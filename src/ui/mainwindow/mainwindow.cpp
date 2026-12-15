// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "ui/mainwindow/mainwindow.h"

#include "core/admin/databaseadmin.h"
#include "core/design/objectsource.h"
#include "core/update/updater.h"

#include "platform/uiplatform.h"
#include "ui/admin/databasedialog.h"
#include "ui/admin/servermonitorview.h"
#include "ui/mainwindow/editmenu.h"
#include "ui/design/structuresyncdialog.h"
#include "ui/admin/usereditor.h"
#include "ui/admin/userlist.h"
#include "ui/appearance.h"

#include "ui/connection/connectiondialog.h"
#include "ui/connection/connectionexportdialog.h"
#include "ui/connection/connectionmanager.h"
#include "ui/data/dataview.h"
#include "ui/design/objecteditor.h"
#include "ui/design/tabledesigner.h"
#include "ui/connection/connectionui.h"
#include "ui/icons.h"
#include "ui/info/infopane.h"
#include "ui/navigator/navigator.h"
#include "ui/objects/objectlist.h"
#include "ui/query/queryview.h"
#include "ui/settings/settingsdialog.h"
#include "ui/terminal/consolepanel.h"
#include "ui/transfer/dumpdialog.h"
#include "ui/transfer/tablecopydialog.h"
#include "ui/transfer/executesqlfiledialog.h"
#include "ui/transfer/exportwizard.h"
#include "ui/transfer/importwizard.h"
#include "ui/update/updatedialog.h"

#include <KActionCollection>
#include <KActionMenu>
#include <KLazyLocalizedString>
#include <KLocalizedString>
#include <KMessageBox>
#include <KStandardActions>
#include <KToggleAction>

#include <QActionGroup>
#include <QApplication>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QIcon>
#include <QLabel>
#include <QCursor>
#include <QMenu>
#include <QScrollArea>
#include <QSet>
#include <QSplitter>
#include <QStatusBar>
#include <QTabWidget>
#include <QTimer>
#include <QToolButton>
#include <QTreeView>
#include <QVBoxLayout>

#include <algorithm>
#include <memory>

