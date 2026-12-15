// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "core/connection/session.h"
#include "core/driver/connection.h"
#include "testenv.h"

#include <QElapsedTimer>
#include <QTemporaryDir>
#include <QTest>

#include <thread>

using namespace SQLNav::Core;

Q_DECLARE_METATYPE(SQLNav::Core::Engine)
Q_DECLARE_METATYPE(SQLNav::Core::SslMode)

class DriverTest : public QObject
{
    Q_OBJECT

private:
    static void networkEngines()
    {
        QTest::addColumn<Engine>("engine");
        QTest::newRow("mariadb") << Engine::MariaDB;
        QTest::newRow("mysql8") << Engine::MySQL;
        QTest::newRow("postgres") << Engine::PostgreSQL;
    }

    static ConnectParams params(Engine engine, const QString &password = TestEnv::password())
    {
        return Session::makeParams(TestEnv::profile(engine), {password, {}});
    }

    static void checkTransaction(Connection *c)
    {
        QueryResult r;
        DbError err;
        QVERIFY(!c->inTransaction());
        QVERIFY(c->execute(QStringLiteral("SELECT 1"), &r, &err));
        QVERIFY(!c->inTransaction());
        for (const char *end : {"COMMIT", "ROLLBACK"}) {
            QVERIFY(c->query(QStringLiteral("BEGIN"), 10, [](const QList<ColumnMeta> &, QList<QVariantList> &&) {
                return true;
            }, &err));
            QVERIFY(c->inTransaction());
            QVERIFY(c->execute(QStringLiteral("SELECT 1"), &r, &err));
            QVERIFY(c->inTransaction());
            QVERIFY(c->execute(QString::fromLatin1(end), &r, &err));
            QVERIFY(!c->inTransaction());
        }
    }

    static void mysqlEngines()
    {
        QTest::addColumn<Engine>("engine");
        QTest::newRow("mariadb") << Engine::MariaDB;
        QTest::newRow("mysql8") << Engine::MySQL;
    }

private Q_SLOTS:
    /// Host errato: l'apertura deve fallire con un messaggio entro il timeout
    /// (non deve restare appesa). Non servono i DB di prova.
    void wrongHostFailsWithinTimeout_data()
    {
        QTest::addColumn<Engine>("engine");
        QTest::addColumn<QString>("host");
        QTest::addColumn<int>("port");
        for (auto [name, e] : {std::pair{"mariadb", Engine::MariaDB}, {"mysql8", Engine::MySQL}, {"postgres", Engine::PostgreSQL}}) {
            // 192.0.2.1 (TEST-NET-1, RFC 5737) non è instradabile: i pacchetti si perdono.
            QTest::addRow("%s-unreachable", name) << e << QStringLiteral("192.0.2.1") << 3306;
            QTest::addRow("%s-unknown-name", name) << e << QStringLiteral("host-inesistente.invalid") << 3306;
            QTest::addRow("%s-closed-port", name) << e << QStringLiteral("127.0.0.1") << 1;
            // Porta che accetta la connessione ma non risponde (SQLNAV_SILENT_PORT, solo se impostata).
            if (qEnvironmentVariableIsSet("SQLNAV_SILENT_PORT")) {
                QTest::addRow("%s-silent", name) << e << QStringLiteral("127.0.0.1") << qEnvironmentVariableIntValue("SQLNAV_SILENT_PORT");
            }
        }
    }
    void wrongHostFailsWithinTimeout()
    {
        QFETCH(Engine, engine);
        QFETCH(QString, host);
        QFETCH(int, port);
        ConnectionProfile prof = TestEnv::profile(engine);
        prof.host = host;
        prof.port = port;
        prof.connectTimeoutSeconds = 3;
        auto c = createConnection(engine);
        DbError err;
        QElapsedTimer timer;
        timer.start();
        QVERIFY(!c->open(Session::makeParams(prof, {TestEnv::password(), {}}), &err));
        const qint64 ms = timer.elapsed();
        qInfo("%s: %lld ms: %s", qPrintable(host), ms, qPrintable(err.message));
        QVERIFY(!err.message.isEmpty());
        QVERIFY2(ms < 5000, qPrintable(QStringLiteral("%1 ms").arg(ms))); // timeout 3 s, senza ritentativi
    }

