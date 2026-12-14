// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only
//
// Comandi sui database: voci dei menu (File e contestuale del navigatore) e,
// sui DB di prova (SQLNAV_TEST_DB=1), creazione, modifica ed eliminazione del
// database sqlnav_dlgtest. MySQL/MariaDB come root del container di prova.

#include "core/connection/connectionstore.h"
#include "core/connection/secretstore.h"
#include "ui/admin/databasedialog.h"
#include "ui/connection/connectionmanager.h"
#include "ui/mainwindow/mainwindow.h"
#include "ui/navigator/navigator.h"
#include "ui/query/queryview.h"
#include "../core/testenv.h"

#include <KActionCollection>
#include <KLocalizedString>
#include <KTextEditor/Document>

#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QPushButton>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>

using namespace SQLNav;
using namespace SQLNav::Core;

Q_DECLARE_METATYPE(SQLNav::Core::Engine)

class DatabaseDialogTest : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;
    Ui::ConnectionManager *m_manager = nullptr;
    Ui::MainWindow *m_window = nullptr;
    Ui::Navigator *m_navigator = nullptr;

    QAction *action(const char *name) const
    {
        return m_window->actionCollection()->action(QString::fromLatin1(name));
    }

    /// Nomi delle azioni di un menu ("-" = separatore); i sottomenu senza nome sono "menu".
    static QStringList names(const QMenu *menu)
    {
        QStringList out;
        for (const QAction *a : menu->actions()) {
            out.append(a->isSeparator() ? QStringLiteral("-") : (a->objectName().isEmpty() ? QStringLiteral("menu") : a->objectName()));
        }
        return out;
    }

    /// Menu contestuale del navigatore per il nodo selezionato.
    QStringList contextMenu()
    {
        QStringList result;
        QTimer::singleShot(0, this, [&] {
            QTRY_VERIFY(QApplication::activePopupWidget());
            auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
            result = names(menu);
            menu->close();
        });
        Q_EMIT m_navigator->contextMenuRequested(QPoint(10, 10));
        return result;
    }

    QUuid add(const ConnectionProfile &p, const Secrets &s)
    {
        QString error;
        if (!m_manager->saveProfile(p, s, &error)) {
            qWarning("%s", qPrintable(error));
            return {};
        }
        m_manager->open(p.id, nullptr);
        return QTest::qWaitFor([&] { return m_manager->isOpen(p.id); }, 10000) ? p.id : QUuid();
    }

    /// Comando della finestra principale che apre una finestra modale.
    template<typename Dialog>
    void trigger(const char *name, const std::function<void(Dialog *)> &use)
    {
        QVERIFY(action(name)->isEnabled());
        bool used = false;
        // Non subito: KMessageBox si mostra prima di mettersi in attesa.
        QTimer::singleShot(200, this, [&] {
            if (!QTest::qWaitFor([] { return qobject_cast<Dialog *>(QApplication::activeModalWidget()) != nullptr; }, 5000)) {
                return;
            }
            used = true;
            use(qobject_cast<Dialog *>(QApplication::activeModalWidget()));
        });
        action(name)->trigger();
        QVERIFY(used);
    }

    static void press(QDialog *dialog, QDialogButtonBox::StandardButton which)
    {
        dialog->findChild<QDialogButtonBox *>()->button(which)->click();
    }

