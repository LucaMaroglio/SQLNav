// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only
//
// Finestre "Dump SQL" ed "Esegui file SQL" su file SQLite temporanei:
// dump → esecuzione in un altro database → stessi dati; errori elencati con
// la riga; interruzione. Configurazione in modalità test.

#include "core/connection/connectionstore.h"
#include "core/connection/secretstore.h"
#include "core/driver/connection.h"
#include "ui/connection/connectionmanager.h"
#include "ui/transfer/dumpdialog.h"
#include "ui/transfer/executesqlfiledialog.h"
#include "ui/transfer/exportwizard.h"
#include "ui/navigator/navigator.h"
#include "ui/objects/objectlist.h"
#include "ui/catalog/catalogui.h"
#include "ui/transfer/tablecopydialog.h"
#include "ui/mainwindow/mainwindow.h"

#include <KLocalizedString>

#include <KActionCollection>

#include <QAbstractButton>
#include <QApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDropEvent>
#include <QFile>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QMenu>
#include <QMimeData>
#include <QTreeView>
#include <QPointer>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QTreeWidget>

using namespace SQLNav;
using namespace SQLNav::Core;

// Qt 6.12 ha il costruttore di QDragEnterEvent con QPointF (quello con QPoint
// è deprecato); il runtime Flatpak (Qt 6.11) ha solo quello con QPoint.
#if QT_VERSION >= QT_VERSION_CHECK(6, 12, 0)
static const QPointF kDragPos(10, 10);
#else
static const QPoint kDragPos(10, 10);
#endif
using Ui::ConnectionManager;

class TransferDialogTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir m_dir;
    ConnectionManager *m_manager = nullptr;
    QUuid m_source;
    QUuid m_target;

    QUuid addSqlite(const QString &name, const QString &file)
    {
        ConnectionProfile profile;
        profile.name = name;
        profile.engine = Engine::SQLite;
        profile.sqliteFile = file;
        QString error;
        if (!m_manager->saveProfile(profile, {}, &error)) {
            qWarning("%s", qPrintable(error));
        }
        return profile.id;
    }

    QVariant scalar(const QString &file, const QString &sql)
    {
        auto c = createConnection(Engine::SQLite);
        ConnectParams p;
        p.engine = Engine::SQLite;
        p.sqliteFile = file;
        DbError e;
        QueryResult r;
        if (!c->open(p, &e) || !c->execute(sql, &r, &e) || r.rows.isEmpty()) {
            qWarning("%s: %s", qPrintable(sql), qPrintable(e.message));
            return {};
        }
        return r.rows.first().value(0);
    }

