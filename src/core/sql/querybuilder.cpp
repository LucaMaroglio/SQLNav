// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "core/sql/querybuilder.h"

#include "core/driver/sqldialect.h"

#include <QHash>
#include <QRegularExpression>
#include <QSet>

namespace SQLNav::Core
{

namespace
{

/// Parole riservate comuni ai tre motori (SQL standard, MySQL, PostgreSQL,
/// SQLite): fra virgolette anche se il nome è altrimenti valido.
const QSet<QString> &reservedWords()
{
    static const QSet<QString> words = [] {
        const char *list[] = {
            "add",      "all",       "alter",    "analyze",   "and",       "as",        "asc",       "between",  "both",     "by",
            "case",     "cast",      "check",    "collate",   "column",    "constraint", "create",   "cross",    "current_date",
            "current_time", "current_timestamp", "current_user", "database", "default", "delete", "desc", "distinct", "drop",
            "else",     "end",       "except",   "exists",    "false",     "fetch",     "for",       "foreign",  "from",     "full",
            "grant",    "group",     "having",   "if",        "in",        "index",     "inner",     "insert",   "intersect", "interval",
            "into",     "is",        "join",     "key",       "keys",      "leading",   "left",      "like",     "limit",    "localtime",
            "localtimestamp", "match", "natural", "not",      "null",      "offset",    "on",        "or",       "order",    "outer",
            "primary",  "range",     "references", "rename",  "replace",   "right",     "row",       "rows",     "schema",   "select",
            "set",      "show",      "table",    "then",      "to",        "trailing",  "true",      "union",    "unique",   "update",
            "user",     "using",     "values",   "when",      "where",     "window",    "with",
        };
        QSet<QString> s;
        for (const char *w : list) {
            s.insert(QString::fromLatin1(w));
        }
        return s;
    }();
    return words;
}

} // namespace

void QueryDesign::removeTable(int index)
{
    if (index < 0 || index >= tables.size()) {
        return;
    }
    tables.removeAt(index);
    auto shift = [index](int &t) {
        if (t > index) {
            --t;
        }
    };
    for (qsizetype i = fields.size() - 1; i >= 0; --i) {
        if (fields.at(i).table == index) {
            fields.removeAt(i);
        } else {
            shift(fields[i].table);
        }
    }
    for (qsizetype i = joins.size() - 1; i >= 0; --i) {
        if (joins.at(i).left == index || joins.at(i).right == index) {
            joins.removeAt(i);
        } else {
            shift(joins[i].left);
            shift(joins[i].right);
        }
    }
}

void QueryDesign::assignAliases()
{
    QHash<QString, int> seen;
    for (QbTable &t : tables) {
        const QString key = t.database + QLatin1Char('\x1f') + t.schema + QLatin1Char('\x1f') + t.name;
        const int n = ++seen[key];
        if (n == 1) {
            if (t.alias.startsWith(t.name + QLatin1Char('_'))) {
                t.alias.clear(); // alias automatico rimasto da una tabella tolta
            }
        } else if (t.alias.isEmpty() || t.alias.startsWith(t.name + QLatin1Char('_'))) {
            t.alias = t.name + QLatin1Char('_') + QString::number(n);
        }
    }
}

QString qbIdentifier(Engine engine, const QString &name)
{
    static const QRegularExpression plain(QStringLiteral("^[A-Za-z_][A-Za-z0-9_]*$"));
    const bool bare = plain.match(name).hasMatch() && !reservedWords().contains(name.toLower())
        && (engine != Engine::PostgreSQL || name == name.toLower());
    return bare ? name : SqlDialect(engine).identifier(name);
}

QString qbTableReference(Engine engine, const QbTable &table)
{
    QString container;
    if (engine == Engine::PostgreSQL) {
        container = table.schema;
    } else if (engine == Engine::SQLite) {
        container = table.database == QLatin1String("main") ? QString() : table.database;
    } else {
        container = table.database;
    }
    const QString name = qbIdentifier(engine, table.name);
    return container.isEmpty() ? name : qbIdentifier(engine, container) + QLatin1Char('.') + name;
}

QString qbTablePrefix(Engine engine, const QbTable &table)
{
    return table.alias.isEmpty() ? qbTableReference(engine, table) : qbIdentifier(engine, table.alias);
}

QString qbFieldName(Engine engine, const QueryDesign &design, int table, const QString &column)
{
    if (table < 0 || table >= design.tables.size()) {
        return column;
    }
    const QString prefix = qbTablePrefix(engine, design.tables.at(table));
    return prefix + QLatin1Char('.') + (column == QLatin1String("*") ? column : qbIdentifier(engine, column));
}

QString buildQuery(Engine engine, const QueryDesign &design)
{
    if (design.tables.isEmpty()) {
        return {};
    }
    auto tableClause = [&](int i) {
        const QbTable &t = design.tables.at(i);
        QString s = qbTableReference(engine, t);
        if (!t.alias.isEmpty()) {
            s += QStringLiteral(" AS ") + qbIdentifier(engine, t.alias);
        }
        return s;
    };
    auto condition = [&](const QbJoin &j) {
        return qbFieldName(engine, design, j.left, j.leftColumn) + QStringLiteral(" = ") + qbFieldName(engine, design, j.right, j.rightColumn);
    };

    // SELECT
    QStringList fields;
    for (const QbField &f : design.fields) {
        if (f.table < 0 || f.table >= design.tables.size()) {
            continue;
        }
        QString s = qbFieldName(engine, design, f.table, f.column);
        if (!f.alias.isEmpty() && f.alias != f.column && f.column != QLatin1String("*")) {
            s += QStringLiteral(" AS ") + qbIdentifier(engine, f.alias);
        }
        fields.append(s);
    }
    if (fields.isEmpty()) {
        fields.append(QStringLiteral("*"));
    }

    // FROM: dalla prima tabella, aggiungendo quelle collegate.
    struct Segment {
        int table;
        QString join; // vuoto = separata da virgola (o prima)
        QStringList on;
    };
    QList<Segment> segments;
    QHash<int, int> segmentOf; // tabella → indice in segments
    QList<bool> used(design.joins.size(), false);
    QStringList extraWhere;
    auto addTable = [&](int table, const QString &join) {
        segmentOf.insert(table, int(segments.size()));
        segments.append(Segment{table, join, {}});
    };
    // Join fra tabelle già presenti: condizione nel segmento aggiunto dopo.
    auto absorb = [&] {
        for (int k = 0; k < design.joins.size(); ++k) {
            const QbJoin &j = design.joins.at(k);
            if (used.at(k) || !segmentOf.contains(j.left) || !segmentOf.contains(j.right)) {
                continue;
            }
            used[k] = true;
            Segment &later = segments[std::max(segmentOf.value(j.left), segmentOf.value(j.right))];
            if (later.join.isEmpty()) {
                extraWhere.append(condition(j));
            } else {
                later.on.append(condition(j));
            }
        }
    };
    addTable(0, QString());
    while (segments.size() < design.tables.size()) {
        absorb();
        int found = -1;
        for (int k = 0; k < design.joins.size() && found < 0; ++k) {
            const QbJoin &j = design.joins.at(k);
            if (!used.at(k) && (segmentOf.contains(j.left) != segmentOf.contains(j.right))) {
                found = k;
            }
        }
        if (found < 0) {
            for (int i = 0; i < design.tables.size(); ++i) {
                if (!segmentOf.contains(i)) {
                    addTable(i, QString());
                    break;
                }
            }
            continue;
        }
        const QbJoin &j = design.joins.at(found);
        const int fresh = segmentOf.contains(j.left) ? j.right : j.left;
        QString keyword = QStringLiteral("INNER JOIN");
        if (j.type != QbJoinType::Inner) {
            const int preserved = j.type == QbJoinType::LeftPreserved ? j.left : j.right;
            keyword = preserved == fresh ? QStringLiteral("RIGHT JOIN") : QStringLiteral("LEFT JOIN");
        }
        addTable(fresh, keyword);
        used[found] = true;
        segments.last().on.append(condition(j));
    }
    absorb();

    QString sql = QStringLiteral("SELECT ") + fields.join(QStringLiteral(",\n       "));
    sql += QStringLiteral("\nFROM ") + tableClause(segments.first().table);
    for (int i = 1; i < segments.size(); ++i) {
        const Segment &s = segments.at(i);
        if (s.join.isEmpty()) {
            sql += QStringLiteral(",\n     ") + tableClause(s.table);
        } else {
            sql += QStringLiteral("\n") + s.join + QLatin1Char(' ') + tableClause(s.table) + QStringLiteral(" ON ") + s.on.join(QStringLiteral(" AND "));
        }
    }
    QStringList where;
    if (!design.where.trimmed().isEmpty()) {
        where.append(extraWhere.isEmpty() ? design.where.trimmed() : QLatin1Char('(') + design.where.trimmed() + QLatin1Char(')'));
    }
    where = extraWhere + where;
    if (!where.isEmpty()) {
        sql += QStringLiteral("\nWHERE ") + where.join(QStringLiteral("\n  AND "));
    }
    if (!design.groupBy.trimmed().isEmpty()) {
        sql += QStringLiteral("\nGROUP BY ") + design.groupBy.trimmed();
    }
    if (!design.having.trimmed().isEmpty()) {
        sql += QStringLiteral("\nHAVING ") + design.having.trimmed();
    }
    QStringList order;
    for (const QbOrder &o : design.orderBy) {
        if (!o.field.trimmed().isEmpty()) {
            order.append(o.field.trimmed() + (o.descending ? QStringLiteral(" DESC") : QStringLiteral(" ASC")));
        }
    }
    if (!order.isEmpty()) {
        sql += QStringLiteral("\nORDER BY ") + order.join(QStringLiteral(", "));
    }
    return sql;
}

} // namespace SQLNav::Core