private Q_SLOTS:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setApplicationName(QStringLiteral("sqlnav")); // per trovare sqlnavui.rc
        QApplication::setQuitOnLastWindowClosed(false);
        KLocalizedString::setLanguages({QStringLiteral("en_US")});
        m_manager = new Ui::ConnectionManager(qApp, new MemorySecretStore);
        for (const ConnectionProfile &p : m_manager->store()->profiles()) {
            QString error;
            m_manager->removeProfile(p.id, &error);
        }
        m_window = new Ui::MainWindow(m_manager);
        m_window->show();
        QVERIFY(QTest::qWaitForWindowExposed(m_window));
        m_navigator = m_window->findChild<Ui::Navigator *>();
        QVERIFY(m_navigator);
    }

    void cleanupTestCase()
    {
        const auto profiles = m_manager->store()->profiles();
        for (const ConnectionProfile &p : profiles) {
            QString error;
            m_manager->removeProfile(p.id, &error);
        }
        delete m_window;
    }

    /// Le voci stanno fra "Nuova connessione" e "Nuova query", con i nomi inglesi nel codice.
    void fileMenu()
    {
        QMenu *file = nullptr;
        for (QAction *a : m_window->menuBar()->actions()) {
            if (a->menu() && a->menu()->objectName() == QLatin1String("file")) {
                file = a->menu();
            }
        }
        QVERIFY(file);
        const QStringList expected{QStringLiteral("new_connection"), QStringLiteral("-"), QStringLiteral("new_database"), QStringLiteral("edit_database"),
                                   QStringLiteral("delete_database"), QStringLiteral("-"), QStringLiteral("new_query")};
        QCOMPARE(names(file).mid(0, expected.size()), expected);
        QCOMPARE(action("new_database")->text().remove(QLatin1Char('&')), QStringLiteral("New Database…"));
        QCOMPARE(action("edit_database")->text().remove(QLatin1Char('&')), QStringLiteral("Edit Database…"));
        QCOMPARE(action("delete_database")->text().remove(QLatin1Char('&')), QStringLiteral("Delete Database…"));
        QVERIFY(!action("new_database")->isEnabled());
    }

    void sqlite()
    {
        ConnectionProfile p;
        p.name = QStringLiteral("file");
        p.engine = Engine::SQLite;
        p.sqliteFile = m_dir.filePath(QStringLiteral("prova.sqlite"));
        QFile f(p.sqliteFile);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.close();
        const QUuid id = add(p, {});
        QVERIFY(!id.isNull());
        m_navigator->selectConnection(id);
        // Un database SQLite è un file: i comandi sui database non valgono.
        QVERIFY(!action("new_database")->isEnabled());
        QCOMPARE(contextMenu().mid(0, 5),
                 (QStringList{QStringLiteral("open_connection"), QStringLiteral("close_connection"), QStringLiteral("-"), QStringLiteral("new_connection"),
                              QStringLiteral("edit_connection")}));
        QVERIFY(!contextMenu().contains(QStringLiteral("new_database")));
        m_navigator->selectDatabase(id, QStringLiteral("main"));
        QCOMPARE(m_navigator->currentKind(), Ui::Navigator::Kind::Database);
        QVERIFY(!action("edit_database")->isEnabled());
        QVERIFY(!action("delete_database")->isEnabled());
        QVERIFY(!contextMenu().contains(QStringLiteral("delete_database")));
    }

    void lifeCycle_data()
    {
        QTest::addColumn<Engine>("engine");
        QTest::newRow("mariadb") << Engine::MariaDB;
        QTest::newRow("mysql") << Engine::MySQL;
        QTest::newRow("postgresql") << Engine::PostgreSQL;
    }

    void lifeCycle()
    {
        SKIP_WITHOUT_TEST_DB();
        QFETCH(Engine, engine);
        const bool pg = engine == Engine::PostgreSQL;
        const QString name = QStringLiteral("sqlnav_dlgtest");
        ConnectionProfile p = TestEnv::profile(engine);
        Secrets s;
        s.password = TestEnv::password();
        if (!pg) {
            p.user = QStringLiteral("root");
            s.password = TestEnv::env("SQLNAV_TEST_ROOT_PASSWORD", QStringLiteral("sqlnav_root_pw"));
        }
        // Elenco personalizzato: il database nuovo vi si aggiunge.
        p.customDatabaseList = true;
        p.databases = {QStringLiteral("sqlnav_test")};
        const QUuid id = add(p, s);
        QVERIFY(!id.isNull());
        for (const QString &old : QStringList{name, name + QStringLiteral("2")}) { // resti di un test interrotto
            bool done = false;
            m_manager->dropDatabase(id, old, this, [&](const DbError &) { done = true; });
            QTRY_VERIFY_WITH_TIMEOUT(done, 10000);
        }

        m_navigator->selectConnection(id);
        QStringList menu = contextMenu();
        QCOMPARE(menu.mid(menu.indexOf(QStringLiteral("new_connection")), 7),
                 (QStringList{QStringLiteral("new_connection"), QStringLiteral("edit_connection"), QStringLiteral("duplicate_connection"),
                              QStringLiteral("delete_connection"), QStringLiteral("-"), QStringLiteral("new_database"), QStringLiteral("new_query")}));
        QCOMPARE(menu.count(QStringLiteral("new_connection")), 1);

        // Nuovo: un errore del server lascia aperta la finestra.
        trigger<Ui::DatabaseDialog>("new_database", [&](Ui::DatabaseDialog *d) {
            QTRY_VERIFY_WITH_TIMEOUT(d->isLoaded(), 10000);
            auto *ok = d->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok);
            auto *edit = d->findChild<QLineEdit *>(QStringLiteral("database_name"));
            QVERIFY(!ok->isEnabled());
            edit->setText(QStringLiteral("sqlnav_test"));
            press(d, QDialogButtonBox::Ok);
            QTRY_VERIFY_WITH_TIMEOUT(ok->isEnabled(), 10000);
            QVERIFY(d->isVisible());
            QVERIFY(d->findChild<QLabel *>(QStringLiteral("status"))->text().contains(QStringLiteral("exists")));

            edit->setText(name);
            auto *charset = d->findChild<QComboBox *>(QStringLiteral("database_charset"));
            auto *collation = d->findChild<QComboBox *>(QStringLiteral("database_collation"));
            charset->setCurrentText(pg ? QStringLiteral("UTF8") : QStringLiteral("utf8mb4"));
            collation->setCurrentText(pg ? QStringLiteral("C") : QStringLiteral("utf8mb4_general_ci"));
            if (pg) {
                d->findChild<QComboBox *>(QStringLiteral("database_ctype"))->setCurrentText(QStringLiteral("C"));
            } else {
                // Solo le collation del set di caratteri; quella incompatibile si toglie.
                QCOMPARE(collation->findText(QStringLiteral("latin1_bin")), -1);
                charset->setCurrentText(QStringLiteral("latin1"));
                QCOMPARE(collation->currentText(), QString());
                QVERIFY(collation->findText(QStringLiteral("latin1_bin")) > 0);
                charset->setCurrentText(QStringLiteral("utf8mb4"));
                collation->setCurrentText(QStringLiteral("utf8mb4_general_ci"));
            }
            press(d, QDialogButtonBox::Ok);
        });
        QVERIFY(m_manager->info(id).databases.contains(name));
        QVERIFY(m_manager->store()->find(id)->databases.contains(name));
        QCOMPARE(m_navigator->currentDatabase(), name);
        QCOMPARE(m_navigator->currentKind(), Ui::Navigator::Kind::Database);

        menu = contextMenu();
        QCOMPARE(menu.mid(menu.indexOf(QStringLiteral("edit_database")), 5),
                 (QStringList{QStringLiteral("edit_database"), QStringLiteral("new_database"), QStringLiteral("delete_database"), QStringLiteral("-"),
                              QStringLiteral("new_query")}));

        // Una scheda query con una transazione aperta non blocca i comandi.
        action("new_query")->trigger();
        auto *query = m_window->findChildren<Ui::QueryView *>().last();
        QCOMPARE(query->database(), name);
        query->setText(QStringLiteral("CREATE TABLE t (id int);\nBEGIN;\nINSERT INTO t VALUES (1);"));
        query->runAll();
        QTRY_VERIFY_WITH_TIMEOUT(!query->isRunning() && query->messagesText().contains(QStringLiteral("INSERT")), 10000);
        query->document()->setModified(false);
        m_navigator->selectDatabase(id, name);
        if (engine == Engine::MySQL) {
            // MySQL 8 attende la transazione: errore dopo pochi secondi, non un blocco.
            DatabaseProperties before;
            before.name = name;
            DatabaseProperties after = before;
            after.charset = QStringLiteral("latin1");
            QString message;
            m_manager->alterDatabase(id, before, after, this, [&](const DbError &e) { message = e.message; });
            QTRY_VERIFY_WITH_TIMEOUT(message.contains(QStringLiteral("timeout"), Qt::CaseInsensitive), 15000);
            query->setText(QStringLiteral("COMMIT;"));
            query->runAll();
            QTRY_VERIFY_WITH_TIMEOUT(!query->isRunning() && query->messagesText().contains(QStringLiteral("COMMIT")), 10000);
            query->document()->setModified(false);
        }

        QString current = name;
        trigger<Ui::DatabaseDialog>("edit_database", [&](Ui::DatabaseDialog *d) {
            QTRY_VERIFY_WITH_TIMEOUT(d->isLoaded(), 10000);
            auto *edit = d->findChild<QLineEdit *>(QStringLiteral("database_name"));
            QCOMPARE(d->properties().name, name);
            QCOMPARE(d->properties().collation, pg ? QStringLiteral("C") : QStringLiteral("utf8mb4_general_ci"));
            QCOMPARE(edit->isEnabled(), pg);
            QCOMPARE(d->findChild<QComboBox *>(QStringLiteral("database_charset"))->isEnabled(), !pg);
            if (pg) {
                current = name + QStringLiteral("2");
                edit->setText(current);
            } else {
                d->findChild<QComboBox *>(QStringLiteral("database_collation"))->setCurrentText(QStringLiteral("utf8mb4_bin"));
            }
            press(d, QDialogButtonBox::Ok);
        });
        QCOMPARE(m_navigator->currentDatabase(), current);
        QCOMPARE(query->database(), current);
        QCOMPARE(m_manager->store()->find(id)->databases, (QStringList{QStringLiteral("sqlnav_test"), current}));
        DatabaseProperties read;
        bool done = false;
        m_manager->run(
            id, QString(), this, [&](Connection *c, DbError *e) { DatabaseAdmin::load(c, current, &read, e); }, [&](const DbError &) { done = true; });
        QTRY_VERIFY(done);
        QCOMPARE(read.name, current);
        QCOMPARE(read.collation, pg ? QStringLiteral("C") : QStringLiteral("utf8mb4_bin"));

        // Elimina: Annulla non tocca niente, Elimina sì.
        trigger<QDialog>("delete_database", [](QDialog *d) { d->reject(); });
        QVERIFY(m_manager->info(id).databases.contains(current));
        trigger<QDialog>("delete_database", [](QDialog *d) {
            QPushButton *remove = nullptr;
            auto *box = d->findChild<QDialogButtonBox *>();
            const auto buttons = box->buttons();
            for (QAbstractButton *button : buttons) {
                // Dal ruolo: il testo è nella lingua del sistema.
                const auto role = box->buttonRole(button);
                if (role != QDialogButtonBox::NoRole && role != QDialogButtonBox::RejectRole) {
                    remove = qobject_cast<QPushButton *>(button);
                }
            }
            // Il pulsante predefinito è Annulla.
            const bool safe = remove && !remove->isDefault();
            if (safe) {
                remove->click();
            } else {
                d->reject();
            }
            QVERIFY(safe);
        });
        QTRY_VERIFY_WITH_TIMEOUT(!m_manager->info(id).databases.contains(current), 10000);
        QTRY_COMPARE(m_navigator->currentKind(), Ui::Navigator::Kind::Connection);
        QCOMPARE(m_navigator->currentConnection(), id);
        QCOMPARE(m_manager->store()->find(id)->databases, QStringList{QStringLiteral("sqlnav_test")});

        // Il database in uso dalla connessione PostgreSQL non si elimina.
        m_navigator->selectDatabase(id, QStringLiteral("sqlnav_test"));
        QCOMPARE(m_manager->isConnectedDatabase(id, QStringLiteral("sqlnav_test")), pg);
    }

    /// MySQL: eliminato il database iniziale, la connessione resta utilizzabile e si riapre.
    void initialDatabase()
    {
        SKIP_WITHOUT_TEST_DB();
        ConnectionProfile p = TestEnv::profile(Engine::MariaDB);
        p.user = QStringLiteral("root");
        Secrets s;
        s.password = TestEnv::env("SQLNAV_TEST_ROOT_PASSWORD", QStringLiteral("sqlnav_root_pw"));
        const QString name = QStringLiteral("sqlnav_dlginit");
        const QUuid first = add(p, s);
        QVERIFY(!first.isNull());
        bool done = false;
        DatabaseProperties database;
        database.name = name;
        m_manager->createDatabase(first, database, this, [&](const DbError &, const QString &) { done = true; });
        QTRY_VERIFY_WITH_TIMEOUT(done, 10000);

        p.id = QUuid::createUuid();
        p.initialDatabase = name;
        const QUuid id = add(p, s);
        QVERIFY(!id.isNull());
        done = false;
        QString message;
        m_manager->dropDatabase(id, name, this, [&](const DbError &e) {
            message = e.message;
            done = true;
        });
        QTRY_VERIFY_WITH_TIMEOUT(done, 10000);
        QCOMPARE(message, QString());
        QCOMPARE(m_manager->store()->find(id)->initialDatabase, QString());
        done = false;
        m_manager->runDedicated(
            id, QStringLiteral("k"), QString(), this, [](Connection *, DbError *) { }, [&](const DbError &e) {
                message = e.message;
                done = true;
            });
        QTRY_VERIFY_WITH_TIMEOUT(done, 10000);
        QCOMPARE(message, QString());
        m_manager->close(id);
        m_manager->open(id, nullptr);
        QTRY_VERIFY_WITH_TIMEOUT(m_manager->isOpen(id), 10000);
    }
};

QTEST_MAIN(DatabaseDialogTest)
#include "databasedialogtest.moc"