namespace SQLNav::Ui
{

using namespace SQLNav::Core;

namespace
{
QString row(const QString &label, const QString &value)
{
    // Spazio a larghezza zero dopo "_" e "," per permettere l'a capo nei valori lunghi.
    QString v = value.toHtmlEscaped();
    v.replace(QLatin1Char('_'), QStringLiteral("_&#8203;")).replace(QLatin1Char(','), QStringLiteral(",&#8203;"));
    return QStringLiteral("<tr><td style='padding-right:8px; color:%INACTIVE%' valign='top'>%1</td><td>%2</td></tr>").replace(QStringLiteral("%INACTIVE%"), semanticColorName(SemanticColor::Inactive)).arg(label.toHtmlEscaped(), v);
}

QString placeholderHtml(const QString &text)
{
    return QStringLiteral("<p style='color:%INACTIVE%'>%1</p>").replace(QStringLiteral("%INACTIVE%"), semanticColorName(SemanticColor::Inactive)).arg(text.toHtmlEscaped());
}

/// Attesa prima del controllo degli aggiornamenti, per non pesare sull'avvio.
constexpr int kUpdateCheckDelayMs = 3000;

/// Azioni della toolbar per le categorie di oggetti.
const struct {
    const char *action;
    ObjectCategory category;
} kCategoryActions[] = {
    {"category_tables", ObjectCategory::Tables},
    {"category_views", ObjectCategory::Views},
    {"category_functions", ObjectCategory::Functions},
    {"category_users", ObjectCategory::Users},
    {"category_others", ObjectCategory::Others},
    {"category_queries", ObjectCategory::Queries},
};
} // namespace

MainWindow::MainWindow(ConnectionManager *manager, QWidget *parent)
    : KXmlGuiWindow(parent)
    , m_manager(manager ? manager : new ConnectionManager(this))
{
    m_manager->setParent(this);
    setupCentralWidget();
    setupActions();

    m_statusLabel = new QLabel(this);
    statusBar()->addWidget(m_statusLabel, 1);
    m_objectsLabel = new QLabel(this);
    statusBar()->addPermanentWidget(m_objectsLabel);

    connect(m_navigator, &Navigator::selectionChanged, this, [this] {
        m_infoFromList = false;
        updateActions();
        syncObjectList();
        updateInfoPane();
    });
    connect(m_navigator, &Navigator::objectActivated, this, &MainWindow::objectActivated);
    connect(m_objectList, &ObjectList::currentObjectChanged, this, [this] {
        m_infoFromList = m_objectList->currentObject().has_value();
        updateInfoPane();
    });
    connect(m_objectList, &ObjectList::objectActivated, this, &MainWindow::objectActivated);
    connect(m_objectList, &ObjectList::summaryChanged, this, [this] {
        m_objectsLabel->setText(m_objectList->summary());
    });
    connect(m_manager, &ConnectionManager::objectsChanged, this, [this](const QUuid &id) {
        if (id == m_navigator->currentConnection() && !m_infoFromList && !m_navigator->currentObject()) {
            updateInfoPane(); // conteggi degli oggetti del database selezionato
        }
    });
    connect(m_navigator, &Navigator::connectionActivated, this, [this](const QUuid &id) {
        if (m_manager->info(id).state == ConnectionManager::State::Closed) {
            m_manager->open(id, this);
        }
    });
    connect(m_navigator, &Navigator::contextMenuRequested, this, [this](const QPoint &pos) {
        showContextMenu(pos, false);
    });
    connect(m_navigator, &Navigator::tablesDropped, this, &MainWindow::tablesDropped);
    connect(m_objectList, &ObjectList::contextMenuRequested, this, [this](const QPoint &pos) {
        showContextMenu(pos, true);
    });
    connect(m_objectList, &ObjectList::tablesDropped, this, &MainWindow::tablesDropped);
    connect(m_objectList->userList(), &UserList::editRequested, this, &MainWindow::openUserEditor);
    connect(m_objectList->userList(), &UserList::newRequested, this, [this](const QUuid &id, const QString &database) {
        openUserEditor(id, database, QString(), QString(), false);
    });
    connect(m_objectList, &ObjectList::selectionChanged, this, &MainWindow::updateActions);
    // Il menu Oggetti e il tasto Canc agiscono sull'ultimo pannello usato.
    connect(qApp, &QApplication::focusChanged, this, [this](QWidget *, QWidget *now) {
        bool fromList = m_contextFromList;
        if (now && (now == m_objectList || m_objectList->isAncestorOf(now))) {
            fromList = true;
        } else if (now && (now == m_navigator || m_navigator->isAncestorOf(now))) {
            fromList = false;
        }
        if (fromList != m_contextFromList) {
            m_contextFromList = fromList;
            updateActions();
        }
    });
    connect(m_manager, &ConnectionManager::stateChanged, this, [this] {
        updateActions();
        updateInfoPane();
        updateStatusBar();
    });
    connect(m_manager, &ConnectionManager::openFailed, this, [this](const QUuid &id, const QString &message) {
        const ConnectionProfile *p = m_manager->store()->find(id);
        KMessageBox::error(this, message, i18n("Cannot connect to %1", p ? p->name : QString()));
    });
    connect(m_manager->store(), &ConnectionStore::changed, this, &MainWindow::updateStatusBar);

    // Crea menu e toolbar da sqlnavui.rc; aggiunge il menu Impostazioni
    // (toolbar, scorciatoie, barra di stato) e salva/ripristina la geometria.
    setupGUI(QSize(1280, 800), Default, QStringLiteral("sqlnavui.rc"));
    Platform::setupMainWindow(this);
    setupEditMenu(
        this,
        [this] {
            copy();
        },
        [this] {
            return currentDataView() != nullptr;
        });

    updateActions();
    updateInfoPane();
    updateStatusBar();
    QTimer::singleShot(0, this, &MainWindow::autoConnect);
}

MainWindow::~MainWindow()
{
    // Dopo questo corpo i figli si distruggono quando l'oggetto non è più un
    // MainWindow: i segnali (fuoco, selezione, stato delle connessioni) non
    // devono più arrivare ai suoi slot.
    disconnect(qApp, nullptr, this, nullptr);
    disconnect(m_navigator, nullptr, this, nullptr);
    disconnect(m_objectList, nullptr, this, nullptr);
    disconnect(m_manager->store(), nullptr, this, nullptr);
    disconnect(m_manager, nullptr, this, nullptr);
}

ConnectionManager *MainWindow::connectionManager() const
{
    return m_manager;
}

bool MainWindow::queryClose()
{
    // Con un messaggio o una finestra modale aperti non si esce: prima si risponde.
    // Chiudere ora distruggerebbe la finestra che li contiene mentre sono in uso.
    if (QWidget *modal = QApplication::activeModalWidget()) {
        modal->raise();
        modal->activateWindow();
        return false;
    }
    for (QueryView *view : queryViews()) {
        if (view->isModified() || view->hasOpenTransaction()) {
            m_tabs->setCurrentWidget(view);
            if (!view->confirmClose()) {
                return false;
            }
        }
    }
    for (DataView *view : dataViews()) {
        if (view->hasChanges()) {
            m_tabs->setCurrentWidget(view);
            if (!view->confirmDiscard()) {
                return false;
            }
        }
    }
    for (EditorTab *view : editorTabs()) {
        if (view->hasChanges()) {
            m_tabs->setCurrentWidget(view);
            if (!view->confirmDiscard()) {
                return false;
            }
        }
    }
    if (!m_console->confirmClose()) {
        return false;
    }
    m_manager->closeAll();
    return true;
}

void MainWindow::setupCentralWidget()
{
    m_splitter = new QSplitter(Qt::Horizontal, this);
    m_splitter->setChildrenCollapsible(false);

    m_navigator = new Navigator(m_manager, m_splitter);

    // Area centrale a schede: la scheda fissa "Objects".
    m_centerSplitter = new QSplitter(Qt::Vertical, m_splitter);
    m_centerSplitter->setChildrenCollapsible(false);
    m_tabs = new QTabWidget(m_centerSplitter);
    m_tabs->setDocumentMode(true);
    m_tabs->setTabsClosable(true);
    m_tabs->setMovable(true);
    m_objectList = new ObjectList(m_manager, m_tabs);
    m_tabs->addTab(m_objectList, QIcon::fromTheme(QStringLiteral("view-list-details")), i18n("Objects"));
    m_tabs->tabBar()->setTabButton(0, QTabBar::RightSide, nullptr);
    m_tabs->tabBar()->setTabButton(0, QTabBar::LeftSide, nullptr);
    connect(m_tabs, &QTabWidget::tabCloseRequested, this, &MainWindow::closeTab);
    connect(m_tabs, &QTabWidget::currentChanged, this, [this] {
        updateActions();
        updateStatusBar();
    });

    // Console sotto le schede, nascosta finché non si apre.
    m_console = new ConsolePanel(m_centerSplitter);
    m_console->hide();
    m_centerSplitter->addWidget(m_tabs);
    m_centerSplitter->addWidget(m_console);
    m_centerSplitter->setStretchFactor(0, 1);
    m_centerSplitter->setStretchFactor(1, 0);
    m_centerSplitter->setSizes({500, 220});

    // Pannello informazioni (destra).
    m_infoPane = new InfoPane(m_splitter);

    m_splitter->addWidget(m_navigator);
    m_splitter->addWidget(m_centerSplitter);
    m_splitter->addWidget(m_infoPane);
    m_splitter->setStretchFactor(0, 0);
    m_splitter->setStretchFactor(1, 1);
    m_splitter->setStretchFactor(2, 0);
    m_splitter->setSizes({260, 720, 300});

    setCentralWidget(m_splitter);
}

void MainWindow::setupActions()
{
    KActionCollection *ac = actionCollection();

    // --- File ----------------------------------------------------------------
    auto *newConnection = new KActionMenu(icon(QStringLiteral("sqlnav-new-connection")), i18n("New Connection"), this);
    newConnection->setPopupMode(QToolButton::InstantPopup);
    ac->addAction(QStringLiteral("new_connection"), newConnection);
    for (Engine engine : {Engine::MySQL, Engine::MariaDB, Engine::PostgreSQL, Engine::SQLite}) {
        QAction *a = ac->addAction(QStringLiteral("new_connection_") + engineId(engine), this, [this, engine] {
            this->newConnection(engine);
        });
        a->setText(i18nc("@action new connection of type", "%1…", engineDisplayName(engine)));
        a->setIcon(engineIcon(engine));
        newConnection->addAction(a);
    }

    const struct {
        const char *name;
        QIcon icon;
        KLazyLocalizedString text;
        void (MainWindow::*slot)();
    } databaseActions[] = {
        {"new_database", icon(QStringLiteral("sqlnav-new-database")), kli18n("New Database…"), &MainWindow::newDatabase},
        {"edit_database", QIcon::fromTheme(QStringLiteral("document-edit")), kli18n("Edit Database…"), &MainWindow::editDatabase},
        {"delete_database", QIcon::fromTheme(QStringLiteral("edit-delete")), kli18n("Delete Database…"), &MainWindow::deleteDatabase},
    };
    for (const auto &d : databaseActions) {
        QAction *a = ac->addAction(QString::fromLatin1(d.name), this, d.slot);
        a->setText(d.text.toString());
        a->setIcon(d.icon);
    }

    QAction *newQuery = ac->addAction(QStringLiteral("new_query"), this, &MainWindow::newQuery);
    newQuery->setText(i18n("New Query"));
    newQuery->setIcon(icon(QStringLiteral("sqlnav-new-query")));
    KActionCollection::setDefaultShortcut(newQuery, QKeySequence(Qt::CTRL | Qt::Key_Y));

    QAction *executeSql = ac->addAction(QStringLiteral("execute_sql_file"), this, &MainWindow::executeSqlFile);
    executeSql->setText(i18n("Execute SQL File…"));
    executeSql->setIcon(icon(QStringLiteral("sqlnav-execute-sql-file")));

    QAction *dumpAll = ac->addAction(QStringLiteral("dump_sql_structure_data"), this, [this] {
        dumpSql(false);
    });
    dumpAll->setText(i18n("Dump SQL File (Structure and Data)…"));
    dumpAll->setIconText(i18n("Structure and Data…"));
    dumpAll->setIcon(icon(QStringLiteral("sqlnav-dump-sql")));
    QAction *dumpStructure = ac->addAction(QStringLiteral("dump_sql_structure"), this, [this] {
        dumpSql(true);
    });
    dumpStructure->setText(i18n("Dump SQL File (Structure Only)…"));
    dumpStructure->setIconText(i18n("Structure Only…"));
    dumpStructure->setIcon(icon(QStringLiteral("sqlnav-dump-sql")));

    QAction *importWizard = ac->addAction(QStringLiteral("import_wizard"), this, &MainWindow::importWizard);
    importWizard->setText(i18n("Import Wizard…"));
    importWizard->setIcon(icon(QStringLiteral("sqlnav-import-wizard")));
    QAction *exportWizard = ac->addAction(QStringLiteral("export_wizard"), this, &MainWindow::exportWizard);
    exportWizard->setText(i18n("Export Wizard…"));
    exportWizard->setIcon(icon(QStringLiteral("sqlnav-export-wizard")));

    QAction *openObject = ac->addAction(QStringLiteral("open_object"), this, &MainWindow::openObjects);
    openObject->setText(i18n("Open Table"));
    openObject->setIcon(icon(QStringLiteral("sqlnav-table")));
    QAction *designObject = ac->addAction(QStringLiteral("design_object"), this, &MainWindow::designObject);
    designObject->setText(i18n("Design Table"));
    designObject->setIcon(QIcon::fromTheme(QStringLiteral("document-edit")));
    QAction *deleteObject = ac->addAction(QStringLiteral("delete_object"), this, &MainWindow::deleteObjects);
    deleteObject->setText(i18n("Delete Table"));
    deleteObject->setIcon(QIcon::fromTheme(QStringLiteral("edit-delete")));
    // Canc solo nel navigatore e nella scheda Oggetti (non nelle griglie o
    // negli editor, dove ha il suo significato).
    deleteObject->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    KActionCollection::setDefaultShortcuts(deleteObject, Platform::deleteObjectShortcuts());
    m_navigator->view()->addAction(deleteObject);
    m_objectList->view()->addAction(deleteObject);
    QAction *emptyTable = ac->addAction(QStringLiteral("empty_table"), this, &MainWindow::emptyTables);
    emptyTable->setText(i18n("Empty Table"));
    emptyTable->setIcon(QIcon::fromTheme(QStringLiteral("edit-clear")));
    const struct {
        const char *name;
        ObjectKind kind;
        KLazyLocalizedString text;
    } newObjects[] = {
        {"new_table", ObjectKind::Table, kli18n("New Table")},
        {"new_view", ObjectKind::View, kli18n("New View")},
        {"new_function", ObjectKind::Function, kli18n("New Function")},
        {"new_procedure", ObjectKind::Procedure, kli18n("New Procedure")},
    };
    for (const auto &n : newObjects) {
        const ObjectKind kind = n.kind;
        QAction *a = ac->addAction(QString::fromLatin1(n.name), this, [this, kind] {
            newObject(kind);
        });
        a->setText(n.text.toString());
        a->setIcon(objectKindIcon(kind));
    }

    // Toolbar della scheda Oggetti: testi brevi (i menu usano quelli lunghi).
    openObject->setIconText(i18nc("@action:intoolbar open object", "Open"));
    designObject->setIconText(i18nc("@action:intoolbar design object", "Design"));
    deleteObject->setIconText(i18nc("@action:intoolbar delete objects", "Delete"));
    importWizard->setIconText(i18nc("@action:intoolbar import wizard", "Import"));
    exportWizard->setIconText(i18nc("@action:intoolbar export wizard", "Export"));
    ObjectList::ToolbarActions listActions;
    listActions.open = openObject;
    listActions.design = designObject;
    for (const auto &n : newObjects) {
        listActions.create.append(ac->action(QString::fromLatin1(n.name)));
    }
    listActions.remove = deleteObject;
    listActions.importData = importWizard;
    listActions.exportData = exportWizard;

    QAction *importConn = ac->addAction(QStringLiteral("import_connections"), this, &MainWindow::importConnections);
    importConn->setText(i18n("Import Connections…"));
    importConn->setIcon(QIcon::fromTheme(QStringLiteral("document-import")));

    QAction *exportConn = ac->addAction(QStringLiteral("export_connections"), this, &MainWindow::exportConnections);
    exportConn->setText(i18n("Export Connections…"));
    exportConn->setIcon(QIcon::fromTheme(QStringLiteral("document-export")));

    KStandardActions::close(
        this,
        [this] {
            closeTab(m_tabs->currentIndex());
        },
        ac);
    KStandardActions::quit(this, &MainWindow::close, ac);
    KStandardActions::preferences(this, &MainWindow::configure, ac);

    // --- Connessione ---------------------------------------------------------
    const struct {
        const char *name;
        const char *icon;
        KLazyLocalizedString text;
        void (MainWindow::*slot)();
    } connActions[] = {
        {"open_connection", "network-connect", kli18n("Open Connection"), &MainWindow::openConnection},
        {"close_connection", "network-disconnect", kli18n("Close Connection"), &MainWindow::closeConnection},
        {"edit_connection", "document-edit", kli18n("Edit Connection…"), &MainWindow::editConnection},
        {"duplicate_connection", "edit-copy", kli18n("Duplicate Connection"), &MainWindow::duplicateConnection},
        {"delete_connection", "edit-delete", kli18n("Delete Connection"), &MainWindow::deleteConnection},
        {"refresh_connection", "view-refresh", kli18n("Refresh"), &MainWindow::refreshConnection},
    };
    for (const auto &c : connActions) {
        QAction *a = ac->addAction(QString::fromLatin1(c.name), this, c.slot);
        a->setText(c.text.toString());
        a->setIcon(QIcon::fromTheme(QString::fromLatin1(c.icon)));
    }
    KActionCollection::setDefaultShortcut(ac->action(QStringLiteral("refresh_connection")), QKeySequence(Qt::Key_F5));
    listActions.refresh = ac->action(QStringLiteral("refresh_connection"));
    m_objectList->setToolbarActions(listActions);

    // --- Modifica (standard KDE): le collega al controllo con il fuoco setupEditMenu()
    KStandardActions::undo(this, &MainWindow::notImplemented, ac);
    KStandardActions::redo(this, &MainWindow::notImplemented, ac);
    KStandardActions::cut(this, &MainWindow::notImplemented, ac);
    KStandardActions::copy(this, &MainWindow::copy, ac);
    KStandardActions::paste(this, &MainWindow::notImplemented, ac);
    KStandardActions::selectAll(this, &MainWindow::notImplemented, ac);
    KStandardActions::find(this, &MainWindow::notImplemented, ac);

    // --- Visualizza: pannelli laterali -------------------------------------
    m_showNavigator = new KToggleAction(QIcon::fromTheme(QStringLiteral("sidebar-expand-left")), i18n("Navigation Pane"), this);
    m_showNavigator->setChecked(true);
    ac->addAction(QStringLiteral("show_navigator"), m_showNavigator);
    connect(m_showNavigator, &QAction::toggled, m_navigator, &QWidget::setVisible);

    m_showInfo = new KToggleAction(QIcon::fromTheme(QStringLiteral("sidebar-expand-right")), i18n("Information Pane"), this);
    m_showInfo->setChecked(true);
    ac->addAction(QStringLiteral("show_info"), m_showInfo);
    connect(m_showInfo, &QAction::toggled, m_infoPane, &QWidget::setVisible);

    // --- Categorie di oggetti (cambiano il contenuto della scheda Objects) --
    auto *categories = new QActionGroup(this);
    categories->setExclusive(true);
    const struct {
        const char *name;
        const char *icon;
        KLazyLocalizedString text;
    } cats[] = {
        {"category_tables", "sqlnav-table", kli18n("Tables")},
        {"category_views", "sqlnav-view", kli18n("Views")},
        {"category_functions", "sqlnav-function", kli18n("Functions")},
        {"category_users", "sqlnav-user", kli18n("Users")},
        {"category_others", "view-more-symbolic", kli18n("Others")},
        {"category_queries", "sqlnav-query", kli18n("Queries")},
    };
    for (const auto &cat : cats) {
        QAction *a = ac->addAction(QString::fromLatin1(cat.name));
        a->setText(cat.text.toString());
        a->setIcon(icon(QString::fromLatin1(cat.icon)));
        a->setCheckable(true);
        a->setActionGroup(categories);
    }
    for (const auto &c : kCategoryActions) {
        const ObjectCategory category = c.category;
        // Dalla barra (o dal menu) si torna sempre alla scheda Oggetti, anche
        // se è in primo piano la scheda di una tabella, una query, ecc.
        connect(ac->action(QString::fromLatin1(c.action)), &QAction::triggered, this, [this, category] {
            setCategory(category);
            m_tabs->setCurrentWidget(m_objectList);
        });
    }
    ac->action(QStringLiteral("category_tables"))->setChecked(true);

    // --- Strumenti ------------------------------------------------------------
    const struct {
        const char *name;
        const char *icon;
        KLazyLocalizedString text;
    } tools[] = {
        {"find_in_database", "sqlnav-find-in-database", kli18n("Find in Database…")},
    };
    for (const auto &tool : tools) {
        QAction *a = ac->addAction(QString::fromLatin1(tool.name), this, &MainWindow::notImplemented);
        a->setText(tool.text.toString());
        a->setIcon(icon(QString::fromLatin1(tool.icon)));
    }
    m_showConsole = new KToggleAction(icon(QStringLiteral("sqlnav-console")), i18n("Console"), this);
    ac->addAction(QStringLiteral("console"), m_showConsole);
    KActionCollection::setDefaultShortcut(m_showConsole, QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_T));
    connect(m_showConsole, &QAction::toggled, this, &MainWindow::showConsole);
    connect(m_console, &ConsolePanel::closeRequested, m_showConsole, [this] {
        m_showConsole->setChecked(false);
    });
    // Monitor del server, uno per famiglia di motori.
    QAction *monitorMysql = ac->addAction(QStringLiteral("server_monitor_mysql"), this, [this] {
        openServerMonitor(Engine::MySQL);
    });
    monitorMysql->setText(i18n("MySQL / MariaDB…"));
    monitorMysql->setIcon(engineIcon(Engine::MySQL));
    QAction *monitorPg = ac->addAction(QStringLiteral("server_monitor_postgresql"), this, [this] {
        openServerMonitor(Engine::PostgreSQL);
    });
    monitorPg->setText(i18n("PostgreSQL…"));
    monitorPg->setIcon(engineIcon(Engine::PostgreSQL));
    QAction *structureSync = ac->addAction(QStringLiteral("structure_sync"), this, &MainWindow::openStructureSync);
    structureSync->setText(i18n("Structure Synchronization…"));
    structureSync->setIcon(icon(QStringLiteral("sqlnav-structure-sync")));

