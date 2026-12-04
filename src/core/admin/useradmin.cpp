// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "core/admin/useradmin.h"

#include <KLocalizedString>

#include <QRegularExpression>

#include <algorithm>

namespace SQLNav::Core
{

namespace
{

bool run(Connection *connection, const QString &sql, QueryResult *result, DbError *error)
{
    if (!connection) {
        error->message = i18n("The connection is closed.");
        return false;
    }
    return connection->execute(sql, result, error);
}

QString text(const QVariant &v)
{
    if (v.isNull()) {
        return QString();
    }
    if (v.typeId() == QMetaType::QByteArray) {
        return QString::fromUtf8(v.toByteArray());
    }
    return v.toString();
}

/// Booleano dal driver: bool, numero o testo ("t", "Y", "true").
bool isTrue(const QVariant &v)
{
    if (v.typeId() == QMetaType::Bool) {
        return v.toBool();
    }
    const QString s = text(v).toLower();
    return s == QLatin1String("t") || s == QLatin1String("y") || s == QLatin1String("true") || s == QLatin1String("1");
}

int column(const QueryResult &r, const QString &name)
{
    for (int i = 0; i < r.columns.size(); ++i) {
        if (r.columns.at(i).compare(name, Qt::CaseInsensitive) == 0) {
            return i;
        }
    }
    return -1;
}

QVariant field(const QueryResult &r, const QVariantList &row, const char *name)
{
    const int i = column(r, QLatin1String(name));
    return i < 0 ? QVariant() : row.value(i);
}

/// Colonna di mysql.user/mysql.db ("Create_tmp_table_priv") → privilegio SQL.
QString privilegeFromColumn(const QString &columnName)
{
    QString p = columnName.chopped(5).replace(QLatin1Char('_'), QLatin1Char(' ')).toUpper();
    static const QList<std::pair<QString, QString>> special = {
        {QStringLiteral("CREATE TMP TABLE"), QStringLiteral("CREATE TEMPORARY TABLES")},
        {QStringLiteral("SHOW DB"), QStringLiteral("SHOW DATABASES")},
        {QStringLiteral("REPL SLAVE"), QStringLiteral("REPLICATION SLAVE")},
        {QStringLiteral("REPL CLIENT"), QStringLiteral("REPLICATION CLIENT")},
        {QStringLiteral("GRANT"), QStringLiteral("GRANT OPTION")},
    };
    for (const auto &[from, to] : special) {
        if (p == from) {
            return to;
        }
    }
    return p;
}

bool isPrivilegeColumn(const QString &name)
{
    return name.endsWith(QLatin1String("_priv"), Qt::CaseInsensitive);
}

/// Valore del SET di tables_priv/procs_priv ("Show view", "Grant") → privilegio SQL.
QString privilegeFromSet(const QString &value)
{
    const QString p = value.trimmed().toUpper();
    if (p == QLatin1String("GRANT")) {
        return QStringLiteral("GRANT OPTION");
    }
    if (p == QLatin1String("DELETE VERSIONING ROWS")) {
        return QStringLiteral("DELETE HISTORY");
    }
    return p;
}

QStringList privilegesFromSet(const QString &set)
{
    QStringList out;
    for (const QString &v : set.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        out.append(privilegeFromSet(v));
    }
    std::sort(out.begin(), out.end());
    return out;
}

QStringList privilegesFromColumns(const QueryResult &r, const QVariantList &row)
{
    QStringList out;
    for (int i = 0; i < r.columns.size(); ++i) {
        if (isPrivilegeColumn(r.columns.at(i)) && isTrue(row.value(i))) {
            out.append(privilegeFromColumn(r.columns.at(i)));
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

const QStringList &pgAttributes()
{
    static const QStringList list = {QStringLiteral("LOGIN"),
                                     QStringLiteral("SUPERUSER"),
                                     QStringLiteral("CREATEDB"),
                                     QStringLiteral("CREATEROLE"),
                                     QStringLiteral("INHERIT"),
                                     QStringLiteral("REPLICATION"),
                                     QStringLiteral("BYPASSRLS")};
    return list;
}

// --- Lettura MySQL/MariaDB ---------------------------------------------------

bool readMysqlUsers(Connection *c, const UserServer &server, const QString &where, QList<UserAccount> *out, DbError *error)
{
    QueryResult r;
    if (!run(c, QStringLiteral("SELECT * FROM mysql.user") + where + QStringLiteral(" ORDER BY User, Host"), &r, error)) {
        return false;
    }
    // MariaDB 10.4+: scadenza e blocco stanno nel JSON di mysql.global_priv.
    QHash<QString, std::pair<int, bool>> mariaExtra;
    if (server.mariadb && server.version >= 100400) {
        QueryResult g;
        if (run(c,
                QStringLiteral("SELECT User, Host, JSON_VALUE(Priv, '$.password_lifetime'), JSON_VALUE(Priv, '$.account_locked') FROM mysql.global_priv")
                    + where,
                &g,
                error)) {
            for (const QVariantList &row : std::as_const(g.rows)) {
                const QVariant lifetime = row.value(2);
                mariaExtra.insert(text(row.value(0)) + QLatin1Char('@') + text(row.value(1)),
                                  {lifetime.isNull() ? -1 : text(lifetime).toInt(), isTrue(row.value(3))});
            }
        } else {
            *error = DbError();
        }
    }
    out->clear();
    for (const QVariantList &row : std::as_const(r.rows)) {
        if (isTrue(field(r, row, "is_role"))) {
            continue; // ruoli MariaDB
        }
        UserAccount a;
        a.name = text(field(r, row, "User"));
        a.host = text(field(r, row, "Host"));
        a.plugin = text(field(r, row, "plugin"));
        a.sslType = text(field(r, row, "ssl_type"));
        a.sslCipher = text(field(r, row, "ssl_cipher"));
        a.x509Issuer = text(field(r, row, "x509_issuer"));
        a.x509Subject = text(field(r, row, "x509_subject"));
        a.maxQueries = field(r, row, "max_questions").toLongLong();
        a.maxUpdates = field(r, row, "max_updates").toLongLong();
        a.maxConnections = field(r, row, "max_connections").toLongLong();
        a.maxUserConnections = field(r, row, "max_user_connections").toLongLong();
        const QVariant lifetime = field(r, row, "password_lifetime");
        a.passwordLifetime = lifetime.isNull() ? -1 : lifetime.toInt();
        a.locked = isTrue(field(r, row, "account_locked"));
        if (auto it = mariaExtra.constFind(a.name + QLatin1Char('@') + a.host); it != mariaExtra.cend()) {
            a.passwordLifetime = it->first;
            a.locked = it->second;
        }
        a.serverPrivileges = privilegesFromColumns(r, row);
        out->append(a);
    }
    return true;
}

QString mysqlWhere(const UserServer &server, const QString &name, const QString &host)
{
    return QStringLiteral(" WHERE User = %1 AND Host = %2").arg(server.dialect.stringLiteral(name), server.dialect.stringLiteral(host));
}

bool loadMysqlGrants(Connection *c, const UserServer &server, UserAccount *a, DbError *error)
{
    const QString where = mysqlWhere(server, a->name, a->host);
    QueryResult r;
    if (!run(c, QStringLiteral("SELECT * FROM mysql.db") + where + QStringLiteral(" ORDER BY Db"), &r, error)) {
        return false;
    }
    for (const QVariantList &row : std::as_const(r.rows)) {
        ObjectGrant g;
        g.level = GrantLevel::Database;
        g.database = text(field(r, row, "Db"));
        g.privileges = privilegesFromColumns(r, row);
        if (!g.privileges.isEmpty()) {
            a->grants.append(g);
        }
    }
    if (!run(c, QStringLiteral("SELECT Db, Table_name, Table_priv FROM mysql.tables_priv") + where + QStringLiteral(" ORDER BY Db, Table_name"), &r, error)) {
        return false;
    }
    for (const QVariantList &row : std::as_const(r.rows)) {
        ObjectGrant g;
        g.level = GrantLevel::Table;
        g.database = text(row.value(0));
        g.name = text(row.value(1));
        g.privileges = privilegesFromSet(text(row.value(2)));
        if (!g.privileges.isEmpty()) {
            a->grants.append(g);
        }
    }
    if (!run(c,
             QStringLiteral("SELECT Db, Routine_name, Routine_type, Proc_priv FROM mysql.procs_priv") + where + QStringLiteral(" ORDER BY Db, Routine_name"),
             &r,
             error)) {
        return false;
    }
    for (const QVariantList &row : std::as_const(r.rows)) {
        ObjectGrant g;
        g.level = text(row.value(2)).compare(QLatin1String("FUNCTION"), Qt::CaseInsensitive) == 0 ? GrantLevel::Function : GrantLevel::Procedure;
        g.database = text(row.value(0));
        g.name = text(row.value(1));
        g.privileges = privilegesFromSet(text(row.value(3)));
        if (!g.privileges.isEmpty()) {
            a->grants.append(g);
        }
    }
    return true;
}

// --- Lettura PostgreSQL ------------------------------------------------------

bool readPgRoles(Connection *c, const UserServer &server, const QString &name, QList<UserAccount> *out, DbError *error)
{
    QString sql = QStringLiteral(
        "SELECT rolname, rolcanlogin, rolsuper, rolcreatedb, rolcreaterole, rolinherit, rolreplication, rolbypassrls,"
        " rolconnlimit, COALESCE(rolvaliduntil::text, '') FROM pg_roles WHERE rolname !~ '^pg_'");
    if (!name.isNull()) {
        sql += QStringLiteral(" AND rolname = ") + server.dialect.stringLiteral(name);
    }
    sql += QStringLiteral(" ORDER BY rolname");
    QueryResult r;
    if (!run(c, sql, &r, error)) {
        return false;
    }
    out->clear();
    for (const QVariantList &row : std::as_const(r.rows)) {
        UserAccount a;
        a.name = text(row.value(0));
        for (int i = 0; i < pgAttributes().size(); ++i) {
            if (isTrue(row.value(i + 1))) {
                a.serverPrivileges.append(pgAttributes().at(i));
            }
        }
        std::sort(a.serverPrivileges.begin(), a.serverPrivileges.end());
        a.connectionLimit = row.value(8).toInt();
        a.validUntil = text(row.value(9));
        if (a.validUntil == QLatin1String("infinity")) {
            a.validUntil.clear();
        }
        out->append(a);
    }
    return true;
}

bool loadPgGrants(Connection *c, const UserServer &server, UserAccount *a, DbError *error)
{
    const QString role = server.dialect.stringLiteral(a->name);
    const QString join = QStringLiteral(" JOIN pg_roles r ON r.oid = a.grantee WHERE r.rolname = ") + role;
    const QString userSchemas = QStringLiteral(" AND n.nspname !~ '^pg_' AND n.nspname <> 'information_schema'");
    const struct {
        GrantLevel level;
        QString sql;
    } queries[] = {
        {GrantLevel::Database,
         QStringLiteral("SELECT d.datname, '', '', a.privilege_type FROM pg_database d CROSS JOIN LATERAL aclexplode(d.datacl) a") + join
             + QStringLiteral(" ORDER BY 1, 4")},
        {GrantLevel::Schema,
         QStringLiteral("SELECT current_database(), n.nspname, '', a.privilege_type FROM pg_namespace n CROSS JOIN LATERAL aclexplode(n.nspacl) a") + join
             + userSchemas + QStringLiteral(" ORDER BY 2, 4")},
        {GrantLevel::Table,
         QStringLiteral("SELECT current_database(), n.nspname, c.relname, a.privilege_type FROM pg_class c JOIN pg_namespace n ON n.oid = c.relnamespace"
                        " CROSS JOIN LATERAL aclexplode(c.relacl) a")
             + join + QStringLiteral(" AND c.relkind IN ('r', 'v', 'm', 'p', 'f')") + userSchemas + QStringLiteral(" ORDER BY 2, 3, 4")},
    };
    for (const auto &q : queries) {
        QueryResult r;
        if (!run(c, q.sql, &r, error)) {
            return false;
        }
        for (const QVariantList &row : std::as_const(r.rows)) {
            ObjectGrant g;
            g.level = q.level;
            g.database = text(row.value(0));
            g.schema = text(row.value(1));
            g.name = text(row.value(2));
            const QString privilege = text(row.value(3));
            if (!a->grants.isEmpty() && a->grants.last().sameObject(g)) {
                if (!a->grants.last().privileges.contains(privilege)) {
                    a->grants.last().privileges.append(privilege);
                }
            } else {
                g.privileges = {privilege};
                a->grants.append(g);
            }
        }
    }
    for (ObjectGrant &g : a->grants) {
        std::sort(g.privileges.begin(), g.privileges.end());
    }
    return true;
}

// --- Scrittura ---------------------------------------------------------------

QString accountSql(const UserServer &server, const UserAccount &a)
{
    if (server.isPostgres()) {
        return server.dialect.identifier(a.name);
    }
    return server.dialect.stringLiteral(a.name) + QLatin1Char('@') + server.dialect.stringLiteral(a.host);
}

QString passwordSql(const UserServer &server, const QString &password, bool mask)
{
    return mask ? QStringLiteral("'********'") : server.dialect.stringLiteral(password);
}

QString onSql(const UserServer &server, const ObjectGrant &g)
{
    const SqlDialect &d = server.dialect;
    if (server.isPostgres()) {
        switch (g.level) {
        case GrantLevel::Database:
            return QStringLiteral("DATABASE ") + d.identifier(g.database);
        case GrantLevel::Schema:
            return QStringLiteral("SCHEMA ") + d.identifier(g.schema);
        default:
            return QStringLiteral("TABLE ") + d.identifier(g.schema) + QLatin1Char('.') + d.identifier(g.name);
        }
    }
    switch (g.level) {
    case GrantLevel::Database:
    case GrantLevel::Schema:
        return d.identifier(g.database) + QStringLiteral(".*");
    case GrantLevel::Table:
        return d.identifier(g.database) + QLatin1Char('.') + d.identifier(g.name);
    case GrantLevel::Function:
        return QStringLiteral("FUNCTION ") + d.identifier(g.database) + QLatin1Char('.') + d.identifier(g.name);
    case GrantLevel::Procedure:
        return QStringLiteral("PROCEDURE ") + d.identifier(g.database) + QLatin1Char('.') + d.identifier(g.name);
    }
    return {};
}

/// GRANT/REVOKE per la differenza fra due elenchi di privilegi su `on`.
void grantDiff(const UserServer &server, const QString &on, const QString &account, const QStringList &before, const QStringList &after, QStringList *out)
{
    QStringList added;
    QStringList removed;
    for (const QString &p : after) {
        if (!before.contains(p)) {
            added.append(p);
        }
    }
    for (const QString &p : before) {
        if (!after.contains(p)) {
            removed.append(p);
        }
    }
    if (!removed.isEmpty()) {
        out->append(QStringLiteral("REVOKE %1 ON %2 FROM %3").arg(removed.join(QStringLiteral(", ")), on, account));
    }
    if (added.isEmpty()) {
        return;
    }
    const bool withGrant = !server.isPostgres() && added.removeAll(QStringLiteral("GRANT OPTION")) > 0;
    if (added.isEmpty()) {
        added.append(QStringLiteral("USAGE"));
    }
    out->append(QStringLiteral("GRANT %1 ON %2 TO %3%4").arg(added.join(QStringLiteral(", ")), on, account, withGrant ? QStringLiteral(" WITH GRANT OPTION") : QString()));
}

QString requireSql(const UserServer &server, const UserAccount &a, bool explicitNone)
{
    const QString type = a.sslType.toUpper();
    if (type == QLatin1String("ANY")) {
        return QStringLiteral(" REQUIRE SSL");
    }
    if (type == QLatin1String("X509")) {
        return QStringLiteral(" REQUIRE X509");
    }
    if (type == QLatin1String("SPECIFIED")) {
        QStringList parts;
        if (!a.sslCipher.isEmpty()) {
            parts.append(QStringLiteral("CIPHER ") + server.dialect.stringLiteral(a.sslCipher));
        }
        if (!a.x509Issuer.isEmpty()) {
            parts.append(QStringLiteral("ISSUER ") + server.dialect.stringLiteral(a.x509Issuer));
        }
        if (!a.x509Subject.isEmpty()) {
            parts.append(QStringLiteral("SUBJECT ") + server.dialect.stringLiteral(a.x509Subject));
        }
        return parts.isEmpty() ? QStringLiteral(" REQUIRE SSL") : QStringLiteral(" REQUIRE ") + parts.join(QStringLiteral(" AND "));
    }
    return explicitNone ? QStringLiteral(" REQUIRE NONE") : QString();
}

bool sameSsl(const UserAccount &a, const UserAccount &b)
{
    const auto norm = [](const UserAccount &x) {
        const QString t = x.sslType.toUpper();
        return t == QLatin1String("SPECIFIED") ? QStringList{t, x.sslCipher, x.x509Issuer, x.x509Subject} : QStringList{t};
    };
    return norm(a) == norm(b);
}

/// " WITH MAX_…" con i limiti diversi da before (tutti i non nulli se before è nullo).
QString limitsSql(const UserAccount &a, const UserAccount *before)
{
    const struct {
        const char *name;
        qint64 value;
        qint64 old;
    } limits[] = {
        {"MAX_QUERIES_PER_HOUR", a.maxQueries, before ? before->maxQueries : 0},
        {"MAX_UPDATES_PER_HOUR", a.maxUpdates, before ? before->maxUpdates : 0},
        {"MAX_CONNECTIONS_PER_HOUR", a.maxConnections, before ? before->maxConnections : 0},
        {"MAX_USER_CONNECTIONS", a.maxUserConnections, before ? before->maxUserConnections : 0},
    };
    QStringList parts;
    for (const auto &l : limits) {
        if (l.value != l.old) {
            parts.append(QStringLiteral("%1 %2").arg(QLatin1String(l.name)).arg(l.value));
        }
    }
    return parts.isEmpty() ? QString() : QStringLiteral(" WITH ") + parts.join(QLatin1Char(' '));
}

QString expirySql(int lifetime)
{
    if (lifetime < 0) {
        return QStringLiteral(" PASSWORD EXPIRE DEFAULT");
    }
    if (lifetime == 0) {
        return QStringLiteral(" PASSWORD EXPIRE NEVER");
    }
    return QStringLiteral(" PASSWORD EXPIRE INTERVAL %1 DAY").arg(lifetime);
}

void objectGrants(const UserServer &server, const UserAccount *before, const UserAccount &after, QStringList *out)
{
    const QString account = accountSql(server, after);
    const QList<ObjectGrant> old = before ? before->grants : QList<ObjectGrant>();
    for (const ObjectGrant &g : old) {
        const bool kept = std::any_of(after.grants.cbegin(), after.grants.cend(), [&g](const ObjectGrant &n) {
            return n.sameObject(g);
        });
        if (!kept) {
            grantDiff(server, onSql(server, g), account, g.privileges, {}, out);
        }
    }
    for (const ObjectGrant &g : after.grants) {
        const auto it = std::find_if(old.cbegin(), old.cend(), [&g](const ObjectGrant &o) {
            return o.sameObject(g);
        });
        grantDiff(server, onSql(server, g), account, it == old.cend() ? QStringList() : it->privileges, g.privileges, out);
    }
}

QStringList mysqlScript(const UserServer &server, const UserAccount *before, const UserAccount &after, const QString *password, bool mask)
{
    QStringList out;
    const QString account = accountSql(server, after);
    const bool alter = server.hasAlterUser();
    const bool expiry = server.hasPasswordExpiry();
    if (!before) {
        QString create = QStringLiteral("CREATE USER ") + account;
        if (password) {
            create += QStringLiteral(" IDENTIFIED BY ") + passwordSql(server, *password, mask);
        }
        if (alter) {
            create += requireSql(server, after, false) + limitsSql(after, nullptr);
            if (expiry && after.passwordLifetime >= 0) {
                create += expirySql(after.passwordLifetime);
            }
            if (expiry && after.locked) {
                create += QStringLiteral(" ACCOUNT LOCK");
            }
        }
        out.append(create);
        if (!alter) {
            const QString options = requireSql(server, after, false) + limitsSql(after, nullptr);
            if (!options.isEmpty()) {
                out.append(QStringLiteral("GRANT USAGE ON *.* TO ") + account + options);
            }
        }
    } else {
        if (before->name != after.name || before->host != after.host) {
            out.append(QStringLiteral("RENAME USER %1 TO %2").arg(accountSql(server, *before), account));
        }
        const bool sslChanged = !sameSsl(*before, after);
        const QString limits = limitsSql(after, before);
        if (alter) {
            QString parts;
            if (password) {
                parts += QStringLiteral(" IDENTIFIED BY ") + passwordSql(server, *password, mask);
            }
            if (sslChanged) {
                parts += requireSql(server, after, true);
            }
            parts += limits;
            if (expiry && before->passwordLifetime != after.passwordLifetime) {
                parts += expirySql(after.passwordLifetime);
            }
            if (expiry && before->locked != after.locked) {
                parts += after.locked ? QStringLiteral(" ACCOUNT LOCK") : QStringLiteral(" ACCOUNT UNLOCK");
            }
            if (!parts.isEmpty()) {
                out.append(QStringLiteral("ALTER USER ") + account + parts);
            }
        } else {
            if (password) {
                out.append(QStringLiteral("SET PASSWORD FOR %1 = PASSWORD(%2)").arg(account, passwordSql(server, *password, mask)));
            }
            if (sslChanged || !limits.isEmpty()) {
                out.append(QStringLiteral("GRANT USAGE ON *.* TO ") + account + (sslChanged ? requireSql(server, after, true) : QString()) + limits);
            }
        }
    }
    grantDiff(server, QStringLiteral("*.*"), account, before ? before->serverPrivileges : QStringList(), after.serverPrivileges, &out);
    objectGrants(server, before, after, &out);
    return out;
}

QStringList pgScript(const UserServer &server, const UserAccount *before, const UserAccount &after, const QString *password, bool mask)
{
    QStringList out;
    const QString role = accountSql(server, after);
    // Attributi: per un ruolo nuovo solo quelli diversi dal predefinito (INHERIT sì, gli altri no).
    QStringList options;
    for (const QString &attr : pgAttributes()) {
        const bool on = after.serverPrivileges.contains(attr);
        const bool was = before ? before->serverPrivileges.contains(attr) : attr == QLatin1String("INHERIT");
        if (on != was) {
            options.append(on ? attr : QStringLiteral("NO") + attr);
        }
    }
    if (after.connectionLimit != (before ? before->connectionLimit : -1)) {
        options.append(QStringLiteral("CONNECTION LIMIT %1").arg(after.connectionLimit));
    }
    if (after.validUntil != (before ? before->validUntil : QString())) {
        options.append(QStringLiteral("VALID UNTIL ") + server.dialect.stringLiteral(after.validUntil.isEmpty() ? QStringLiteral("infinity") : after.validUntil));
    }
    if (password) {
        options.append(QStringLiteral("PASSWORD ") + passwordSql(server, *password, mask));
    }
    const QString with = options.isEmpty() ? QString() : QStringLiteral(" WITH ") + options.join(QLatin1Char(' '));
    if (!before) {
        out.append(QStringLiteral("CREATE ROLE ") + role + with);
    } else {
        if (before->name != after.name) {
            out.append(QStringLiteral("ALTER ROLE %1 RENAME TO %2").arg(accountSql(server, *before), role));
        }
        if (!with.isEmpty()) {
            out.append(QStringLiteral("ALTER ROLE ") + role + with);
        }
    }
    objectGrants(server, before, after, &out);
    return out;
}

} // namespace

// --- UserServer --------------------------------------------------------------

UserServer UserServer::of(Connection *connection)
{
    UserServer s = fromVersion(connection->engine(), connection->serverVersion());
    s.dialect = connection->dialect();
    return s;
}

UserServer UserServer::fromVersion(Engine engine, const QString &serverVersion)
{
    UserServer s;
    s.dialect = SqlDialect(engine);
    QString v = serverVersion;
    s.mariadb = isMySqlFamily(engine) && v.contains(QLatin1String("MariaDB"), Qt::CaseInsensitive);
    if (s.mariadb && v.startsWith(QLatin1String("5.5.5-"))) {
        v = v.mid(6); // prefisso di compatibilità dei server MariaDB
    }
    static const QRegularExpression re(QStringLiteral("^(\\d+)\\.(\\d+)(?:\\.(\\d+))?"));
    const auto m = re.match(v);
    if (m.hasMatch()) {
        s.version = m.captured(1).toInt() * 10000 + m.captured(2).toInt() * 100 + m.captured(3).toInt();
    }
    return s;
}

bool UserServer::hasAlterUser() const
{
    return !isPostgres() && (mariadb ? version >= 100200 : version >= 50706);
}

bool UserServer::hasPasswordExpiry() const
{
    return !isPostgres() && (mariadb ? version >= 100403 : version >= 50706);
}

QString grantLevelName(GrantLevel level)
{
    switch (level) {
    case GrantLevel::Database:
        return i18nc("@item privilege level", "Database");
    case GrantLevel::Schema:
        return i18nc("@item privilege level", "Schema");
    case GrantLevel::Table:
        return i18nc("@item privilege level", "Table");
    case GrantLevel::Function:
        return i18nc("@item privilege level", "Function");
    case GrantLevel::Procedure:
        return i18nc("@item privilege level", "Procedure");
    }
    return {};
}

QString UserAccount::displayName() const
{
    // I ruoli PostgreSQL non hanno host.
    return host.isEmpty() ? name : QStringLiteral("'%1'@'%2'").arg(name, host);
}

QStringList PrivilegeCatalog::forLevel(GrantLevel level) const
{
    switch (level) {
    case GrantLevel::Database:
        return database;
    case GrantLevel::Schema:
        return schema;
    case GrantLevel::Table:
        return table;
    case GrantLevel::Function:
    case GrantLevel::Procedure:
        return routine;
    }
    return {};
}

// --- UserAdmin ---------------------------------------------------------------

namespace UserAdmin
{

bool supports(Engine engine)
{
    return engine != Engine::SQLite;
}

bool users(Connection *connection, QList<UserAccount> *out, DbError *error)
{
    if (!connection) {
        return run(connection, QString(), nullptr, error);
    }
    const UserServer server = UserServer::of(connection);
    if (server.isPostgres()) {
        return readPgRoles(connection, server, QString(), out, error);
    }
    return readMysqlUsers(connection, server, QString(), out, error);
}

bool load(Connection *connection, const QString &name, const QString &host, UserAccount *out, DbError *error)
{
    if (!connection) {
        return run(connection, QString(), nullptr, error);
    }
    const UserServer server = UserServer::of(connection);
    QList<UserAccount> found;
    const bool ok = server.isPostgres() ? readPgRoles(connection, server, name.isNull() ? QStringLiteral("") : name, &found, error)
                                        : readMysqlUsers(connection, server, mysqlWhere(server, name, host), &found, error);
    if (!ok) {
        return false;
    }
    if (found.isEmpty()) {
        error->message = server.isPostgres() ? i18n("The role %1 does not exist.", name) : i18n("The user '%1'@'%2' does not exist.", name, host);
        return false;
    }
    *out = found.first();
    return server.isPostgres() ? loadPgGrants(connection, server, out, error) : loadMysqlGrants(connection, server, out, error);
}

bool privileges(Connection *connection, PrivilegeCatalog *out, DbError *error)
{
    if (!connection) {
        return run(connection, QString(), nullptr, error);
    }
    const UserServer server = UserServer::of(connection);
    *out = PrivilegeCatalog();
    if (server.isPostgres()) {
        out->server = pgAttributes();
        out->database = {QStringLiteral("CONNECT"), QStringLiteral("CREATE"), QStringLiteral("TEMPORARY")};
        out->schema = {QStringLiteral("CREATE"), QStringLiteral("USAGE")};
        out->table = {QStringLiteral("DELETE"),
                      QStringLiteral("INSERT"),
                      QStringLiteral("REFERENCES"),
                      QStringLiteral("SELECT"),
                      QStringLiteral("TRIGGER"),
                      QStringLiteral("TRUNCATE"),
                      QStringLiteral("UPDATE")};
        if (server.version >= 170000) {
            out->table.insert(1, QStringLiteral("MAINTAIN"));
            std::sort(out->table.begin(), out->table.end());
        }
        return true;
    }
    const auto fromColumns = [&](const QString &table, QStringList *list) {
        QueryResult r;
        if (!run(connection, QStringLiteral("SELECT * FROM mysql.%1 LIMIT 0").arg(table), &r, error)) {
            return false;
        }
        for (const QString &c : std::as_const(r.columns)) {
            if (isPrivilegeColumn(c)) {
                list->append(privilegeFromColumn(c));
            }
        }
        std::sort(list->begin(), list->end());
        return true;
    };
    if (!fromColumns(QStringLiteral("user"), &out->server) || !fromColumns(QStringLiteral("db"), &out->database)) {
        return false;
    }
    QueryResult r;
    if (!run(connection,
             QStringLiteral("SELECT column_type FROM information_schema.columns WHERE table_schema = 'mysql' AND table_name = 'tables_priv'"
                            " AND column_name = 'Table_priv'"),
             &r,
             error)) {
        return false;
    }
    // set('Select','Insert',…)
    QString set = text(r.rows.value(0).value(0));
    set = set.mid(set.indexOf(QLatin1Char('(')) + 1);
    set.chop(1);
    out->table = privilegesFromSet(set.remove(QLatin1Char('\'')));
    out->routine = {QStringLiteral("ALTER ROUTINE"), QStringLiteral("EXECUTE"), QStringLiteral("GRANT OPTION")};
    return true;
}

QStringList saveScript(const UserServer &server, const UserAccount *before, const UserAccount &after, const QString *password, bool maskPassword)
{
    return server.isPostgres() ? pgScript(server, before, after, password, maskPassword) : mysqlScript(server, before, after, password, maskPassword);
}

QStringList dropScript(const UserServer &server, const UserAccount &account)
{
    QStringList out;
    if (server.isPostgres()) {
        UserAccount none = account;
        none.grants.clear();
        objectGrants(server, &account, none, &out);
    }
    out.append((server.isPostgres() ? QStringLiteral("DROP ROLE ") : QStringLiteral("DROP USER ")) + accountSql(server, account));
    return out;
}

QString privilegeLabel(const QString &privilege)
{
    // Attributi dei ruoli PostgreSQL: etichette descrittive, tradotte.
    if (privilege == QLatin1String("LOGIN")) {
        return i18nc("@item role attribute", "Can Login");
    }
    if (privilege == QLatin1String("SUPERUSER")) {
        return i18nc("@item role attribute", "Superuser");
    }
    if (privilege == QLatin1String("CREATEDB")) {
        return i18nc("@item role attribute", "Create Databases");
    }
    if (privilege == QLatin1String("CREATEROLE")) {
        return i18nc("@item role attribute", "Create Roles");
    }
    if (privilege == QLatin1String("INHERIT")) {
        return i18nc("@item role attribute", "Inherit Privileges");
    }
    if (privilege == QLatin1String("REPLICATION")) {
        return i18nc("@item role attribute", "Replication");
    }
    if (privilege == QLatin1String("BYPASSRLS")) {
        return i18nc("@item role attribute", "Bypass Row Level Security");
    }
    QStringList words = privilege.toLower().split(QLatin1Char(' '), Qt::SkipEmptyParts);
    for (QString &w : words) {
        w[0] = w[0].toUpper();
    }
    return words.join(QLatin1Char(' '));
}

} // namespace UserAdmin

} // namespace SQLNav::Core
