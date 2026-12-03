// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "core/data/tablequery.h"

#include <KLocalizedString>

#include <array>

namespace SQLNav::Core
{

namespace
{
struct OperatorInfo {
    FilterOperator op;
    const char *id;
    int operands;
};

constexpr std::array<OperatorInfo, 21> kOperators{{
    {FilterOperator::Equal, "eq", 1},
    {FilterOperator::NotEqual, "ne", 1},
    {FilterOperator::Less, "lt", 1},
    {FilterOperator::LessOrEqual, "le", 1},
    {FilterOperator::Greater, "gt", 1},
    {FilterOperator::GreaterOrEqual, "ge", 1},
    {FilterOperator::Contains, "contains", 1},
    {FilterOperator::NotContains, "not-contains", 1},
    {FilterOperator::BeginsWith, "begins", 1},
    {FilterOperator::NotBeginsWith, "not-begins", 1},
    {FilterOperator::EndsWith, "ends", 1},
    {FilterOperator::NotEndsWith, "not-ends", 1},
    {FilterOperator::IsNull, "null", 0},
    {FilterOperator::IsNotNull, "not-null", 0},
    {FilterOperator::IsEmpty, "empty", 0},
    {FilterOperator::IsNotEmpty, "not-empty", 0},
    {FilterOperator::Between, "between", 2},
    {FilterOperator::NotBetween, "not-between", 2},
    {FilterOperator::InList, "in", 1},
    {FilterOperator::NotInList, "not-in", 1},
    {FilterOperator::Custom, "custom", 1},
}};

const OperatorInfo &info(FilterOperator op)
{
    for (const auto &i : kOperators) {
        if (i.op == op) {
            return i;
        }
    }
    return kOperators.front();
}

QString conditionSql(const SqlDialect &d, const FilterCondition &c)
{
    if (c.op == FilterOperator::Custom) {
        return c.value.trimmed().isEmpty() ? QString() : QLatin1Char('(') + c.value.trimmed() + QLatin1Char(')');
    }
    const QString col = d.identifier(c.column);
    const QString text = d.asText(col);
    const QString like = d.likeOperator();
    const auto lit = [&d](const QString &v) {
        return d.stringLiteral(v);
    };
    const auto listSql = [&]() {
        QStringList items;
        for (const QString &part : c.value.split(QLatin1Char(','))) {
            items.append(lit(part.trimmed()));
        }
        return QLatin1Char('(') + items.join(QStringLiteral(", ")) + QLatin1Char(')');
    };
    switch (c.op) {
    case FilterOperator::Equal:
        return col + QStringLiteral(" = ") + lit(c.value);
    case FilterOperator::NotEqual:
        return col + QStringLiteral(" <> ") + lit(c.value);
    case FilterOperator::Less:
        return col + QStringLiteral(" < ") + lit(c.value);
    case FilterOperator::LessOrEqual:
        return col + QStringLiteral(" <= ") + lit(c.value);
    case FilterOperator::Greater:
        return col + QStringLiteral(" > ") + lit(c.value);
    case FilterOperator::GreaterOrEqual:
        return col + QStringLiteral(" >= ") + lit(c.value);
    case FilterOperator::Contains:
        return text + QLatin1Char(' ') + like + QLatin1Char(' ') + lit(QLatin1Char('%') + c.value + QLatin1Char('%'));
    case FilterOperator::NotContains:
        return text + QStringLiteral(" NOT ") + like + QLatin1Char(' ') + lit(QLatin1Char('%') + c.value + QLatin1Char('%'));
    case FilterOperator::BeginsWith:
        return text + QLatin1Char(' ') + like + QLatin1Char(' ') + lit(c.value + QLatin1Char('%'));
    case FilterOperator::NotBeginsWith:
        return text + QStringLiteral(" NOT ") + like + QLatin1Char(' ') + lit(c.value + QLatin1Char('%'));
    case FilterOperator::EndsWith:
        return text + QLatin1Char(' ') + like + QLatin1Char(' ') + lit(QLatin1Char('%') + c.value);
    case FilterOperator::NotEndsWith:
        return text + QStringLiteral(" NOT ") + like + QLatin1Char(' ') + lit(QLatin1Char('%') + c.value);
    case FilterOperator::IsNull:
        return col + QStringLiteral(" IS NULL");
    case FilterOperator::IsNotNull:
        return col + QStringLiteral(" IS NOT NULL");
    case FilterOperator::IsEmpty:
        return text + QStringLiteral(" = ''");
    case FilterOperator::IsNotEmpty:
        return text + QStringLiteral(" <> ''");
    case FilterOperator::Between:
        return col + QStringLiteral(" BETWEEN ") + lit(c.value) + QStringLiteral(" AND ") + lit(c.value2);
    case FilterOperator::NotBetween:
        return col + QStringLiteral(" NOT BETWEEN ") + lit(c.value) + QStringLiteral(" AND ") + lit(c.value2);
    case FilterOperator::InList:
        return col + QStringLiteral(" IN ") + listSql();
    case FilterOperator::NotInList:
        return col + QStringLiteral(" NOT IN ") + listSql();
    case FilterOperator::Custom:
        break;
    }
    return {};
}

QString keyCondition(const SqlDialect &d, const EditTarget &target, const QVariantList &key)
{
    QStringList parts;
    for (int i = 0; i < target.keyColumns.size(); ++i) {
        const QVariant v = key.value(i);
        const QString col = d.identifier(target.keyColumns.at(i));
        if (!v.isValid() || v.isNull()) {
            parts.append(col + QStringLiteral(" IS NULL"));
        } else {
            parts.append(col + QStringLiteral(" = ") + d.literal(v));
        }
    }
    return parts.join(QStringLiteral(" AND "));
}
} // namespace

int filterOperandCount(FilterOperator op)
{
    return info(op).operands;
}

QString filterOperatorId(FilterOperator op)
{
    return QString::fromLatin1(info(op).id);
}

std::optional<FilterOperator> filterOperatorFromId(const QString &id)
{
    for (const auto &i : kOperators) {
        if (id == QLatin1String(i.id)) {
            return i.op;
        }
    }
    return std::nullopt;
}

bool Filter::isActive() const
{
    for (const auto &c : conditions) {
        if (c.enabled && !c.column.isEmpty()) {
            return true;
        }
        if (c.enabled && c.op == FilterOperator::Custom && !c.value.trimmed().isEmpty()) {
            return true;
        }
    }
    return false;
}

QString TableQuery::tableName(const SqlDialect &dialect, const ObjectRef &object)
{
    // PostgreSQL: la connessione è già sul database giusto; si qualifica con lo schema.
    const QString container = dialect.engine() == Engine::PostgreSQL ? object.schema : object.database;
    return dialect.qualified(container, object.name);
}

QString TableQuery::whereClause(const SqlDialect &dialect) const
{
    QStringList parts;
    for (const auto &c : filter.conditions) {
        if (!c.enabled || (c.column.isEmpty() && c.op != FilterOperator::Custom)) {
            continue;
        }
        const QString sql = conditionSql(dialect, c);
        if (!sql.isEmpty()) {
            parts.append(sql);
        }
    }
    if (parts.size() > 1) {
        for (QString &p : parts) {
            if (!p.startsWith(QLatin1Char('('))) {
                p = QLatin1Char('(') + p + QLatin1Char(')');
            }
        }
    }
    return parts.join(filter.matchAll ? QStringLiteral(" AND ") : QStringLiteral(" OR "));
}

QString TableQuery::selectSql(const SqlDialect &dialect) const
{
    QString sql = QStringLiteral("SELECT *");
    if (withRowid) {
        sql += QStringLiteral(", rowid AS ") + dialect.identifier(QString::fromLatin1(RowidColumn));
    }
    sql += QStringLiteral(" FROM ") + tableName(dialect, object);
    const QString where = whereClause(dialect);
    if (!where.isEmpty()) {
        sql += QStringLiteral(" WHERE ") + where;
    }
    QStringList order;
    for (const auto &k : sort) {
        order.append(dialect.identifier(k.column) + (k.ascending ? QStringLiteral(" ASC") : QStringLiteral(" DESC")));
    }
    if (!order.isEmpty()) {
        sql += QStringLiteral(" ORDER BY ") + order.join(QStringLiteral(", "));
    }
    const QString limitSql = dialect.limitClause(offset, limit);
    if (!limitSql.isEmpty()) {
        sql += QLatin1Char(' ') + limitSql;
    }
    return sql;
}

QString TableQuery::countSql(const SqlDialect &dialect) const
{
    QString sql = QStringLiteral("SELECT COUNT(*) FROM ") + tableName(dialect, object);
    const QString where = whereClause(dialect);
    if (!where.isEmpty()) {
        sql += QStringLiteral(" WHERE ") + where;
    }
    return sql;
}

QStringList buildEditStatements(const SqlDialect &d, const EditTarget &target, const QList<RowEdit> &edits)
{
    const QString table = TableQuery::tableName(d, target.object);
    QStringList deletes;
    QStringList updates;
    QStringList inserts;
    for (const auto &e : edits) {
        switch (e.kind) {
        case RowEdit::Kind::Delete:
            if (!target.keyColumns.isEmpty()) {
                deletes.append(QStringLiteral("DELETE FROM %1 WHERE %2;").arg(table, keyCondition(d, target, e.key)));
            }
            break;
        case RowEdit::Kind::Update: {
            if (target.keyColumns.isEmpty() || e.values.isEmpty()) {
                break;
            }
            QStringList set;
            for (const auto &[column, value] : e.values) {
                set.append(d.identifier(column) + QStringLiteral(" = ") + d.literal(value));
            }
            updates.append(QStringLiteral("UPDATE %1 SET %2 WHERE %3;").arg(table, set.join(QStringLiteral(", ")), keyCondition(d, target, e.key)));
            break;
        }
        case RowEdit::Kind::Insert: {
            if (e.values.isEmpty()) {
                if (d.engine() == Engine::PostgreSQL || d.engine() == Engine::SQLite) {
                    inserts.append(QStringLiteral("INSERT INTO %1 DEFAULT VALUES;").arg(table));
                } else {
                    inserts.append(QStringLiteral("INSERT INTO %1 () VALUES ();").arg(table));
                }
                break;
            }
            QStringList cols;
            QStringList vals;
            for (const auto &[column, value] : e.values) {
                cols.append(d.identifier(column));
                vals.append(d.literal(value));
            }
            inserts.append(QStringLiteral("INSERT INTO %1 (%2) VALUES (%3);").arg(table, cols.join(QStringLiteral(", ")), vals.join(QStringLiteral(", "))));
            break;
        }
        }
    }
    return deletes + updates + inserts;
}

ApplyResult applyEdits(Connection *connection, const QStringList &statements)
{
    ApplyResult result;
    if (statements.isEmpty()) {
        result.ok = true;
        return result;
    }
    const SqlDialect d = connection->dialect();
    QueryResult r;
    if (!connection->execute(d.beginTransaction(), &r, &result.error)) {
        return result;
    }
    for (int i = 0; i < statements.size(); ++i) {
        DbError error;
        if (!connection->execute(statements.at(i), &r, &error)) {
            result.failedStatement = i;
            result.error = error;
            connection->execute(QStringLiteral("ROLLBACK"), nullptr, &error);
            return result;
        }
        if (r.affectedRows != 1) {
            result.failedStatement = i;
            result.error.message = r.affectedRows == 0
                ? i18n("The row was not found: it may have been changed or deleted by someone else. No change has been applied.")
                : i18np("The statement changed %1 row instead of one: the key does not identify a single row. No change has been applied.",
                        "The statement changed %1 rows instead of one: the key does not identify a single row. No change has been applied.",
                        int(r.affectedRows));
            connection->execute(QStringLiteral("ROLLBACK"), nullptr, &error);
            return result;
        }
    }
    if (!connection->execute(QStringLiteral("COMMIT"), &r, &result.error)) {
        DbError ignored;
        connection->execute(QStringLiteral("ROLLBACK"), nullptr, &ignored);
        return result;
    }
    result.ok = true;
    return result;
}

} // namespace SQLNav::Core
