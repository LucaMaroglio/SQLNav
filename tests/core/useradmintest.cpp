// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only
//
// Utenti e privilegi: versione del server, istruzioni generate e, sui DB di
// prova (SQLNAV_TEST_DB=1), creazione, lettura, modifica ed eliminazione di
// un account di prova (sqlnav_ut*, eliminato alla fine). MySQL/MariaDB come
// root del container di prova, PostgreSQL con l'utente di prova
// (superutente).

#include "core/admin/useradmin.h"
#include "core/connection/session.h"
#include "testenv.h"

#include <QTest>

using namespace SQLNav::Core;

Q_DECLARE_METATYPE(SQLNav::Core::Engine)

namespace
{

std::unique_ptr<Connection> connectAs(Engine engine, const QString &user, const QString &password)
{
    ConnectionProfile p = TestEnv::profile(engine);
    p.user = user;
    Secrets secrets;
    secrets.password = password;
    auto c = createConnection(engine);
    DbError e;
    if (!c->open(Session::makeParams(p, secrets), &e)) {
        qWarning("connessione %s come %s: %s", qPrintable(engineId(engine)), qPrintable(user), qPrintable(e.message));
        return nullptr;
    }
    return c;
}

std::unique_ptr<Connection> connectAdmin(Engine engine)
{
    if (engine == Engine::PostgreSQL) {
        return connectAs(engine, QStringLiteral("sqlnav"), TestEnv::password());
    }
    return connectAs(engine, QStringLiteral("root"), TestEnv::env("SQLNAV_TEST_ROOT_PASSWORD", QStringLiteral("sqlnav_root_pw")));
}

bool execAll(Connection *c, const QStringList &statements, QString *failed)
{
    for (const QString &sql : statements) {
        DbError e;
        if (!c->execute(sql, nullptr, &e)) {
            *failed = sql + QStringLiteral(": ") + e.message;
            return false;
        }
    }
    return true;
}

ObjectGrant grant(GrantLevel level, const QString &database, const QString &schema, const QString &name, const QStringList &privileges)
{
    ObjectGrant g;
    g.level = level;
    g.database = database;
    g.schema = schema;
    g.name = name;
    g.privileges = privileges;
    return g;
}

QString grantsText(const QList<ObjectGrant> &grants)
{
    QStringList out;
    for (const ObjectGrant &g : grants) {
        out.append(QStringLiteral("%1:%2.%3.%4=%5").arg(int(g.level)).arg(g.database, g.schema, g.name, g.privileges.join(QLatin1Char(','))));
    }
    return out.join(QLatin1Char(' '));
}

void dropIfExists(Connection *c, const UserServer &server, const QString &name, const QString &host)
{
    QList<UserAccount> all;
    DbError e;
    UserAdmin::users(c, &all, &e);
    for (const UserAccount &a : std::as_const(all)) {
        if (a.name == name && (server.isPostgres() || a.host == host)) {
            UserAccount full;
            UserAdmin::load(c, a.name, a.host, &full, &e);
            QString failed;
            execAll(c, UserAdmin::dropScript(server, full), &failed);
        }
    }
}

} // namespace

class UserAdminTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void versions()
    {
        UserServer s = UserServer::fromVersion(Engine::MySQL, QStringLiteral("8.4.13"));
        QVERIFY(!s.mariadb);
        QCOMPARE(s.version, 80413);
        QVERIFY(s.hasAlterUser() && s.hasPasswordExpiry());
        s = UserServer::fromVersion(Engine::MySQL, QStringLiteral("5.6.51-log"));
        QCOMPARE(s.version, 50651);
        QVERIFY(!s.hasAlterUser() && !s.hasPasswordExpiry());
        s = UserServer::fromVersion(Engine::MySQL, QStringLiteral("5.5.5-10.3.39-MariaDB-0+deb10u1"));
        QVERIFY(s.mariadb);
        QCOMPARE(s.version, 100339);
        QVERIFY(s.hasAlterUser() && !s.hasPasswordExpiry());
        s = UserServer::fromVersion(Engine::MariaDB, QStringLiteral("11.4.14-MariaDB-ubu2404"));
        QCOMPARE(s.version, 110414);
        QVERIFY(s.hasPasswordExpiry());
        s = UserServer::fromVersion(Engine::PostgreSQL, QStringLiteral("17.12 (Debian 17.12-1.pgdg13+1)"));
        QVERIFY(s.isPostgres() && s.version >= 170000);
        QVERIFY(!s.hasAlterUser());
        QCOMPARE(UserAdmin::privilegeLabel(QStringLiteral("CREATE TEMPORARY TABLES")), QStringLiteral("Create Temporary Tables"));
        QCOMPARE(UserAdmin::privilegeLabel(QStringLiteral("CREATEDB")), QStringLiteral("Create Databases"));
        QVERIFY(!UserAdmin::supports(Engine::SQLite));
    }

    void mysqlScripts()
    {
        const UserServer m8 = UserServer::fromVersion(Engine::MySQL, QStringLiteral("8.4.13"));
        const UserServer m56 = UserServer::fromVersion(Engine::MySQL, QStringLiteral("5.6.51"));
        UserAccount a;
        a.name = QStringLiteral("o'brien");
        a.host = QStringLiteral("%");
        a.maxQueries = 100;
        a.sslType = QStringLiteral("SPECIFIED");
        a.sslCipher = QStringLiteral("AES256-SHA");
        a.passwordLifetime = 0;
        a.serverPrivileges = {QStringLiteral("GRANT OPTION"), QStringLiteral("PROCESS")};
        a.grants = {grant(GrantLevel::Database, QStringLiteral("app"), {}, {}, {QStringLiteral("SELECT")}),
                    grant(GrantLevel::Procedure, QStringLiteral("app"), {}, QStringLiteral("p1"), {QStringLiteral("EXECUTE")})};
        const QString pw = QStringLiteral("segreta");
        QCOMPARE(UserAdmin::saveScript(m8, nullptr, a, &pw, true),
                 (QStringList{QStringLiteral("CREATE USER 'o\\'brien'@'%' IDENTIFIED BY '********' REQUIRE CIPHER 'AES256-SHA' WITH MAX_QUERIES_PER_HOUR 100 "
                                             "PASSWORD EXPIRE NEVER"),
                              QStringLiteral("GRANT PROCESS ON *.* TO 'o\\'brien'@'%' WITH GRANT OPTION"),
                              QStringLiteral("GRANT SELECT ON `app`.* TO 'o\\'brien'@'%'"),
                              QStringLiteral("GRANT EXECUTE ON PROCEDURE `app`.`p1` TO 'o\\'brien'@'%'")}));
        // MySQL 5.6: SSL e limiti con GRANT USAGE, niente scadenza.
        QCOMPARE(UserAdmin::saveScript(m56, nullptr, a, &pw).mid(0, 2),
                 (QStringList{QStringLiteral("CREATE USER 'o\\'brien'@'%' IDENTIFIED BY 'segreta'"),
                              QStringLiteral("GRANT USAGE ON *.* TO 'o\\'brien'@'%' REQUIRE CIPHER 'AES256-SHA' WITH MAX_QUERIES_PER_HOUR 100")}));

        // Modifica: nuovo nome, password, limiti, SSL tolto, privilegi cambiati.
        UserAccount b = a;
        b.name = QStringLiteral("obrien");
        b.maxQueries = 0;
        b.maxUserConnections = 3;
        b.sslType.clear();
        b.locked = true;
        b.serverPrivileges = {QStringLiteral("PROCESS"), QStringLiteral("RELOAD")};
        b.grants = {grant(GrantLevel::Database, QStringLiteral("app"), {}, {}, {QStringLiteral("INSERT"), QStringLiteral("SELECT")}),
                    grant(GrantLevel::Table, QStringLiteral("app"), {}, QStringLiteral("t"), {QStringLiteral("GRANT OPTION")})};
        QCOMPARE(UserAdmin::saveScript(m8, &a, b, &pw, true),
                 (QStringList{QStringLiteral("RENAME USER 'o\\'brien'@'%' TO 'obrien'@'%'"),
                              QStringLiteral("ALTER USER 'obrien'@'%' IDENTIFIED BY '********' REQUIRE NONE WITH MAX_QUERIES_PER_HOUR 0 MAX_USER_CONNECTIONS 3 "
                                             "ACCOUNT LOCK"),
                              QStringLiteral("REVOKE GRANT OPTION ON *.* FROM 'obrien'@'%'"),
                              QStringLiteral("GRANT RELOAD ON *.* TO 'obrien'@'%'"),
                              QStringLiteral("REVOKE EXECUTE ON PROCEDURE `app`.`p1` FROM 'obrien'@'%'"),
                              QStringLiteral("GRANT INSERT ON `app`.* TO 'obrien'@'%'"),
                              QStringLiteral("GRANT USAGE ON `app`.`t` TO 'obrien'@'%' WITH GRANT OPTION")}));
        QCOMPARE(UserAdmin::saveScript(m56, &a, b, &pw, true).mid(0, 3),
                 (QStringList{QStringLiteral("RENAME USER 'o\\'brien'@'%' TO 'obrien'@'%'"),
                              QStringLiteral("SET PASSWORD FOR 'obrien'@'%' = PASSWORD('********')"),
                              QStringLiteral("GRANT USAGE ON *.* TO 'obrien'@'%' REQUIRE NONE WITH MAX_QUERIES_PER_HOUR 0 MAX_USER_CONNECTIONS 3")}));
        // Nessuna differenza: nessuna istruzione.
        QVERIFY(UserAdmin::saveScript(m8, &b, b, nullptr).isEmpty());
        QCOMPARE(UserAdmin::dropScript(m8, b), QStringList{QStringLiteral("DROP USER 'obrien'@'%'")});
    }

    void postgresScripts()
    {
        const UserServer pg = UserServer::fromVersion(Engine::PostgreSQL, QStringLiteral("17.12"));
        UserAccount a;
        a.name = QStringLiteral("Lettore");
        a.serverPrivileges = {QStringLiteral("LOGIN"), QStringLiteral("INHERIT")};
        a.connectionLimit = 5;
        a.grants = {grant(GrantLevel::Database, QStringLiteral("app"), {}, {}, {QStringLiteral("CONNECT")}),
                    grant(GrantLevel::Table, QStringLiteral("app"), QStringLiteral("s"), QStringLiteral("t"), {QStringLiteral("SELECT"), QStringLiteral("UPDATE")})};
        const QString pw = QStringLiteral("x");
        QCOMPARE(UserAdmin::saveScript(pg, nullptr, a, &pw),
                 (QStringList{QStringLiteral("CREATE ROLE \"Lettore\" WITH LOGIN CONNECTION LIMIT 5 PASSWORD 'x'"),
                              QStringLiteral("GRANT CONNECT ON DATABASE \"app\" TO \"Lettore\""),
                              QStringLiteral("GRANT SELECT, UPDATE ON TABLE \"s\".\"t\" TO \"Lettore\"")}));
        UserAccount b = a;
        b.name = QStringLiteral("lettore");
        b.serverPrivileges = {QStringLiteral("LOGIN"), QStringLiteral("CREATEDB")};
        b.validUntil = QStringLiteral("2030-01-01");
        b.grants.removeFirst();
        b.grants.first().privileges = {QStringLiteral("SELECT")};
        QCOMPARE(UserAdmin::saveScript(pg, &a, b, nullptr),
                 (QStringList{QStringLiteral("ALTER ROLE \"Lettore\" RENAME TO \"lettore\""),
                              QStringLiteral("ALTER ROLE \"lettore\" WITH CREATEDB NOINHERIT VALID UNTIL '2030-01-01'"),
                              QStringLiteral("REVOKE CONNECT ON DATABASE \"app\" FROM \"lettore\""),
                              QStringLiteral("REVOKE UPDATE ON TABLE \"s\".\"t\" FROM \"lettore\"")}));
        QCOMPARE(UserAdmin::dropScript(pg, b),
                 (QStringList{QStringLiteral("REVOKE SELECT ON TABLE \"s\".\"t\" FROM \"lettore\""), QStringLiteral("DROP ROLE \"lettore\"")}));
    }

    void roundTrip_data()
    {
        QTest::addColumn<Engine>("engine");
        QTest::newRow("mariadb") << Engine::MariaDB;
        QTest::newRow("mysql") << Engine::MySQL;
        QTest::newRow("postgresql") << Engine::PostgreSQL;
    }

    void roundTrip()
    {
        QFETCH(Engine, engine);
        SKIP_WITHOUT_TEST_DB();
        auto c = connectAdmin(engine);
        QVERIFY(c);
        const UserServer server = UserServer::of(c.get());
        const bool pg = server.isPostgres();
        const QString host = pg ? QString() : QStringLiteral("%");
        dropIfExists(c.get(), server, QStringLiteral("sqlnav_ut"), host);
        dropIfExists(c.get(), server, QStringLiteral("sqlnav_ut2"), host);

        PrivilegeCatalog catalog;
        DbError e;
        QVERIFY2(UserAdmin::privileges(c.get(), &catalog, &e), qPrintable(e.message));
        if (pg) {
            QVERIFY(catalog.server.contains(QStringLiteral("LOGIN")));
            QVERIFY(catalog.table.contains(QStringLiteral("TRUNCATE")));
        } else {
            QVERIFY(catalog.server.contains(QStringLiteral("CREATE USER")));
            QVERIFY(catalog.server.contains(QStringLiteral("CREATE TEMPORARY TABLES")));
            QVERIFY(catalog.server.contains(QStringLiteral("GRANT OPTION")));
            QVERIFY(catalog.database.contains(QStringLiteral("CREATE VIEW")));
            QVERIFY(catalog.table.contains(QStringLiteral("SHOW VIEW")));
            QVERIFY(!catalog.table.contains(QStringLiteral("PROCESS")));
            QCOMPARE(catalog.table.contains(QStringLiteral("DELETE HISTORY")), server.mariadb);
        }

        // Creazione.
        UserAccount a;
        a.name = QStringLiteral("sqlnav_ut");
        a.host = host;
        if (pg) {
            a.serverPrivileges = {QStringLiteral("INHERIT"), QStringLiteral("LOGIN")};
            a.connectionLimit = 5;
            a.grants = {grant(GrantLevel::Database, QStringLiteral("sqlnav_test"), {}, {}, {QStringLiteral("CONNECT"), QStringLiteral("TEMPORARY")}),
                        grant(GrantLevel::Schema, QStringLiteral("sqlnav_test"), QStringLiteral("anagrafiche"), {}, {QStringLiteral("USAGE")}),
                        grant(GrantLevel::Table,
                              QStringLiteral("sqlnav_test"),
                              QStringLiteral("anagrafiche"),
                              QStringLiteral("clienti"),
                              {QStringLiteral("SELECT"), QStringLiteral("UPDATE")})};
        } else {
            a.maxQueries = 1000;
            a.maxUserConnections = 4;
            a.serverPrivileges = {QStringLiteral("GRANT OPTION"), QStringLiteral("PROCESS")};
            a.grants = {grant(GrantLevel::Database, QStringLiteral("sqlnav_test"), {}, {}, {QStringLiteral("INSERT"), QStringLiteral("SELECT")}),
                        grant(GrantLevel::Table, QStringLiteral("sqlnav_test"), {}, QStringLiteral("prodotti"), {QStringLiteral("SELECT"), QStringLiteral("UPDATE")})};
        }
        const QString pw = QStringLiteral("Ut_pw-1234");
        QString failed;
        QVERIFY2(execAll(c.get(), UserAdmin::saveScript(server, nullptr, a, &pw), &failed), qPrintable(failed));

        // Lettura: tutto come richiesto, e la password funziona.
        UserAccount loaded;
        QVERIFY2(UserAdmin::load(c.get(), a.name, a.host, &loaded, &e), qPrintable(e.message));
        QCOMPARE(loaded.serverPrivileges, a.serverPrivileges);
        QCOMPARE(grantsText(loaded.grants), grantsText(a.grants));
        if (pg) {
            QCOMPARE(loaded.connectionLimit, 5);
            QVERIFY(loaded.validUntil.isEmpty());
        } else {
            QCOMPARE(loaded.maxQueries, 1000);
            QCOMPARE(loaded.maxUserConnections, 4);
            QVERIFY(!loaded.plugin.isEmpty());
            QCOMPARE(loaded.passwordLifetime, -1);
            QVERIFY(!loaded.locked);
        }
        QVERIFY(UserAdmin::saveScript(server, &loaded, loaded, nullptr).isEmpty());
        {
            auto login = connectAs(engine, a.name, pw);
            QVERIFY(login);
        }
        QList<UserAccount> all;
        QVERIFY2(UserAdmin::users(c.get(), &all, &e), qPrintable(e.message));
        QVERIFY(std::any_of(all.cbegin(), all.cend(), [&a](const UserAccount &u) {
            return u.name == a.name && u.host == a.host && u.grants.isEmpty();
        }));

        // Modifica: nome, limiti, privilegi (uno tolto, uno aggiunto, un oggetto tolto).
        UserAccount b = loaded;
        b.name = QStringLiteral("sqlnav_ut2");
        if (pg) {
            b.serverPrivileges = {QStringLiteral("CREATEDB"), QStringLiteral("LOGIN")};
            b.connectionLimit = -1;
            b.validUntil = QStringLiteral("2030-01-01 00:00:00+00");
            b.grants.removeAt(1);
            b.grants.last().privileges = {QStringLiteral("DELETE"), QStringLiteral("SELECT")};
        } else {
            b.maxQueries = 0;
            b.maxUpdates = 50;
            b.serverPrivileges = {QStringLiteral("PROCESS"), QStringLiteral("RELOAD")};
            b.grants.first().privileges = {QStringLiteral("DELETE"), QStringLiteral("SELECT")};
            b.grants.removeLast();
            b.sslType = QStringLiteral("X509");
            if (server.hasPasswordExpiry()) {
                b.passwordLifetime = 30;
                b.locked = true;
            }
        }
        const QString pw2 = QStringLiteral("Ut_pw-5678");
        QVERIFY2(execAll(c.get(), UserAdmin::saveScript(server, &loaded, b, &pw2), &failed), qPrintable(failed));
        UserAccount reloaded;
        QVERIFY2(UserAdmin::load(c.get(), b.name, b.host, &reloaded, &e), qPrintable(e.message));
        QCOMPARE(reloaded.serverPrivileges, b.serverPrivileges);
        QCOMPARE(grantsText(reloaded.grants), grantsText(b.grants));
        if (pg) {
            QCOMPARE(reloaded.connectionLimit, -1);
            QVERIFY2(reloaded.validUntil.startsWith(QStringLiteral("2030-01-01")), qPrintable(reloaded.validUntil));
            auto login = connectAs(engine, b.name, pw2);
            QVERIFY(login);
        } else {
            QCOMPARE(reloaded.maxQueries, 0);
            QCOMPARE(reloaded.maxUpdates, 50);
            QCOMPARE(reloaded.sslType, QStringLiteral("X509"));
            QCOMPARE(reloaded.passwordLifetime, b.passwordLifetime);
            QCOMPARE(reloaded.locked, b.locked);
        }
        QVERIFY(!UserAdmin::load(c.get(), a.name, a.host, &loaded, &e));

        // Eliminazione (PostgreSQL: con i privilegi revocati prima).
        QVERIFY2(execAll(c.get(), UserAdmin::dropScript(server, reloaded), &failed), qPrintable(failed));
        QVERIFY2(UserAdmin::users(c.get(), &all, &e), qPrintable(e.message));
        QVERIFY(std::none_of(all.cbegin(), all.cend(), [](const UserAccount &u) {
            return u.name.startsWith(QLatin1String("sqlnav_ut"));
        }));
    }
};

QTEST_GUILESS_MAIN(UserAdminTest)

#include "useradmintest.moc"
