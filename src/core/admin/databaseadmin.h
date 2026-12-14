// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

// Creazione, modifica ed eliminazione dei database di un server. Le letture
// sono bloccanti (da un thread di lavoro); le istruzioni si generano senza
// toccare la connessione. SQLite non è gestito: un database è un file.

#include "core/driver/connection.h"
#include "core/driver/sqldialect.h"

#include <QList>
#include <QString>
#include <QStringList>

namespace SQLNav::Core
{

/// Proprietà di un database. Un campo vuoto vale "predefinito del server".
struct DatabaseProperties {
    QString name;
    QString charset; // MySQL/MariaDB: set di caratteri; PostgreSQL: codifica
    QString collation; // MySQL/MariaDB: collation; PostgreSQL: LC_COLLATE
    QString ctype; // PostgreSQL: LC_CTYPE
    QString owner; // PostgreSQL

    bool operator==(const DatabaseProperties &) const = default;
};

/// Valori fra cui scegliere, letti dal server.
struct DatabaseOptions {
    struct Collation {
        QString name;
        QString charset; // MySQL/MariaDB; vuoto in PostgreSQL

        bool operator==(const Collation &) const = default;
    };
    QStringList charsets;
    QList<Collation> collations;
    QStringList owners; // PostgreSQL

    /// Collation utilizzabili con un set di caratteri (vuoto = tutte).
    QStringList collationsFor(const QString &charset) const;
};

namespace DatabaseAdmin
{

/// true per i motori con più database per server (non SQLite).
bool supports(Engine engine);
/// Database di servizio del server: non si modificano né si eliminano.
bool isSystem(Engine engine, const QString &database);

bool options(Connection *connection, DatabaseOptions *out, DbError *error);
bool load(Connection *connection, const QString &database, DatabaseProperties *out, DbError *error);

QString createSql(const SqlDialect &dialect, const DatabaseProperties &database);
/// Istruzioni per passare da before ad after; vuoto se non cambia niente.
/// MySQL/MariaDB: set di caratteri e collation. PostgreSQL: proprietario e nome
/// (codifica e impostazioni locali sono fissate alla creazione).
QStringList alterSql(const SqlDialect &dialect, const DatabaseProperties &before, const DatabaseProperties &after);
QString dropSql(const SqlDialect &dialect, const QString &database);

} // namespace DatabaseAdmin

} // namespace SQLNav::Core
