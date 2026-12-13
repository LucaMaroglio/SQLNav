// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

// Chiusura della finestra principale mentre è aperto un messaggio di errore.

#include "core/connection/secretstore.h"
#include "ui/connection/connectionmanager.h"
#include "ui/mainwindow/mainwindow.h"

#include <KActionCollection>

#include <QAction>
#include <QApplication>
#include <QPointer>
#include <QStandardPaths>
#include <QTest>
#include <QTimer>

using namespace SQLNav;

class MainWindowCloseTest : public QObject
{
    Q_OBJECT

private:
    /// Emette openFailed(), che apre il messaggio, ed esegue action mentre è aperto.
    static void withError(Ui::ConnectionManager *manager, const std::function<void()> &action)
    {
        bool ran = false;
        QTimer::singleShot(300, qApp, [&] {
            QVERIFY(QApplication::activeModalWidget());
            ran = true;
            action();
            // Il messaggio si chiude comunque, altrimenti il test non finirebbe.
            QTimer::singleShot(300, qApp, [] {
                while (QWidget *modal = QApplication::activeModalWidget()) {
                    if (!modal->close()) {
                        break;
                    }
                }
            });
        });
        Q_EMIT manager->openFailed(QUuid::createUuid(), QStringLiteral("server spento"));
        QVERIFY(ran);
    }

private Q_SLOTS:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QApplication::setQuitOnLastWindowClosed(false);
    }

    void closeWithMessage_data()
    {
        QTest::addColumn<QString>("how");
        QTest::newRow("close()") << QStringLiteral("close");
        QTest::newRow("comando Esci") << QStringLiteral("action");
    }

    /// Con un messaggio aperto la finestra resta aperta; chiuso il messaggio, si chiude.
    void closeWithMessage()
    {
        QFETCH(QString, how);
        auto *manager = new Ui::ConnectionManager(qApp, new Core::MemorySecretStore);
        QPointer<Ui::MainWindow> window = new Ui::MainWindow(manager);
        window->setAttribute(Qt::WA_DeleteOnClose);
        window->show();
        QVERIFY(QTest::qWaitForWindowExposed(window));

        withError(manager, [&] {
            if (how == QLatin1String("close")) {
                window->close();
            } else {
                window->actionCollection()->action(QStringLiteral("file_quit"))->trigger();
            }
        });
        QTest::qWait(50);
        QVERIFY(window);
        QVERIFY(window->isVisible());

        QVERIFY(window->close());
        QTRY_VERIFY(!window);
    }

    /// Uscita chiesta dalla sessione: Qt chiude prima il messaggio, poi la finestra.
    void quitWithMessage()
    {
        auto *manager = new Ui::ConnectionManager(qApp, new Core::MemorySecretStore);
        QPointer<Ui::MainWindow> window = new Ui::MainWindow(manager);
        window->setAttribute(Qt::WA_DeleteOnClose);
        window->show();
        QVERIFY(QTest::qWaitForWindowExposed(window));
        withError(manager, [] {
            QEvent quit(QEvent::Quit);
            QApplication::sendEvent(qApp, &quit);
        });
        QTest::qWait(50);
        if (window) {
            QVERIFY(window->close());
        }
        QTRY_VERIFY(!window);
    }
};

QTEST_MAIN(MainWindowCloseTest)
#include "mainwindowclosetest.moc"
