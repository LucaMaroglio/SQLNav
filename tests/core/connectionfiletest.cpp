// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only
//
// File di import/export delle connessioni: JSON di SQLNav e NCX di Navicat.
// SQLNAV_TEST_NCX=<file> prova anche un file reale esportato da Navicat.

#include "core/connection/connectionfile.h"
#include "core/connection/navicatfile.h"

#include <QFile>
#include <QTemporaryDir>
#include <QTest>

using namespace SQLNav::Core;

namespace
{
/// "PassWordFinta#01" codificata da Navicat Premium.
const QString kEncoded = QStringLiteral("FD69C0AB723457E6B3F8C6E55458FDA706F03C98669FD2E2B95E74B4EC5E1214");
const QString kPassword = QStringLiteral("PassWordFinta#01");

QByteArray ncx(const QByteArray &connections)
{
    return "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<Connections Ver=\"1.4\">\n" + connections + "</Connections>\n";
}

ConnectionEntry fullEntry(Engine engine)
{
    ConnectionEntry e;
    ConnectionProfile &p = e.profile;
    p.name = QStringLiteral("Città \"A\" <1> & C");
    p.engine = engine;
    p.host = QStringLiteral("db.example.test");
    p.port = 6543;
    p.user = QStringLiteral("admin");
    p.initialDatabase = QStringLiteral("erp");
    p.autoConnect = true;
    p.keepAliveSeconds = 60;
    p.ssl.mode = SslMode::VerifyFull;
    p.ssl.caFile = QStringLiteral("/etc/ssl/ca.pem");
    p.ssl.certFile = QStringLiteral("/etc/ssl/client.pem");
    p.ssl.keyFile = QStringLiteral("/etc/ssl/client.key");
    p.ssh.enabled = true;
    p.ssh.host = QStringLiteral("bastion.example.test");
    p.ssh.port = 2200;
    p.ssh.user = QStringLiteral("ops");
    p.ssh.auth = SshAuth::PublicKey;
    p.ssh.keyFile = QStringLiteral("/home/u/.ssh/id_ed25519");
    p.ssh.compression = true;
    e.secrets.password = QStringLiteral("pàss €\"<&>");
    e.secrets.sshSecret = QStringLiteral("passphrase di più di sedici caratteri");
    return e;
}
} // namespace

class ConnectionFileTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void passwordEncoding()
    {
        QCOMPARE(Navicat::encodePassword(kPassword), kEncoded);
        QCOMPARE(Navicat::decodePassword(kEncoded), std::optional<QString>(kPassword));
        QCOMPARE(Navicat::decodePassword(kEncoded.toLower()), std::optional<QString>(kPassword));
        for (const QString &text : {QString(QLatin1String("")), QStringLiteral("àèì€😀"), QString(300, QLatin1Char('x'))}) {
            QCOMPARE(Navicat::decodePassword(Navicat::encodePassword(text)), std::optional<QString>(text));
        }
        // Navicat 11 (Blowfish), testo qualsiasi, blocco alterato.
        for (const QString &bad : {QStringLiteral("15057D7BA390"), QStringLiteral("password in chiaro"), QStringLiteral("00112233445566778899AABBCCDDEEFF"), kEncoded.chopped(1)}) {
            QVERIFY2(!Navicat::decodePassword(bad).has_value(), qPrintable(bad));
        }
    }

    void navicatImport()
    {
        const QByteArray password = kEncoded.toLatin1();
        const QByteArray data = ncx(
            "<Connection ConnectionName=\"uno\" ConnType=\"MYSQL\" Host=\"db1.example.test\" Port=\"3306\" UserName=\"root\" Password=\"" + password
            + "\" SavePassword=\"true\" Keepalive=\"false\" KeepaliveInterval=\"240\" SSL=\"false\" SSL_PGSSLMode=\"REQUIRE\" SSH=\"false\" SSH_Port=\"22\"/>\n"
              "<Connection ConnectionName=\"due\" ConnType=\"SQLITE\" Host=\"avanzo\" Port=\"\" DatabaseFileName=\"/tmp/a b.sqlite\" Password=\"" + password
            + "\" SavePassword=\"true\"/>\n"
              "<Connection ConnectionName=\"tre\" ConnType=\"SQLSERVER\" Host=\"db3.example.test\" Port=\"1433\"/>\n"
              "<Connection ConnectionName=\"quattro\" ConnType=\"POSTGRESQL\" Host=\"db4.example.test\" Port=\"5433\" Database=\"erp\" Password=\"\" SavePassword=\"true\"/>\n"
              "<Connection ConnectionName=\"cinque\" ConnType=\"MARIADB\" Host=\"db5.example.test\" Port=\"x\" Password=\"15057D7BA390\" SavePassword=\"true\" SSH=\"true\" "
              "SSH_Host=\"ssh.example.test\" SSH_Port=\"2222\" SSH_UserName=\"ops\" SSH_AuthenMethod=\"PASSWORD\" SSH_Password=\"" + password
            + "\" SSH_SavePassword=\"true\"/>\n");
        ConnectionFileContent content;
        QString error;
        QVERIFY2(parseConnections(data, &content, &error), qPrintable(error));
        QCOMPARE(content.format, ConnectionFileFormat::Navicat);
        QCOMPARE(content.entries.size(), 4);

        const ConnectionEntry &mysql = content.entries.at(0);
        QCOMPARE(mysql.profile.engine, Engine::MySQL);
        QCOMPARE(mysql.profile.host, QStringLiteral("db1.example.test"));
        QCOMPARE(mysql.profile.port, 0);
        QCOMPARE(mysql.profile.user, QStringLiteral("root"));
        QCOMPARE(mysql.profile.keepAliveSeconds, 0);
        QCOMPARE(mysql.profile.ssl.mode, SslMode::Preferred);
        QVERIFY(mysql.profile.savePassword);
        QCOMPARE(mysql.secrets.password, kPassword);

        const ConnectionEntry &sqlite = content.entries.at(1);
        QCOMPARE(sqlite.profile.engine, Engine::SQLite);
        QCOMPARE(sqlite.profile.sqliteFile, QStringLiteral("/tmp/a b.sqlite"));
        QVERIFY(sqlite.secrets.password.isEmpty());

        // Esportata senza password: la si chiede all'apertura.
        const ConnectionEntry &postgres = content.entries.at(2);
        QCOMPARE(postgres.profile.port, 5433);
        QCOMPARE(postgres.profile.initialDatabase, QStringLiteral("erp"));
        QVERIFY(!postgres.profile.savePassword);

        const ConnectionEntry &maria = content.entries.at(3);
        QCOMPARE(maria.profile.port, 0);
        QVERIFY(!maria.profile.savePassword);
        QVERIFY(maria.secrets.password.isEmpty());
        QCOMPARE(maria.profile.ssh.port, 2222);
        QCOMPARE(maria.secrets.sshSecret, kPassword);

        // SQL Server escluso e password non riconosciuta.
        QCOMPARE(content.notes.size(), 2);
        QVERIFY(content.notes.at(0).contains(QStringLiteral("tre")));
        QVERIFY(content.notes.at(1).contains(QStringLiteral("cinque")));
    }

    void roundTrip_data()
    {
        QTest::addColumn<ConnectionFileFormat>("format");
        QTest::addColumn<Engine>("engine");
        for (Engine e : {Engine::MySQL, Engine::MariaDB, Engine::PostgreSQL}) {
            QTest::addRow("json %s", qPrintable(engineId(e))) << ConnectionFileFormat::SQLNav << e;
            QTest::addRow("ncx %s", qPrintable(engineId(e))) << ConnectionFileFormat::Navicat << e;
        }
    }

    void roundTrip()
    {
        QFETCH(ConnectionFileFormat, format);
        QFETCH(Engine, engine);
        ConnectionEntry entry = fullEntry(engine);
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("export"));
        ConnectionFileContent content;
        QString error;

        QVERIFY2(writeConnectionFile(path, format, {entry}, true, &error), qPrintable(error));
        QCOMPARE(QFile::permissions(path) & (QFileDevice::ReadGroup | QFileDevice::ReadOther), QFileDevice::Permissions());
        QVERIFY2(readConnectionFile(path, &content, &error), qPrintable(error));
        QCOMPARE(content.format, format);
        QCOMPARE(content.entries.size(), 1);
        QVERIFY(content.notes.isEmpty());
        QCOMPARE(content.entries.first().secrets.password, entry.secrets.password);
        QCOMPARE(content.entries.first().secrets.sshSecret, entry.secrets.sshSecret);
        ConnectionProfile back = content.entries.first().profile;
        if (format == ConnectionFileFormat::Navicat) {
            back.id = entry.profile.id; // il formato non ha un identificativo
        }
        QCOMPARE(back, entry.profile);

        // Senza password: nessuna traccia nel file, nemmeno codificata.
        const QByteArray plain = serializeConnections(format, {entry}, false);
        QVERIFY(!plain.contains(Navicat::encodePassword(entry.secrets.password).toLatin1()));
        QVERIFY(!plain.contains(Navicat::encodePassword(entry.secrets.sshSecret).toLatin1()));
        QVERIFY(parseConnections(plain, &content, &error));
        QVERIFY(content.entries.first().secrets.password.isEmpty());
        QVERIFY(content.entries.first().secrets.sshSecret.isEmpty());
    }

    void navicatKeepsSshModes()
    {
        for (SshAuth auth : {SshAuth::Password, SshAuth::PublicKey, SshAuth::Agent}) {
            ConnectionEntry entry = fullEntry(Engine::MySQL);
            entry.profile.ssh.auth = auth;
            ConnectionFileContent content;
            QVERIFY(parseConnections(serializeConnections(ConnectionFileFormat::Navicat, {entry}, true), &content));
            QCOMPARE(content.entries.first().profile.ssh.auth, auth);
            QCOMPARE(content.entries.first().secrets.sshSecret, auth == SshAuth::Agent ? QString() : entry.secrets.sshSecret);
        }
    }

    void detectsFormatAndRejectsOthers()
    {
        ConnectionFileContent content;
        QString error;
        QVERIFY(parseConnections("\xEF\xBB\xBF" + ncx({}), &content, &error));
        QVERIFY(content.entries.isEmpty());
        for (const QByteArray &bad : {QByteArray(),
                                      QByteArray("testo"),
                                      QByteArray("[]"),
                                      QByteArray("{"),
                                      QByteArray(R"({"format":"altro","connections":[]})"),
                                      QByteArray(R"({"format":"sqlnav-connections","version":99})"),
                                      QByteArray("<html/>"),
                                      QByteArray("<Connections><Connection ConnectionName=\"x\""),
                                      QByteArray("<Connections>")}) {
            error.clear();
            QVERIFY2(!parseConnections(bad, &content, &error), bad.constData());
            QVERIFY2(!error.isEmpty(), bad.constData());
        }
    }

    /// Gli attributi scritti da SQLNav sono quelli del file di Navicat.
    void realFile()
    {
        const QString path = qEnvironmentVariable("SQLNAV_TEST_NCX");
        if (path.isEmpty()) {
            QSKIP("SQLNAV_TEST_NCX non impostata");
        }
        ConnectionFileContent content;
        QString error;
        QVERIFY2(readConnectionFile(path, &content, &error), qPrintable(error));
        for (const auto &e : std::as_const(content.entries)) {
            qInfo("%s [%s] %s:%d %s %s password:%s", qPrintable(e.profile.name), qPrintable(engineId(e.profile.engine)), qPrintable(e.profile.host),
                  e.profile.effectivePort(), qPrintable(e.profile.user), qPrintable(e.profile.sqliteFile), e.secrets.password.isEmpty() ? "no" : "sì");
        }
        for (const auto &n : std::as_const(content.notes)) {
            qInfo("nota: %s", qPrintable(n));
        }
        if (const QString out = qEnvironmentVariable("SQLNAV_TEST_NCX_OUT"); !out.isEmpty()) {
            QVERIFY(writeConnectionFile(out, ConnectionFileFormat::Navicat, content.entries, true));
        }
    }
};

QTEST_GUILESS_MAIN(ConnectionFileTest)
#include "connectionfiletest.moc"
