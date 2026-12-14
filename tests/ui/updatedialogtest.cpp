// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

// Finestra degli aggiornamenti: quando compare e quali comandi offre.

#include "core/update/updater.h"
#include "testhttpserver.h"
#include "ui/update/updatedialog.h"

#include <QDialog>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

using namespace SQLNav;
using State = Core::Updater::State;

class UpdateDialogTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir m_dir;

    std::unique_ptr<Core::Updater> make(const TestHttpServer &server, TestInstaller::Log *log)
    {
        return std::make_unique<Core::Updater>(QStringLiteral("0.2.2"),
                                               server.url(QStringLiteral("/latest")),
                                               m_dir.filePath(QStringLiteral("updates")),
                                               std::make_unique<TestInstaller>(log));
    }
    static QPushButton *button(const Ui::UpdateDialog &dialog, const char *name)
    {
        return dialog.findChild<QPushButton *>(QString::fromLatin1(name));
    }

private Q_SLOTS:
    void silentWithoutUpdates()
    {
        TestHttpServer server;
        TestInstaller::Log log;
        const auto updater = make(server, &log);
        Ui::UpdateDialog dialog(updater.get(), nullptr);
        updater->check();
        QTRY_COMPARE(updater->state(), State::CheckFailed); // es. senza rete
        QVERIFY(!dialog.isVisible());
        server.publish(QStringLiteral("0.2.2"), "dati");
        updater->check();
        QTRY_COMPARE(updater->state(), State::UpToDate);
        QVERIFY(!dialog.isVisible());
        // Su richiesta la risposta si mostra sempre.
        dialog.checkNow();
        QVERIFY(dialog.isVisible());
        QTRY_COMPARE(updater->state(), State::UpToDate);
        QVERIFY(dialog.isVisible());
        QVERIFY(dialog.findChild<QLabel *>(QStringLiteral("text"))->text().contains(QLatin1String("0.2.2")));
    }

    void updateFlow()
    {
        TestHttpServer server;
        server.publish(QStringLiteral("0.3.0"), QByteArray(1'000'000, 'x'));
        server.stall = true;
        TestInstaller::Log log;
        const auto updater = make(server, &log);
        Ui::UpdateDialog dialog(updater.get(), nullptr);
        updater->check();
        QTRY_VERIFY(dialog.isVisible());
        QVERIFY(!dialog.isModal());
        // Il testo si legge per intero.
        const auto *text = dialog.findChild<QLabel *>(QStringLiteral("text"));
        QTRY_VERIFY(text->height() >= text->heightForWidth(text->width()));
        QVERIFY(button(dialog, "update")->isVisible());
        QVERIFY(!button(dialog, "page")->isVisible());
        QVERIFY(!button(dialog, "restart")->isVisible());

        button(dialog, "update")->click();
        auto *progress = dialog.findChild<QProgressBar *>();
        QVERIFY(progress->isVisible());
        QTRY_VERIFY(progress->value() > 0);
        button(dialog, "stop")->click();
        QCOMPARE(updater->state(), State::Available);
        QVERIFY(!progress->isVisible());

        // Chiusa durante lo scaricamento: prosegue e ricompare alla fine.
        server.stall = false;
        button(dialog, "update")->click();
        button(dialog, "close")->click();
        QVERIFY(!dialog.isVisible());
        QTRY_COMPARE(updater->state(), State::Ready);
        QVERIFY(dialog.isVisible());
        QSignalSpy restart(&dialog, &Ui::UpdateDialog::restartRequested);
        button(dialog, "restart")->click();
        QCOMPARE(restart.size(), 1);
        button(dialog, "close")->click(); // "Più tardi"
        QVERIFY(!dialog.isVisible());
    }

    void unsupportedCopyOffersThePage()
    {
        TestHttpServer server;
        server.publish(QStringLiteral("0.3.0"), "dati");
        TestInstaller::Log log;
        log.supported = false;
        const auto updater = make(server, &log);
        Ui::UpdateDialog dialog(updater.get(), nullptr);
        updater->check();
        QTRY_VERIFY(dialog.isVisible());
        QVERIFY(!button(dialog, "update")->isVisible());
        QVERIFY(button(dialog, "page")->isVisible());
    }

    void waitsForModalDialogs()
    {
        TestHttpServer server;
        server.publish(QStringLiteral("0.3.0"), "dati");
        TestInstaller::Log log;
        const auto updater = make(server, &log);
        Ui::UpdateDialog dialog(updater.get(), nullptr);
        QDialog modal;
        modal.setModal(true);
        modal.show();
        updater->check();
        QTRY_COMPARE(updater->state(), State::Available);
        QTest::qWait(700);
        QVERIFY(!dialog.isVisible());
        modal.close();
        QTRY_VERIFY(dialog.isVisible());
    }
};

QTEST_MAIN(UpdateDialogTest)
#include "updatedialogtest.moc"
