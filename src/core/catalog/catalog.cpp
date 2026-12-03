// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "core/catalog/catalog.h"
#include "core/catalog/catalog_p.h"

#include <algorithm>

namespace SQLNav::Core
{

QString objectKindId(ObjectKind kind)
{
    switch (kind) {
    case ObjectKind::Table:
        return QStringLiteral("table");
    case ObjectKind::View:
        return QStringLiteral("view");
    case ObjectKind::MaterializedView:
        return QStringLiteral("materialized-view");
    case ObjectKind::Function:
        return QStringLiteral("function");
    case ObjectKind::Procedure:
        return QStringLiteral("procedure");
    case ObjectKind::Trigger:
        return QStringLiteral("trigger");
    case ObjectKind::Index:
        return QStringLiteral("index");
    case ObjectKind::Sequence:
        return QStringLiteral("sequence");
    }
    return {};
}

QString ObjectRef::displayName() const
{
    if ((kind == ObjectKind::Function || kind == ObjectKind::Procedure) && !arguments.isNull()) {
        return QStringLiteral("%1(%2)").arg(name, arguments);
    }
    return name;
}

QVariant ObjectInfo::property(const QString &key) const
{
    for (const auto &[k, v] : properties) {
        if (k == key) {
            return v;
        }
    }
    return {};
}

void ObjectInfo::set(const QString &key, const QVariant &value)
{
    for (auto &[k, v] : properties) {
        if (k == key) {
            v = value;
            return;
        }
    }
    properties.append({key, value});
}

std::unique_ptr<Catalog> Catalog::create(Engine engine)
{
    switch (engine) {
    case Engine::MySQL:
    case Engine::MariaDB:
        return std::make_unique<MySqlCatalog>(engine);
    case Engine::PostgreSQL:
        return std::make_unique<PostgresCatalog>();
    case Engine::SQLite:
        return std::make_unique<SqliteCatalog>();
    }
    return {};
}

QStringList Catalog::schemas(Connection *, DbError *)
{
    return {};
}

bool Catalog::query(Connection *connection, const QString &sql, QueryResult *result, DbError *error)
{
    if (!connection) {
        if (error) {
            error->message = QStringLiteral("not connected");
        }
        return false;
    }
    DbError local;
    if (!connection->execute(sql, result, &local)) {
        if (error) {
            *error = local;
        }
        return false;
    }
    return true;
}

void sortObjects(QList<ObjectInfo> *objects)
{
    std::stable_sort(objects->begin(), objects->end(), [](const ObjectInfo &a, const ObjectInfo &b) {
        if (a.ref.kind != b.ref.kind) {
            return int(a.ref.kind) < int(b.ref.kind);
        }
        const int c = QString::compare(a.ref.name, b.ref.name, Qt::CaseInsensitive);
        if (c != 0) {
            return c < 0;
        }
        const int t = QString::compare(a.ref.table, b.ref.table, Qt::CaseInsensitive);
        return t != 0 ? t < 0 : a.ref.arguments < b.ref.arguments;
    });
}

QString firstValue(const QueryResult &result)
{
    return result.rows.isEmpty() ? QString() : result.rows.first().value(0).toString();
}

QString terminated(const QString &statement)
{
    QString s = statement;
    while (!s.isEmpty() && (s.back().isSpace() || s.back() == QLatin1Char(';'))) {
        s.chop(1);
    }
    return s.isEmpty() ? s : s + QLatin1Char(';');
}

} // namespace SQLNav::Core
