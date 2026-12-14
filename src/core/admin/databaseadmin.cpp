// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "core/admin/databaseadmin.h"

#include <KLocalizedString>

namespace SQLNav::Core
{

QStringList DatabaseOptions::collationsFor(const QString &charset) const
{
    QStringList names;
    for (const Collation &c : collations) {
        if (charset.isEmpty() || c.charset.isEmpty() || c.charset.compare(charset, Qt::CaseInsensitive) == 0) {
            names.append(c.name);
        }
    }
    names.removeDuplicates();
    return names;
}

namespace
{
bool firstColumn(Connection *connection, const QString &sql, QStringList *out, DbError *error)
{
    QueryResult r;
    if (!connection->execute(sql, &r, error)) {
        return false;
    }
    for (const QVariantList &row : std::as_const(r.rows)) {
        out->append(row.value(0).toString());
    }
    return true;
}

bool mysqlOptions(Connection *connection, DatabaseOptions *out, DbError *error)
{
    if (!firstColumn(connection, QStringLiteral("SELECT CHARACTER_SET_NAME FROM information_schema.CHARACTER_SETS ORDER BY 1"), &out->charsets, error)) {
        return false;
    }
    // Da MariaDB 10.10 alcune collation (uca1400_…) valgono per più set di
    // caratteri e il nome completo sta solo in FULL_COLLATION_NAME.
    const QString sql = QStringLiteral("SELECT %1, CHARACTER_SET_NAME FROM information_schema.COLLATION_CHARACTER_SET_APPLICABILITY ORDER BY 1");
    QueryResult r;
    DbError ignored;
    if (!connection->execute(sql.arg(QStringLiteral("FULL_COLLATION_NAME")), &r, &ignored)) {
        r = QueryResult();
        if (!connection->execute(sql.arg(QStringLiteral("COLLATION_NAME")), &r, error)) {
            return false;
        }
    }
    for (const QVariantList &row : std::as_const(r.rows)) {
        out->collations.append({row.value(0).toString(), row.value(1).toString()});
    }
    return true;
}

bool postgresOptions(Connection *connection, DatabaseOptions *out, DbError *error)
{
    // I numeri da 0 a 34 sono le codifiche ammesse per un database (le altre
    // valgono solo per il client).
    QStringList locales;
    if (!firstColumn(connection,
                     QStringLiteral("SELECT pg_encoding_to_char(i) FROM generate_series(0, 34) AS i WHERE pg_encoding_to_char(i) <> '' ORDER BY 1"),
                     &out->charsets,
                     error)
        || !firstColumn(connection,
                        QStringLiteral("SELECT DISTINCT collcollate FROM pg_collation WHERE collcollate IS NOT NULL AND collcollate <> '' ORDER BY 1"),
                        &locales,
                        error)
        || !firstColumn(connection, QStringLiteral("SELECT rolname FROM pg_roles WHERE rolname !~ '^pg_' ORDER BY 1"), &out->owners, error)) {
        return false;
    }
    for (const QString &locale : std::as_const(locales)) {
        out->collations.append({locale, QString()});
    }
    return true;
}
} // namespace

bool DatabaseAdmin::supports(Engine engine)
{
    return engine != Engine::SQLite;
}

bool DatabaseAdmin::isSystem(Engine engine, const QString &database)
{
    if (!isMySqlFamily(engine)) {
        return false; // PostgreSQL: i modelli non compaiono nell'elenco
    }
    static const QStringList names{
        QStringLiteral("information_schema"), QStringLiteral("mysql"), QStringLiteral("performance_schema"), QStringLiteral("sys")};
    return names.contains(database, Qt::CaseInsensitive);
}

bool DatabaseAdmin::options(Connection *connection, DatabaseOptions *out, DbError *error)
{
    *out = DatabaseOptions();
    return connection->engine() == Engine::PostgreSQL ? postgresOptions(connection, out, error) : mysqlOptions(connection, out, error);
}

bool DatabaseAdmin::load(Connection *connection, const QString &database, DatabaseProperties *out, DbError *error)
{
    const QString name = connection->quoteLiteral(database);
    const bool postgres = connection->engine() == Engine::PostgreSQL;
    const QString sql = postgres
        ? QStringLiteral("SELECT datname, pg_encoding_to_char(encoding), datcollate, datctype, pg_get_userbyid(datdba) FROM pg_database WHERE datname = ") + name
        : QStringLiteral("SELECT SCHEMA_NAME, DEFAULT_CHARACTER_SET_NAME, DEFAULT_COLLATION_NAME FROM information_schema.SCHEMATA WHERE SCHEMA_NAME = ") + name;
    QueryResult r;
    if (!connection->execute(sql, &r, error)) {
        return false;
    }
    if (r.rows.isEmpty()) {
        if (error) {
            error->message = i18n("The database \"%1\" does not exist.", database);
        }
        return false;
    }
    const QVariantList &row = r.rows.first();
    *out = DatabaseProperties{row.value(0).toString(), row.value(1).toString(), row.value(2).toString(), row.value(3).toString(), row.value(4).toString()};
    return true;
}

QString DatabaseAdmin::createSql(const SqlDialect &dialect, const DatabaseProperties &database)
{
    QString sql = QStringLiteral("CREATE DATABASE ") + dialect.identifier(database.name);
    if (dialect.engine() != Engine::PostgreSQL) {
        // I nomi di set di caratteri e collation si accettano anche come identificatori.
        if (!database.charset.isEmpty()) {
            sql += QStringLiteral(" CHARACTER SET ") + dialect.identifier(database.charset);
        }
        if (!database.collation.isEmpty()) {
            sql += QStringLiteral(" COLLATE ") + dialect.identifier(database.collation);
        }
        return sql;
    }
    if (!database.owner.isEmpty()) {
        sql += QStringLiteral(" OWNER ") + dialect.identifier(database.owner);
    }
    if (!database.charset.isEmpty() || !database.collation.isEmpty() || !database.ctype.isEmpty()) {
        // template1 impone la sua codifica e le sue impostazioni locali.
        sql += QStringLiteral(" TEMPLATE template0");
    }
    if (!database.charset.isEmpty()) {
        sql += QStringLiteral(" ENCODING ") + dialect.stringLiteral(database.charset);
    }
    if (!database.collation.isEmpty()) {
        sql += QStringLiteral(" LC_COLLATE ") + dialect.stringLiteral(database.collation);
    }
    if (!database.ctype.isEmpty()) {
        sql += QStringLiteral(" LC_CTYPE ") + dialect.stringLiteral(database.ctype);
    }
    return sql;
}

QStringList DatabaseAdmin::alterSql(const SqlDialect &dialect, const DatabaseProperties &before, const DatabaseProperties &after)
{
    const QString alter = QStringLiteral("ALTER DATABASE ") + dialect.identifier(before.name);
    QStringList statements;
    if (dialect.engine() != Engine::PostgreSQL) {
        QString sql = alter;
        // Cambiando solo il set di caratteri il server usa la sua collation
        // predefinita: si scrivono entrambi, se indicati.
        if (before.charset != after.charset && !after.charset.isEmpty()) {
            sql += QStringLiteral(" CHARACTER SET ") + dialect.identifier(after.charset);
        }
        if ((before.collation != after.collation || sql != alter) && !after.collation.isEmpty()) {
            sql += QStringLiteral(" COLLATE ") + dialect.identifier(after.collation);
        }
        if (sql != alter) {
            statements.append(sql);
        }
        return statements;
    }
    if (before.owner != after.owner && !after.owner.isEmpty()) {
        statements.append(alter + QStringLiteral(" OWNER TO ") + dialect.identifier(after.owner));
    }
    if (before.name != after.name && !after.name.isEmpty()) {
        statements.append(alter + QStringLiteral(" RENAME TO ") + dialect.identifier(after.name));
    }
    return statements;
}

QString DatabaseAdmin::dropSql(const SqlDialect &dialect, const QString &database)
{
    return QStringLiteral("DROP DATABASE ") + dialect.identifier(database);
}

} // namespace SQLNav::Core
