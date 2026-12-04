// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

// Utenti e privilegi: account MySQL/MariaDB ('utente'@'host') e ruoli
// PostgreSQL. Lettura (funzioni bloccanti, da un thread di lavoro) e
// generazione delle istruzioni CREATE/ALTER/RENAME/GRANT/REVOKE/DROP.

#include "core/driver/connection.h"
#include "core/driver/sqldialect.h"

#include <QList>
#include <QString>
#include <QStringList>

namespace SQLNav::Core
{

/// Server per cui si scrive l'SQL: la sintassi cambia con motore e versione
/// (es. MySQL 5.6 non ha ALTER USER per limiti e SSL).
struct UserServer {
    SqlDialect dialect;
    bool mariadb = false;
    int version = 0; // 80413, 110414, 50651; PostgreSQL 170012

    static UserServer of(Connection *connection);
    /// Da "8.4.13", "11.4.14-MariaDB-…", "5.5.5-10.6.1-MariaDB", "17.12 (Debian…)".
    static UserServer fromVersion(Engine engine, const QString &serverVersion);

    Engine engine() const
    {
        return dialect.engine();
    }
    bool isPostgres() const
    {
        return dialect.engine() == Engine::PostgreSQL;
    }
    /// ALTER USER con password, SSL, limiti (MySQL 5.7.6+, MariaDB 10.2+).
    bool hasAlterUser() const;
    /// Scadenza della password e blocco dell'account (MySQL 5.7.6+, MariaDB 10.4+).
    bool hasPasswordExpiry() const;
};

/// Livello di un privilegio sugli oggetti.
enum class GrantLevel {
    Database, // MySQL: `db`.*; PostgreSQL: DATABASE
    Schema, // PostgreSQL
    Table,
    Function, // MySQL
    Procedure, // MySQL
};

QString grantLevelName(GrantLevel level);

/// Privilegi di un utente su un oggetto.
struct ObjectGrant {
    GrantLevel level = GrantLevel::Database;
    QString database; // MySQL: come in mysql.db (può contenere i caratteri jolly _ e %)
    QString schema; // PostgreSQL
    QString name; // tabella o routine; vuoto per database e schemi
    QStringList privileges; // nomi SQL ("SELECT", "GRANT OPTION"…)

    bool sameObject(const ObjectGrant &other) const
    {
        return level == other.level && database == other.database && schema == other.schema && name == other.name;
    }
};

/// Account MySQL/MariaDB o ruolo PostgreSQL.
struct UserAccount {
    QString name;
    QString host; // MySQL/MariaDB
    QString plugin; // MySQL/MariaDB: plugin di autenticazione (sola lettura)

    // MySQL/MariaDB
    int passwordLifetime = -1; // -1 predefinita del server, 0 mai, n giorni
    bool locked = false;
    qint64 maxQueries = 0; // per ora; 0 = nessun limite
    qint64 maxUpdates = 0;
    qint64 maxConnections = 0;
    qint64 maxUserConnections = 0;
    QString sslType; // "", "ANY" (SSL), "X509", "SPECIFIED"
    QString sslCipher;
    QString x509Issuer;
    QString x509Subject;

    // PostgreSQL
    int connectionLimit = -1; // -1 = nessun limite
    QString validUntil; // vuoto = senza scadenza

    /// MySQL/MariaDB: privilegi globali (ON *.*, con "GRANT OPTION");
    /// PostgreSQL: attributi del ruolo ("LOGIN", "SUPERUSER"…).
    QStringList serverPrivileges;
    QList<ObjectGrant> grants;

    /// 'utente'@'host' o nome del ruolo, per i messaggi.
    QString displayName() const;
};

/// Privilegi che il server conosce, per livello (dipendono da versione e motore).
struct PrivilegeCatalog {
    QStringList server;
    QStringList database;
    QStringList schema;
    QStringList table;
    QStringList routine;

    QStringList forLevel(GrantLevel level) const;
};

namespace UserAdmin
{

/// true per i motori con utenti (non SQLite).
bool supports(Engine engine);

/// Account del server, senza i privilegi sugli oggetti (serverPrivileges sì).
/// PostgreSQL: ruoli esclusi quelli di sistema (pg_*).
bool users(Connection *connection, QList<UserAccount> *out, DbError *error);
/// Account completo, con i privilegi. PostgreSQL: privilegi sui database e
/// su schemi e tabelle del database della connessione.
bool load(Connection *connection, const QString &name, const QString &host, UserAccount *out, DbError *error);
bool privileges(Connection *connection, PrivilegeCatalog *out, DbError *error);

/// Istruzioni per creare (before nullo) o modificare un account. password
/// nullo: password invariata. maskPassword: la password diventa '********'
/// (anteprima). Senza differenze restituisce un elenco vuoto.
QStringList saveScript(const UserServer &server, const UserAccount *before, const UserAccount &after, const QString *password, bool maskPassword = false);
/// Eliminazione. PostgreSQL: prima si revocano i privilegi di account.grants
/// (account letto con load()), altrimenti DROP ROLE fallisce; un ruolo che
/// possiede oggetti o ha privilegi in altri database resta e dà errore.
QStringList dropScript(const UserServer &server, const UserAccount &account);

/// "CREATE TEMPORARY TABLES" → "Create Temporary Tables".
QString privilegeLabel(const QString &privilege);

} // namespace UserAdmin

} // namespace SQLNav::Core