private Q_SLOTS:
    void initTestCase()
    {
        QVERIFY(m_dir.isValid());
        QStandardPaths::setTestModeEnabled(true);
        KLocalizedString::setLanguages({QStringLiteral("en_US")});
        const QString source = m_dir.filePath(QStringLiteral("sorgente.sqlite"));
        QVERIFY(QFile::copy(QStringLiteral(SQLNAV_SOURCE_DIR "/dev/data/sqlnav_test.sqlite"), source));
        QFile::setPermissions(source, QFile::ReadOwner | QFile::WriteOwner);
        // Destinazione: file vuoto.
        const QString target = m_dir.filePath(QStringLiteral("destinazione.sqlite"));
        {
            auto c = createConnection(Engine::SQLite);
            ConnectParams p;
            p.engine = Engine::SQLite;
            p.sqliteFile = target;
            p.sqliteCreate = true;
            DbError e;
            QVERIFY(c->open(p, &e));
        }
        m_manager = new ConnectionManager(this, new MemorySecretStore);
        // Profili lasciati da esecuzioni precedenti (configurazione di test).
        const QList<ConnectionProfile> old = m_manager->store()->profiles();
        for (const ConnectionProfile &p : old) {
            QString error;
            m_manager->removeProfile(p.id, &error);
        }
        m_source = addSqlite(QStringLiteral("sorgente"), source);
        m_target = addSqlite(QStringLiteral("destinazione"), target);
        for (const QUuid &id : {m_source, m_target}) {
            m_manager->open(id, nullptr);
            QTRY_COMPARE_WITH_TIMEOUT(m_manager->info(id).state, ConnectionManager::State::Open, 5000);
        }
    }

    void dumpThenExecute()
    {
        const QString path = m_dir.filePath(QStringLiteral("dump.sql.gz"));
        SqlDumpOptions options;
        options.database = QStringLiteral("main");
        QPointer<Ui::DumpDialog> dump = new Ui::DumpDialog(m_manager, m_source, options, path);
        QSignalSpy dumped(dump.data(), &Ui::DumpDialog::finished);
        dump->show();
        dump->start();
        QVERIFY(dump->isRunning());
        QVERIFY(dumped.wait(30000));
        QVERIFY2(dump->succeeded(), qPrintable(dump->logText()));
        QCOMPARE(dump->status().errors, 0);
        QVERIFY(dump->status().rows > 1000);
        QVERIFY(dump->logText().contains(QStringLiteral("Finished successfully")));
        QVERIFY(QFile::exists(path));
        dump->close();
        QTRY_VERIFY(dump.isNull()); // WA_DeleteOnClose

        QPointer<Ui::ExecuteSqlFileDialog> exec = new Ui::ExecuteSqlFileDialog(m_manager, m_target, QStringLiteral("main"));
        QSignalSpy executed(exec.data(), &Ui::ExecuteSqlFileDialog::executed);
        exec->setFile(path);
        exec->setContinueOnError(false);
        exec->setSingleTransaction(false);
        exec->show();
        exec->start();
        QVERIFY(executed.wait(30000));
        QVERIFY2(exec->succeeded(), qPrintable(exec->logText()));
        QCOMPARE(exec->errorCount(), 0);
        QVERIFY(exec->status().statements > 20);
        exec->close();
        QTRY_VERIFY(exec.isNull());

        const QString sql = QStringLiteral("SELECT (SELECT count(*) FROM ordini) || '/' || (SELECT count(*) FROM righe_ordine) || '/' || (SELECT sum(prezzo) FROM prodotti)");
        QCOMPARE(scalar(m_dir.filePath(QStringLiteral("destinazione.sqlite")), sql), scalar(m_dir.filePath(QStringLiteral("sorgente.sqlite")), sql));
    }

    void errorsAreListed()
    {
        const QString path = m_dir.filePath(QStringLiteral("errori.sql"));
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("CREATE TABLE IF NOT EXISTS prova (x INTEGER);\n"
                "-- commento\n"
                "INSERT INTO manca VALUES (1);\n"
                "INSERT INTO prova VALUES (1);\n"
                "SELEC 1;\n");
        f.close();
        QPointer<Ui::ExecuteSqlFileDialog> exec = new Ui::ExecuteSqlFileDialog(m_manager, m_target, QStringLiteral("main"));
        QSignalSpy executed(exec.data(), &Ui::ExecuteSqlFileDialog::executed);
        exec->setFile(path);
        exec->setContinueOnError(true);
        exec->start();
        QVERIFY(executed.wait(10000));
        QVERIFY(exec->succeeded());
        QCOMPARE(exec->errorCount(), 2);
        auto *list = exec->findChild<QTreeWidget *>(QStringLiteral("errors"));
        QVERIFY(list);
        QCOMPARE(list->topLevelItem(0)->text(0), QStringLiteral("3"));
        QCOMPARE(list->topLevelItem(1)->text(0), QStringLiteral("5"));
        QCOMPARE(exec->status().statements, 4);

        // Senza "continua": si ferma al primo errore.
        exec->setContinueOnError(false);
        exec->start();
        QVERIFY(executed.wait(10000));
        QVERIFY(!exec->succeeded());
        QCOMPARE(exec->errorCount(), 1);
        exec->close();
        QTRY_VERIFY(exec.isNull());
    }

    /// Trascinamento nel navigatore: le tabelle selezionate si rilasciano sul
    /// database di un'altra connessione e il navigatore segnala la copia.
    void navigatorDrop()
    {
        Ui::Navigator navigator(m_manager);
        QAbstractItemModel *model = navigator.view()->model();
        auto find = [model](const QModelIndex &parent, const QString &text, auto &&self) -> QModelIndex {
            for (int i = 0; i < model->rowCount(parent); ++i) {
                const QModelIndex idx = model->index(i, 0, parent);
                if (idx.data().toString() == text) {
                    return idx;
                }
                const QModelIndex found = self(idx, text, self);
                if (found.isValid()) {
                    return found;
                }
            }
            return {};
        };
        auto findIn = [&](const QString &connection, const QString &text) {
            return find(find(QModelIndex(), connection, find), text, find);
        };
        QTRY_VERIFY(findIn(QStringLiteral("sorgente"), QStringLiteral("main")).isValid());
        navigator.view()->expand(findIn(QStringLiteral("sorgente"), QStringLiteral("main")));
        QTRY_VERIFY_WITH_TIMEOUT(findIn(QStringLiteral("sorgente"), QStringLiteral("ordini")).isValid(), 5000);
        const QModelIndex clienti = findIn(QStringLiteral("sorgente"), QStringLiteral("clienti"));
        const QModelIndex ordini = findIn(QStringLiteral("sorgente"), QStringLiteral("ordini"));
        const QModelIndex target = findIn(QStringLiteral("destinazione"), QStringLiteral("main"));
        QVERIFY(clienti.isValid() && ordini.isValid() && target.isValid());
        QVERIFY(model->flags(clienti) & Qt::ItemIsDragEnabled);
        QVERIFY(model->flags(target) & Qt::ItemIsDropEnabled);
        QVERIFY(!(model->flags(target) & Qt::ItemIsDragEnabled));
        // Categoria "Tables" della sorgente: si trascina? No; si rilascia? Sì.
        QVERIFY(!(model->flags(clienti.parent()) & Qt::ItemIsDragEnabled));
        QVERIFY(model->flags(clienti.parent()) & Qt::ItemIsDropEnabled);

        std::unique_ptr<QMimeData> data(model->mimeData({clienti, ordini}));
        QVERIFY(data);
        QVERIFY(model->canDropMimeData(data.get(), Qt::CopyAction, -1, -1, target));
        // Sulla connessione no: serve un database.
        QVERIFY(!model->canDropMimeData(data.get(), Qt::CopyAction, -1, -1, find(QModelIndex(), QStringLiteral("destinazione"), find)));
        QSignalSpy dropped(&navigator, &Ui::Navigator::tablesDropped);
        model->dropMimeData(data.get(), Qt::CopyAction, -1, -1, target);
        QVERIFY(dropped.wait(2000));
        const auto args = dropped.first();
        QCOMPARE(args.at(0).toUuid(), m_source);
        const auto tables = args.at(1).value<QList<ObjectRef>>();
        QCOMPARE(tables.size(), 2);
        QCOMPARE(tables.at(0).name, QStringLiteral("clienti"));
        QCOMPARE(tables.at(1).name, QStringLiteral("ordini"));
        QCOMPARE(tables.at(0).database, QStringLiteral("main"));
        QCOMPARE(args.at(2).toUuid(), m_target);
        QCOMPARE(args.at(3).toString(), QStringLiteral("main"));
    }

    /// Finestra di copia: due tabelle con i dati, poi di nuovo (saltate).
    void copyTables()
    {
        TableCopyOptions options;
        options.tables = {ObjectRef{QStringLiteral("main"), {}, ObjectKind::Table, QStringLiteral("clienti"), {}, {}},
                          ObjectRef{QStringLiteral("main"), {}, ObjectKind::Table, QStringLiteral("ordini"), {}, {}}};
        options.targetDatabase = QStringLiteral("main");
        options.data = true;
        QPointer<Ui::TableCopyDialog> dialog = new Ui::TableCopyDialog(m_manager, m_source, m_target, options);
        QSignalSpy finished(dialog.data(), &Ui::TableCopyDialog::finished);
        dialog->show();
        dialog->start();
        QVERIFY(dialog->isRunning());
        QVERIFY(finished.wait(30000));
        QVERIFY2(dialog->succeeded(), qPrintable(dialog->logText()));
        QCOMPARE(dialog->status().tablesDone, 2);
        QVERIFY(dialog->logText().contains(QStringLiteral("Copy finished.")));
        dialog->close();
        QTRY_VERIFY(dialog.isNull());
        const QString target = m_dir.filePath(QStringLiteral("destinazione.sqlite"));
        const QString source = m_dir.filePath(QStringLiteral("sorgente.sqlite"));
        QCOMPARE(scalar(target, QStringLiteral("SELECT COUNT(*) FROM ordini")), scalar(source, QStringLiteral("SELECT COUNT(*) FROM ordini")));
        QCOMPARE(scalar(target, QStringLiteral("SELECT COUNT(*) FROM pragma_foreign_key_list('ordini')")).toInt(), 1);

        dialog = new Ui::TableCopyDialog(m_manager, m_source, m_target, options);
        QSignalSpy again(dialog.data(), &Ui::TableCopyDialog::finished);
        dialog->start();
        QVERIFY(again.wait(30000));
        QCOMPARE(dialog->status().skipped, 2);
        dialog->close();
    }

    /// Navigatore nella finestra principale: Ctrl+clic aggiunge una tabella
    /// alla selezione, Maiusc+clic seleziona l'intervallo (clic simulati).
    void navigatorMultiSelect()
    {
        // La finestra prende possesso del manager: uno proprio, con la sorgente aperta.
        auto *manager = new ConnectionManager(nullptr, new MemorySecretStore);
        manager->open(m_source, nullptr);
        QTRY_COMPARE_WITH_TIMEOUT(manager->info(m_source).state, ConnectionManager::State::Open, 5000);
        Ui::MainWindow window(manager);
        window.setAttribute(Qt::WA_DeleteOnClose, false); // sta sullo stack: KMainWindow si eliminerebbe alla chiusura
        window.resize(1200, 800);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QTreeView *tree = window.findChild<Ui::Navigator *>()->view();
        QAbstractItemModel *model = tree->model();
        auto find = [model](const QModelIndex &parent, const QString &text, auto &&self) -> QModelIndex {
            for (int i = 0; i < model->rowCount(parent); ++i) {
                const QModelIndex idx = model->index(i, 0, parent);
                if (idx.data().toString() == text) {
                    return idx;
                }
                const QModelIndex found = self(idx, text, self);
                if (found.isValid()) {
                    return found;
                }
            }
            return {};
        };
        const auto source = [&] {
            return find(QModelIndex(), QStringLiteral("sorgente"), find);
        };
        QTRY_VERIFY(find(source(), QStringLiteral("main"), find).isValid());
        tree->expand(find(source(), QStringLiteral("main"), find));
        QTRY_VERIFY_WITH_TIMEOUT(find(source(), QStringLiteral("ordini"), find).isValid(), 5000);
        tree->expand(find(source(), QStringLiteral("ordini"), find).parent());
        auto click = [&](const QString &name, Qt::KeyboardModifiers modifiers) {
            const QModelIndex idx = find(source(), name, find);
            tree->scrollTo(idx);
            QTest::mouseClick(tree->viewport(), Qt::LeftButton, modifiers, tree->visualRect(idx).center());
            QTest::qWait(500); // niente doppio clic fra un clic e l'altro
            QStringList names;
            for (const QModelIndex &i : tree->selectionModel()->selectedIndexes()) {
                names.append(i.data().toString());
            }
            names.sort();
            return names;
        };
        QCOMPARE(click(QStringLiteral("clienti"), Qt::NoModifier), QStringList{QStringLiteral("clienti")});
        QCOMPARE(click(QStringLiteral("ordini"), Qt::ControlModifier), (QStringList{QStringLiteral("clienti"), QStringLiteral("ordini")}));
        // Intervallo fino a righe_ordine (comportamento standard di Qt: dal primo clic).
        const QStringList range = click(QStringLiteral("righe_ordine"), Qt::ShiftModifier);
        for (const char *n : {"ordini", "prodotti", "registro_eventi", "righe_ordine"}) {
            QVERIFY2(range.contains(QLatin1String(n)), qPrintable(range.join(QStringLiteral(", "))));
        }
        const QModelIndex ordini = find(source(), QStringLiteral("ordini"), find);
        QVERIFY(model->flags(ordini) & Qt::ItemIsDragEnabled);
        QVERIFY(tree->dragEnabled());
        QCOMPARE(tree->dragDropMode(), QAbstractItemView::DragDrop);
        manager->closeAll(); // come queryClose() alla chiusura dell'applicazione
    }

    /// Scheda Oggetti: selezione multipla, trascinamento, rilascio, azioni
    /// Elimina/Svuota con il tasto Canc e la conferma.
    void objectListActions()
    {
        const QString file = m_dir.filePath(QStringLiteral("lavoro.sqlite"));
        {
            auto c = createConnection(Engine::SQLite);
            ConnectParams p;
            p.engine = Engine::SQLite;
            p.sqliteFile = file;
            p.sqliteCreate = true;
            DbError e;
            QVERIFY(c->open(p, &e));
            for (const char *sql : {"CREATE TABLE t1 (id INTEGER PRIMARY KEY)",
                                    "CREATE TABLE t2 (id INTEGER PRIMARY KEY, t1 INTEGER REFERENCES t1(id))",
                                    "CREATE TABLE t3 (id INTEGER PRIMARY KEY)",
                                    "CREATE VIEW v1 AS SELECT id FROM t3",
                                    "INSERT INTO t1 VALUES (1), (2)",
                                    "INSERT INTO t2 VALUES (10, 1), (11, 2)"}) {
                QVERIFY2(c->execute(QString::fromLatin1(sql), nullptr, &e), qPrintable(e.message));
            }
        }
        const QUuid work = addSqlite(QStringLiteral("lavoro"), file);
        auto *manager = new ConnectionManager(nullptr, new MemorySecretStore);
        manager->open(work, nullptr);
        QTRY_COMPARE_WITH_TIMEOUT(manager->info(work).state, ConnectionManager::State::Open, 5000);
        Ui::MainWindow window(manager);
        window.setAttribute(Qt::WA_DeleteOnClose, false); // sta sullo stack: KMainWindow si eliminerebbe alla chiusura
        window.resize(1200, 800);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));

        // Database "main" di "lavoro" nel navigatore: la scheda Oggetti lo mostra.
        QTreeView *tree = window.findChild<Ui::Navigator *>()->view();
        QAbstractItemModel *model = tree->model();
        QModelIndex main;
        for (int i = 0; i < model->rowCount() && !main.isValid(); ++i) {
            const QModelIndex conn = model->index(i, 0);
            if (conn.data().toString() == QLatin1String("lavoro")) {
                QTRY_VERIFY(model->rowCount(conn) > 0);
                main = model->index(0, 0, conn);
            }
        }
        QVERIFY(main.isValid());
        tree->setCurrentIndex(main);
        auto *list = window.findChild<Ui::ObjectList *>();
        QTreeView *view = list->view();
        QTRY_COMPARE_WITH_TIMEOUT(view->model()->rowCount(), 3, 5000); // t1, t2, t3
        QCOMPARE(view->selectionMode(), QAbstractItemView::ExtendedSelection);
        QVERIFY(view->dragEnabled());

        auto row = [view](const QString &name) {
            for (int r = 0; r < view->model()->rowCount(); ++r) {
                if (view->model()->index(r, 0).data().toString() == name) {
                    return view->model()->index(r, 0);
                }
            }
            return QModelIndex();
        };
        // Chiusi menu e finestre secondarie, su macOS con "offscreen" la finestra
        // principale non torna attiva da sola: senza, la lista non riceve il fuoco.
        auto focusView = [&] {
            window.activateWindow();
            view->setFocus();
            return QTest::qWaitFor([&] {
                return view->hasFocus();
            });
        };
        auto click = [&](const QString &name, Qt::KeyboardModifiers modifiers) {
            QTest::mouseClick(view->viewport(), Qt::LeftButton, modifiers, view->visualRect(row(name)).center());
            QTest::qWait(500); // niente doppio clic
            QStringList names;
            for (const ObjectRef &o : list->selectedObjects()) {
                names.append(o.name);
            }
            return names;
        };
        QCOMPARE(click(QStringLiteral("t1"), Qt::NoModifier), QStringList{QStringLiteral("t1")});
        QCOMPARE(click(QStringLiteral("t3"), Qt::ControlModifier), (QStringList{QStringLiteral("t3"), QStringLiteral("t1")}));
        // Ctrl+clic su una selezionata la toglie.
        QCOMPARE(click(QStringLiteral("t3"), Qt::ControlModifier), QStringList{QStringLiteral("t1")});
        QCOMPARE(click(QStringLiteral("t1"), Qt::NoModifier), QStringList{QStringLiteral("t1")});
        QCOMPARE(click(QStringLiteral("t3"), Qt::ShiftModifier), (QStringList{QStringLiteral("t3"), QStringLiteral("t1"), QStringLiteral("t2")}));

        // Trascinamento: le tabelle selezionate, con la connessione d'origine.
        std::unique_ptr<QMimeData> data(view->model()->mimeData(view->selectionModel()->selectedIndexes()));
        QVERIFY(data);
        QUuid from;
        QList<ObjectRef> dragged;
        QVERIFY(Ui::decodeTablesMimeData(data.get(), &from, &dragged));
        QCOMPARE(from, work);
        QCOMPARE(dragged.size(), 3);

        // Rilascio sulla lista: dallo stesso database no, da un altro sì.
        QDragEnterEvent same(kDragPos, Qt::CopyAction, data.get(), Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(list, &same);
        QVERIFY(!same.isAccepted());
        std::unique_ptr<QMimeData> other(Ui::tablesMimeData(m_source, {ObjectRef{QStringLiteral("main"), {}, ObjectKind::Table, QStringLiteral("clienti"), {}, {}}}));
        QDragEnterEvent enter(kDragPos, Qt::CopyAction, other.get(), Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(list, &enter);
        QVERIFY(enter.isAccepted());
        QSignalSpy dropped(list, &Ui::ObjectList::tablesDropped);
        // La finestra apre il menu "struttura e dati / solo struttura": si chiude.
        bool menuShown = false;
        auto *closer = new QTimer(&window);
        connect(closer, &QTimer::timeout, closer, [&menuShown] {
            if (QWidget *popup = QApplication::activePopupWidget()) {
                menuShown = popup->objectName() == QLatin1String("copy_tables_menu");
                popup->close();
            }
        });
        closer->start(50);
        QDropEvent drop(QPointF(10, 10), Qt::CopyAction, other.get(), Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(list, &drop);
        QVERIFY(dropped.wait(2000));
        QCOMPARE(dropped.first().at(0).toUuid(), m_source);
        QCOMPARE(dropped.first().at(2).toUuid(), work);
        QCOMPARE(dropped.first().at(3).toString(), QStringLiteral("main"));
        QTRY_VERIFY(menuShown);
        delete closer;

        // Export di più tabelle scelte nella lista: t1 e t3 già spuntate
        // nell'Export Wizard, t2 no; anche il dump è abilitato.
        {
            click(QStringLiteral("t1"), Qt::NoModifier);
            QStringList two = click(QStringLiteral("t3"), Qt::ControlModifier);
            two.sort();
            QCOMPARE(two, (QStringList{QStringLiteral("t1"), QStringLiteral("t3")}));
            QVERIFY(focusView());
            KActionCollection *ac = window.actionCollection();
            QTRY_VERIFY(ac->action(QStringLiteral("dump_sql_structure"))->isEnabled());
            // Toolbar della lista: Apri (al plurale), Nuovo per la categoria,
            // Esporta cliccato col mouse.
            QToolBar *toolbar = list->toolBar();
            QVERIFY(toolbar->isVisible());
            QAction *openAction = ac->action(QStringLiteral("open_object"));
            QVERIFY(toolbar->actions().contains(openAction));
            QVERIFY(openAction->isEnabled());
            QCOMPARE(openAction->text(), QStringLiteral("Open Tables"));
            auto *newButton = toolbar->findChild<QToolButton *>(QStringLiteral("object_new"));
            QVERIFY(newButton);
            QCOMPARE(newButton->defaultAction(), ac->action(QStringLiteral("new_table")));
            QCOMPARE(newButton->menu()->actions().size(), 4);
            QAction *exportAction = ac->action(QStringLiteral("export_wizard"));
            QTRY_VERIFY(exportAction->isEnabled());
            QWidget *exportButton = toolbar->widgetForAction(exportAction);
            QVERIFY(exportButton && exportButton->isVisible());
            QCOMPARE(qobject_cast<QToolButton *>(exportButton)->text(), QStringLiteral("Export"));
            QTest::mouseClick(exportButton, Qt::LeftButton);
            QPointer<Ui::ExportWizard> wizard;
            QTRY_VERIFY_WITH_TIMEOUT((wizard = window.findChild<Ui::ExportWizard *>(QStringLiteral("export_wizard"))), 5000);
            QStringList checked;
            for (const auto &[object, file] : wizard->checkedFiles()) {
                checked.append(object.name);
            }
            checked.sort();
            QCOMPARE(checked, (QStringList{QStringLiteral("t1"), QStringLiteral("t3")}));
            delete wizard.data();
        }

        // Azioni sulla selezione della lista: t1 e t2.
        click(QStringLiteral("t1"), Qt::NoModifier);
        QCOMPARE(click(QStringLiteral("t2"), Qt::ShiftModifier), (QStringList{QStringLiteral("t2"), QStringLiteral("t1")}));
        QVERIFY(focusView());
        KActionCollection *ac = window.actionCollection();
        QAction *remove = ac->action(QStringLiteral("delete_object"));
        QAction *empty = ac->action(QStringLiteral("empty_table"));
        QTRY_VERIFY(remove->isEnabled());
        QCOMPARE(remove->text(), QStringLiteral("Delete Tables"));
        QVERIFY(empty->isEnabled());

        // Conferma: si preme il pulsante indicato nella finestra modale.
        // Conferma (accept) o annulla nella finestra modale. KMessageBox elabora
        // eventi prima di mostrarsi: si attende la finestra. Il testo del
        // pulsante di conferma si controlla; quello di annullamento è tradotto
        // da KWidgetsAddons secondo la lingua del sistema.
        auto confirm = [&window](bool accept, const QString &acceptText = QString()) {
            auto *timer = new QTimer(&window);
            connect(timer, &QTimer::timeout, timer, [timer, accept, acceptText] {
                QWidget *modal = QApplication::activeModalWidget();
                auto *box = modal && modal->isVisible() ? modal->findChild<QDialogButtonBox *>() : nullptr;
                if (!box) {
                    return;
                }
                timer->deleteLater();
                for (QAbstractButton *b : box->buttons()) {
                    const auto role = box->buttonRole(b);
                    if (accept && (role == QDialogButtonBox::AcceptRole || role == QDialogButtonBox::YesRole)) {
                        if (!acceptText.isEmpty() && b->text().remove(QLatin1Char('&')) != acceptText) {
                            qWarning("pulsante \"%s\" invece di \"%s\"", qPrintable(b->text()), qPrintable(acceptText));
                        }
                        b->click();
                        return;
                    }
                    if (!accept && (role == QDialogButtonBox::RejectRole || role == QDialogButtonBox::NoRole)) {
                        b->click();
                        return;
                    }
                }
                qWarning("pulsante non trovato");
            });
            timer->start(20);
        };
        confirm(false);
        empty->trigger();
        QCOMPARE(scalar(file, QStringLiteral("SELECT COUNT(*) FROM t2")).toInt(), 2);
        confirm(true, QStringLiteral("Empty Tables"));
        empty->trigger();
        QTRY_COMPARE_WITH_TIMEOUT(scalar(file, QStringLiteral("SELECT COUNT(*) FROM t2")).toInt(), 0, 5000);
        QCOMPARE(scalar(file, QStringLiteral("SELECT COUNT(*) FROM t1")).toInt(), 0);

        // Canc nella lista: t1 e t2 eliminate (t1 dopo t2), t3 e v1 restano.
        QTRY_COMPARE(list->selectedObjects().size(), 2);
        // Le scorciatoie valgono solo nella finestra attiva.
        window.activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        QVERIFY(focusView());
        confirm(true);
        QTest::keyClick(view, Qt::Key_Delete);
        QTRY_COMPARE_WITH_TIMEOUT(scalar(file, QStringLiteral("SELECT group_concat(name) FROM (SELECT name FROM sqlite_master ORDER BY name)")).toString(),
                                  QStringLiteral("t3,v1"),
                                  5000);
        QTRY_COMPARE_WITH_TIMEOUT(view->model()->rowCount(), 1, 5000);

        // Con la scheda dati di t3 in primo piano, un pulsante delle categorie
        // (Viste, poi Tabelle) torna alla scheda Oggetti con quella categoria.
        QTabWidget *tabs = nullptr; // quella che contiene la scheda Oggetti
        for (QWidget *w = list->parentWidget(); w && !tabs; w = w->parentWidget()) {
            tabs = qobject_cast<QTabWidget *>(w);
        }
        QVERIFY(tabs);
        QCOMPARE(click(QStringLiteral("t3"), Qt::NoModifier), QStringList{QStringLiteral("t3")});
        Q_EMIT list->objectActivated(work, list->selectedObjects().constFirst()); // come il doppio clic
        QTRY_VERIFY(tabs->count() == 2 && tabs->currentWidget() != list);
        ac->action(QStringLiteral("category_views"))->trigger();
        QCOMPARE(tabs->currentWidget(), list);
        QTRY_COMPARE_WITH_TIMEOUT(view->model()->rowCount(), 1, 5000);
        QCOMPARE(view->model()->index(0, 0).data().toString(), QStringLiteral("v1"));
        tabs->setCurrentIndex(1);
        ac->action(QStringLiteral("category_tables"))->trigger();
        QCOMPARE(tabs->currentWidget(), list);
        QTRY_COMPARE_WITH_TIMEOUT(view->model()->index(0, 0).data().toString(), QStringLiteral("t3"), 5000);
        manager->closeAll();
    }
};

QTEST_MAIN(TransferDialogTest)
#include "transferdialogtest.moc"
