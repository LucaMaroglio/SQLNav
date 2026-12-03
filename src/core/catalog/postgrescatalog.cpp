// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only
//
// Catalogo PostgreSQL: pg_catalog per gli elenchi; il DDL delle tabelle è
// ricostruito (PostgreSQL non ha SHOW CREATE TABLE), gli altri oggetti usano
// le funzioni pg_get_*def. Richiede PostgreSQL 12 o successivo.

#include "core/catalog/catalog_p.h"

#include <QHash>

namespace SQLNav::Core
{

namespace
{
bool pgBool(const QVariant &v)
{
    return v.toString() == QLatin1String("t");
}

QVariant numberOrNull(const QVariant &v)
{
    return v.isNull() ? QVariant() : QVariant(v.toLongLong());
}

/// Decodifica pg_trigger.tgtype.
void decodeTriggerType(int type, ObjectInfo *o)
{
    constexpr int Row = 1, Before = 2, Insert = 4, Delete = 8, Update = 16, Truncate = 32, Instead = 64;
    o->set(QStringLiteral("timing"),
           (type & Instead) ? QStringLiteral("INSTEAD OF") : ((type & Before) ? QStringLiteral("BEFORE") : QStringLiteral("AFTER")));
    QStringList events;
    if (type & Insert) {
        events.append(QStringLiteral("INSERT"));
    }
    if (type & Update) {
        events.append(QStringLiteral("UPDATE"));
    }
    if (type & Delete) {
        events.append(QStringLiteral("DELETE"));
    }
    if (type & Truncate) {
        events.append(QStringLiteral("TRUNCATE"));
    }
    o->set(QStringLiteral("event"), events.join(QStringLiteral(" OR ")));
    o->set(QStringLiteral("level"), (type & Row) ? QStringLiteral("ROW") : QStringLiteral("STATEMENT"));
}
} // namespace

QList<ObjectKind> PostgresCatalog::kinds() const
{
    return {ObjectKind::Table,
            ObjectKind::View,
            ObjectKind::MaterializedView,
            ObjectKind::Function,
            ObjectKind::Procedure,
            ObjectKind::Trigger,
            ObjectKind::Index,
            ObjectKind::Sequence};
}

QStringList PostgresCatalog::schemas(Connection *c, DbError *error)
{
    QueryResult r;
    if (!query(c,
               QStringLiteral("SELECT nspname FROM pg_namespace "
                              "WHERE nspname !~ '^pg_' AND nspname <> 'information_schema' ORDER BY nspname"),
               &r,
               error)) {
        return {};
    }
    QStringList out;
    for (const auto &row : std::as_const(r.rows)) {
        out.append(row.value(0).toString());
    }
    return out;
}

QList<ObjectInfo> PostgresCatalog::objects(Connection *c, const QString &database, const QString &schema, DbError *error)
{
    QList<ObjectInfo> out;
    const QString s = c ? c->quoteLiteral(schema) : QString();
    auto make = [&](ObjectKind kind, const QString &name) {
        ObjectInfo o;
        o.ref.database = database;
        o.ref.schema = schema;
        o.ref.kind = kind;
        o.ref.name = name;
        return o;
    };

    // Relazioni: tabelle, viste, viste materializzate, sequenze.
    QueryResult r;
    if (!query(c,
               QStringLiteral("SELECT c.relname, c.relkind, pg_get_userbyid(c.relowner), "
                              "CASE WHEN c.reltuples < 0 THEN NULL ELSE c.reltuples::bigint END, "
                              "CASE WHEN c.relkind IN ('r', 'p', 'm') THEN pg_total_relation_size(c.oid) END, "
                              "obj_description(c.oid, 'pg_class'), c.relhasindex, c.relhastriggers, c.relispartition "
                              "FROM pg_class c JOIN pg_namespace n ON n.oid = c.relnamespace "
                              "WHERE n.nspname = %1 AND c.relkind IN ('r', 'p', 'v', 'm', 'S')")
                   .arg(s),
               &r,
               error)) {
        return {};
    }
    QHash<QString, qsizetype> sequences;
    for (const auto &row : std::as_const(r.rows)) {
        const QString kind = row.value(1).toString();
        ObjectKind k = ObjectKind::Table;
        if (kind == QLatin1String("v")) {
            k = ObjectKind::View;
        } else if (kind == QLatin1String("m")) {
            k = ObjectKind::MaterializedView;
        } else if (kind == QLatin1String("S")) {
            k = ObjectKind::Sequence;
        }
        ObjectInfo o = make(k, row.value(0).toString());
        o.set(QStringLiteral("owner"), row.value(2));
        if (k == ObjectKind::Table || k == ObjectKind::MaterializedView) {
            o.set(QStringLiteral("rows"), numberOrNull(row.value(3)));
            o.set(QStringLiteral("size"), numberOrNull(row.value(4)));
            o.set(QStringLiteral("hasIndexes"), pgBool(row.value(6)));
        }
        if (k == ObjectKind::Table) {
            o.set(QStringLiteral("hasTriggers"), pgBool(row.value(7)));
            if (kind == QLatin1String("p")) {
                o.set(QStringLiteral("partitioned"), true);
            }
            if (pgBool(row.value(8))) {
                o.set(QStringLiteral("partition"), true);
            }
        }
        o.set(QStringLiteral("comment"), row.value(5));
        if (k == ObjectKind::Sequence) {
            sequences.insert(o.ref.name, out.size());
        }
        out.append(o);
    }

    if (!sequences.isEmpty()) {
        if (!query(c,
                   QStringLiteral("SELECT c.relname, format_type(q.seqtypid, NULL), q.seqstart, q.seqincrement, q.seqmin, q.seqmax, q.seqcycle "
                                  "FROM pg_sequence q JOIN pg_class c ON c.oid = q.seqrelid JOIN pg_namespace n ON n.oid = c.relnamespace "
                                  "WHERE n.nspname = %1")
                       .arg(s),
                   &r,
                   error)) {
            return {};
        }
        for (const auto &row : std::as_const(r.rows)) {
            const auto it = sequences.constFind(row.value(0).toString());
            if (it == sequences.constEnd()) {
                continue;
            }
            ObjectInfo &o = out[*it];
            o.set(QStringLiteral("dataType"), row.value(1));
            o.set(QStringLiteral("start"), numberOrNull(row.value(2)));
            o.set(QStringLiteral("increment"), numberOrNull(row.value(3)));
            o.set(QStringLiteral("minValue"), numberOrNull(row.value(4)));
            o.set(QStringLiteral("maxValue"), numberOrNull(row.value(5)));
            o.set(QStringLiteral("cycle"), pgBool(row.value(6)));
        }
    }

    // Funzioni e procedure (escluse aggregate e window).
    if (!query(c,
               QStringLiteral("SELECT p.proname, p.prokind, pg_get_function_identity_arguments(p.oid), "
                              "CASE WHEN p.prokind = 'f' THEN pg_get_function_result(p.oid) END, l.lanname, "
                              "pg_get_userbyid(p.proowner), obj_description(p.oid, 'pg_proc') "
                              "FROM pg_proc p JOIN pg_namespace n ON n.oid = p.pronamespace JOIN pg_language l ON l.oid = p.prolang "
                              "WHERE n.nspname = %1 AND p.prokind IN ('f', 'p')")
                   .arg(s),
               &r,
               error)) {
        return {};
    }
    for (const auto &row : std::as_const(r.rows)) {
        ObjectInfo o = make(row.value(1).toString() == QLatin1String("p") ? ObjectKind::Procedure : ObjectKind::Function, row.value(0).toString());
        o.ref.arguments = row.value(2).toString();
        if (o.ref.arguments.isNull()) {
            o.ref.arguments = QStringLiteral(""); // non nullo: distingue "f()" da "f"
        }
        o.set(QStringLiteral("arguments"), o.ref.arguments);
        if (o.ref.kind == ObjectKind::Function) {
            o.set(QStringLiteral("returns"), row.value(3));
        }
        o.set(QStringLiteral("language"), row.value(4));
        o.set(QStringLiteral("owner"), row.value(5));
        o.set(QStringLiteral("comment"), row.value(6));
        out.append(o);
    }

    // Trigger (esclusi quelli interni dei vincoli).
    if (!query(c,
               QStringLiteral("SELECT t.tgname, c.relname, t.tgtype, p.proname, t.tgenabled "
                              "FROM pg_trigger t JOIN pg_class c ON c.oid = t.tgrelid JOIN pg_namespace n ON n.oid = c.relnamespace "
                              "JOIN pg_proc p ON p.oid = t.tgfoid "
                              "WHERE NOT t.tgisinternal AND n.nspname = %1")
                   .arg(s),
               &r,
               error)) {
        return {};
    }
    for (const auto &row : std::as_const(r.rows)) {
        ObjectInfo o = make(ObjectKind::Trigger, row.value(0).toString());
        o.ref.table = row.value(1).toString();
        o.set(QStringLiteral("table"), o.ref.table);
        decodeTriggerType(row.value(2).toInt(), &o);
        o.set(QStringLiteral("function"), row.value(3));
        o.set(QStringLiteral("enabled"), row.value(4).toString() != QLatin1String("D"));
        out.append(o);
    }

    // Indici.
    if (!query(c,
               QStringLiteral("SELECT i.relname, t.relname, x.indisunique, x.indisprimary, am.amname, "
                              "(SELECT string_agg(pg_get_indexdef(i.oid, k, true), ', ' ORDER BY k) FROM generate_series(1, x.indnkeyatts) k), "
                              "pg_relation_size(i.oid) "
                              "FROM pg_index x JOIN pg_class i ON i.oid = x.indexrelid JOIN pg_class t ON t.oid = x.indrelid "
                              "JOIN pg_namespace n ON n.oid = i.relnamespace JOIN pg_am am ON am.oid = i.relam "
                              "WHERE n.nspname = %1")
                   .arg(s),
               &r,
               error)) {
        return {};
    }
    for (const auto &row : std::as_const(r.rows)) {
        ObjectInfo o = make(ObjectKind::Index, row.value(0).toString());
        o.ref.table = row.value(1).toString();
        o.set(QStringLiteral("table"), o.ref.table);
        o.set(QStringLiteral("unique"), pgBool(row.value(2)));
        o.set(QStringLiteral("primary"), pgBool(row.value(3)));
        o.set(QStringLiteral("method"), row.value(4));
        o.set(QStringLiteral("columns"), row.value(5));
        o.set(QStringLiteral("size"), numberOrNull(row.value(6)));
        out.append(o);
    }

    sortObjects(&out);
    return out;
}

QString PostgresCatalog::relationOid(Connection *c, const QString &schema, const QString &name, DbError *error)
{
    QueryResult r;
    if (!query(c,
               QStringLiteral("SELECT c.oid FROM pg_class c JOIN pg_namespace n ON n.oid = c.relnamespace WHERE n.nspname = %1 AND c.relname = %2")
                   .arg(c->quoteLiteral(schema), c->quoteLiteral(name)),
               &r,
               error)) {
        return {};
    }
    const QString oid = firstValue(r);
    if (oid.isEmpty() && error) {
        error->message = QStringLiteral("object not found: %1.%2").arg(schema, name);
    }
    return oid;
}

QList<ColumnInfo> PostgresCatalog::columns(Connection *c, const ObjectRef &object, DbError *error)
{
    if (!c) {
        return {};
    }
    const QString oid = relationOid(c, object.schema, object.name, error);
    if (oid.isEmpty()) {
        return {};
    }
    QueryResult r;
    if (!query(c,
               QStringLiteral("SELECT a.attname, format_type(a.atttypid, a.atttypmod), a.attnotnull, pg_get_expr(d.adbin, d.adrelid), "
                              "a.attidentity, a.attgenerated, "
                              "(SELECT quote_ident(co.collname) FROM pg_collation co WHERE co.oid = a.attcollation AND a.attcollation <> t.typcollation), "
                              "col_description(a.attrelid, a.attnum), "
                              "EXISTS (SELECT 1 FROM pg_index x WHERE x.indrelid = a.attrelid AND x.indisprimary AND a.attnum = ANY (x.indkey)) "
                              "FROM pg_attribute a JOIN pg_type t ON t.oid = a.atttypid "
                              "LEFT JOIN pg_attrdef d ON d.adrelid = a.attrelid AND d.adnum = a.attnum "
                              "WHERE a.attrelid = %1 AND a.attnum > 0 AND NOT a.attisdropped ORDER BY a.attnum")
                   .arg(oid),
               &r,
               error)) {
        return {};
    }
    QList<ColumnInfo> cols;
    for (const auto &row : std::as_const(r.rows)) {
        ColumnInfo col;
        col.name = row.value(0).toString();
        col.type = row.value(1).toString();
        col.nullable = !pgBool(row.value(2));
        const QString identity = row.value(4).toString();
        const QString generated = row.value(5).toString();
        if (identity == QLatin1String("a")) {
            col.extra = QStringLiteral("GENERATED ALWAYS AS IDENTITY");
        } else if (identity == QLatin1String("d")) {
            col.extra = QStringLiteral("GENERATED BY DEFAULT AS IDENTITY");
        } else if (generated == QLatin1String("s")) {
            col.extra = QStringLiteral("GENERATED ALWAYS AS (%1) STORED").arg(row.value(3).toString());
        } else if (generated == QLatin1String("v")) { // colonne virtuali, PostgreSQL 18
            col.extra = QStringLiteral("GENERATED ALWAYS AS (%1) VIRTUAL").arg(row.value(3).toString());
        }
        if (generated.isEmpty() && !row.value(3).isNull()) {
            col.defaultValue = row.value(3);
        }
        col.collation = row.value(6).toString();
        col.comment = row.value(7).toString();
        col.primaryKey = pgBool(row.value(8));
        cols.append(col);
    }
    return cols;
}

QString PostgresCatalog::dependentsDdl(Connection *c, const QString &oid, DbError *error)
{
    QStringList parts;
    QueryResult r;
    if (!query(c,
               QStringLiteral("SELECT pg_get_indexdef(x.indexrelid) FROM pg_index x JOIN pg_class i ON i.oid = x.indexrelid "
                              "WHERE x.indrelid = %1 AND NOT EXISTS (SELECT 1 FROM pg_constraint k WHERE k.conindid = x.indexrelid "
                              "AND k.conrelid = x.indrelid AND k.contype IN ('p', 'u', 'x')) ORDER BY i.relname")
                   .arg(oid),
               &r,
               error)) {
        return {};
    }
    for (const auto &row : std::as_const(r.rows)) {
        parts.append(terminated(row.value(0).toString()));
    }
    if (!query(c, QStringLiteral("SELECT pg_get_triggerdef(oid, true) FROM pg_trigger WHERE tgrelid = %1 AND NOT tgisinternal ORDER BY tgname").arg(oid), &r, error)) {
        return {};
    }
    for (const auto &row : std::as_const(r.rows)) {
        parts.append(terminated(row.value(0).toString()));
    }
    return parts.join(QLatin1Char('\n'));
}

QString PostgresCatalog::tableDdl(Connection *c, const ObjectRef &object, DbError *error)
{
    const QString oid = relationOid(c, object.schema, object.name, error);
    if (oid.isEmpty()) {
        return {};
    }
    const QString table = c->quoteIdentifier(object.schema) + QLatin1Char('.') + c->quoteIdentifier(object.name);

    QueryResult r;
    if (!query(c,
               QStringLiteral("SELECT c.relpersistence, c.relkind, pg_get_partkeydef(c.oid), obj_description(c.oid, 'pg_class') FROM pg_class c WHERE c.oid = %1")
                   .arg(oid),
               &r,
               error)
        || r.rows.isEmpty()) {
        return {};
    }
    const bool unlogged = r.rows.first().value(0).toString() == QLatin1String("u");
    const QString partitionKey = r.rows.first().value(2).toString();
    const QVariant tableComment = r.rows.first().value(3);

    const QList<ColumnInfo> cols = columns(c, object, error);
    if (cols.isEmpty() && error && !error->isEmpty()) {
        return {};
    }
    QStringList lines;
    for (const ColumnInfo &col : cols) {
        QString line = QStringLiteral("    %1 %2").arg(c->quoteIdentifier(col.name), col.type);
        if (!col.collation.isEmpty()) {
            line += QStringLiteral(" COLLATE ") + col.collation;
        }
        if (!col.extra.isEmpty()) {
            line += QLatin1Char(' ') + col.extra;
        } else if (!col.defaultValue.isNull()) {
            line += QStringLiteral(" DEFAULT ") + col.defaultValue.toString();
        }
        if (!col.nullable) {
            line += QStringLiteral(" NOT NULL");
        }
        lines.append(line);
    }

    if (!query(c,
               QStringLiteral("SELECT conname, pg_get_constraintdef(oid, true) FROM pg_constraint "
                              "WHERE conrelid = %1 AND contype IN ('p', 'u', 'c', 'f', 'x') "
                              "ORDER BY CASE contype WHEN 'p' THEN 0 WHEN 'u' THEN 1 WHEN 'c' THEN 2 WHEN 'x' THEN 3 ELSE 4 END, conname")
                   .arg(oid),
               &r,
               error)) {
        return {};
    }
    for (const auto &row : std::as_const(r.rows)) {
        lines.append(QStringLiteral("    CONSTRAINT %1 %2").arg(c->quoteIdentifier(row.value(0).toString()), row.value(1).toString()));
    }

    QString sql = QStringLiteral("CREATE %1TABLE %2 (\n%3\n)").arg(unlogged ? QStringLiteral("UNLOGGED ") : QString(), table, lines.join(QStringLiteral(",\n")));
    if (!partitionKey.isEmpty()) {
        sql += QStringLiteral(" PARTITION BY ") + partitionKey;
    }
    sql += QLatin1Char(';');

    QStringList parts{sql};
    QStringList comments;
    if (!tableComment.isNull()) {
        comments.append(QStringLiteral("COMMENT ON TABLE %1 IS %2;").arg(table, c->quoteLiteral(tableComment.toString())));
    }
    for (const ColumnInfo &col : cols) {
        if (!col.comment.isEmpty()) {
            comments.append(QStringLiteral("COMMENT ON COLUMN %1.%2 IS %3;").arg(table, c->quoteIdentifier(col.name), c->quoteLiteral(col.comment)));
        }
    }
    if (!comments.isEmpty()) {
        parts.append(comments.join(QLatin1Char('\n')));
    }
    DbError depError;
    const QString deps = dependentsDdl(c, oid, &depError);
    if (!depError.isEmpty()) {
        if (error) {
            *error = depError;
        }
        return {};
    }
    if (!deps.isEmpty()) {
        parts.append(deps);
    }
    return parts.join(QStringLiteral("\n\n"));
}

QString PostgresCatalog::indexDdl(Connection *c, const ObjectRef &object, DbError *error)
{
    const QString oid = relationOid(c, object.schema, object.name, error);
    if (oid.isEmpty()) {
        return {};
    }
    // Gli indici dei vincoli (PK, UNIQUE, EXCLUDE) si creano con ALTER TABLE.
    QueryResult r;
    if (!query(c,
               QStringLiteral("SELECT k.conname, pg_get_constraintdef(k.oid, true), k.conrelid::regclass::text FROM pg_constraint k "
                              "WHERE k.conindid = %1 AND k.contype IN ('p', 'u', 'x') AND k.conrelid = (SELECT indrelid FROM pg_index WHERE indexrelid = %1)")
                   .arg(oid),
               &r,
               error)) {
        return {};
    }
    if (!r.rows.isEmpty()) {
        const auto &row = r.rows.first();
        return QStringLiteral("ALTER TABLE %1 ADD CONSTRAINT %2 %3;").arg(row.value(2).toString(), c->quoteIdentifier(row.value(0).toString()), row.value(1).toString());
    }
    if (!query(c, QStringLiteral("SELECT pg_get_indexdef(%1)").arg(oid), &r, error)) {
        return {};
    }
    return terminated(firstValue(r));
}

QString PostgresCatalog::sequenceDdl(Connection *c, const ObjectRef &object, DbError *error)
{
    const QString oid = relationOid(c, object.schema, object.name, error);
    if (oid.isEmpty()) {
        return {};
    }
    QueryResult r;
    if (!query(c,
               QStringLiteral("SELECT format_type(seqtypid, NULL), seqstart, seqincrement, seqmin, seqmax, seqcache, seqcycle FROM pg_sequence WHERE seqrelid = %1")
                   .arg(oid),
               &r,
               error)
        || r.rows.isEmpty()) {
        return {};
    }
    const auto &row = r.rows.first();
    return QStringLiteral("CREATE SEQUENCE %1.%2\n    AS %3\n    START WITH %4\n    INCREMENT BY %5\n    MINVALUE %6\n    MAXVALUE %7\n    CACHE %8\n    %9;")
        .arg(c->quoteIdentifier(object.schema),
             c->quoteIdentifier(object.name),
             row.value(0).toString(),
             row.value(1).toString(),
             row.value(2).toString(),
             row.value(3).toString(),
             row.value(4).toString(),
             row.value(5).toString(),
             pgBool(row.value(6)) ? QStringLiteral("CYCLE") : QStringLiteral("NO CYCLE"));
}

QString PostgresCatalog::ddl(Connection *c, const ObjectRef &object, DbError *error)
{
    if (!c) {
        return {};
    }
    const QString name = c->quoteIdentifier(object.schema) + QLatin1Char('.') + c->quoteIdentifier(object.name);
    QueryResult r;
    switch (object.kind) {
    case ObjectKind::Table:
        return tableDdl(c, object, error);
    case ObjectKind::View:
    case ObjectKind::MaterializedView: {
        const QString oid = relationOid(c, object.schema, object.name, error);
        if (oid.isEmpty() || !query(c, QStringLiteral("SELECT pg_get_viewdef(%1, true)").arg(oid), &r, error)) {
            return {};
        }
        QString def = terminated(firstValue(r));
        def.chop(1); // senza ";": lo aggiunge la forma finale
        if (object.kind == ObjectKind::View) {
            return QStringLiteral("CREATE OR REPLACE VIEW %1 AS\n%2;").arg(name, def);
        }
        QString sql = QStringLiteral("CREATE MATERIALIZED VIEW %1 AS\n%2\nWITH DATA;").arg(name, def);
        const QString deps = dependentsDdl(c, oid, error);
        return deps.isEmpty() ? sql : sql + QStringLiteral("\n\n") + deps;
    }
    case ObjectKind::Function:
    case ObjectKind::Procedure:
        if (!query(c,
                   QStringLiteral("SELECT pg_get_functiondef(p.oid) FROM pg_proc p JOIN pg_namespace n ON n.oid = p.pronamespace "
                                  "WHERE n.nspname = %1 AND p.proname = %2 AND pg_get_function_identity_arguments(p.oid) = %3")
                       .arg(c->quoteLiteral(object.schema), c->quoteLiteral(object.name), c->quoteLiteral(object.arguments)),
                   &r,
                   error)) {
            return {};
        }
        if (r.rows.isEmpty() && error) {
            error->message = QStringLiteral("function not found: %1").arg(object.displayName());
        }
        return terminated(firstValue(r));
    case ObjectKind::Trigger: {
        const QString table = relationOid(c, object.schema, object.table, error);
        if (table.isEmpty()
            || !query(c,
                      QStringLiteral("SELECT pg_get_triggerdef(oid, true) FROM pg_trigger WHERE tgrelid = %1 AND tgname = %2").arg(table, c->quoteLiteral(object.name)),
                      &r,
                      error)) {
            return {};
        }
        return terminated(firstValue(r));
    }
    case ObjectKind::Index:
        return indexDdl(c, object, error);
    case ObjectKind::Sequence:
        return sequenceDdl(c, object, error);
    }
    return {};
}

} // namespace SQLNav::Core
