// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "ui/mainwindow/mainwindow.h"

#include <KActionCollection>
#include <KActionMenu>
#include <KLazyLocalizedString>
#include <KLocalizedString>
#include <KStandardActions>
#include <KToggleAction>

#include <QActionGroup>
#include <QHeaderView>
#include <QIcon>
#include <QLabel>
#include <QLineEdit>
#include <QSplitter>
#include <QStatusBar>
#include <QTabWidget>
#include <QToolButton>
#include <QTreeView>
#include <QVBoxLayout>

namespace SQLNav::Ui
{

namespace
{
QLabel *placeholderLabel(const QString &text, QWidget *parent)
{
    auto *label = new QLabel(text, parent);
    label->setAlignment(Qt::AlignCenter);
    label->setWordWrap(true);
    label->setEnabled(false); // testo in grigio
    return label;
}
} // namespace

MainWindow::MainWindow(QWidget *parent)
    : KXmlGuiWindow(parent)
{
    setupCentralWidget();
    setupActions();

    m_statusLabel = new QLabel(i18n("No connection open"), this);
    statusBar()->addWidget(m_statusLabel, 1);

    // Crea menu e toolbar da sqlnavui.rc; aggiunge il menu Impostazioni
    // (toolbar, scorciatoie, barra di stato) e salva/ripristina la geometria.
    setupGUI(QSize(1280, 800), Default, QStringLiteral("sqlnavui.rc"));
}

MainWindow::~MainWindow() = default;

void MainWindow::setupCentralWidget()
{
    m_splitter = new QSplitter(Qt::Horizontal, this);
    m_splitter->setChildrenCollapsible(false);

    // --- Navigatore (sinistra): albero connessioni + campo di ricerca -------
    m_navigatorPane = new QWidget(m_splitter);
    auto *navLayout = new QVBoxLayout(m_navigatorPane);
    navLayout->setContentsMargins(0, 0, 0, 0);
    navLayout->setSpacing(0);
    auto *tree = new QTreeView(m_navigatorPane);
    tree->setHeaderHidden(true);
    tree->setFrameShape(QFrame::NoFrame);
    auto *search = new QLineEdit(m_navigatorPane);
    search->setPlaceholderText(i18n("Search…"));
    search->setClearButtonEnabled(true);
    navLayout->addWidget(tree, 1);
    navLayout->addWidget(search);

    // --- Area centrale a schede: la scheda fissa "Objects" ------------------
    m_tabs = new QTabWidget(m_splitter);
    m_tabs->setDocumentMode(true);
    m_tabs->setTabsClosable(true);
    m_tabs->setMovable(true);
    m_tabs->addTab(placeholderLabel(i18n("Open a connection to list its objects."), m_tabs),
                   QIcon::fromTheme(QStringLiteral("view-list-details")),
                   i18n("Objects"));
    // La scheda Objects non si chiude.
    m_tabs->tabBar()->setTabButton(0, QTabBar::RightSide, nullptr);
    m_tabs->tabBar()->setTabButton(0, QTabBar::LeftSide, nullptr);

    // --- Pannello informazioni (destra) ------------------------------------
    m_infoPane = placeholderLabel(i18n("Select an object to see its properties."), m_splitter);

    m_splitter->addWidget(m_navigatorPane);
    m_splitter->addWidget(m_tabs);
    m_splitter->addWidget(m_infoPane);
    m_splitter->setStretchFactor(0, 0);
    m_splitter->setStretchFactor(1, 1);
    m_splitter->setStretchFactor(2, 0);
    m_splitter->setSizes({260, 760, 260});

    setCentralWidget(m_splitter);
}

void MainWindow::setupActions()
{
    KActionCollection *ac = actionCollection();

    // --- File ----------------------------------------------------------------
    auto *newConnection = new KActionMenu(QIcon::fromTheme(QStringLiteral("network-connect")), i18n("New Connection"), this);
    newConnection->setPopupMode(QToolButton::InstantPopup);
    ac->addAction(QStringLiteral("new_connection"), newConnection);

    const struct {
        const char *name;
        KLazyLocalizedString text;
    } engines[] = {
        {"new_connection_mysql", kli18n("MySQL…")},
        {"new_connection_mariadb", kli18n("MariaDB…")},
        {"new_connection_postgresql", kli18n("PostgreSQL…")},
        {"new_connection_sqlite", kli18n("SQLite…")},
    };
    for (const auto &engine : engines) {
        QAction *a = ac->addAction(QString::fromLatin1(engine.name), this, &MainWindow::notImplemented);
        a->setText(engine.text.toString());
        newConnection->addAction(a);
    }

    QAction *newQuery = ac->addAction(QStringLiteral("new_query"), this, &MainWindow::notImplemented);
    newQuery->setText(i18n("New Query"));
    newQuery->setIcon(QIcon::fromTheme(QStringLiteral("document-new")));
    KActionCollection::setDefaultShortcut(newQuery, QKeySequence(Qt::CTRL | Qt::Key_Y));

    QAction *executeSql = ac->addAction(QStringLiteral("execute_sql_file"), this, &MainWindow::notImplemented);
    executeSql->setText(i18n("Execute SQL File…"));
    executeSql->setIcon(QIcon::fromTheme(QStringLiteral("system-run")));

    QAction *importConn = ac->addAction(QStringLiteral("import_connections"), this, &MainWindow::notImplemented);
    importConn->setText(i18n("Import Connections…"));
    importConn->setIcon(QIcon::fromTheme(QStringLiteral("document-import")));

    QAction *exportConn = ac->addAction(QStringLiteral("export_connections"), this, &MainWindow::notImplemented);
    exportConn->setText(i18n("Export Connections…"));
    exportConn->setIcon(QIcon::fromTheme(QStringLiteral("document-export")));

    KStandardActions::close(this, &MainWindow::notImplemented, ac)->setEnabled(false);
    KStandardActions::quit(this, &MainWindow::close, ac);

    // --- Modifica (standard KDE; si abilitano con i componenti) ------------
    KStandardActions::undo(this, &MainWindow::notImplemented, ac)->setEnabled(false);
    KStandardActions::redo(this, &MainWindow::notImplemented, ac)->setEnabled(false);
    KStandardActions::cut(this, &MainWindow::notImplemented, ac)->setEnabled(false);
    KStandardActions::copy(this, &MainWindow::notImplemented, ac)->setEnabled(false);
    KStandardActions::paste(this, &MainWindow::notImplemented, ac)->setEnabled(false);
    KStandardActions::selectAll(this, &MainWindow::notImplemented, ac)->setEnabled(false);
    KStandardActions::find(this, &MainWindow::notImplemented, ac)->setEnabled(false);

    // --- Visualizza: pannelli laterali -------------------------------------
    m_showNavigator = new KToggleAction(QIcon::fromTheme(QStringLiteral("sidebar-expand-left")), i18n("Navigation Pane"), this);
    m_showNavigator->setChecked(true);
    ac->addAction(QStringLiteral("show_navigator"), m_showNavigator);
    connect(m_showNavigator, &QAction::toggled, m_navigatorPane, &QWidget::setVisible);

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
        {"category_tables", "table", kli18n("Tables")},
        {"category_views", "view-preview", kli18n("Views")},
        {"category_functions", "code-function", kli18n("Functions")},
        {"category_users", "system-users", kli18n("Users")},
        {"category_others", "view-more-symbolic", kli18n("Others")},
        {"category_queries", "code-context", kli18n("Queries")},
    };
    for (const auto &cat : cats) {
        QAction *a = ac->addAction(QString::fromLatin1(cat.name));
        a->setText(cat.text.toString());
        a->setIcon(QIcon::fromTheme(QString::fromLatin1(cat.icon)));
        a->setCheckable(true);
        a->setActionGroup(categories);
    }
    ac->action(QStringLiteral("category_tables"))->setChecked(true);

    // --- Strumenti ------------------------------------------------------------
    const struct {
        const char *name;
        const char *icon;
        KLazyLocalizedString text;
    } tools[] = {
        {"find_in_database", "edit-find", kli18n("Find in Database…")},
        {"console", "utilities-terminal", kli18n("Console")},
        {"server_monitor", "utilities-system-monitor", kli18n("Server Monitor")},
        {"history_log", "view-history", kli18n("History Log")},
    };
    for (const auto &tool : tools) {
        QAction *a = ac->addAction(QString::fromLatin1(tool.name), this, &MainWindow::notImplemented);
        a->setText(tool.text.toString());
        a->setIcon(QIcon::fromTheme(QString::fromLatin1(tool.icon)));
    }
}

void MainWindow::notImplemented()
{
    statusBar()->showMessage(i18n("Not implemented yet."), 3000);
}

} // namespace SQLNav::Ui