    // --- Aiuto ------------------------------------------------------------------
    QAction *checkUpdates = ac->addAction(QStringLiteral("check_updates"), this, [this] {
        m_updateDialog->checkNow();
    });
    checkUpdates->setText(i18n("Check for Updates…"));
    checkUpdates->setIcon(QIcon::fromTheme(QStringLiteral("update-none")));
    checkUpdates->setVisible(false); // fino a setUpdater()
}

void MainWindow::setUpdater(Updater *updater)
{
    m_updateDialog = new UpdateDialog(updater, this);
    actionCollection()->action(QStringLiteral("check_updates"))->setVisible(true);
    connect(m_updateDialog, &UpdateDialog::restartRequested, this, [this, updater] {
        // Chiusura normale: se ci sono modifiche non salvate si può annullare.
        updater->setRestart(true);
        if (!close()) {
            updater->setRestart(false);
        }
    });
    // Dopo la comparsa della finestra e l'apertura automatica delle connessioni.
    QTimer::singleShot(kUpdateCheckDelayMs, updater, &Updater::check);
}

void MainWindow::configure()
{
    SettingsDialog dialog(this);
    dialog.exec();
}

void MainWindow::changeEvent(QEvent *event)
{
    KXmlGuiWindow::changeEvent(event);
    if (event->type() == QEvent::PaletteChange && m_infoPane) {
        // Il pannello informazioni contiene HTML con i colori della palette.
        m_shownObject.reset();
        updateInfoPane();
    }
}

void MainWindow::showConsole(bool show)
{
    m_console->setVisible(show);
    if (show) {
        m_console->activate();
    } else if (QWidget *page = m_tabs->currentWidget()) {
        page->setFocus();
    }
}

void MainWindow::notImplemented()
{
    statusBar()->showMessage(i18n("Not implemented yet."), 3000);
}

// --- Connessioni -------------------------------------------------------------

void MainWindow::newConnection(Engine engine)
{
    ConnectionProfile p;
    p.engine = engine;
    if (isNetworkEngine(engine)) {
        p.user = engine == Engine::PostgreSQL ? QStringLiteral("postgres") : QStringLiteral("root");
    }
    createConnection(p);
}

bool MainWindow::createConnection(const ConnectionProfile &profile)
{
    ConnectionDialog dlg(profile, true, m_manager, this);
    if (dlg.exec() != QDialog::Accepted) {
        return false;
    }
    QString error;
    const ConnectionProfile saved = dlg.profile();
    if (!m_manager->saveProfile(saved, dlg.secrets(), &error)) {
        KMessageBox::error(this, i18n("Cannot save the connection:\n%1", error));
        return false;
    }
    m_navigator->selectConnection(saved.id);
    return true;
}

void MainWindow::editConnection()
{
    const QUuid id = m_navigator->currentConnection();
    const ConnectionProfile *found = m_manager->store()->find(id);
    if (!found) {
        return;
    }
    const ConnectionProfile current = *found;
    if (m_manager->isOpen(id)
        && KMessageBox::questionTwoActions(this,
                                           i18n("The connection \"%1\" is open. It must be closed to edit it.", current.name),
                                           i18n("Edit Connection"),
                                           KGuiItem(i18n("Close and Edit"), QStringLiteral("network-disconnect")),
                                           KStandardGuiItem::cancel())
            != KMessageBox::PrimaryAction) {
        return;
    }
    if (!confirmTransactionLoss(id)) {
        return;
    }
    m_manager->close(id);
    ConnectionDialog dlg(current, false, m_manager, this);
    if (dlg.exec() != QDialog::Accepted) {
        return;
    }
    QString error;
    if (!m_manager->saveProfile(dlg.profile(), dlg.secrets(), &error)) {
        KMessageBox::error(this, i18n("Cannot save the connection:\n%1", error));
    }
}

void MainWindow::duplicateConnection()
{
    const ConnectionProfile *p = m_manager->store()->find(m_navigator->currentConnection());
    if (!p) {
        return;
    }
    ConnectionProfile copy = *p;
    copy.id = QUuid::createUuid();
    copy.name = i18nc("name of a duplicated connection", "%1 (copy)", p->name);
    // Copia anche le password salvate.
    m_manager->loadSecrets(*p, [this, copy](const Secrets &secrets) {
        QString error;
        if (!m_manager->saveProfile(copy, secrets, &error)) {
            KMessageBox::error(this, i18n("Cannot save the connection:\n%1", error));
            return;
        }
        m_navigator->selectConnection(copy.id);
    });
}

void MainWindow::deleteConnection()
{
    const ConnectionProfile *p = m_manager->store()->find(m_navigator->currentConnection());
    if (!p) {
        return;
    }
    const QUuid id = p->id;
    if (KMessageBox::warningContinueCancel(this,
                                           i18n("Delete the connection \"%1\"?\n\nThe saved passwords are removed from the keychain. "
                                                "The database itself is not touched.",
                                                p->name),
                                           i18n("Delete Connection"),
                                           KStandardGuiItem::del())
        != KMessageBox::Continue) {
        return;
    }
    // Le query modificate chiedono prima se salvare, quelle con una transazione aperta se annullarla.
    for (QueryView *view : queryViews()) {
        if (view->connectionId() == id && (view->isModified() || view->hasOpenTransaction())) {
            m_tabs->setCurrentWidget(view);
            if (!view->confirmClose()) {
                return;
            }
        }
    }
    // Le schede della connessione si chiudono (modifiche non applicate comprese).
    for (int i = m_tabs->count() - 1; i >= 0; --i) {
        QWidget *w = m_tabs->widget(i);
        auto *data = qobject_cast<DataView *>(w);
        auto *query = qobject_cast<QueryView *>(w);
        auto *designer = qobject_cast<EditorTab *>(w);
        if ((data && data->connectionId() == id) || (query && query->connectionId() == id) || (designer && designer->connectionId() == id)) {
            m_tabs->removeTab(i);
            w->deleteLater();
        }
    }
    QString error;
    if (!m_manager->removeProfile(id, &error)) {
        KMessageBox::error(this, i18n("Cannot save the connection list:\n%1", error));
    }
}

void MainWindow::openConnection()
{
    const QUuid id = m_navigator->currentConnection();
    if (!id.isNull()) {
        m_manager->open(id, this);
    }
}

void MainWindow::closeConnection()
{
    const QUuid id = m_navigator->currentConnection();
    if (confirmTransactionLoss(id)) {
        m_manager->close(id);
    }
}

bool MainWindow::confirmTransactionLoss(const QUuid &connection)
{
    for (QueryView *view : queryViews()) {
        if (view->connectionId() == connection && view->hasOpenTransaction()) {
            m_tabs->setCurrentWidget(view);
            if (!view->confirmTransactionLoss()) {
                return false;
            }
        }
    }
    return true;
}

void MainWindow::refreshConnection()
{
    // F5 nella scheda dati: rilegge la pagina.
    if (DataView *view = currentDataView(); view && view->isAncestorOf(QApplication::focusWidget())) {
        view->reload();
        return;
    }
    const QUuid id = m_navigator->currentConnection();
    const QString db = m_navigator->currentDatabase();
    if (m_navigator->currentKind() == Navigator::Kind::Connection || db.isEmpty()) {
        m_manager->refresh(id); // elenco dei database e catalogo da capo
    } else {
        m_manager->refreshDatabase(id, db);
    }
    m_shownObject.reset(); // rilegge anche il DDL mostrato
    updateInfoPane();
}

