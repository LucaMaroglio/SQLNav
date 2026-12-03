// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "core/connection/session.h"
#include "core/connection/sshtunnel.h"
#include "testenv.h"

#include <QElapsedTimer>
#include <QFile>
#include <QTemporaryDir>
#include <QTest>

using namespace SQLNav::Core;

Q_DECLARE_METATYPE(SQLNav::Core::Engine)

class SshTunnelTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir m_dir;
    QString knownHosts() const
    {
        return m_dir.filePath(QStringLiteral("known_hosts"));
    }

    /// Prima connessione: la chiave è sconosciuta, poi viene accettata e salvata.
    void trustHost()
    {
        if (QFile::exists(knownHosts())) {
            return;
        }
        SshTunnel t;
        auto r = t.start(TestEnv::ssh(), TestEnv::sshPassword(), QStringLiteral("sqlnav-mariadb"), 3306, false, knownHosts());
        QVERIFY(!r.ok);
        QCOMPARE(r.hostKey, HostKeyStatus::Unknown);
        QVERIFY(r.fingerprint.startsWith(QLatin1String("SHA256:")));
        r = t.start(TestEnv::ssh(), TestEnv::sshPassword(), QStringLiteral("sqlnav-mariadb"), 3306, true, knownHosts());
        QVERIFY2(r.ok, qPrintable(r.error));
        QVERIFY(QFile::exists(knownHosts()));
    }

