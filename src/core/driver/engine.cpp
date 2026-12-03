// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "core/driver/engine.h"

namespace SQLNav::Core
{

QString engineId(Engine engine)
{
    switch (engine) {
    case Engine::MySQL:
        return QStringLiteral("mysql");
    case Engine::MariaDB:
        return QStringLiteral("mariadb");
    case Engine::PostgreSQL:
        return QStringLiteral("postgresql");
    case Engine::SQLite:
        return QStringLiteral("sqlite");
    }
    return {};
}

std::optional<Engine> engineFromId(const QString &id)
{
    for (Engine e : {Engine::MySQL, Engine::MariaDB, Engine::PostgreSQL, Engine::SQLite}) {
        if (engineId(e) == id) {
            return e;
        }
    }
    return std::nullopt;
}

QString engineDisplayName(Engine engine)
{
    switch (engine) {
    case Engine::MySQL:
        return QStringLiteral("MySQL");
    case Engine::MariaDB:
        return QStringLiteral("MariaDB");
    case Engine::PostgreSQL:
        return QStringLiteral("PostgreSQL");
    case Engine::SQLite:
        return QStringLiteral("SQLite");
    }
    return {};
}

int defaultPort(Engine engine)
{
    switch (engine) {
    case Engine::MySQL:
    case Engine::MariaDB:
        return 3306;
    case Engine::PostgreSQL:
        return 5432;
    case Engine::SQLite:
        return 0;
    }
    return 0;
}

} // namespace SQLNav::Core