    // --- SQLite: sempre eseguiti ------------------------------------------
    void sqliteCreateAndQuery()
    {
        QTemporaryDir dir;
        ConnectParams p;
        p.engine = Engine::SQLite;
        p.sqliteFile = dir.filePath(QStringLiteral("t.sqlite"));

        auto c = createConnection(Engine::SQLite);
        DbError err;
        QVERIFY2(!c->open(p, &err), "senza sqliteCreate un file inesistente non va creato");

        p.sqliteCreate = true;
        QVERIFY2(c->open(p, &err), qPrintable(err.message));
        QVERIFY(c->serverVersion().startsWith(QLatin1String("3.")));
        QVERIFY(c->tlsInfo().isEmpty());

        QueryResult r;
        QVERIFY2(c->execute(QStringLiteral("CREATE TABLE t (id INTEGER PRIMARY KEY, nome TEXT, peso REAL, dati BLOB);"
                                           "INSERT INTO t (nome, peso, dati) VALUES ('à€', 1.5, x'00ff'), (NULL, NULL, NULL);"),
                            &r, &err),
                 qPrintable(err.message));
        QCOMPARE(r.affectedRows, 2);

        QVERIFY(c->execute(QStringLiteral("SELECT id, nome, peso, dati FROM t ORDER BY id"), &r, &err));
        QCOMPARE(r.columns, (QStringList{QStringLiteral("id"), QStringLiteral("nome"), QStringLiteral("peso"), QStringLiteral("dati")}));
        QCOMPARE(r.rows.size(), 2);
        QCOMPARE(r.rows[0][0].toLongLong(), 1);
        QCOMPARE(r.rows[0][1].toString(), QStringLiteral("à€"));
        QCOMPARE(r.rows[0][2].toDouble(), 1.5);
        QCOMPARE(r.rows[0][3].toByteArray(), QByteArray("\x00\xff", 2));
        QVERIFY(!r.rows[1][1].isValid()); // NULL

        QCOMPARE(c->databases(&err), QStringList{QStringLiteral("main")});

        QVERIFY(!c->execute(QStringLiteral("SELECT * FROM inesistente"), &r, &err));
        QVERIFY(err.message.contains(QLatin1String("inesistente")));
    }

    void sqliteInTransaction()
    {
        QTemporaryDir dir;
        ConnectParams p;
        p.engine = Engine::SQLite;
        p.sqliteFile = dir.filePath(QStringLiteral("t.sqlite"));
        p.sqliteCreate = true;
        auto c = createConnection(Engine::SQLite);
        DbError err;
        QVERIFY(!c->inTransaction());
        QVERIFY2(c->open(p, &err), qPrintable(err.message));
        checkTransaction(c.get());
    }

