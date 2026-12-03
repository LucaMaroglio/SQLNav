// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only
//
// Catalogo MySQL/MariaDB: information_schema per gli elenchi, SHOW CREATE per il DDL.

#include "core/catalog/catalog_p.h"

#include <KLocalizedString>

#include <QHash>

namespace SQLNav::Core
{

namespace
{
/// Colonna del risultato il cui nome inizia con uno dei prefissi (SHOW CREATE ...).
QString columnStartingWith(const QueryResult &r, std::initializer_list<const char *> prefixes)
{
    if (r.rows.isEmpty()) {
        return {};
    }
    for (int i = 0; i < r.columns.size(); ++i) {
        for (const char *p : prefixes) {
            if (r.columns.at(i).startsWith(QLatin1String(p), Qt::CaseInsensitive)) {
                return r.rows.first().value(i).toString();
            }
        }
    }
    return {};
}

QVariant numberOrNull(const QVariant &v)
{
    return v.isNull() ? QVariant() : QVariant(v.toLongLong());
}

/// Esegue SHOW CREATE ... e restituisce l'istruzione terminata da ";".
/// Se il server nasconde la definizione (colonna NULL), restituisce un errore.
QString showCreate(Connection *c, const QString &sql, const QString &objectName, std::initializer_list<const char *> columns, DbError *error)
{
    QueryResult r;
    DbError local;
    if (!c->execute(sql, &r, &local)) {
        if (error) {
            *error = local;
        }
        return {};
    }
    const QString def = columnStartingWith(r, columns);
    if (def.isEmpty()) {
        if (error) {
            error->code = DefinitionNotVisibleError;
            error->message = i18n("The server does not show the definition of %1 to this user. "
                                  "The user must be the definer of the object or have the privilege to read it (SHOW_ROUTINE on MySQL 8).",
                                  objectName);
        }
        return {};
    }
    return terminated(def);
}
} // namespace

MySqlCatalog::MySqlCatalog(Engine engine)
    : m_engine(engine)
{
}

QList<ObjectKind> MySqlCatalog::kinds() const
{
    QList<ObjectKind> k{ObjectKind::Table, ObjectKind::View, ObjectKind::Function, ObjectKind::Procedure, ObjectKind::Trigger, ObjectKind::Index};
    if (m_engine == Engine::MariaDB) {
        k.append(ObjectKind::Sequence);
    }
    return k;
}

QList<ObjectInfo> MySqlCatalog::objects(Connection *c, const QString &database, const QString &, DbError *error)
{
    QList<ObjectInfo> out;
    const QString db = c ? c->quoteLiteral(database) : QString();

    // Tabelle, viste e (MariaDB) sequenze.
    QueryResult r;
    if (!query(c,
               QStringLiteral("SELECT TABLE_NAME, TABLE_TYPE, ENGINE, TABLE_ROWS, DATA_LENGTH, INDEX_LENGTH, AUTO_INCREMENT, "
                              "CREATE_TIME, UPDATE_TIME, TABLE_COLLATION, TABLE_COMMENT "
                              "FROM information_schema.TABLES WHERE TABLE_SCHEMA = %1")
                   .arg(db),
               &r,
               error)) {
        return {};
    }
    QHash<QString, qsizetype> views;
    for (const auto &row : std::as_const(r.rows)) {
        ObjectInfo o;
        o.ref.database = database;
        o.ref.name = row.value(0).toString();
        const QString type = row.value(1).toString();
        if (type == QLatin1String("VIEW") || type == QLatin1String("SYSTEM VIEW")) {
            o.ref.kind = ObjectKind::View;
            views.insert(o.ref.name, out.size());
        } else if (type == QLatin1String("SEQUENCE")) {
            o.ref.kind = ObjectKind::Sequence;
        } else {
            o.ref.kind = ObjectKind::Table;
            o.set(QStringLiteral("engine"), row.value(2));
            o.set(QStringLiteral("rows"), numberOrNull(row.value(3)));
            o.set(QStringLiteral("dataLength"), numberOrNull(row.value(4)));
            o.set(QStringLiteral("indexLength"), numberOrNull(row.value(5)));
            o.set(QStringLiteral("autoIncrement"), numberOrNull(row.value(6)));
            o.set(QStringLiteral("created"), row.value(7));
            o.set(QStringLiteral("updated"), row.value(8));
            o.set(QStringLiteral("collation"), row.value(9));
            o.set(QStringLiteral("comment"), row.value(10));
        }
        out.append(o);
    }

    if (!query(c,
               QStringLiteral("SELECT TABLE_NAME, DEFINER, SECURITY_TYPE, CHECK_OPTION, IS_UPDATABLE "
                              "FROM information_schema.VIEWS WHERE TABLE_SCHEMA = %1")
                   .arg(db),
               &r,
               error)) {
        return {};
    }
    for (const auto &row : std::as_const(r.rows)) {
        const auto it = views.constFind(row.value(0).toString());
        if (it == views.constEnd()) {
            continue;
        }
        ObjectInfo &o = out[*it];
        o.set(QStringLiteral("definer"), row.value(1));
        o.set(QStringLiteral("security"), row.value(2));
        o.set(QStringLiteral("checkOption"), row.value(3));
        o.set(QStringLiteral("updatable"), row.value(4).toString() == QLatin1String("YES"));
    }

    // Routine e loro parametri.
    QHash<QString, QString> args; // "TIPO\x1fnome" -> elenco parametri
    if (!query(c,
               QStringLiteral("SELECT ROUTINE_TYPE, SPECIFIC_NAME, GROUP_CONCAT(CONCAT_WS(' ', IF(ROUTINE_TYPE = 'PROCEDURE', PARAMETER_MODE, NULL), "
                              "PARAMETER_NAME, DTD_IDENTIFIER) ORDER BY ORDINAL_POSITION SEPARATOR ', ') "
                              "FROM information_schema.PARAMETERS WHERE SPECIFIC_SCHEMA = %1 AND ORDINAL_POSITION > 0 "
                              "GROUP BY ROUTINE_TYPE, SPECIFIC_NAME")
                   .arg(db),
               &r,
               error)) {
        return {};
    }
    for (const auto &row : std::as_const(r.rows)) {
        args.insert(row.value(0).toString() + QLatin1Char('\x1f') + row.value(1).toString(), row.value(2).toString());
    }
    if (!query(c,
               QStringLiteral("SELECT ROUTINE_TYPE, ROUTINE_NAME, DTD_IDENTIFIER, DEFINER, SECURITY_TYPE, CREATED, LAST_ALTERED, ROUTINE_COMMENT "
                              "FROM information_schema.ROUTINES WHERE ROUTINE_SCHEMA = %1")
                   .arg(db),
               &r,
               error)) {
        return {};
    }
    for (const auto &row : std::as_const(r.rows)) {
        const QString type = row.value(0).toString();
        ObjectInfo o;
        if (type == QLatin1String("FUNCTION")) {
            o.ref.kind = ObjectKind::Function;
        } else if (type == QLatin1String("PROCEDURE")) {
            o.ref.kind = ObjectKind::Procedure;
        } else {
            continue; // PACKAGE di MariaDB: non gestiti
        }
        o.ref.database = database;
        o.ref.name = row.value(1).toString();
        o.set(QStringLiteral("arguments"), args.value(type + QLatin1Char('\x1f') + o.ref.name));
        if (o.ref.kind == ObjectKind::Function) {
            o.set(QStringLiteral("returns"), row.value(2));
        }
        o.set(QStringLiteral("definer"), row.value(3));
        o.set(QStringLiteral("security"), row.value(4));
        o.set(QStringLiteral("created"), row.value(5));
        o.set(QStringLiteral("updated"), row.value(6));
        o.set(QStringLiteral("comment"), row.value(7));
        out.append(o);
    }

    // Trigger.
    if (!query(c,
               QStringLiteral("SELECT TRIGGER_NAME, EVENT_OBJECT_TABLE, ACTION_TIMING, EVENT_MANIPULATION, DEFINER, CREATED "
                              "FROM information_schema.TRIGGERS WHERE TRIGGER_SCHEMA = %1")
                   .arg(db),
               &r,
               error)) {
        return {};
    }
    for (const auto &row : std::as_const(r.rows)) {
        ObjectInfo o;
        o.ref.kind = ObjectKind::Trigger;
        o.ref.database = database;
        o.ref.name = row.value(0).toString();
        o.ref.table = row.value(1).toString();
        o.set(QStringLiteral("table"), o.ref.table);
        o.set(QStringLiteral("timing"), row.value(2));
        o.set(QStringLiteral("event"), row.value(3));
        o.set(QStringLiteral("definer"), row.value(4));
        o.set(QStringLiteral("created"), row.value(5));
        out.append(o);
    }

    // Indici (una riga per colonna in STATISTICS).
    if (!query(c,
               QStringLiteral("SELECT TABLE_NAME, INDEX_NAME, MIN(NON_UNIQUE), MIN(INDEX_TYPE), "
                              "GROUP_CONCAT(CONCAT(COLUMN_NAME, IF(SUB_PART IS NULL, '', CONCAT('(', SUB_PART, ')'))) "
                              "ORDER BY SEQ_IN_INDEX SEPARATOR ', ') "
                              "FROM information_schema.STATISTICS WHERE TABLE_SCHEMA = %1 GROUP BY TABLE_NAME, INDEX_NAME")
                   .arg(db),
               &r,
               error)) {
        return {};
    }
    for (const auto &row : std::as_const(r.rows)) {
        ObjectInfo o;
        o.ref.kind = ObjectKind::Index;
        o.ref.database = database;
        o.ref.name = row.value(1).toString();
        o.ref.table = row.value(0).toString();
        o.set(QStringLiteral("table"), o.ref.table);
        o.set(QStringLiteral("primary"), o.ref.name == QLatin1String("PRIMARY"));
        o.set(QStringLiteral("unique"), row.value(2).toInt() == 0);
        o.set(QStringLiteral("method"), row.value(3));
        o.set(QStringLiteral("columns"), row.value(4));
        out.append(o);
    }

    sortObjects(&out);
    return out;
}

QList<ColumnInfo> MySqlCatalog::columns(Connection *c, const ObjectRef &object, DbError *error)
{
    QueryResult r;
    if (!c
        || !query(c,
                  QStringLiteral("SELECT COLUMN_NAME, COLUMN_TYPE, IS_NULLABLE, COLUMN_DEFAULT, COLUMN_KEY, EXTRA, COLLATION_NAME, COLUMN_COMMENT "
                                 "FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = %1 AND TABLE_NAME = %2 ORDER BY ORDINAL_POSITION")
                      .arg(c->quoteLiteral(object.database), c->quoteLiteral(object.name)),
                  &r,
                  error)) {
        return {};
    }
    QList<ColumnInfo> cols;
    for (const auto &row : std::as_const(r.rows)) {
        ColumnInfo col;
        col.name = row.value(0).toString();
        col.type = row.value(1).toString();
        col.nullable = row.value(2).toString() == QLatin1String("YES");
        // MariaDB >= 10.2.7 restituisce il default come espressione ("NULL" se assente).
        const QVariant def = row.value(3);
        if (!def.isNull() && !(m_engine == Engine::MariaDB && def.toString() == QLatin1String("NULL"))) {
            col.defaultValue = def;
        }
        col.primaryKey = row.value(4).toString() == QLatin1String("PRI");
        col.extra = row.value(5).toString();
        col.collation = row.value(6).toString();
        col.comment = row.value(7).toString();
        cols.append(col);
    }
    return cols;
}

QString MySqlCatalog::indexDdl(Connection *c, const ObjectRef &object, DbError *error)
{
    QueryResult r;
    if (!query(c,
               QStringLiteral("SELECT NON_UNIQUE, INDEX_TYPE, COLUMN_NAME, SUB_PART, COLLATION "
                              "FROM information_schema.STATISTICS WHERE TABLE_SCHEMA = %1 AND TABLE_NAME = %2 AND INDEX_NAME = %3 "
                              "ORDER BY SEQ_IN_INDEX")
                   .arg(c->quoteLiteral(object.database), c->quoteLiteral(object.table), c->quoteLiteral(object.name)),
               &r,
               error)) {
        return {};
    }
    if (r.rows.isEmpty()) {
        if (error) {
            error->message = QStringLiteral("index not found");
        }
        return {};
    }
    QStringList cols;
    for (const auto &row : std::as_const(r.rows)) {
        QString col = c->quoteIdentifier(row.value(2).toString());
        if (!row.value(3).isNull()) {
            col += QStringLiteral("(%1)").arg(row.value(3).toString());
        }
        if (row.value(4).toString() == QLatin1String("D")) {
            col += QStringLiteral(" DESC");
        }
        cols.append(col);
    }
    const QString table = c->quoteIdentifier(object.database) + QLatin1Char('.') + c->quoteIdentifier(object.table);
    if (object.name == QLatin1String("PRIMARY")) {
        return QStringLiteral("ALTER TABLE %1 ADD PRIMARY KEY (%2);").arg(table, cols.join(QStringLiteral(", ")));
    }
    const QString type = r.rows.first().value(1).toString();
    QString prefix;
    QString using_;
    if (type == QLatin1String("FULLTEXT") || type == QLatin1String("SPATIAL")) {
        prefix = type + QLatin1Char(' ');
    } else {
        if (r.rows.first().value(0).toInt() == 0) {
            prefix = QStringLiteral("UNIQUE ");
        }
        if (type == QLatin1String("HASH")) {
            using_ = QStringLiteral(" USING HASH");
        }
    }
    return QStringLiteral("CREATE %1INDEX %2 ON %3 (%4)%5;").arg(prefix, c->quoteIdentifier(object.name), table, cols.join(QStringLiteral(", ")), using_);
}

QString MySqlCatalog::ddl(Connection *c, const ObjectRef &object, DbError *error)
{
    if (!c) {
        return {};
    }
    const QString name = c->quoteIdentifier(object.database) + QLatin1Char('.') + c->quoteIdentifier(object.name);
    switch (object.kind) {
    case ObjectKind::Table: {
        const QString table = showCreate(c, QStringLiteral("SHOW CREATE TABLE %1").arg(name), object.name, {"Create Table"}, error);
        if (table.isEmpty()) {
            return {};
        }
        QStringList parts{table};
        // Trigger della tabella.
        QueryResult t;
        if (!query(c,
                   QStringLiteral("SELECT TRIGGER_NAME FROM information_schema.TRIGGERS WHERE TRIGGER_SCHEMA = %1 AND EVENT_OBJECT_TABLE = %2 "
                                  "ORDER BY ACTION_TIMING, EVENT_MANIPULATION, ACTION_ORDER")
                       .arg(c->quoteLiteral(object.database), c->quoteLiteral(object.name)),
                   &t,
                   error)) {
            return {};
        }
        for (const auto &row : std::as_const(t.rows)) {
            ObjectRef trg{object.database, QString(), ObjectKind::Trigger, row.value(0).toString(), object.name, QString()};
            const QString d = ddl(c, trg, error);
            if (d.isEmpty()) {
                return {};
            }
            parts.append(d);
        }
        return parts.join(QStringLiteral("\n\n"));
    }
    case ObjectKind::View:
        // SHOW CREATE TABLE funziona anche sulle viste (comprese quelle di sistema).
        return showCreate(c, QStringLiteral("SHOW CREATE TABLE %1").arg(name), object.name, {"Create View", "Create Table"}, error);
    case ObjectKind::Function:
        return showCreate(c, QStringLiteral("SHOW CREATE FUNCTION %1").arg(name), object.name, {"Create Function"}, error);
    case ObjectKind::Procedure:
        return showCreate(c, QStringLiteral("SHOW CREATE PROCEDURE %1").arg(name), object.name, {"Create Procedure"}, error);
    case ObjectKind::Trigger:
        return showCreate(c, QStringLiteral("SHOW CREATE TRIGGER %1").arg(name), object.name, {"SQL Original Statement"}, error);
    case ObjectKind::Sequence:
        return showCreate(c, QStringLiteral("SHOW CREATE SEQUENCE %1").arg(name), object.name, {"Create Table"}, error);
    case ObjectKind::Index:
        return indexDdl(c, object, error);
    case ObjectKind::MaterializedView:
        break;
    }
    if (error) {
        error->message = QStringLiteral("unsupported object type");
    }
    return {};
}

} // namespace SQLNav::Core
