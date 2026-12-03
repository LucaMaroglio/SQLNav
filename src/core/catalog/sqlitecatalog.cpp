// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only
//
// Catalogo SQLite: sqlite_schema e PRAGMA table_xinfo. Il DDL è quello
// salvato da SQLite al momento della creazione.

#include "core/catalog/catalog_p.h"

#include <QHash>
#include <QRegularExpression>

namespace SQLNav::Core
{

namespace
{
QString schemaTable(Connection *c, const QString &database)
{
    return c->quoteIdentifier(database.isEmpty() ? QStringLiteral("main") : database) + QStringLiteral(".sqlite_schema");
}
} // namespace

QList<ObjectKind> SqliteCatalog::kinds() const
{
    return {ObjectKind::Table, ObjectKind::View, ObjectKind::Trigger, ObjectKind::Index};
}

QList<ObjectInfo> SqliteCatalog::objects(Connection *c, const QString &database, const QString &, DbError *error)
{
    if (!c) {
        return {};
    }
    // Gli oggetti interni (sqlite_sequence, sqlite_stat1, indici automatici)
    // hanno il prefisso "sqlite_" e non si mostrano.
    QueryResult r;
    if (!query(c,
               QStringLiteral("SELECT type, name, tbl_name, rootpage, sql FROM %1 ORDER BY type, name").arg(schemaTable(c, database)),
               &r,
               error)) {
        return {};
    }
    QHash<QString, int> indexCount; // compresi gli indici automatici di PK e UNIQUE
    QHash<QString, int> triggerCount;
    for (const auto &row : std::as_const(r.rows)) {
        const QString type = row.value(0).toString();
        if (type == QLatin1String("index")) {
            ++indexCount[row.value(2).toString()];
        } else if (type == QLatin1String("trigger")) {
            ++triggerCount[row.value(2).toString()];
        }
    }

    static const QRegularExpression withoutRowid(QStringLiteral("\\)\\s*(?:STRICT\\s*,\\s*)?WITHOUT\\s+ROWID\\s*(?:,\\s*STRICT\\s*)?;?\\s*$"),
                                                 QRegularExpression::CaseInsensitiveOption);
    QList<ObjectInfo> out;
    for (const auto &row : std::as_const(r.rows)) {
        const QString type = row.value(0).toString();
        const QString name = row.value(1).toString();
        if (name.startsWith(QLatin1String("sqlite_"), Qt::CaseInsensitive)) {
            continue;
        }
        ObjectInfo o;
        o.ref.database = database;
        o.ref.name = name;
        if (type == QLatin1String("table")) {
            o.ref.kind = ObjectKind::Table;
            o.set(QStringLiteral("rootPage"), row.value(3).toLongLong());
            o.set(QStringLiteral("hasIndexes"), indexCount.value(name) > 0);
            o.set(QStringLiteral("hasTriggers"), triggerCount.value(name) > 0);
            o.set(QStringLiteral("withoutRowid"), withoutRowid.match(row.value(4).toString()).hasMatch());
        } else if (type == QLatin1String("view")) {
            o.ref.kind = ObjectKind::View;
        } else if (type == QLatin1String("trigger")) {
            o.ref.kind = ObjectKind::Trigger;
            o.ref.table = row.value(2).toString();
            o.set(QStringLiteral("table"), o.ref.table);
        } else if (type == QLatin1String("index")) {
            o.ref.kind = ObjectKind::Index;
            o.ref.table = row.value(2).toString();
            o.set(QStringLiteral("table"), o.ref.table);
            o.set(QStringLiteral("unique"), row.value(4).toString().contains(QRegularExpression(QStringLiteral("^\\s*CREATE\\s+UNIQUE\\b"), QRegularExpression::CaseInsensitiveOption)));
        } else {
            continue;
        }
        out.append(o);
    }

    // Colonne degli indici, con una sola PRAGMA per indice.
    for (ObjectInfo &o : out) {
        if (o.ref.kind != ObjectKind::Index) {
            continue;
        }
        QueryResult cols;
        if (!query(c, QStringLiteral("PRAGMA %1.index_info(%2)").arg(c->quoteIdentifier(database.isEmpty() ? QStringLiteral("main") : database), c->quoteIdentifier(o.ref.name)), &cols, error)) {
            return {};
        }
        QStringList names;
        for (const auto &row : std::as_const(cols.rows)) {
            names.append(row.value(2).isNull() ? QStringLiteral("<expr>") : row.value(2).toString());
        }
        o.set(QStringLiteral("columns"), names.join(QStringLiteral(", ")));
    }

    sortObjects(&out);
    return out;
}

QList<ColumnInfo> SqliteCatalog::columns(Connection *c, const ObjectRef &object, DbError *error)
{
    if (!c) {
        return {};
    }
    QueryResult r;
    const QString db = object.database.isEmpty() ? QStringLiteral("main") : object.database;
    if (!query(c, QStringLiteral("PRAGMA %1.table_xinfo(%2)").arg(c->quoteIdentifier(db), c->quoteIdentifier(object.name)), &r, error)) {
        return {};
    }
    // cid, name, type, notnull, dflt_value, pk, hidden (2/3 = colonna generata)
    QList<ColumnInfo> cols;
    for (const auto &row : std::as_const(r.rows)) {
        const int hidden = row.value(6).toInt();
        if (hidden == 1) {
            continue; // colonne nascoste delle tabelle virtuali
        }
        ColumnInfo col;
        col.name = row.value(1).toString();
        col.type = row.value(2).toString();
        col.nullable = row.value(3).toInt() == 0;
        col.defaultValue = row.value(4);
        col.primaryKey = row.value(5).toInt() > 0;
        if (hidden == 2) {
            col.extra = QStringLiteral("GENERATED VIRTUAL");
        } else if (hidden == 3) {
            col.extra = QStringLiteral("GENERATED STORED");
        }
        cols.append(col);
    }
    if (cols.isEmpty() && error) {
        error->message = QStringLiteral("object not found: %1").arg(object.name);
    }
    return cols;
}

QString SqliteCatalog::ddl(Connection *c, const ObjectRef &object, DbError *error)
{
    if (!c) {
        return {};
    }
    QString type;
    switch (object.kind) {
    case ObjectKind::Table:
        type = QStringLiteral("table");
        break;
    case ObjectKind::View:
        type = QStringLiteral("view");
        break;
    case ObjectKind::Trigger:
        type = QStringLiteral("trigger");
        break;
    case ObjectKind::Index:
        type = QStringLiteral("index");
        break;
    default:
        if (error) {
            error->message = QStringLiteral("unsupported object type");
        }
        return {};
    }
    const QString master = schemaTable(c, object.database);
    QueryResult r;
    if (!query(c, QStringLiteral("SELECT sql FROM %1 WHERE type = %2 AND name = %3").arg(master, c->quoteLiteral(type), c->quoteLiteral(object.name)), &r, error)) {
        return {};
    }
    if (r.rows.isEmpty()) {
        if (error) {
            error->message = QStringLiteral("object not found: %1").arg(object.name);
        }
        return {};
    }
    QStringList parts{terminated(firstValue(r))};
    if (object.kind == ObjectKind::Table) {
        // Indici espliciti (quelli automatici hanno sql NULL) e trigger.
        if (!query(c,
                   QStringLiteral("SELECT sql FROM %1 WHERE type IN ('index', 'trigger') AND tbl_name = %2 AND sql IS NOT NULL "
                                  "ORDER BY type, name")
                       .arg(master, c->quoteLiteral(object.name)),
                   &r,
                   error)) {
            return {};
        }
        QStringList deps;
        for (const auto &row : std::as_const(r.rows)) {
            deps.append(terminated(row.value(0).toString()));
        }
        if (!deps.isEmpty()) {
            parts.append(deps.join(QStringLiteral("\n\n")));
        }
    }
    return parts.join(QStringLiteral("\n\n"));
}

} // namespace SQLNav::Core
