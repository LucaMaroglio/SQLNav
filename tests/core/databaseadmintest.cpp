// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only
//
// Database del server: istruzioni generate e, sui DB di prova
// (SQLNAV_TEST_DB=1), creazione, lettura, modifica ed eliminazione del
// database sqlnav_dbtest. MySQL/MariaDB come root del container di prova.

#include "core/admin/databaseadmin.h"
#include "core/connection/session.h"
#include "testenv.h"

#include <QTest>

using namespace SQLNav::Core;

Q_DECLARE_METATYPE(SQLNav::Core::Engine)

class DatabaseAdminTest : public QObject
{
    Q_OBJECT

private:
    static void engines()
    {
        QTest::addColumn<Engine>("engine");
        QTest::newRow("mariadb") << Engine::MariaDB;
        QTest::newRow("mysql") << Engine::MySQL;
        QTest::newRow("postgresql") << Engine::PostgreSQL;
    }

    static std::unique_ptr<Session> session(Engine engine)
    {
        ConnectionProfile p = TestEnv::profile(engine);
        Secrets s;
        s.password = TestEnv::password();
        if (engine != Engine::PostgreSQL) {
            p.user = QStringLiteral("root");
            s.password = TestEnv::env("SQLNAV_TEST_ROOT_PASSWORD", QStringLiteral("sqlnav_root_pw"));
        }
        auto session = std::make_unique<Session>(p);
        const auto r = session->open(s);
        if (!r.ok) {
            qWarning("%s", qPrintable(r.error));
            return nullptr;
        }
        return session;
    }

private Q_SLOTS:
    void systemDatabases()
    {
        QVERIFY(DatabaseAdmin::isSystem(Engine::MySQL, QStringLiteral("mysql")));
        QVERIFY(DatabaseAdmin::isSystem(Engine::MariaDB, QStringLiteral("INFORMATION_SCHEMA")));
        QVERIFY(!DatabaseAdmin::isSystem(Engine::MySQL, QStringLiteral("negozio")));
        QVERIFY(!DatabaseAdmin::isSystem(Engine::PostgreSQL, QStringLiteral("mysql")));
        QVERIFY(!DatabaseAdmin::supports(Engine::SQLite));
        QVERIFY(DatabaseAdmin::supports(Engine::PostgreSQL));
    }

    void mysqlSql()
    {
        const SqlDialect d(Engine::MySQL);
        DatabaseProperties p;
        p.name = QStringLiteral("a`b");
        QCOMPARE(DatabaseAdmin::createSql(d, p), QStringLiteral("CREATE DATABASE `a``b`"));
        p.charset = QStringLiteral("utf8mb4");
        p.collation = QStringLiteral("utf8mb4_general_ci");
        QCOMPARE(DatabaseAdmin::createSql(d, p), QStringLiteral("CREATE DATABASE `a``b` CHARACTER SET `utf8mb4` COLLATE `utf8mb4_general_ci`"));
        QCOMPARE(DatabaseAdmin::dropSql(d, p.name), QStringLiteral("DROP DATABASE `a``b`"));

        QVERIFY(DatabaseAdmin::alterSql(d, p, p).isEmpty());
        DatabaseProperties q = p;
        q.collation = QStringLiteral("utf8mb4_bin");
        QCOMPARE(DatabaseAdmin::alterSql(d, p, q), QStringList{QStringLiteral("ALTER DATABASE `a``b` COLLATE `utf8mb4_bin`")});
        q.charset = QStringLiteral("latin1");
        q.collation.clear();
        QCOMPARE(DatabaseAdmin::alterSql(d, p, q), QStringList{QStringLiteral("ALTER DATABASE `a``b` CHARACTER SET `latin1`")});
    }

    void postgresSql()
    {
        const SqlDialect d(Engine::PostgreSQL);
        DatabaseProperties p;
        p.name = QStringLiteral("Nuovo DB");
        QCOMPARE(DatabaseAdmin::createSql(d, p), QStringLiteral("CREATE DATABASE \"Nuovo DB\""));
        p.owner = QStringLiteral("luca");
        p.charset = QStringLiteral("UTF8");
        p.collation = QStringLiteral("C");
        p.ctype = QStringLiteral("C");
        QCOMPARE(DatabaseAdmin::createSql(d, p),
                 QStringLiteral("CREATE DATABASE \"Nuovo DB\" OWNER \"luca\" TEMPLATE template0 ENCODING 'UTF8' LC_COLLATE 'C' LC_CTYPE 'C'"));
        DatabaseProperties q = p;
        q.name = QStringLiteral("altro");
        q.owner = QStringLiteral("anna");
        QCOMPARE(DatabaseAdmin::alterSql(d, p, q),
                 (QStringList{QStringLiteral("ALTER DATABASE \"Nuovo DB\" OWNER TO \"anna\""), QStringLiteral("ALTER DATABASE \"Nuovo DB\" RENAME TO \"altro\"")}));
    }

