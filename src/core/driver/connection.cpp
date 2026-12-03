// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "core/driver/connection.h"

#include "core/driver/mysql/mysqlconnection.h"
#include "core/driver/postgres/postgresconnection.h"
#include "core/driver/sqlite/sqliteconnection.h"

namespace SQLNav::Core
{

std::unique_ptr<Connection> createConnection(Engine engine)
{
    switch (engine) {
    case Engine::MySQL:
    case Engine::MariaDB:
        return std::make_unique<MySqlConnection>(engine);
    case Engine::PostgreSQL:
        return std::make_unique<PostgresConnection>();
    case Engine::SQLite:
        return std::make_unique<SqliteConnection>();
    }
    return nullptr;
}

} // namespace SQLNav::Core