    void sqliteRejectsNonDatabaseFile()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("not.sqlite"));
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(QByteArray(4096, 'x'));
        f.close();
        ConnectParams p;
        p.engine = Engine::SQLite;
        p.sqliteFile = path;
        auto c = createConnection(Engine::SQLite);
        DbError err;
        QVERIFY(!c->open(p, &err));
        QVERIFY(!err.message.isEmpty());
        QVERIFY(!c->isOpen());
    }

    void sqliteSampleDatabase()
    {
        const QString path = QStringLiteral(SQLNAV_SOURCE_DIR "/dev/data/sqlnav_test.sqlite");
        if (!QFile::exists(path)) {
            QSKIP("dev/data/sqlnav_test.sqlite assente: eseguire dev/testdb.sh sqlite");
        }
        ConnectParams p;
        p.engine = Engine::SQLite;
        p.sqliteFile = path;
        auto c = createConnection(Engine::SQLite);
        DbError err;
        QVERIFY2(c->open(p, &err), qPrintable(err.message));
        QueryResult r;
        QVERIFY(c->execute(QStringLiteral("SELECT count(*) FROM righe_ordine"), &r, &err));
        QCOMPARE(r.rows[0][0].toLongLong(), 5000);
    }

    // --- Server in container: solo con SQLNAV_TEST_DB=1 ----------------
    void connectAndQuery_data()
    {
        networkEngines();
    }
    void connectAndQuery()
    {
        SKIP_WITHOUT_TEST_DB();
        QFETCH(Engine, engine);
        auto c = createConnection(engine);
        DbError err;
        QVERIFY2(c->open(params(engine), &err), qPrintable(err.message));
        QVERIFY(c->isOpen());
        QVERIFY(!c->serverVersion().isEmpty());

        const QString table = engine == Engine::PostgreSQL ? QStringLiteral("vendite.righe_ordine") : QStringLiteral("righe_ordine");
        QueryResult r;
        QVERIFY2(c->execute(QStringLiteral("SELECT count(*) FROM ") + table, &r, &err), qPrintable(err.message));
        QCOMPARE(r.rows.value(0).value(0).toString(), QStringLiteral("5000"));

        // UTF-8, NULL e binari
        const QString clienti = engine == Engine::PostgreSQL ? QStringLiteral("anagrafiche.clienti") : QStringLiteral("clienti");
        QVERIFY(c->execute(QStringLiteral("SELECT note, telefono FROM ") + clienti + QStringLiteral(" WHERE id = 55"), &r, &err));
        QCOMPARE(r.rows[0][0].toString(), QStringLiteral("Cliente con note: àèìòù €"));
        QVERIFY(!r.rows[0][1].isValid());

        const QString prodotti = engine == Engine::PostgreSQL ? QStringLiteral("anagrafiche.prodotti") : QStringLiteral("prodotti");
        QVERIFY(c->execute(QStringLiteral("SELECT immagine FROM ") + prodotti + QStringLiteral(" WHERE id = 10"), &r, &err));
        QCOMPARE(r.rows[0][0].toByteArray(), QByteArray::fromHex("89504e470d0a1a0a"));

        const QStringList dbs = c->databases(&err);
        QVERIFY2(dbs.contains(QStringLiteral("sqlnav_test")), qPrintable(dbs.join(QLatin1Char(','))));

        // Comando senza risultato
        QVERIFY(c->execute(QStringLiteral("CREATE TEMPORARY TABLE tmp_x (a int)"), &r, &err));
        QVERIFY(r.columns.isEmpty());
        // Errore di sintassi
        QVERIFY(!c->execute(QStringLiteral("SELEC 1"), &r, &err));
        QVERIFY(!err.message.isEmpty());
        QVERIFY(!err.sqlState.isEmpty());
        // La connessione resta utilizzabile dopo un errore
        QVERIFY(c->execute(QStringLiteral("SELECT 1"), &r, &err));
    }

    void wrongPassword_data()
    {
        networkEngines();
    }
    void wrongPassword()
    {
        SKIP_WITHOUT_TEST_DB();
        QFETCH(Engine, engine);
        auto c = createConnection(engine);
        DbError err;
        QVERIFY(!c->open(params(engine, QStringLiteral("sbagliata")), &err));
        QVERIFY(!err.message.isEmpty());
        QVERIFY(!c->isOpen());
    }

    void tlsModes_data()
    {
        QTest::addColumn<Engine>("engine");
        QTest::addColumn<SslMode>("mode");
        QTest::addColumn<bool>("expectTls");
        for (auto [name, e] : {std::pair{"mariadb", Engine::MariaDB}, {"mysql8", Engine::MySQL}, {"postgres", Engine::PostgreSQL}}) {
            QTest::addRow("%s-disabled", name) << e << SslMode::Disabled << false;
            QTest::addRow("%s-preferred", name) << e << SslMode::Preferred << (e != Engine::PostgreSQL);
        }
        // MySQL 8 ha un certificato autofirmato: "Required" deve funzionare senza verifica.
        QTest::newRow("mysql8-required") << Engine::MySQL << SslMode::Required << true;
        // Il PostgreSQL del container non ha TLS: "Required" deve fallire.
        QTest::newRow("postgres-required") << Engine::PostgreSQL << SslMode::Required << false;
    }
    void tlsModes()
    {
        SKIP_WITHOUT_TEST_DB();
        QFETCH(Engine, engine);
        QFETCH(SslMode, mode);
        QFETCH(bool, expectTls);
        ConnectParams p = params(engine);
        p.ssl.mode = mode;
        auto c = createConnection(engine);
        DbError err;
        const bool opened = c->open(p, &err);
        if (engine == Engine::PostgreSQL && mode == SslMode::Required) {
            QVERIFY(!opened);
            return;
        }
        QVERIFY2(opened, qPrintable(err.message));
        QCOMPARE(!c->tlsInfo().isEmpty(), expectTls);
    }

    void tlsVerificationRejectsUnknownServer()
    {
        SKIP_WITHOUT_TEST_DB();
        // Il certificato autofirmato di MySQL 8 non viene da una CA pubblica.
        ConnectParams p = params(Engine::MySQL);
        p.ssl.mode = SslMode::VerifyFull;
        auto c = createConnection(Engine::MySQL);
        DbError err;
        QVERIFY(!c->open(p, &err));
        QVERIFY2(err.message.contains(QLatin1String("certificate"), Qt::CaseInsensitive), qPrintable(err.message));
    }

    void cancelLongQuery_data()
    {
        networkEngines();
    }
    void cancelLongQuery()
    {
        SKIP_WITHOUT_TEST_DB();
        QFETCH(Engine, engine);
        auto c = createConnection(engine);
        DbError err;
        QVERIFY2(c->open(params(engine), &err), qPrintable(err.message));

        const QString sleep = engine == Engine::PostgreSQL ? QStringLiteral("SELECT pg_sleep(20)") : QStringLiteral("SELECT SLEEP(20)");
        std::thread canceller([&c] {
            std::this_thread::sleep_for(std::chrono::milliseconds(700));
            c->cancel();
        });
        QElapsedTimer timer;
        timer.start();
        QueryResult r;
        DbError execErr;
        const bool ok = c->execute(sleep, &r, &execErr);
        canceller.join();
        QVERIFY2(timer.elapsed() < 10000, "l'annullamento non ha interrotto la query");
        if (engine == Engine::PostgreSQL) {
            QVERIFY(!ok);
            QCOMPARE(execErr.sqlState, QStringLiteral("57014")); // query_canceled
        } else if (ok) {
            // MySQL: SLEEP interrotto da KILL QUERY restituisce 1 senza errore.
            QCOMPARE(r.rows.value(0).value(0).toString(), QStringLiteral("1"));
        } else {
            // MariaDB: errore 1317 "Query execution was interrupted".
            QCOMPARE(execErr.code, 1317);
        }
        QVERIFY(c->execute(QStringLiteral("SELECT 1"), &r, &err));
    }

    void inTransaction_data()
    {
        networkEngines();
    }
    void inTransaction()
    {
        SKIP_WITHOUT_TEST_DB();
        QFETCH(Engine, engine);
        auto c = createConnection(engine);
        DbError err;
        QVERIFY2(c->open(params(engine), &err), qPrintable(err.message));
        checkTransaction(c.get());
    }

    /// Una procedura che fallisce dopo il primo risultato è un errore.
    void callErrorAfterResult_data()
    {
        mysqlEngines();
    }
    void callErrorAfterResult()
    {
        SKIP_WITHOUT_TEST_DB();
        QFETCH(Engine, engine);
        // Come root, in un database proprio: sqlnav_test serve agli altri test.
        ConnectParams p = params(engine, TestEnv::env("SQLNAV_TEST_ROOT_PASSWORD", QStringLiteral("sqlnav_root_pw")));
        p.user = QStringLiteral("root");
        p.database.clear();
        auto c = createConnection(engine);
        DbError err;
        QueryResult r;
        QVERIFY2(c->open(p, &err), qPrintable(err.message));
        for (const char *sql : {"DROP DATABASE IF EXISTS sqlnav_call",
                                "CREATE DATABASE sqlnav_call",
                                "USE sqlnav_call",
                                "CREATE TABLE t (id INT PRIMARY KEY)",
                                "INSERT INTO t VALUES (1)",
                                "CREATE PROCEDURE fails() BEGIN SELECT 'primo'; INSERT INTO t VALUES (1); END",
                                "CREATE PROCEDURE works() BEGIN SELECT 'primo'; SELECT 'secondo'; END"}) {
            QVERIFY2(c->execute(QString::fromLatin1(sql), &r, &err), qPrintable(err.message));
        }
        QStringList rows;
        const auto onBlock = [&rows](const QList<ColumnMeta> &, QList<QVariantList> &&block) {
            for (const QVariantList &row : block) {
                rows.append(row.value(0).toString());
            }
            return true;
        };
        DbError callError;
        QVERIFY(!c->query(QStringLiteral("CALL fails()"), 10, onBlock, &callError));
        QCOMPARE(callError.code, 1062); // ER_DUP_ENTRY
        QCOMPARE(rows, QStringList{QStringLiteral("primo")});

        rows.clear();
        callError = {};
        QVERIFY2(c->query(QStringLiteral("CALL works()"), 10, onBlock, &callError), qPrintable(callError.message));
        QVERIFY(callError.isEmpty());
        QCOMPARE(rows, QStringList{QStringLiteral("primo")});
        // Lettura interrotta dal chiamante: non è un errore.
        QVERIFY(c->query(QStringLiteral("CALL fails()"), 1, [](const QList<ColumnMeta> &, QList<QVariantList> &&) {
            return false;
        }, &callError));
        // La connessione resta utilizzabile.
        QVERIFY(c->execute(QStringLiteral("DROP DATABASE sqlnav_call"), &r, &err));
    }

    /// Il ping periodico evita la chiusura per inattività (wait_timeout).
    void keepAlive_data()
    {
        mysqlEngines();
    }
    void keepAlive()
    {
        SKIP_WITHOUT_TEST_DB();
        QFETCH(Engine, engine);
        Session session(TestEnv::profile(engine));
        const auto opened = session.open({TestEnv::password(), {}});
        QVERIFY2(opened.ok, qPrintable(opened.error));
        const QString key = QStringLiteral("scheda");
        const QString db = QStringLiteral("sqlnav_test");
        const QString timeout = QStringLiteral("SET SESSION wait_timeout = 3");
        QueryResult r;
        DbError err;
        QVERIFY(session.connection()->execute(timeout, &r, &err));
        {
            auto handle = session.dedicated(key, db, &err);
            QVERIFY2(handle.connection, qPrintable(err.message));
            QVERIFY(handle.connection->execute(timeout, &r, &err));
        }
        for (int i = 0; i < 6; ++i) {
            QTest::qSleep(1000);
            session.keepAlive();
        }
        QVERIFY2(session.connection()->execute(QStringLiteral("SELECT 1"), &r, &err), qPrintable(err.message));
        {
            auto handle = session.dedicated(key, db, &err);
            QVERIFY2(handle.connection->execute(QStringLiteral("SELECT 1"), &r, &err), qPrintable(err.message));
        }
        // Senza ping il server chiude davvero: il test misura la cosa giusta.
        QTest::qSleep(5000);
        QVERIFY(!session.connection()->ping());
    }
};

QTEST_GUILESS_MAIN(DriverTest)
#include "drivertest.moc"