    void collationsByCharset()
    {
        DatabaseOptions o;
        o.collations = {{QStringLiteral("latin1_bin"), QStringLiteral("latin1")}, {QStringLiteral("utf8mb4_bin"), QStringLiteral("utf8mb4")}};
        QCOMPARE(o.collationsFor(QString()).size(), 2);
        QCOMPARE(o.collationsFor(QStringLiteral("LATIN1")), QStringList{QStringLiteral("latin1_bin")});
        QVERIFY(o.collationsFor(QStringLiteral("xx")).isEmpty());
    }

    void roundTrip_data()
    {
        engines();
    }

    void roundTrip()
    {
        SKIP_WITHOUT_TEST_DB();
        QFETCH(Engine, engine);
        const bool pg = engine == Engine::PostgreSQL;
        const QString name = QStringLiteral("sqlnav_dbtest");
        const QString renamed = QStringLiteral("sqlnav_dbtest2");
        auto s = session(engine);
        QVERIFY(s);
        auto lock = s->lock();
        Connection *c = s->connection();
        const SqlDialect d = c->dialect();
        DbError e;
        for (const QString &db : {name, renamed}) {
            if (c->databases(&e).contains(db)) {
                QVERIFY2(c->execute(DatabaseAdmin::dropSql(d, db), nullptr, &e), qPrintable(e.message));
            }
        }

        DatabaseOptions o;
        QVERIFY2(DatabaseAdmin::options(c, &o, &e), qPrintable(e.message));
        QVERIFY(o.charsets.contains(pg ? QStringLiteral("UTF8") : QStringLiteral("utf8mb4")));
        QVERIFY(o.collationsFor(QStringLiteral("utf8mb4")).contains(pg ? QStringLiteral("C") : QStringLiteral("utf8mb4_general_ci")));
        QCOMPARE(o.owners.contains(QStringLiteral("sqlnav")), pg);
        // Ogni collation proposta ha un nome e, per MySQL, un set di caratteri.
        for (const auto &collation : std::as_const(o.collations)) {
            QVERIFY(!collation.name.isEmpty());
            QCOMPARE(collation.charset.isEmpty(), pg);
        }

        DatabaseProperties p;
        p.name = name;
        p.charset = pg ? QStringLiteral("SQL_ASCII") : QStringLiteral("utf8mb4");
        p.collation = pg ? QStringLiteral("C") : QStringLiteral("utf8mb4_unicode_ci");
        if (pg) {
            p.ctype = QStringLiteral("C");
            p.owner = QStringLiteral("sqlnav");
        }
        QVERIFY2(c->execute(DatabaseAdmin::createSql(d, p), nullptr, &e), qPrintable(e.message));
        DatabaseProperties read;
        QVERIFY2(DatabaseAdmin::load(c, name, &read, &e), qPrintable(e.message));
        QCOMPARE(read, p);

        DatabaseProperties q = p;
        if (pg) {
            q.name = renamed;
        } else {
            q.charset = QStringLiteral("latin1");
            q.collation = QStringLiteral("latin1_bin");
        }
        // Connessioni aperte di SQLNav sul database: vanno chiuse, altrimenti
        // PostgreSQL rifiuta e MySQL attende la fine della transazione.
        QVERIFY(s->connectionFor(name, &e));
        {
            auto handle = s->dedicated(QStringLiteral("scheda"), name, &e);
            QVERIFY2(handle.connection, qPrintable(e.message));
            QVERIFY2(handle.connection->execute(QStringLiteral("CREATE TABLE t (id int)"), nullptr, &e), qPrintable(e.message));
            QVERIFY2(handle.connection->execute(QStringLiteral("BEGIN; INSERT INTO t VALUES (1)"), nullptr, &e), qPrintable(e.message));
        }
        s->releaseDatabase(name);
        for (const QString &sql : DatabaseAdmin::alterSql(d, p, q)) {
            QVERIFY2(c->execute(sql, nullptr, &e), qPrintable(e.message));
        }
        QVERIFY2(DatabaseAdmin::load(c, q.name, &read, &e), qPrintable(e.message));
        QCOMPARE(read, q);

        QVERIFY2(c->execute(DatabaseAdmin::dropSql(d, q.name), nullptr, &e), qPrintable(e.message));
        QVERIFY(!c->databases(&e).contains(q.name));
        QVERIFY(!DatabaseAdmin::load(c, q.name, &read, &e));
        QVERIFY(!e.isEmpty());
        // La stessa scheda si riapre su un altro database.
        e = DbError();
        auto again = s->dedicated(QStringLiteral("scheda"), QStringLiteral("sqlnav_test"), &e);
        QVERIFY2(again.connection, qPrintable(e.message));
    }
};

QTEST_GUILESS_MAIN(DatabaseAdminTest)
#include "databaseadmintest.moc"