void MainWindow::objectActivated(const QUuid &id, const ObjectRef &object)
{
    switch (object.kind) {
    case ObjectKind::Table:
    case ObjectKind::View:
    case ObjectKind::MaterializedView:
        openData(id, object);
        break;
    case ObjectKind::Function:
    case ObjectKind::Procedure:
        openObjectEditor(id, object);
        break;
    default:
        // Trigger, indici e sequenze: si modificano dal designer della tabella.
        notImplemented();
        break;
    }
}

void MainWindow::openData(const QUuid &id, const ObjectRef &object)
{
    for (DataView *view : dataViews()) {
        if (view->connectionId() == id && view->object() == object) {
            m_tabs->setCurrentWidget(view);
            return;
        }
    }
    auto *view = new DataView(m_manager, id, object, m_tabs);
    const QIcon tabIcon = objectKindIcon(object.kind);
    const int index = m_tabs->addTab(view, tabIcon, view->title());
    m_tabs->setTabToolTip(index, view->title());
    connect(view, &DataView::titleChanged, this, [this, view] {
        const int i = m_tabs->indexOf(view);
        if (i >= 0) {
            m_tabs->setTabText(i, view->title());
            m_tabs->setTabToolTip(i, view->title());
        }
    });
    connect(view, &DataView::statusChanged, this, [this, view] {
        if (m_tabs->currentWidget() == view) {
            updateStatusBar();
        }
    });
    m_tabs->setCurrentIndex(index);
    view->reload();
}

void MainWindow::newQuery()
{
    QUuid id = m_navigator->currentConnection();
    QString database = m_navigator->currentDatabase();
    if (id.isNull()) {
        // Nessuna selezione: la connessione della scheda corrente o la prima aperta.
        if (DataView *view = currentDataView()) {
            id = view->connectionId();
            database = view->object().database;
        } else if (QueryView *view = currentQueryView()) {
            id = view->connectionId();
            database = view->database();
        } else {
            for (const auto &p : m_manager->store()->profiles()) {
                if (m_manager->isOpen(p.id)) {
                    id = p.id;
                    break;
                }
            }
        }
    }
    if (id.isNull()) {
        statusBar()->showMessage(i18n("Select a connection first."), 4000);
        return;
    }
    if (database.isEmpty()) {
        if (const ConnectionProfile *p = m_manager->store()->find(id)) {
            database = p->initialDatabase;
        }
        if (m_manager->engine(id) == Engine::SQLite) {
            database = QStringLiteral("main");
        }
    }
    if (m_manager->info(id).state == ConnectionManager::State::Closed) {
        m_manager->open(id, this);
    }
    openQuery(id, database);
}

void MainWindow::openFile(const QString &path)
{
    raise();
    activateWindow();
    if (QFileInfo(path).suffix().compare(QLatin1String("sql"), Qt::CaseInsensitive) == 0) {
        const int before = m_tabs->count();
        newQuery();
        QueryView *view = currentQueryView();
        if (m_tabs->count() > before && view) {
            view->openFile(path);
        } else {
            KMessageBox::information(this, i18n("To open “%1”, first select or create a connection.", QFileInfo(path).fileName()));
        }
        return;
    }
    // Database SQLite: la connessione esistente, altrimenti una nuova già compilata.
    const QString canonical = QFileInfo(path).canonicalFilePath();
    const auto profiles = m_manager->store()->profiles();
    for (const ConnectionProfile &p : profiles) {
        if (p.engine == Engine::SQLite && QFileInfo(p.sqliteFile).canonicalFilePath() == canonical) {
            m_navigator->selectConnection(p.id);
            m_manager->open(p.id, this);
            return;
        }
    }
    ConnectionProfile p;
    p.engine = Engine::SQLite;
    p.name = QFileInfo(path).fileName();
    p.sqliteFile = path;
    if (createConnection(p)) {
        openConnection();
    }
}

QueryView *MainWindow::openQuery(const QUuid &id, const QString &database)
{
    auto *view = new QueryView(m_manager, id, database, m_tabs);
    const int index = m_tabs->addTab(view, icon(QStringLiteral("sqlnav-query")), view->title());
    m_tabs->setTabToolTip(index, view->title());
    connect(view, &QueryView::titleChanged, this, [this, view] {
        const int i = m_tabs->indexOf(view);
        if (i >= 0) {
            m_tabs->setTabText(i, view->title());
            m_tabs->setTabToolTip(i, view->title());
        }
    });
    connect(view, &QueryView::statusChanged, this, [this, view] {
        if (m_tabs->currentWidget() == view) {
            updateStatusBar();
        }
    });
    m_tabs->setCurrentIndex(index);
    view->setFocus();
    return view;
}

void MainWindow::openObjects()
{
    const ObjectContext ctx = objectContext();
    if (!m_manager->isOpen(ctx.id)) {
        return;
    }
    for (const ObjectRef &o : ctx.objects) {
        if (o.kind == ObjectKind::Table || o.kind == ObjectKind::View || o.kind == ObjectKind::MaterializedView) {
            openData(ctx.id, o);
        }
    }
}

void MainWindow::designObject()
{
    const ObjectContext ctx = objectContext();
    const auto object = ctx.objects.isEmpty() ? std::nullopt : std::optional<ObjectRef>(ctx.objects.first());
    const QUuid id = ctx.id;
    if (!object || !m_manager->isOpen(id)) {
        return;
    }
    if (object->kind == ObjectKind::Table) {
        openDesigner(id, *object);
    } else if (object->kind == ObjectKind::View || object->kind == ObjectKind::MaterializedView || object->kind == ObjectKind::Function
               || object->kind == ObjectKind::Procedure) {
        openObjectEditor(id, *object);
    }
}

void MainWindow::newObject(ObjectKind kind)
{
    const QUuid id = m_navigator->currentConnection();
    if (id.isNull() || !m_manager->isOpen(id) || m_navigator->currentDatabase().isEmpty()) {
        return;
    }
    ObjectRef ref;
    ref.kind = kind;
    ref.database = m_navigator->currentDatabase();
    ref.schema = m_navigator->currentSchema();
    if (m_manager->engine(id) == Engine::PostgreSQL && ref.schema.isEmpty()) {
        ref.schema = QStringLiteral("public");
    }
    if (kind == ObjectKind::Table) {
        openDesigner(id, ref);
    } else {
        openObjectEditor(id, ref);
    }
}

void MainWindow::openDesigner(const QUuid &id, const ObjectRef &table)
{
    if (!table.name.isEmpty()) {
        for (EditorTab *view : editorTabs()) {
            if (qobject_cast<TableDesigner *>(view) && view->connectionId() == id && view->object().database == table.database
                && view->object().schema == table.schema && view->object().name == table.name) {
                m_tabs->setCurrentWidget(view);
                return;
            }
        }
    }
    addEditorTab(new TableDesigner(m_manager, id, table, m_tabs));
}

void MainWindow::openObjectEditor(const QUuid &id, const ObjectRef &object)
{
    if (!object.name.isEmpty()) {
        for (EditorTab *view : editorTabs()) {
            if (qobject_cast<ObjectEditor *>(view) && view->connectionId() == id && view->object() == object) {
                m_tabs->setCurrentWidget(view);
                return;
            }
        }
    }
    addEditorTab(new ObjectEditor(m_manager, id, object, m_tabs));
}

void MainWindow::openUserEditor(const QUuid &id, const QString &database, const QString &name, const QString &host, bool privileges)
{
    if (!name.isNull()) {
        for (EditorTab *view : editorTabs()) {
            auto *editor = qobject_cast<UserEditor *>(view);
            if (editor && editor->connectionId() == id && !editor->isNew() && editor->userName() == name && editor->userHost() == host) {
                m_tabs->setCurrentWidget(editor);
                if (privileges) {
                    editor->setPage(UserEditor::ObjectPage);
                }
                return;
            }
        }
    }
    auto *editor = new UserEditor(m_manager, id, database, name, host, m_tabs);
    if (privileges) {
        editor->setPage(UserEditor::ObjectPage);
    }
    connect(editor, &UserEditor::userSaved, this, [this](const QUuid &connection) {
        if (m_objectList->userList()->connectionId() == connection) {
            m_objectList->userList()->refresh();
        }
    });
    addEditorTab(editor);
    m_tabs->setTabIcon(m_tabs->indexOf(editor), icon(QStringLiteral("sqlnav-user")));
}