private Q_SLOTS:
    /// Server SSH errato: start() deve fallire con un messaggio entro il timeout.
    void wrongSshHostFails_data()
    {
        QTest::addColumn<QString>("host");
        QTest::addColumn<int>("port");
        QTest::newRow("unreachable") << QStringLiteral("192.0.2.1") << 22;
        QTest::newRow("unknown-name") << QStringLiteral("host-inesistente.invalid") << 22;
        QTest::newRow("closed-port") << QStringLiteral("127.0.0.1") << 1;
        if (qEnvironmentVariableIsSet("SQLNAV_SILENT_PORT")) {
            QTest::newRow("silent") << QStringLiteral("127.0.0.1") << qEnvironmentVariableIntValue("SQLNAV_SILENT_PORT");
        }
    }
    void wrongSshHostFails()
    {
        QFETCH(QString, host);
        QFETCH(int, port);
        SshSettings ssh = TestEnv::ssh();
        ssh.host = host;
        ssh.port = port;
        SshTunnel t;
        QElapsedTimer timer;
        timer.start();
        const auto r = t.start(ssh, TestEnv::sshPassword(), QStringLiteral("db"), 3306, false, knownHosts());
        const qint64 ms = timer.elapsed();
        qInfo("%s: %lld ms: %s", qPrintable(host), ms, qPrintable(r.error));
        QVERIFY(!r.ok);
        QVERIFY(!r.error.isEmpty());
        QVERIFY2(ms < 20000, qPrintable(QStringLiteral("%1 ms").arg(ms)));
    }

    void hostKeyVerification()
    {
        SKIP_WITHOUT_TEST_DB();
        trustHost();
        // Ora la chiave è nota.
        SshTunnel t;
        const auto r = t.start(TestEnv::ssh(), TestEnv::sshPassword(), QStringLiteral("sqlnav-mariadb"), 3306, false, knownHosts());
        QVERIFY2(r.ok, qPrintable(r.error));
        QVERIFY(r.localPort > 0);
        QVERIFY(t.isRunning());
        t.stop();
        QVERIFY(!t.isRunning());
    }

    void changedHostKeyIsRefused()
    {
        SKIP_WITHOUT_TEST_DB();
        QTemporaryDir dir;
        const QString fake = dir.filePath(QStringLiteral("known_hosts"));
        QFile f(fake);
        QVERIFY(f.open(QIODevice::WriteOnly));
        // Chiave ed25519 qualunque registrata per lo stesso host: deve risultare "cambiata".
        f.write("[127.0.0.1]:12222 ssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAIOMqqnkVzrm0SdG6UOoqKLsabgH5C9okWi0dh2l9GKJl\n");
        f.close();
        SshTunnel t;
        const auto r = t.start(TestEnv::ssh(), TestEnv::sshPassword(), QStringLiteral("sqlnav-mariadb"), 3306, true, fake);
        QVERIFY(!r.ok);
        QCOMPARE(r.hostKey, HostKeyStatus::Changed);
    }

    void wrongPassword()
    {
        SKIP_WITHOUT_TEST_DB();
        trustHost();
        SshTunnel t;
        const auto r = t.start(TestEnv::ssh(), QStringLiteral("sbagliata"), QStringLiteral("sqlnav-mariadb"), 3306, false, knownHosts());
        QVERIFY(!r.ok);
        QCOMPARE(r.hostKey, HostKeyStatus::Ok);
        QVERIFY(!r.error.isEmpty());
    }

    void publicKeyAuth_data()
    {
        QTest::addColumn<bool>("withPassphrase");
        QTest::newRow("senza-passphrase") << false;
        QTest::newRow("con-passphrase") << true;
    }
    void publicKeyAuth()
    {
        SKIP_WITHOUT_TEST_DB();
        trustHost();
        QFETCH(bool, withPassphrase);
        SshSettings s = TestEnv::ssh();
        s.auth = SshAuth::PublicKey;
        s.keyFile = TestEnv::sshKey(withPassphrase);
        SshTunnel t;
        const auto r = t.start(s, withPassphrase ? TestEnv::sshKeyPassphrase() : QString(), QStringLiteral("sqlnav-postgres"), 5432, false, knownHosts());
        QVERIFY2(r.ok, qPrintable(r.error));
        if (withPassphrase) {
            SshTunnel t2;
            const auto bad = t2.start(s, QStringLiteral("sbagliata"), QStringLiteral("sqlnav-postgres"), 5432, false, knownHosts());
            QVERIFY(!bad.ok);
        }
    }

    /// Connessione al DB attraverso il tunnel, con più connessioni contemporanee.
    void queryThroughTunnel_data()
    {
        QTest::addColumn<Engine>("engine");
        QTest::newRow("mariadb") << Engine::MariaDB;
        QTest::newRow("mysql8") << Engine::MySQL;
        QTest::newRow("postgres") << Engine::PostgreSQL;
    }
    void queryThroughTunnel()
    {
        SKIP_WITHOUT_TEST_DB();
        trustHost();
        QFETCH(Engine, engine);
        const auto [remoteHost, remotePort] = TestEnv::remoteFromSsh(engine);
        SshTunnel t;
        const auto r = t.start(TestEnv::ssh(), TestEnv::sshPassword(), remoteHost, remotePort, false, knownHosts());
        QVERIFY2(r.ok, qPrintable(r.error));

        ConnectionProfile p = TestEnv::profile(engine);
        const ConnectParams params = Session::makeParams(p, {TestEnv::password(), {}}, r.localPort);
        auto c1 = createConnection(engine);
        auto c2 = createConnection(engine);
        DbError err;
        QVERIFY2(c1->open(params, &err), qPrintable(err.message));
        QVERIFY2(c2->open(params, &err), qPrintable(err.message));

        // Risultato di qualche centinaio di KB: verifica l'inoltro di più pacchetti.
        const QString table = engine == Engine::PostgreSQL ? QStringLiteral("vendite.v_ordini_clienti") : QStringLiteral("v_ordini_clienti");
        QueryResult res;
        QVERIFY2(c1->execute(QStringLiteral("SELECT * FROM ") + table, &res, &err), qPrintable(err.message));
        QCOMPARE(res.rows.size(), 2000);
        QVERIFY(c2->execute(QStringLiteral("SELECT 42"), &res, &err));
        QCOMPARE(res.rows[0][0].toString(), QStringLiteral("42"));

        // Annullamento attraverso il tunnel (MySQL apre una seconda connessione).
        c1->cancel();
        c1->close();
        c2->close();
        t.stop();
    }

    /// Tunnel corretto ma host del DB errato (risolto dal server SSH): la
    /// sessione deve fallire entro un tempo ragionevole.
    void wrongDbHostBehindTunnel_data()
    {
        QTest::addColumn<Engine>("engine");
        QTest::addColumn<QString>("host");
        for (auto [name, e] : {std::pair{"mariadb", Engine::MariaDB}, {"postgres", Engine::PostgreSQL}}) {
            QTest::addRow("%s-unreachable", name) << e << QStringLiteral("192.0.2.1");
            QTest::addRow("%s-unknown-name", name) << e << QStringLiteral("host-inesistente.invalid");
        }
    }
    void wrongDbHostBehindTunnel()
    {
        SKIP_WITHOUT_TEST_DB();
        trustHost();
        QFETCH(Engine, engine);
        QFETCH(QString, host);
        ConnectionProfile p = TestEnv::profile(engine);
        p.host = host;
        p.port = 3306;
        p.connectTimeoutSeconds = 3;
        p.ssh = TestEnv::ssh();
        Session s(p);
        s.setKnownHostsFile(knownHosts());
        QElapsedTimer timer;
        timer.start();
        const auto r = s.open({TestEnv::password(), TestEnv::sshPassword()});
        const qint64 ms = timer.elapsed();
        qInfo("%s: %lld ms: %s", qPrintable(host), ms, qPrintable(r.error));
        QVERIFY(!r.ok);
        QVERIFY(!r.error.isEmpty());
        QVERIFY2(ms < 20000, qPrintable(QStringLiteral("%1 ms").arg(ms)));
    }

    /// PostgreSQL via SSH: le connessioni agli altri database usano lo stesso tunnel.
    void postgresSecondDatabaseThroughTunnel()
    {
        SKIP_WITHOUT_TEST_DB();
        trustHost();
        const auto [remoteHost, remotePort] = TestEnv::remoteFromSsh(Engine::PostgreSQL);
        ConnectionProfile p = TestEnv::profile(Engine::PostgreSQL);
        p.host = remoteHost;
        p.port = remotePort;
        p.ssh = TestEnv::ssh();
        Session s(p);
        s.setKnownHostsFile(knownHosts());
        const auto opened = s.open({TestEnv::password(), TestEnv::sshPassword()});
        QVERIFY2(opened.ok, qPrintable(opened.error));
        auto lock = s.lock();
        DbError err;
        Connection *other = s.connectionFor(QStringLiteral("postgres"), &err);
        QVERIFY2(other, qPrintable(err.message));
        QVERIFY(other != s.connection());
        QueryResult r;
        QVERIFY2(other->execute(QStringLiteral("SELECT current_database(), inet_server_port()"), &r, &err), qPrintable(err.message));
        QCOMPARE(r.rows.value(0).value(0).toString(), QStringLiteral("postgres"));
        QCOMPARE(r.rows.value(0).value(1).toString(), QStringLiteral("5432")); // porta vista dal server: via tunnel
    }
};

QTEST_GUILESS_MAIN(SshTunnelTest)
#include "sshtunneltest.moc"
