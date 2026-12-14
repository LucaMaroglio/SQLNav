// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

// Aggiornamenti: lettura del rilascio, confronto delle versioni, scaricamento
// con verifica e installazione, con un server locale al posto di GitHub.

#include "core/update/updater.h"
#include "testhttpserver.h"

#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

using namespace SQLNav::Core;
using State = Updater::State;

class UpdaterTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir m_dir;

    std::unique_ptr<Updater> make(const TestHttpServer &server, TestInstaller::Log *log, const QString &current = QStringLiteral("0.2.2"))
    {
        return std::make_unique<Updater>(current, server.url(QStringLiteral("/latest")), downloads(), std::make_unique<TestInstaller>(log));
    }
    QString downloads() const
    {
        return m_dir.filePath(QStringLiteral("updates"));
    }
    QStringList downloadedFiles() const
    {
        return QDir(downloads()).entryList(QDir::Files);
    }

private Q_SLOTS:
    void versions()
    {
        QCOMPARE(parseVersion(QStringLiteral("v0.2.2")), QVersionNumber(0, 2, 2));
        QCOMPARE(parseVersion(QStringLiteral("0.10.0")), QVersionNumber(0, 10, 0));
        QVERIFY(parseVersion(QStringLiteral("v0.3.0-beta1")).isNull());
        QVERIFY(parseVersion(QString()).isNull());
    }

    void invalidRelease()
    {
        QVERIFY(!parseRelease("non è JSON"));
        QVERIFY(!parseRelease("[]"));
        QVERIFY(!parseRelease("{\"tag_name\":\"ultima\",\"html_url\":\"https://github.com/x\"}"));
    }

    void packageNeedsDigest()
    {
        const auto release = parseRelease("{\"tag_name\":\"v1.0\",\"html_url\":\"https://github.com/x\",\"assets\":["
            "{\"name\":\"a\",\"size\":3,\"browser_download_url\":\"https://github.com/a\",\"digest\":null},"
            "{\"name\":\"b\",\"size\":3,\"browser_download_url\":\"https://github.com/b\",\"digest\":\"sha256:8a8f14c66d402b14cfa57c80bc405a001e4b045916536ce809e0062a79d95937\"}]}");
        QVERIFY(release);
        QVERIFY(!release->package(QStringLiteral("a")));
        QVERIFY(release->package(QStringLiteral("b")));
        QVERIFY(!release->package(QStringLiteral("c")));
    }

    void compare_data()
    {
        QTest::addColumn<QString>("current");
        QTest::addColumn<State>("expected");
        QTest::newRow("più vecchia") << QStringLiteral("0.9.9") << State::Available;
        QTest::newRow("uguale") << QStringLiteral("0.10.0") << State::UpToDate;
        QTest::newRow("uguale senza zero") << QStringLiteral("0.10") << State::UpToDate;
        QTest::newRow("più recente") << QStringLiteral("0.11.0") << State::UpToDate;
    }

    void compare()
    {
        QFETCH(QString, current);
        QFETCH(State, expected);
        TestHttpServer server;
        server.publish(QStringLiteral("0.10.0"), "dati");
        TestInstaller::Log log;
        const auto updater = make(server, &log, current);
        updater->check();
        QCOMPARE(updater->state(), State::Checking);
        QTRY_COMPARE(updater->state(), expected);
        QCOMPARE(updater->newVersion(), expected == State::Available ? QStringLiteral("0.10.0") : QString());
    }

    void checkFails()
    {
        TestHttpServer server; // 404
        TestInstaller::Log log;
        const auto updater = make(server, &log);
        updater->check();
        QTRY_COMPARE(updater->state(), State::CheckFailed);
        QVERIFY(!updater->errorMessage().isEmpty());
        server.publish(QStringLiteral("0.3.0"), "dati");
        updater->check();
        QTRY_COMPARE(updater->state(), State::Available);
    }

    void updateAndRestart()
    {
        TestHttpServer server;
        const QByteArray package(3'000'000, 'x');
        server.publish(QStringLiteral("0.3.0"), package);
        TestInstaller::Log log;
        const auto updater = make(server, &log);
        QString error;
        QVERIFY(updater->finish(&error)); // niente di pronto: nessun effetto
        QCOMPARE(log.finished, 0);
        updater->check();
        QTRY_COMPARE(updater->state(), State::Available);
        QVERIFY(updater->canUpdate());
        QSignalSpy progress(updater.get(), &Updater::downloadProgress);
        updater->update();
        QCOMPARE(updater->state(), State::Downloading);
        QTRY_COMPARE(updater->state(), State::Ready);
        QCOMPARE(log.package, package);
        QCOMPARE(progress.last().at(0).toLongLong(), package.size());
        updater->check(); // non annulla l'aggiornamento pronto
        QCOMPARE(updater->state(), State::Ready);
        updater->setRestart(true);
        QVERIFY(updater->finish(&error));
        QCOMPARE(log.finished, 1);
        QVERIFY(log.restart);
    }

    void corruptedPackage()
    {
        TestHttpServer server;
        server.publish(QStringLiteral("0.3.0"), "originale");
        server.files.insert(QStringLiteral("/package-0.3.0"), "alterato!");
        TestInstaller::Log log;
        const auto updater = make(server, &log);
        updater->check();
        QTRY_COMPARE(updater->state(), State::Available);
        updater->update();
        QTRY_COMPARE(updater->state(), State::UpdateFailed);
        QVERIFY(log.package.isEmpty()); // mai arrivato all'installatore
        QVERIFY(downloadedFiles().isEmpty());
        // Si può riprovare.
        server.files.insert(QStringLiteral("/package-0.3.0"), "originale");
        updater->update();
        QTRY_COMPARE(updater->state(), State::Ready);
    }

    void cancel()
    {
        TestHttpServer server;
        server.publish(QStringLiteral("0.3.0"), QByteArray(1'000'000, 'x'));
        server.stall = true;
        TestInstaller::Log log;
        auto updater = make(server, &log);
        updater->check();
        QTRY_COMPARE(updater->state(), State::Available);
        updater->update();
        QTRY_VERIFY(!downloadedFiles().isEmpty());
        updater->cancelDownload();
        QCOMPARE(updater->state(), State::Available);
        QVERIFY(downloadedFiles().isEmpty());
        // Uscita durante lo scaricamento.
        updater->update();
        QCOMPARE(updater->state(), State::Downloading);
        updater.reset();
        QVERIFY(downloadedFiles().isEmpty());
    }

    void installerFails()
    {
        TestHttpServer server;
        server.publish(QStringLiteral("0.3.0"), "dati");
        TestInstaller::Log log;
        log.fail = true;
        const auto updater = make(server, &log);
        updater->check();
        QTRY_COMPARE(updater->state(), State::Available);
        updater->update();
        QTRY_COMPARE(updater->state(), State::UpdateFailed);
        QCOMPARE(updater->errorMessage(), QStringLiteral("installazione fallita"));
        QVERIFY(downloadedFiles().isEmpty());
    }

    void unsupportedCopy()
    {
        TestHttpServer server;
        server.publish(QStringLiteral("0.3.0"), "dati");
        TestInstaller::Log log;
        log.supported = false;
        const auto updater = make(server, &log);
        updater->check();
        QTRY_COMPARE(updater->state(), State::Available);
        QVERIFY(!updater->canUpdate());
        updater->update();
        QCOMPARE(updater->state(), State::Available);
    }

    /// La build di sviluppo e quella dei test non si aggiornano da sé.
    void developmentBuild()
    {
        const auto installer = SQLNav::Platform::createUpdateInstaller();
        QVERIFY(!installer->canInstall());
        QVERIFY(installer->packageName(QStringLiteral("1.2.3")).startsWith(QLatin1String("SQLNav-1.2.3")));
    }

    void commands()
    {
#ifdef Q_OS_WIN
        QSKIP("comandi Unix");
#endif
        const QString sh = QStringLiteral("/bin/sh");
        std::atomic_bool stop = false;
        QString error;
        QVERIFY(runUpdateCommand(sh, {QStringLiteral("-c"), QStringLiteral("exit 0")}, stop, &error));
        QVERIFY(!runUpdateCommand(sh, {QStringLiteral("-c"), QStringLiteral("echo motivo >&2; exit 3")}, stop, &error));
        QCOMPARE(error, QStringLiteral("motivo"));
        QVERIFY(!runUpdateCommand(QStringLiteral("/non/esiste"), {}, stop, &error));
        stop = true;
        QVERIFY(!runUpdateCommand(sh, {QStringLiteral("-c"), QStringLiteral("exec sleep 30")}, stop, &error));
    }
};

QTEST_GUILESS_MAIN(UpdaterTest)
#include "updatertest.moc"
