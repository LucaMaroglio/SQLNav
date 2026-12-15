// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "core/connection/connectionprofile.h"
#include "core/connection/connectionstore.h"
#include "core/connection/session.h"

#include <QFile>
#include <QJsonDocument>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

using namespace SQLNav::Core;

namespace
{
ConnectionProfile fullProfile()
{
    ConnectionProfile p;
    p.name = QStringLiteral("Produzione àèì");
    p.group = QStringLiteral("Clienti");
    p.engine = Engine::PostgreSQL;
    p.environment = Environment::Production;
    p.host = QStringLiteral("db.example.test");
    p.port = 6543;
    p.user = QStringLiteral("admin");
    p.savePassword = false;
    p.initialDatabase = QStringLiteral("erp");
    p.autoConnect = true;
    p.connectTimeoutSeconds = 7;
    p.keepAliveSeconds = 60;
    p.compression = true;
    p.customDatabaseList = true;
    p.databases = {QStringLiteral("erp"), QStringLiteral("log")};
    p.ssl.mode = SslMode::VerifyFull;
    p.ssl.caFile = QStringLiteral("/etc/ssl/ca.pem");
    p.ssh.enabled = true;
    p.ssh.host = QStringLiteral("bastion.example.test");
    p.ssh.port = 2200;
    p.ssh.user = QStringLiteral("ops");
    p.ssh.auth = SshAuth::PublicKey;
    p.ssh.keyFile = QStringLiteral("/home/u/.ssh/id_ed25519");
    p.ssh.compression = true;
    return p;
}
} // namespace

class ConnectionProfileTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void engineIds()
    {
        for (Engine e : {Engine::MySQL, Engine::MariaDB, Engine::PostgreSQL, Engine::SQLite}) {
            QCOMPARE(engineFromId(engineId(e)), std::optional<Engine>(e));
        }
        QVERIFY(!engineFromId(QStringLiteral("oracle")).has_value());
        QCOMPARE(defaultPort(Engine::MariaDB), 3306);
        QCOMPARE(defaultPort(Engine::PostgreSQL), 5432);
    }

    void jsonRoundTrip()
    {
        const ConnectionProfile p = fullProfile();
        ConnectionProfile back;
        QVERIFY(ConnectionProfile::fromJson(p.toJson(), &back));
        QCOMPARE(back, p);
    }

    void jsonHasNoPasswords()
    {
        const QByteArray json = QJsonDocument(fullProfile().toJson()).toJson();
        QVERIFY(!json.contains("password\":\""));
        QVERIFY(!json.toLower().contains("secret"));
    }

    void jsonDefaultsForMissingFields()
    {
        const QJsonObject minimal{
            {QStringLiteral("id"), QUuid::createUuid().toString()},
            {QStringLiteral("name"), QStringLiteral("x")},
            {QStringLiteral("engine"), QStringLiteral("mariadb")},
        };
        ConnectionProfile p;
        QVERIFY(ConnectionProfile::fromJson(minimal, &p));
        QCOMPARE(p.effectivePort(), 3306);
        QCOMPARE(p.ssl.mode, SslMode::Preferred);
        QCOMPARE(p.ssh.port, 22);
        QVERIFY(!p.ssh.enabled);
    }

    void jsonRejectsInvalid()
    {
        ConnectionProfile p;
        QVERIFY(!ConnectionProfile::fromJson(QJsonObject{{QStringLiteral("name"), QStringLiteral("x")}}, &p));
        QVERIFY(!ConnectionProfile::fromJson(QJsonObject{{QStringLiteral("id"), QUuid::createUuid().toString()},
                                                         {QStringLiteral("name"), QStringLiteral("x")},
                                                         {QStringLiteral("engine"), QStringLiteral("oracle")}},
                                             &p));
    }

    void storeSaveLoadUpsertRemove()
    {
        QTemporaryDir dir;
        ConnectionStore store;
        store.setPath(dir.filePath(QStringLiteral("sub/connections.json")));
        QVERIFY(store.load()); // file assente = elenco vuoto
        QVERIFY(store.profiles().isEmpty());

        QSignalSpy spy(&store, &ConnectionStore::changed);
        ConnectionProfile a = fullProfile();
        ConnectionProfile b;
        b.name = QStringLiteral("locale");
        b.engine = Engine::SQLite;
        b.sqliteFile = QStringLiteral("/tmp/x.sqlite");
        QVERIFY(store.upsert(a));
        QVERIFY(store.upsert(b));
        QCOMPARE(spy.count(), 2);

        a.name = QStringLiteral("rinominata");
        QVERIFY(store.upsert(a));
        QCOMPARE(store.profiles().size(), 2);

        QFile f(store.path());
        QVERIFY(f.exists());
        QCOMPARE(f.permissions() & (QFileDevice::ReadGroup | QFileDevice::ReadOther), QFileDevice::Permissions());

        ConnectionStore reloaded;
        reloaded.setPath(store.path());
        QVERIFY(reloaded.load());
        QCOMPARE(reloaded.profiles().size(), 2);
        QCOMPARE(reloaded.find(a.id)->name, QStringLiteral("rinominata"));
        QCOMPARE(*reloaded.find(b.id), b);

        QVERIFY(reloaded.remove(a.id));
        QCOMPARE(reloaded.profiles().size(), 1);
        QVERIFY(!reloaded.find(a.id));
    }

    void appendAssignsNewIdsOnConflict()
    {
        QTemporaryDir dir;
        ConnectionStore store;
        store.setPath(dir.filePath(QStringLiteral("connections.json")));
        const ConnectionProfile a = fullProfile();
        QVERIFY(store.upsert(a));

        QList<ConnectionEntry> entries{{a, {}}, {a, {}}};
        QVERIFY(store.append(&entries));
        QCOMPARE(store.profiles().size(), 3);
        QSet<QUuid> ids;
        for (const auto &p : store.profiles()) {
            ids.insert(p.id);
            QCOMPARE(p.name, a.name);
        }
        QCOMPARE(ids.size(), 3);
        // Gli id assegnati tornano a chi deve salvare le password.
        QCOMPARE(entries.at(0).profile.id, store.profiles().at(1).id);
    }

    void appendUndoneWhenSaveFails()
    {
        QTemporaryDir dir;
        QFile blocker(dir.filePath(QStringLiteral("file")));
        QVERIFY(blocker.open(QIODevice::WriteOnly));
        ConnectionStore store;
        store.setPath(blocker.fileName() + QStringLiteral("/connections.json"));
        QList<ConnectionEntry> entries{{fullProfile(), {}}};
        QString error;
        QVERIFY(!store.append(&entries, &error));
        QVERIFY(!error.isEmpty());
        QVERIFY(store.profiles().isEmpty());
    }

    void paramsUseTunnelEndpoint()
    {
        ConnectionProfile p = fullProfile();
        p.socketPath = QStringLiteral("/run/mysqld.sock");
        const ConnectParams direct = Session::makeParams(p, {QStringLiteral("pw"), {}});
        QCOMPARE(direct.host, QStringLiteral("db.example.test"));
        QCOMPARE(direct.port, 6543);
        QCOMPARE(direct.password, QStringLiteral("pw"));

        const ConnectParams tunneled = Session::makeParams(p, {}, 40001);
        QCOMPARE(tunneled.host, QStringLiteral("127.0.0.1"));
        QCOMPARE(tunneled.port, 40001);
        QVERIFY(tunneled.socketPath.isEmpty());
    }
};

QTEST_GUILESS_MAIN(ConnectionProfileTest)
#include "connectionprofiletest.moc"
