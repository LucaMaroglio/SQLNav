// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QString>

#include <optional>

namespace SQLNav::Core
{

/// Motori di database supportati.
enum class Engine {
    MySQL,
    MariaDB,
    PostgreSQL,
    SQLite,
};

/// Identificativo stabile, usato nei file JSON ("mysql", "mariadb", "postgresql", "sqlite").
QString engineId(Engine engine);
std::optional<Engine> engineFromId(const QString &id);

/// Nome leggibile ("MySQL", "PostgreSQL", ...).
QString engineDisplayName(Engine engine);

/// Porta TCP predefinita (0 per SQLite).
int defaultPort(Engine engine);

/// true per i motori client/server (tutti tranne SQLite).
inline bool isNetworkEngine(Engine engine)
{
    return engine != Engine::SQLite;
}

/// true per MySQL e MariaDB, che condividono il driver (libmariadb).
inline bool isMySqlFamily(Engine engine)
{
    return engine == Engine::MySQL || engine == Engine::MariaDB;
}

} // namespace SQLNav::Core