void MainWindow::openStructureSync()
{
    // Finestra non modale: se è già aperta si porta in primo piano.
    if (auto *existing = findChild<StructureSyncDialog *>(QString(), Qt::FindDirectChildrenOnly)) {
        existing->show();
        existing->raise();
        existing->activateWindow();
        return;
    }
    auto *dialog = new StructureSyncDialog(m_manager, this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    // Origine proposta: la connessione e il database selezionati nel navigatore.
    const QUuid id = m_navigator->currentConnection();
    if (!id.isNull()) {
        dialog->setSource(id, m_navigator->currentDatabase(), m_navigator->currentSchema());
    }
    connect(dialog, &StructureSyncDialog::openInQueryEditor, this, [this](const QUuid &connection, const QString &database, const QString &sql) {
        if (QueryView *view = openQuery(connection, database)) {
            view->setText(sql);
        }
        activateWindow();
    });
    dialog->show();
}

void MainWindow::openServerMonitor(Engine family)
{
    for (int i = 0; i < m_tabs->count(); ++i) {
        auto *monitor = qobject_cast<ServerMonitorView *>(m_tabs->widget(i));
        if (monitor && monitor->family() == family) {
            m_tabs->setCurrentIndex(i);
            return;
        }
    }
    // Si spunta la connessione selezionata nel navigatore, se è aperta e della famiglia.
    const QUuid current = m_navigator->currentConnection();
    const Engine engine = m_manager->engine(current);
    const bool same = family == Engine::PostgreSQL ? engine == Engine::PostgreSQL : isMySqlFamily(engine);
    auto *monitor = new ServerMonitorView(m_manager, family, !current.isNull() && same && m_manager->isOpen(current) ? current : QUuid(), m_tabs);
    const int index = m_tabs->addTab(monitor, icon(QStringLiteral("sqlnav-server-monitor")), monitor->title());
    connect(monitor, &ServerMonitorView::statusChanged, this, [this, monitor] {
        if (m_tabs->currentWidget() == monitor) {
            updateStatusBar();
        }
    });
    m_tabs->setCurrentIndex(index);
}

void MainWindow::addEditorTab(EditorTab *view)
{
    const int index = m_tabs->addTab(view, QIcon::fromTheme(QStringLiteral("document-edit")), view->title());
    m_tabs->setTabToolTip(index, view->title());
    connect(view, &EditorTab::titleChanged, this, [this, view] {
        const int i = m_tabs->indexOf(view);
        if (i >= 0) {
            m_tabs->setTabText(i, view->title());
            m_tabs->setTabToolTip(i, view->title());
        }
    });
    connect(view, &EditorTab::statusChanged, this, [this, view] {
        if (m_tabs->currentWidget() == view) {
            updateStatusBar();
        }
    });
    connect(view, &EditorTab::saved, this, [this](const QUuid &connection, const ObjectRef &object, const ObjectRef &previous) {
        // Elenchi degli oggetti e DDL nel pannello informazioni.
        const bool pg = m_manager->engine(connection) == Engine::PostgreSQL;
        m_manager->loadObjects(connection, object.database, pg ? object.schema : QString(), true);
        if (!previous.name.isEmpty() && (previous.database != object.database || previous.schema != object.schema)) {
            m_manager->loadObjects(connection, previous.database, pg ? previous.schema : QString(), true);
        }
        m_shownObject.reset();
        updateInfoPane();
        // Le schede dati della tabella rileggono le colonne.
        for (DataView *data : dataViews()) {
            if (data->connectionId() == connection && data->object().database == object.database && data->object().schema == object.schema
                && data->object().name == object.name && !data->hasChanges()) {
                data->reload();
            }
        }
    });
    m_tabs->setCurrentIndex(index);
}

void MainWindow::closeTab(int index)
{
    QWidget *w = m_tabs->widget(index);
    if (auto *view = qobject_cast<DataView *>(w)) {
        if (!view->confirmDiscard()) {
            return;
        }
    } else if (auto *query = qobject_cast<QueryView *>(w)) {
        if (!query->confirmClose()) {
            return;
        }
    } else if (auto *designer = qobject_cast<EditorTab *>(w)) {
        if (!designer->confirmDiscard()) {
            return;
        }
    } else if (qobject_cast<ServerMonitorView *>(w)) {
        // niente da salvare
    } else {
        return;
    }
    m_tabs->removeTab(index);
    w->deleteLater();
}

EditorTab *MainWindow::currentEditorTab() const
{
    return qobject_cast<EditorTab *>(m_tabs->currentWidget());
}

QList<EditorTab *> MainWindow::editorTabs() const
{
    QList<EditorTab *> views;
    for (int i = 0; i < m_tabs->count(); ++i) {
        if (auto *view = qobject_cast<EditorTab *>(m_tabs->widget(i))) {
            views.append(view);
        }
    }
    return views;
}

QueryView *MainWindow::currentQueryView() const
{
    return qobject_cast<QueryView *>(m_tabs->currentWidget());
}

QList<QueryView *> MainWindow::queryViews() const
{
    QList<QueryView *> views;
    for (int i = 0; i < m_tabs->count(); ++i) {
        if (auto *view = qobject_cast<QueryView *>(m_tabs->widget(i))) {
            views.append(view);
        }
    }
    return views;
}

DataView *MainWindow::currentDataView() const
{
    return qobject_cast<DataView *>(m_tabs->currentWidget());
}

QList<DataView *> MainWindow::dataViews() const
{
    QList<DataView *> views;
    for (int i = 0; i < m_tabs->count(); ++i) {
        if (auto *view = qobject_cast<DataView *>(m_tabs->widget(i))) {
            views.append(view);
        }
    }
    return views;
}

void MainWindow::copy()
{
    if (DataView *view = currentDataView()) {
        view->copySelection();
    }
}

// --- Scheda Oggetti e pannello informazioni -------------------------------------

void MainWindow::setCategory(ObjectCategory category)
{
    const ObjectCategory toolbar = category == ObjectCategory::Triggers ? ObjectCategory::Others : category;
    for (const auto &c : kCategoryActions) {
        if (c.category == toolbar) {
            actionCollection()->action(QString::fromLatin1(c.action))->setChecked(true);
        }
    }
    m_objectList->setCategory(toolbar);
}

void MainWindow::syncObjectList()
{
    const QUuid id = m_navigator->currentConnection();
    const QString db = m_navigator->currentDatabase();
    const QString schema = m_navigator->currentSchema();
    const bool needSchema = !id.isNull() && !db.isEmpty() && schema.isEmpty() && m_manager->hasSchemas(id);
    m_objectList->setContainer(id, db, schema, needSchema);
    if (const auto category = m_navigator->currentCategory()) {
        setCategory(*category);
    }
    if (const auto object = m_navigator->currentObject()) {
        m_objectList->selectObject(*object);
    }
}

void MainWindow::importConnections()
{
    const QStringList filters{i18n("Connection files (*.json *.ncx)"),
                              connectionFileFilter(ConnectionFileFormat::SQLNav),
                              connectionFileFilter(ConnectionFileFormat::Navicat),
                              i18n("All files (*)")};
    const QString file = QFileDialog::getOpenFileName(this, i18n("Import Connections"), QDir::homePath(), filters.join(QStringLiteral(";;")));
    if (file.isEmpty()) {
        return;
    }
    QString error;
    ConnectionFileContent content;
    if (!readConnectionFile(file, &content, &error)) {
        KMessageBox::error(this, i18n("Cannot import the connections:\n%1", error));
        return;
    }
    if (content.entries.isEmpty()) {
        KMessageBox::errorList(this, i18n("The file has no connections that can be imported."), content.notes, i18n("Import Connections"));
        return;
    }
    const bool passwords = std::any_of(content.entries.cbegin(), content.entries.cend(), [](const ConnectionEntry &e) {
        return !e.secrets.password.isEmpty() || !e.secrets.sshSecret.isEmpty();
    });
    const auto finished = [this, count = content.entries.size(), notes = content.notes, passwords](int failed) {
        QStringList text{i18np("%1 connection imported.", "%1 connections imported.", count)};
        if (failed > 0) {
            text.append(i18np("%1 password could not be saved in the system keychain: enter it by editing the connection.",
                              "%1 passwords could not be saved in the system keychain: enter them by editing each connection.",
                              failed));
        } else if (passwords) {
            text.append(i18n("The imported passwords were saved in the system keychain."));
        } else {
            text.append(i18n("No password was imported: enter them by editing each connection."));
        }
        KMessageBox::informationList(this, text.join(QLatin1Char('\n')), notes, i18n("Import Connections"));
    };
    if (!m_manager->importConnections(content.entries, finished, &error)) {
        KMessageBox::error(this, i18n("Cannot import the connections:\n%1", error));
    }
}

void MainWindow::exportConnections()
{
    if (m_manager->store()->profiles().isEmpty()) {
        KMessageBox::information(this, i18n("There are no connections to export."));
        return;
    }
    ConnectionExportDialog options(this);
    if (options.exec() != QDialog::Accepted) {
        return;
    }
    const ConnectionFileFormat format = options.format();
    const bool passwords = options.includePasswords();

    // Con il suffisso predefinito la conferma di sovrascrittura vale per il nome finale.
    const QString suffix = connectionFileSuffix(format);
    QFileDialog dialog(this, i18n("Export Connections"), QDir::homePath(), connectionFileFilter(format));
    dialog.setAcceptMode(QFileDialog::AcceptSave);
    dialog.setDefaultSuffix(suffix);
    dialog.selectFile(QStringLiteral("sqlnav-connections.") + suffix);
    if (dialog.exec() != QDialog::Accepted || dialog.selectedFiles().isEmpty()) {
        return;
    }
    const QString file = dialog.selectedFiles().constFirst();

    m_manager->collectConnections(passwords, [this, file, format, passwords](const QList<ConnectionEntry> &entries, int missing) {
        QString error;
        if (!writeConnectionFile(file, format, entries, passwords, &error)) {
            KMessageBox::error(this, i18n("Cannot export the connections:\n%1", error));
            return;
        }
        if (missing > 0) {
            KMessageBox::information(this,
                                     i18np("Connections exported. The saved password of %1 connection is empty or could not be read from the system keychain, and is not in the file.",
                                           "Connections exported. The saved passwords of %1 connections are empty or could not be read from the system keychain, and are not in the file.",
                                           missing),
                                     i18n("Export Connections"));
        }
        statusBar()->showMessage(passwords ? i18n("Connections exported to %1 (with passwords).", file)
                                           : i18n("Connections exported to %1 (without passwords).", file),
                                 5000);
    });
}

void MainWindow::autoConnect()
{
    for (const auto &p : m_manager->store()->profiles()) {
        if (p.autoConnect) {
            m_manager->open(p.id, this);
        }
    }
}

// --- Stato dell'interfaccia --------------------------------------------------

void MainWindow::updateActions()
{
    const QUuid id = m_navigator->currentConnection();
    const bool hasConnection = !id.isNull();
    const auto state = m_manager->info(id).state;
    KActionCollection *ac = actionCollection();
    ac->action(QStringLiteral("open_connection"))->setEnabled(hasConnection && state == ConnectionManager::State::Closed);
    // Durante l'apertura la stessa azione annulla il tentativo.
    QAction *closeAction = ac->action(QStringLiteral("close_connection"));
    const bool opening = hasConnection && state == ConnectionManager::State::Opening;
    closeAction->setEnabled(hasConnection && state != ConnectionManager::State::Closed);
    closeAction->setText(opening ? i18n("Cancel Connection") : i18n("Close Connection"));
    closeAction->setIcon(QIcon::fromTheme(opening ? QStringLiteral("process-stop") : QStringLiteral("network-disconnect")));
    ac->action(QStringLiteral("refresh_connection"))->setEnabled((hasConnection && state == ConnectionManager::State::Open) || currentDataView());
    ac->action(QStringLiteral("file_close"))->setEnabled(m_tabs->currentWidget() != m_objectList);
    const bool open = hasConnection && state == ConnectionManager::State::Open;
    ac->action(QStringLiteral("execute_sql_file"))->setEnabled(open);
    const ObjectContext ctx = objectContext();
    const auto isTable = [](const ObjectRef &o) {
        return o.kind == ObjectKind::Table;
    };
    // Database o schema interi, oppure solo tabelle.
    const bool dumpable = open && !ctx.database.isEmpty() && std::all_of(ctx.objects.cbegin(), ctx.objects.cend(), isTable);
    ac->action(QStringLiteral("dump_sql_structure_data"))->setEnabled(dumpable);
    ac->action(QStringLiteral("dump_sql_structure"))->setEnabled(dumpable);
    // Export: tabelle e viste di un database (PostgreSQL: di uno schema).
    const auto isData = [](const ObjectRef &o) {
        return o.kind == ObjectKind::Table || o.kind == ObjectKind::View || o.kind == ObjectKind::MaterializedView;
    };
    const bool needsSchema = open && m_manager->hasSchemas(ctx.id);
    const bool oneTable = ctx.objects.isEmpty() || (ctx.objects.size() == 1 && isTable(ctx.objects.first()));
    ac->action(QStringLiteral("import_wizard"))->setEnabled(open && !ctx.database.isEmpty() && (!needsSchema || !ctx.schema.isEmpty()) && oneTable);
    ac->action(QStringLiteral("export_wizard"))
        ->setEnabled(open && !ctx.database.isEmpty() && (!needsSchema || !ctx.schema.isEmpty()) && std::all_of(ctx.objects.cbegin(), ctx.objects.cend(), isData));
    // Apri: tabelle e viste selezionate (testo secondo il primo tipo).
    QAction *openObject = ac->action(QStringLiteral("open_object"));
    const qsizetype openable = std::count_if(ctx.objects.cbegin(), ctx.objects.cend(), isData);
    const bool firstTable = openable == 0 || isTable(*std::find_if(ctx.objects.cbegin(), ctx.objects.cend(), isData));
    openObject->setText(openable > 1 ? (firstTable ? i18n("Open Tables") : i18n("Open Views")) : (firstTable ? i18n("Open Table") : i18n("Open View")));
    openObject->setEnabled(open && openable > 0);
    const auto object = ctx.objects.size() == 1 ? std::optional<ObjectRef>(ctx.objects.first()) : std::nullopt;
    QAction *design = ac->action(QStringLiteral("design_object"));
    bool designable = false;
    if (object) {
        switch (object->kind) {
        case ObjectKind::Table:
            design->setText(i18n("Design Table"));
            designable = true;
            break;
        case ObjectKind::View:
        case ObjectKind::MaterializedView:
            design->setText(i18n("Design View"));
            designable = true;
            break;
        case ObjectKind::Function:
            design->setText(i18n("Edit Function"));
            designable = true;
            break;
        case ObjectKind::Procedure:
            design->setText(i18n("Edit Procedure"));
            designable = true;
            break;
        default:
            break;
        }
    }
    design->setEnabled(open && designable);
    // Elimina: testo secondo il tipo (uno solo o tutti dello stesso tipo).
    QAction *remove = ac->action(QStringLiteral("delete_object"));
    const Engine engine = hasConnection ? m_manager->engine(id) : Engine::SQLite;
    const bool deletable = open && !ctx.objects.isEmpty() && std::all_of(ctx.objects.cbegin(), ctx.objects.cend(), [engine](const ObjectRef &o) {
                               return !dropObjectSql(engine, o).isEmpty();
                           });
    auto kindOf = [](ObjectKind k) {
        return k == ObjectKind::MaterializedView ? ObjectKind::View : k;
    };
    const bool sameKind = !ctx.objects.isEmpty() && std::all_of(ctx.objects.cbegin(), ctx.objects.cend(), [&](const ObjectRef &o) {
        return kindOf(o.kind) == kindOf(ctx.objects.first().kind);
    });
    const bool many = ctx.objects.size() > 1;
    QString removeText = i18n("Delete Objects");
    if (ctx.objects.isEmpty() || sameKind) {
        switch (ctx.objects.isEmpty() ? ObjectKind::Table : kindOf(ctx.objects.first().kind)) {
        case ObjectKind::Table:
            removeText = many ? i18n("Delete Tables") : i18n("Delete Table");
            break;
        case ObjectKind::View:
            removeText = many ? i18n("Delete Views") : i18n("Delete View");
            break;
        case ObjectKind::Function:
            removeText = many ? i18n("Delete Functions") : i18n("Delete Function");
            break;
        case ObjectKind::Procedure:
            removeText = many ? i18n("Delete Procedures") : i18n("Delete Procedure");
            break;
        default:
            break;
        }
    }
    remove->setText(removeText);
    remove->setEnabled(deletable);
    QAction *empty = ac->action(QStringLiteral("empty_table"));
    empty->setText(many ? i18n("Empty Tables") : i18n("Empty Table"));
    empty->setEnabled(open && !ctx.objects.isEmpty() && std::all_of(ctx.objects.cbegin(), ctx.objects.cend(), isTable));
    const bool inDatabase = open && !m_navigator->currentDatabase().isEmpty();
    const bool routines = hasConnection && m_manager->engine(id) != Engine::SQLite;
    const bool serverDatabases = open && DatabaseAdmin::supports(engine);
    const bool ownDatabase = serverDatabases && inDatabase && !DatabaseAdmin::isSystem(engine, m_navigator->currentDatabase());
    ac->action(QStringLiteral("new_database"))->setEnabled(serverDatabases);
    ac->action(QStringLiteral("edit_database"))->setEnabled(ownDatabase);
    ac->action(QStringLiteral("delete_database"))->setEnabled(ownDatabase);
    ac->action(QStringLiteral("new_table"))->setEnabled(inDatabase);
    ac->action(QStringLiteral("new_view"))->setEnabled(inDatabase);
    ac->action(QStringLiteral("new_function"))->setEnabled(inDatabase && routines);
    ac->action(QStringLiteral("new_procedure"))->setEnabled(inDatabase && routines);
    for (const char *name : {"edit_connection", "duplicate_connection", "delete_connection"}) {
        ac->action(QString::fromLatin1(name))->setEnabled(hasConnection && state != ConnectionManager::State::Opening);
    }
}

QString MainWindow::connectionInfoHtml(const QUuid &id) const
{
    const ConnectionProfile *p = m_manager->store()->find(id);
    if (!p) {
        return placeholderHtml(i18n("Select an object to see its properties."));
    }
    const auto info = m_manager->info(id);
    QString state;
    switch (info.state) {
    case ConnectionManager::State::Closed:
        state = i18n("Closed");
        break;
    case ConnectionManager::State::Opening:
        state = i18n("Connecting…");
        break;
    case ConnectionManager::State::Open:
        state = i18n("Open");
        break;
    }

    QString html = QStringLiteral("<h3>%1</h3><table>").arg(p->name.toHtmlEscaped());
    html += row(i18n("Type"), engineDisplayName(p->engine));
    html += row(i18n("State"), state);
    if (p->environment != Environment::None) {
        html += QStringLiteral("<tr><td style='padding-right:8px; color:%INACTIVE%'>%1</td><td><span style='color:%2'>&#9632;</span> %3</td></tr>").replace(QStringLiteral("%INACTIVE%"), semanticColorName(SemanticColor::Inactive))
                    .arg(i18n("Environment").toHtmlEscaped(), environmentColor(p->environment).name(), environmentName(p->environment).toHtmlEscaped());
    }
    if (isNetworkEngine(p->engine)) {
        html += row(i18n("Host"), p->socketPath.isEmpty() ? QStringLiteral("%1:%2").arg(p->host).arg(p->effectivePort()) : p->socketPath);
        html += row(i18n("User"), p->user);
        if (p->ssh.enabled) {
            html += row(i18n("SSH tunnel"), QStringLiteral("%1@%2:%3").arg(p->ssh.user, p->ssh.host).arg(p->ssh.port));
        }
    } else {
        html += row(i18n("File"), p->sqliteFile);
    }
    if (info.state == ConnectionManager::State::Open) {
        html += row(i18n("Server version"), info.serverVersion);
        if (isNetworkEngine(p->engine)) {
            html += row(i18n("Encryption"), info.tls.isEmpty() ? i18n("None") : info.tls);
        }
        html += row(i18n("Databases"), QString::number(info.databases.size()));
    }
    html += QStringLiteral("</table>");
    if (info.state == ConnectionManager::State::Closed && !info.lastError.isEmpty()) {
        html += QStringLiteral("<p style='color:%1'>%2</p>").arg(semanticColorName(SemanticColor::Negative), info.lastError.toHtmlEscaped());
    }
    return html;
}

void MainWindow::updateInfoPane()
{
    const QUuid id = m_navigator->currentConnection();
    const auto object = m_infoFromList ? m_objectList->currentObject() : m_navigator->currentObject();
    if (object && !id.isNull()) {
        showObjectInfo(id, *object);
        return;
    }
    m_shownObject.reset();
    ++m_ddlRequest; // scarta un DDL ancora in arrivo
    m_infoPane->clearDdl();

    const QString db = m_navigator->currentDatabase();
    if (db.isEmpty() || !m_manager->isOpen(id)) {
        m_infoPane->setGeneral(connectionInfoHtml(id), !m_manager->store()->find(id));
        return;
    }
    // Database o schema: nome, connessione e conteggio degli oggetti caricati.
    const QString schema = m_navigator->currentSchema();
    const ConnectionProfile *p = m_manager->store()->find(id);
    QString html = QStringLiteral("<h3>%1</h3><table>").arg((schema.isEmpty() ? db : schema).toHtmlEscaped());
    html += row(i18n("Type"), schema.isEmpty() ? i18nc("object type", "Database") : i18nc("object type", "Schema"));
    if (!schema.isEmpty()) {
        html += row(i18n("Database"), db);
    }
    if (p) {
        html += row(i18nc("object property", "Connection"), p->name);
    }
    const bool needSchema = schema.isEmpty() && m_manager->hasSchemas(id);
    if (needSchema && m_manager->schemasState(id, db) == ConnectionManager::LoadState::Loaded) {
        html += row(i18nc("object property", "Schemas"), QString::number(m_manager->schemas(id, db).size()));
    }
    if (!needSchema && m_manager->objectsState(id, db, schema) == ConnectionManager::LoadState::Loaded) {
        QMap<int, int> counts;
        for (const ObjectInfo &o : m_manager->objects(id, db, schema)) {
            ++counts[int(o.ref.kind)];
        }
        for (ObjectKind kind : m_manager->objectKinds(id)) {
            html += row(objectKindName(kind), QString::number(counts.value(int(kind))));
        }
    }
    html += QStringLiteral("</table>");
    m_infoPane->setGeneral(html);
}

void MainWindow::showObjectInfo(const QUuid &id, const ObjectRef &object)
{
    // Proprietà dalla cache del catalogo.
    ObjectInfo info;
    info.ref = object;
    for (const ObjectInfo &o : m_manager->objects(id, object.database, object.schema)) {
        if (o.ref == object) {
            info = o;
            break;
        }
    }
    QString html = QStringLiteral("<h3>%1</h3><table>").arg(object.displayName().toHtmlEscaped());
    html += row(i18n("Type"), objectKindName(object.kind));
    html += row(i18n("Database"), object.database);
    if (!object.schema.isEmpty()) {
        html += row(i18nc("object type", "Schema"), object.schema);
    }
    for (const auto &[key, value] : std::as_const(info.properties)) {
        const QString text = formatProperty(key, value);
        if (!text.isEmpty() && key != QLatin1String("arguments")) {
            html += row(propertyLabel(key), text);
        }
    }
    html += QStringLiteral("</table>");
    m_infoPane->setGeneral(html);

    // DDL: solo se l'oggetto è cambiato.
    if (m_shownObject && *m_shownObject == object && m_shownId == id) {
        return;
    }
    m_shownId = id;
    m_shownObject = object;
    const quint64 request = ++m_ddlRequest;
    const ConnectionProfile *p = m_manager->store()->find(id);
    const Engine engine = p ? p->engine : Engine::SQLite;
    m_infoPane->setDdlLoading();
    m_manager->fetchDdl(id, object, this, [this, request, engine](const QString &ddl, const QString &error) {
        if (request != m_ddlRequest) {
            return; // nel frattempo è stato selezionato altro
        }
        if (!error.isEmpty()) {
            m_infoPane->setDdlError(error);
        } else {
            m_infoPane->setDdl(ddl, engine);
        }
    });
}

void MainWindow::updateStatusBar()
{
    if (DataView *view = currentDataView()) {
        m_statusLabel->setText(view->statusText());
        return;
    }
    if (QueryView *view = currentQueryView(); view && !view->statusText().isEmpty()) {
        m_statusLabel->setText(view->statusText());
        return;
    }
    if (EditorTab *view = currentEditorTab()) {
        m_statusLabel->setText(view->statusText());
        return;
    }
    if (auto *monitor = qobject_cast<ServerMonitorView *>(m_tabs->currentWidget())) {
        m_statusLabel->setText(monitor->statusText());
        return;
    }
    const auto &profiles = m_manager->store()->profiles();
    int open = 0;
    QStringList opening;
    for (const auto &p : profiles) {
        if (m_manager->isOpen(p.id)) {
            ++open;
        } else if (m_manager->info(p.id).state == ConnectionManager::State::Opening) {
            opening.append(p.name);
        }
    }
    if (profiles.isEmpty()) {
        m_statusLabel->setText(i18n("No connections. Use File ▸ New Connection to add one."));
    } else {
        m_statusLabel->setText(i18np("%1 connection", "%1 connections", profiles.size()) + QStringLiteral(", ") + i18np("%1 open", "%1 open", open));
    }
    if (!opening.isEmpty()) {
        m_statusLabel->setText(m_statusLabel->text() + QStringLiteral(" — ")
                               + i18n("Connecting to %1… (Connection ▸ Cancel Connection to stop)", opening.join(QStringLiteral(", "))));
    }
}

void MainWindow::executeSqlFile()
{
    const QUuid id = m_navigator->currentConnection();
    if (id.isNull() || !m_manager->isOpen(id)) {
        KMessageBox::information(this, i18n("Select an open connection first."));
        return;
    }
    QString database = m_navigator->currentDatabase();
    if (database.isEmpty() && m_manager->engine(id) == Engine::PostgreSQL) {
        if (const ConnectionProfile *p = m_manager->store()->find(id)) {
            database = p->initialDatabase;
        }
    }
    auto *dialog = new ExecuteSqlFileDialog(m_manager, id, database, this);
    connect(dialog, &ExecuteSqlFileDialog::executed, this, [this](const QUuid &connection, const QString &db) {
        // Il file può aver creato o eliminato oggetti (anche database).
        if (db.isEmpty()) {
            m_manager->refresh(connection);
        } else {
            m_manager->refreshDatabase(connection, db);
        }
    });
    dialog->show();
}

void MainWindow::dumpSql(bool structureOnly)
{
    const QUuid id = m_navigator->currentConnection();
    const QString database = m_navigator->currentDatabase();
    if (id.isNull() || database.isEmpty() || !m_manager->isOpen(id)) {
        return;
    }
    const ObjectContext ctx = objectContext();
    QStringList schemas;
    if (!ctx.schema.isEmpty()) {
        schemas.append(ctx.schema);
    }
    QStringList tables;
    for (const ObjectRef &object : ctx.objects) {
        if (object.kind != ObjectKind::Table) {
            return;
        }
        tables.append(object.name);
    }
    DumpDialog::dump(this, m_manager, id, database, schemas, tables, structureOnly);
}

void MainWindow::exportWizard()
{
    const ObjectContext ctx = objectContext();
    if (ctx.database.isEmpty() || !m_manager->isOpen(ctx.id)) {
        return;
    }
    const QList<ObjectRef> selected = ctx.objects;
    withObjects(ctx.id, ctx.database, ctx.schema, [this, ctx, selected] {
        ExportWizard::exportData(this, m_manager, ctx.id, ctx.database, ctx.schema, selected);
    });
}

void MainWindow::importWizard()
{
    const ObjectContext ctx = objectContext();
    if (ctx.database.isEmpty() || !m_manager->isOpen(ctx.id)) {
        return;
    }
    const QString target = ctx.objects.size() == 1 ? ctx.objects.first().name : QString();
    withObjects(ctx.id, ctx.database, ctx.schema, [this, ctx, target] {
        ImportWizard::importData(this, m_manager, ctx.id, ctx.database, ctx.schema, target);
    });
}

void MainWindow::withObjects(const QUuid &id, const QString &database, const QString &schema, std::function<void()> open)
{
    if (m_manager->objectsState(id, database, schema) == ConnectionManager::LoadState::Loaded) {
        open();
        return;
    }
    // Elenco degli oggetti non ancora letto: si apre appena arriva.
    auto *pending = new QObject(this);
    connect(m_manager, &ConnectionManager::objectsChanged, pending, [this, pending, id, database, schema, open](const QUuid &changed, const QString &db, const QString &sc) {
        if (changed != id || db != database || sc != schema) {
            return;
        }
        const auto state = m_manager->objectsState(id, database, schema);
        if (state == ConnectionManager::LoadState::Loading) {
            return;
        }
        disconnect(m_manager, nullptr, pending, nullptr);
        pending->deleteLater();
        open();
    });
    m_manager->loadObjects(id, database, schema);
}

void MainWindow::tablesDropped(const QUuid &source, const QList<ObjectRef> &tables, const QUuid &target, const QString &database, const QString &schema)
{
    if (tables.isEmpty()) {
        return;
    }
    QMenu menu(this);
    menu.setObjectName(QStringLiteral("copy_tables_menu"));
    const QString where = schema.isEmpty() ? database : database + QStringLiteral(" › ") + schema;
    menu.addSection(i18np("Copy %1 table to %2", "Copy %1 tables to %2", tables.size(), where));
    QAction *both = menu.addAction(QIcon::fromTheme(QStringLiteral("edit-copy")), i18n("Copy Structure and Data"));
    QAction *structure = menu.addAction(i18n("Copy Structure Only"));
    menu.addSeparator();
    menu.addAction(QIcon::fromTheme(QStringLiteral("dialog-cancel")), i18n("Cancel"));
    QAction *chosen = menu.exec(QCursor::pos());
    if (chosen != both && chosen != structure) {
        return;
    }
    TableCopyDialog::copy(this, m_manager, source, tables, target, database, schema, chosen == both);
}

void MainWindow::showContextMenu(const QPoint &globalPos, bool fromList)
{
    if (m_contextFromList != fromList) {
        m_contextFromList = fromList;
        updateActions();
    }
    KActionCollection *ac = actionCollection();
    QMenu menu(this);
    const auto kind = m_navigator->currentKind();
    const ObjectContext ctx = objectContext();
    if ((fromList || kind != Navigator::Kind::Connection) && !ctx.database.isEmpty()) {
        const bool open = m_manager->isOpen(ctx.id);
        bool tablesOnly = !ctx.objects.isEmpty();
        for (const ObjectRef &o : ctx.objects) {
            tablesOnly = tablesOnly && o.kind == ObjectKind::Table;
        }
        if (QAction *openObject = ac->action(QStringLiteral("open_object")); openObject->isEnabled()) {
            menu.addAction(openObject);
        }
        if (!ctx.objects.isEmpty()) {
            if (ac->action(QStringLiteral("design_object"))->isEnabled()) {
                menu.addAction(ac->action(QStringLiteral("design_object")));
            }
            menu.addSeparator();
        }
        QMenu *newMenu = menu.addMenu(QIcon::fromTheme(QStringLiteral("list-add")), i18n("New"));
        for (const char *name : {"new_table", "new_view", "new_function", "new_procedure"}) {
            if (QAction *a = ac->action(QString::fromLatin1(name)); a->isEnabled()) {
                newMenu->addAction(a);
            }
        }
        if (!ctx.objects.isEmpty()) {
            menu.addAction(ac->action(QStringLiteral("delete_object")));
            if (tablesOnly) {
                menu.addAction(ac->action(QStringLiteral("empty_table")));
                QMenu *duplicate = menu.addMenu(QIcon::fromTheme(QStringLiteral("edit-copy")), ctx.objects.size() > 1 ? i18n("Duplicate Tables") : i18n("Duplicate Table"));
                duplicate->addAction(i18n("Structure and Data"), this, [this] {
                    duplicateTables(true);
                });
                duplicate->addAction(i18n("Structure Only"), this, [this] {
                    duplicateTables(false);
                });
                duplicate->setEnabled(open);
            }
        }
        menu.addSeparator();
        if (!fromList && kind == Navigator::Kind::Database && DatabaseAdmin::supports(m_manager->engine(ctx.id))) {
            for (const char *name : {"edit_database", "new_database", "delete_database"}) {
                menu.addAction(ac->action(QString::fromLatin1(name)));
            }
            menu.addSeparator();
        }
        menu.addAction(ac->action(QStringLiteral("new_query")));
        menu.addSeparator();
        menu.addAction(ac->action(QStringLiteral("execute_sql_file")));
        QMenu *dumpMenu = menu.addMenu(icon(QStringLiteral("sqlnav-dump-sql")), i18n("Dump SQL File"));
        for (const char *name : {"dump_sql_structure_data", "dump_sql_structure"}) {
            QAction *a = ac->action(QString::fromLatin1(name));
            dumpMenu->addAction(a->icon(), a->iconText(), a, &QAction::trigger)->setEnabled(a->isEnabled());
        }
        dumpMenu->setEnabled(ac->action(QStringLiteral("dump_sql_structure"))->isEnabled());
        for (const char *name : {"import_wizard", "export_wizard"}) {
            if (QAction *a = ac->action(QString::fromLatin1(name)); a->isEnabled()) {
                menu.addAction(a);
            }
        }
        menu.addSeparator();
        menu.addAction(ac->action(QStringLiteral("refresh_connection")));
        menu.exec(globalPos);
        return;
    }
    if (fromList) {
        return; // lista senza database: niente da proporre
    }
    if (!m_navigator->currentConnection().isNull()) {
        for (const char *name : {"open_connection", "close_connection"}) {
            menu.addAction(ac->action(QString::fromLatin1(name)));
        }
        menu.addSeparator();
        for (const char *name : {"new_connection", "edit_connection", "duplicate_connection", "delete_connection"}) {
            menu.addAction(ac->action(QString::fromLatin1(name)));
        }
        menu.addSeparator();
        if (DatabaseAdmin::supports(m_manager->engine(m_navigator->currentConnection()))) {
            menu.addAction(ac->action(QStringLiteral("new_database")));
        }
        for (const char *name : {"new_query", "execute_sql_file", "refresh_connection"}) {
            menu.addAction(ac->action(QString::fromLatin1(name)));
        }
    } else {
        menu.addAction(ac->action(QStringLiteral("new_connection")));
    }
    menu.exec(globalPos);
}

// --- Database del server -----------------------------------------------------

void MainWindow::newDatabase()
{
    const QUuid id = m_navigator->currentConnection();
    if (!actionCollection()->action(QStringLiteral("new_database"))->isEnabled()) {
        return;
    }
    DatabaseDialog dialog(m_manager, id, QString(), this);
    if (dialog.exec() == QDialog::Accepted) {
        m_navigator->selectDatabase(id, dialog.properties().name);
    }
}

void MainWindow::editDatabase()
{
    const QUuid id = m_navigator->currentConnection();
    const QString database = m_navigator->currentDatabase();
    if (!actionCollection()->action(QStringLiteral("edit_database"))->isEnabled()) {
        return;
    }
    DatabaseDialog dialog(m_manager, id, database, this);
    dialog.setBeforeRename([this, id, database] {
        // Le schede del database si chiudono: prima si salvano le modifiche.
        for (DataView *view : dataViews()) {
            if (view->connectionId() == id && view->object().database == database && view->hasChanges()) {
                m_tabs->setCurrentWidget(view);
                if (!view->confirmDiscard()) {
                    return false;
                }
            }
        }
        for (EditorTab *view : editorTabs()) {
            if (view->connectionId() == id && view->object().database == database && view->hasChanges()) {
                m_tabs->setCurrentWidget(view);
                if (!view->confirmDiscard()) {
                    return false;
                }
            }
        }
        return true;
    });
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    const QString name = dialog.properties().name;
    if (name != database) {
        closeDatabaseTabs(id, database);
        for (QueryView *view : queryViews()) {
            if (view->connectionId() == id && view->database() == database) {
                view->setConnection(id, name);
            }
        }
    }
    m_navigator->selectDatabase(id, name);
}

void MainWindow::deleteDatabase()
{
    const QUuid id = m_navigator->currentConnection();
    const QString database = m_navigator->currentDatabase();
    if (!actionCollection()->action(QStringLiteral("delete_database"))->isEnabled()) {
        return;
    }
    const QString title = i18nc("@title:window", "Delete Database");
    if (m_manager->isConnectedDatabase(id, database)) {
        KMessageBox::error(this,
                           i18n("The connection uses the database \"%1\", so the server does not allow deleting it.\n\n"
                                "Set another database in the connection properties, then try again.",
                                database),
                           title);
        return;
    }
    const ConnectionProfile *p = m_manager->store()->find(id);
    if (KMessageBox::warningContinueCancel(this,
                                           i18n("Delete the database \"%1\" from %2?\n\nAll its tables and data are deleted. This cannot be undone.",
                                                database,
                                                p ? p->name : QString()),
                                           title,
                                           KStandardGuiItem::del(),
                                           KStandardGuiItem::cancel(),
                                           QString(),
                                           KMessageBox::Dangerous)
        != KMessageBox::Continue) {
        return;
    }
    m_manager->dropDatabase(id, database, this, [this, id, database, title](const DbError &error) {
        if (!error.isEmpty()) {
            KMessageBox::error(this, error.message, title);
            return;
        }
        closeDatabaseTabs(id, database);
        m_navigator->selectConnection(id);
        statusBar()->showMessage(i18n("Database \"%1\" deleted.", database), 5000);
    });
}

void MainWindow::closeDatabaseTabs(const QUuid &id, const QString &database)
{
    for (int i = m_tabs->count() - 1; i >= 0; --i) {
        QWidget *w = m_tabs->widget(i);
        auto *data = qobject_cast<DataView *>(w);
        auto *editor = qobject_cast<EditorTab *>(w);
        if ((data && data->connectionId() == id && data->object().database == database)
            || (editor && editor->connectionId() == id && editor->object().database == database)) {
            m_tabs->removeTab(i);
            w->deleteLater();
        }
    }
}

// --- Oggetti selezionati: elimina, svuota, duplica ---------------------------

MainWindow::ObjectContext MainWindow::objectContext() const
{
    ObjectContext ctx;
    ctx.id = m_navigator->currentConnection();
    ctx.database = m_navigator->currentDatabase();
    ctx.schema = m_navigator->currentSchema();
    ctx.fromList = m_contextFromList && m_tabs->currentWidget() == m_objectList;
    ctx.objects = ctx.fromList ? m_objectList->selectedObjects() : m_navigator->selectedObjects();
    return ctx;
}

namespace
{
/// Righe dell'elenco nelle conferme: "nome (tipo)".
QStringList describe(const QList<ObjectRef> &objects)
{
    QStringList lines;
    for (const ObjectRef &o : objects) {
        lines.append(QStringLiteral("%1 (%2)").arg(o.displayName(), objectKindName(o.kind)));
    }
    return lines;
}

QString containerName(const ObjectRef &o, Engine engine)
{
    return engine == Engine::PostgreSQL ? o.database + QStringLiteral(" › ") + o.schema : o.database;
}

bool sameObject(const ObjectRef &a, const ObjectRef &b)
{
    return a.kind == b.kind && a.database == b.database && a.schema == b.schema && a.name == b.name && a.arguments == b.arguments;
}
} // namespace

void MainWindow::deleteObjects()
{
    const ObjectContext ctx = objectContext();
    if (ctx.objects.isEmpty() || !m_manager->isOpen(ctx.id) || !actionCollection()->action(QStringLiteral("delete_object"))->isEnabled()) {
        return;
    }
    const Engine engine = m_manager->engine(ctx.id);
    const QList<ObjectRef> objects = ctx.objects;
    const QString where = containerName(objects.first(), engine);
    const QString text = i18np("Delete this object from %2?\n\nThis cannot be undone.",
                               "Delete these %1 objects from %2?\n\nThis cannot be undone.",
                               objects.size(),
                               where);
    if (KMessageBox::warningContinueCancelList(this,
                                               text,
                                               describe(objects),
                                               actionCollection()->action(QStringLiteral("delete_object"))->text(),
                                               KStandardGuiItem::del(),
                                               KStandardGuiItem::cancel(),
                                               QString(),
                                               KMessageBox::Dangerous)
        != KMessageBox::Continue) {
        return;
    }
    auto failed = std::make_shared<QList<std::pair<ObjectRef, QString>>>();
    const QUuid id = ctx.id;
    m_manager->run(
        id,
        ctx.database,
        this,
        [objects, failed](Connection *c, DbError *) {
            if (c) {
                dropObjects(c, objects, failed.get());
            }
        },
        [this, id, objects, failed, engine](const DbError &error) {
            // Schede degli oggetti eliminati: chiuse senza chiedere (non c'è
            // più niente da salvare).
            for (const ObjectRef &o : objects) {
                const bool kept = std::any_of(failed->cbegin(), failed->cend(), [&o](const auto &f) {
                    return sameObject(f.first, o);
                });
                if (kept || !error.message.isEmpty()) {
                    continue;
                }
                for (int i = m_tabs->count() - 1; i >= 0; --i) {
                    QWidget *w = m_tabs->widget(i);
                    const ObjectRef *shown = nullptr;
                    QUuid connection;
                    if (auto *data = qobject_cast<DataView *>(w)) {
                        shown = &data->object();
                        connection = data->connectionId();
                    } else if (auto *editor = qobject_cast<EditorTab *>(w)) {
                        shown = &editor->object();
                        connection = editor->connectionId();
                    }
                    if (shown && connection == id && sameObject(*shown, o)) {
                        m_tabs->removeTab(i);
                        w->deleteLater();
                    }
                }
            }
            QSet<std::pair<QString, QString>> containers;
            for (const ObjectRef &o : objects) {
                containers.insert({o.database, engine == Engine::PostgreSQL ? o.schema : QString()});
            }
            for (const auto &[database, schema] : std::as_const(containers)) {
                m_manager->loadObjects(id, database, schema, true);
            }
            m_shownObject.reset();
            updateInfoPane();
            if (!error.message.isEmpty()) {
                KMessageBox::error(this, error.message, i18n("Delete Objects"));
            } else if (!failed->isEmpty()) {
                QStringList lines;
                for (const auto &[o, message] : std::as_const(*failed)) {
                    lines.append(QStringLiteral("%1: %2").arg(o.displayName(), message));
                }
                KMessageBox::errorList(this,
                                       i18np("%1 object was not deleted.", "%1 objects were not deleted.", failed->size()),
                                       lines,
                                       i18n("Delete Objects"));
            }
        });
}

void MainWindow::emptyTables()
{
    const ObjectContext ctx = objectContext();
    if (ctx.objects.isEmpty() || !m_manager->isOpen(ctx.id) || !actionCollection()->action(QStringLiteral("empty_table"))->isEnabled()) {
        return;
    }
    const Engine engine = m_manager->engine(ctx.id);
    const QList<ObjectRef> tables = ctx.objects;
    const QString text = i18np("Delete all records of this table in %2?\n\nThe structure is kept. This cannot be undone.",
                               "Delete all records of these %1 tables in %2?\n\nThe structure is kept. This cannot be undone.",
                               tables.size(),
                               containerName(tables.first(), engine));
    QStringList names;
    for (const ObjectRef &t : tables) {
        names.append(t.displayName());
    }
    const QString title = actionCollection()->action(QStringLiteral("empty_table"))->text();
    if (KMessageBox::warningContinueCancelList(this,
                                               text,
                                               names,
                                               title,
                                               KGuiItem(title, QStringLiteral("edit-clear")),
                                               KStandardGuiItem::cancel(),
                                               QString(),
                                               KMessageBox::Dangerous)
        != KMessageBox::Continue) {
        return;
    }
    auto failed = std::make_shared<QList<std::pair<ObjectRef, QString>>>();
    const QUuid id = ctx.id;
    m_manager->run(
        id,
        ctx.database,
        this,
        [tables, failed](Connection *c, DbError *) {
            if (c) {
                Core::emptyTables(c, tables, failed.get());
            }
        },
        [this, id, tables, failed, engine, title](const DbError &error) {
            // Schede dati delle tabelle: si rileggono (se senza modifiche).
            for (DataView *data : dataViews()) {
                for (const ObjectRef &t : tables) {
                    if (data->connectionId() == id && sameObject(data->object(), t) && !data->hasChanges()) {
                        data->reload();
                    }
                }
            }
            m_manager->loadObjects(id, tables.first().database, engine == Engine::PostgreSQL ? tables.first().schema : QString(), true);
            m_shownObject.reset();
            updateInfoPane();
            if (!error.message.isEmpty()) {
                KMessageBox::error(this, error.message, title);
            } else if (!failed->isEmpty()) {
                QStringList lines;
                for (const auto &[o, message] : std::as_const(*failed)) {
                    lines.append(QStringLiteral("%1: %2").arg(o.displayName(), message));
                }
                KMessageBox::errorList(this, i18np("%1 table was not emptied.", "%1 tables were not emptied.", failed->size()), lines, title);
            }
        });
}

void MainWindow::duplicateTables(bool data)
{
    const ObjectContext ctx = objectContext();
    QList<ObjectRef> tables;
    for (const ObjectRef &o : ctx.objects) {
        if (o.kind == ObjectKind::Table) {
            tables.append(o);
        }
    }
    if (tables.isEmpty() || !m_manager->isOpen(ctx.id)) {
        return;
    }
    TableCopyDialog::copy(this, m_manager, ctx.id, tables, ctx.id, tables.first().database, tables.first().schema, data);
}

} // namespace SQLNav::Ui
