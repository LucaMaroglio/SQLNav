// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

// Importazione ed esportazione delle connessioni dai comandi del menu File.
// SQLNAV_TEST_SHOTS=<cartella> salva le schermate delle finestre.

#include "core/connection/connectionfile.h"
#include "core/connection/secretstore.h"
#include "ui/connection/connectionexportdialog.h"
#include "ui/connection/connectionmanager.h"
#include "ui/localization.h"
#include "ui/mainwindow/mainwindow.h"

#include <KActionCollection>

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QFile>
#include <QFileDialog>
#include <QLineEdit>
#include <QListWidget>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>

using namespace SQLNav;
using namespace SQLNav::Core;

class ConnectionTransferTest : public QObject
{
    Q_OBJECT

private:
    using Steps = QList<std::function<void(QDialog *)>>;

    /// Esegue il comando; ogni passo agisce sulla finestra modale successiva.
    static void run(Ui::MainWindow *window, const QString &action, const Steps &steps)
    {
        qsizetype done = 0;
        QPointer<QWidget> last;
        QTimer timer;
        connect(&timer, &QTimer::timeout, window, [&] {
            auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!dialog || dialog == last || !dialog->isVisible()) {
                return;
            }
            last = dialog;
            if (done < steps.size()) {
                steps.at(done++)(dialog);
            } else {
                dialog->reject(); // finestra inattesa: il conteggio la segnala
                ++done;
            }
        });
        timer.start(150);
        window->actionCollection()->action(action)->trigger();
        QTRY_COMPARE(done, steps.size());
        QTRY_VERIFY(!QApplication::activeModalWidget());
    }

    static void shot(QWidget *widget, const QString &name)
    {
        if (const QString dir = qEnvironmentVariable("SQLNAV_TEST_SHOTS"); !dir.isEmpty()) {
            widget->grab().save(dir + QLatin1Char('/') + name + QStringLiteral(".png"));
        }
    }

    static std::function<void(QDialog *)> chooseFile(const QString &path)
    {
        return [path](QDialog *dialog) {
            QVERIFY(qobject_cast<QFileDialog *>(dialog));
            dialog->findChild<QLineEdit *>(QStringLiteral("fileNameEdit"))->setText(path);
            QMetaObject::invokeMethod(dialog, "accept");
        };
    }

private Q_SLOTS:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QApplication::setQuitOnLastWindowClosed(false);
        QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
        Ui::initLocalization();
    }

    void exportThenImportNavicat()
    {
        QFile::remove(ConnectionStore::defaultPath());
        QTemporaryDir dir;
        auto *manager = new Ui::ConnectionManager(nullptr, new MemorySecretStore);
        auto *window = new Ui::MainWindow(manager);
        window->resize(1000, 640);
        window->show();
        QVERIFY(QTest::qWaitForWindowExposed(window));

        ConnectionProfile p;
        p.name = QStringLiteral("Prova");
        p.host = QStringLiteral("192.0.2.1");
        p.user = QStringLiteral("root");
        QString error;
        QVERIFY(manager->saveProfile(p, {QStringLiteral("segreta"), {}}, &error));

        // Esportazione: senza estensione, la aggiunge la finestra.
        const QString file = dir.filePath(QStringLiteral("esportate.ncx"));
        run(window,
            QStringLiteral("export_connections"),
            {[](QDialog *dialog) {
                 QVERIFY(qobject_cast<Ui::ConnectionExportDialog *>(dialog));
                 dialog->findChild<QComboBox *>(QStringLiteral("format"))->setCurrentIndex(1);
                 dialog->findChild<QCheckBox *>(QStringLiteral("passwords"))->setChecked(true);
                 QCoreApplication::processEvents();
                 shot(dialog, QStringLiteral("export"));
                 dialog->accept();
             },
             chooseFile(dir.filePath(QStringLiteral("esportate")))});
        QTRY_VERIFY(QFile::exists(file));

        // Un'altra connessione, che SQLNav non gestisce: va segnalata.
        QFile f(file);
        QVERIFY(f.open(QIODevice::ReadWrite));
        QByteArray xml = f.readAll();
        xml.replace("</Connections>", "<Connection ConnectionName=\"Altra\" ConnType=\"SQLSERVER\"/></Connections>");
        f.resize(0);
        f.seek(0);
        f.write(xml);
        f.close();

        run(window,
            QStringLiteral("import_connections"),
            {chooseFile(file), [](QDialog *dialog) {
                 shot(dialog, QStringLiteral("import"));
                 auto *list = dialog->findChild<QListWidget *>();
                 QVERIFY(list);
                 QCOMPARE(list->count(), 1);
                 QVERIFY(list->item(0)->text().contains(QStringLiteral("Altra")));
                 dialog->accept();
             }});
        shot(window, QStringLiteral("window"));
        QCOMPARE(manager->store()->profiles().size(), 2);
        const ConnectionProfile imported = manager->store()->profiles().at(1);
        QCOMPARE(imported.name, p.name);
        QString password;
        manager->loadSecrets(imported, [&password](const Secrets &s) {
            password = s.password;
        });
        QTRY_COMPARE(password, QStringLiteral("segreta"));
        window->close();
        delete window;
    }

    /// File di altro tipo: errore e nessuna connessione aggiunta.
    void importRejectsOtherFiles()
    {
        QFile::remove(ConnectionStore::defaultPath());
        QTemporaryDir dir;
        QFile f(dir.filePath(QStringLiteral("altro.ncx")));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("<html/>");
        f.close();
        auto *manager = new Ui::ConnectionManager(nullptr, new MemorySecretStore);
        auto *window = new Ui::MainWindow(manager);
        window->show();
        QVERIFY(QTest::qWaitForWindowExposed(window));
        run(window, QStringLiteral("import_connections"), {chooseFile(f.fileName()), [](QDialog *dialog) {
                dialog->accept();
            }});
        QVERIFY(manager->store()->profiles().isEmpty());
        window->close();
        delete window;
    }
};

QTEST_MAIN(ConnectionTransferTest)
#include "connectiontransfertest.moc"
