// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "ui/mainwindow/mainwindow.h"

#include "ui/connection/connectiondialog.h"
#include "ui/connection/connectionmanager.h"
#include "ui/connection/connectionui.h"
#include "ui/icons.h"
#include "ui/navigator/navigator.h"

#include <KActionCollection>
#include <KActionMenu>
#include <KLazyLocalizedString>
#include <KLocalizedString>
#include <KMessageBox>
#include <KStandardActions>
#include <KToggleAction>

#include <QActionGroup>
#include <QDir>
#include <QFileDialog>
#include <QIcon>
#include <QLabel>
#include <QMenu>
#include <QScrollArea>
#include <QSplitter>
#include <QStatusBar>
#include <QTabWidget>
#include <QTimer>
#include <QToolButton>
#include <QTreeView>
#include <QVBoxLayout>

namespace SQLNav::Ui
{

using namespace SQLNav::Core;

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

QString row(const QString &label, const QString &value)
{
    return QStringLiteral("<tr><td style='padding-right:8px; color:palette(placeholder-text)'>%1</td><td>%2</td></tr>").arg(label.toHtmlEscaped(), value.toHtmlEscaped());
}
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

    connect(m_navigator, &Navigator::selectionChanged, this, [this] {
        updateActions();
        updateInfoPane();
    });
    connect(m_navigator, &Navigator::connectionActivated, this, [this](const QUuid &id) {
        if (m_manager->info(id).state == ConnectionManager::State::Closed) {
            m_manager->open(id, this);
        }
    });
    connect(m_navigator, &Navigator::contextMenuRequested, this, &MainWindow::showNavigatorMenu);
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

    updateActions();
    updateInfoPane();
    updateStatusBar();
    QTimer::singleShot(0, this, &MainWindow::autoConnect);
}

MainWindow::~MainWindow() = default;

ConnectionManager *MainWindow::connectionManager() const
{
    return m_manager;
}

bool MainWindow::queryClose()
{
    m_manager->closeAll();
    return true;
}

void MainWindow::setupCentralWidget()
{
    m_splitter = new QSplitter(Qt::Horizontal, this);
    m_splitter->setChildrenCollapsible(false);

    m_navigator = new Navigator(m_manager, m_splitter);

    // Area centrale a schede: la scheda fissa "Objects".
    m_tabs = new QTabWidget(m_splitter);
    m_tabs->setDocumentMode(true);
    m_tabs->setTabsClosable(true);
    m_tabs->setMovable(true);
    m_tabs->addTab(placeholderLabel(i18n("Open a connection to list its objects."), m_tabs),
                   QIcon::fromTheme(QStringLiteral("view-list-details")),
                   i18n("Objects"));
    m_tabs->tabBar()->setTabButton(0, QTabBar::RightSide, nullptr);
    m_tabs->tabBar()->setTabButton(0, QTabBar::LeftSide, nullptr);

    // Pannello informazioni (destra).
    auto *scroll = new QScrollArea(m_splitter);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    m_infoLabel = new QLabel(scroll);
    m_infoLabel->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    m_infoLabel->setWordWrap(true);
    m_infoLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_infoLabel->setContentsMargins(8, 8, 8, 8);
    scroll->setWidget(m_infoLabel);
    m_infoPane = scroll;

    m_splitter->addWidget(m_navigator);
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

    QAction *newQuery = ac->addAction(QStringLiteral("new_query"), this, &MainWindow::notImplemented);
    newQuery->setText(i18n("New Query"));
    newQuery->setIcon(icon(QStringLiteral("sqlnav-new-query")));
    KActionCollection::setDefaultShortcut(newQuery, QKeySequence(Qt::CTRL | Qt::Key_Y));

    QAction *executeSql = ac->addAction(QStringLiteral("execute_sql_file"), this, &MainWindow::notImplemented);
    executeSql->setText(i18n("Execute SQL File…"));
    executeSql->setIcon(icon(QStringLiteral("sqlnav-execute-sql-file")));

    QAction *importConn = ac->addAction(QStringLiteral("import_connections"), this, &MainWindow::importConnections);
    importConn->setText(i18n("Import Connections…"));
    importConn->setIcon(QIcon::fromTheme(QStringLiteral("document-import")));

    QAction *exportConn = ac->addAction(QStringLiteral("export_connections"), this, &MainWindow::exportConnections);
    exportConn->setText(i18n("Export Connections…"));
    exportConn->setIcon(QIcon::fromTheme(QStringLiteral("document-export")));

    KStandardActions::close(this, &MainWindow::notImplemented, ac)->setEnabled(false);
    KStandardActions::quit(this, &MainWindow::close, ac);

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
    ac->action(QStringLiteral("category_tables"))->setChecked(true);

    // --- Strumenti ------------------------------------------------------------
    const struct {
        const char *name;
        const char *icon;
        KLazyLocalizedString text;
    } tools[] = {
        {"find_in_database", "sqlnav-find-in-database", kli18n("Find in Database…")},
        {"console", "sqlnav-console", kli18n("Console")},
        {"server_monitor", "sqlnav-server-monitor", kli18n("Server Monitor")},
        {"history_log", "sqlnav-history", kli18n("History Log")},
    };
    for (const auto &tool : tools) {
        QAction *a = ac->addAction(QString::fromLatin1(tool.name), this, &MainWindow::notImplemented);
        a->setText(tool.text.toString());
        a->setIcon(icon(QString::fromLatin1(tool.icon)));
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
    ConnectionDialog dlg(p, true, m_manager, this);
    if (dlg.exec() != QDialog::Accepted) {
        return;
    }
    QString error;
    const ConnectionProfile saved = dlg.profile();
    if (!m_manager->saveProfile(saved, dlg.secrets(), &error)) {
        KMessageBox::error(this, i18n("Cannot save the connection:\n%1", error));
        return;
    }
    m_navigator->selectConnection(saved.id);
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
    m_manager->close(m_navigator->currentConnection());
}

void MainWindow::refreshConnection()
{
    m_manager->refresh(m_navigator->currentConnection());
}

void MainWindow::importConnections()
{
    const QString file = QFileDialog::getOpenFileName(this, i18n("Import Connections"), QDir::homePath(), i18n("SQLNav connections (*.json)"));
    if (file.isEmpty()) {
        return;
    }
    QString error;
    const int n = m_manager->store()->importFrom(file, &error);
    if (n < 0) {
        KMessageBox::error(this, i18n("Cannot import the connections:\n%1", error));
        return;
    }
    KMessageBox::information(this,
                             i18np("%1 connection imported. Passwords are not included: enter them by editing each connection.",
                                   "%1 connections imported. Passwords are not included: enter them by editing each connection.",
                                   n));
}

void MainWindow::exportConnections()
{
    if (m_manager->store()->profiles().isEmpty()) {
        KMessageBox::information(this, i18n("There are no connections to export."));
        return;
    }
    const QString file = QFileDialog::getSaveFileName(this,
                                                      i18n("Export Connections"),
                                                      QDir::homePath() + QStringLiteral("/sqlnav-connections.json"),
                                                      i18n("SQLNav connections (*.json)"));
    if (file.isEmpty()) {
        return;
    }
    QString error;
    if (!m_manager->store()->exportTo(file, {}, &error)) {
        KMessageBox::error(this, i18n("Cannot export the connections:\n%1", error));
        return;
    }
    statusBar()->showMessage(i18n("Connections exported to %1 (without passwords).", file), 5000);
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
    ac->action(QStringLiteral("close_connection"))->setEnabled(hasConnection && state == ConnectionManager::State::Open);
    ac->action(QStringLiteral("refresh_connection"))->setEnabled(hasConnection && state == ConnectionManager::State::Open);
    for (const char *name : {"edit_connection", "duplicate_connection", "delete_connection"}) {
        ac->action(QString::fromLatin1(name))->setEnabled(hasConnection && state != ConnectionManager::State::Opening);
    }
}

void MainWindow::updateInfoPane()
{
    const QUuid id = m_navigator->currentConnection();
    const ConnectionProfile *p = m_manager->store()->find(id);
    if (!p) {
        m_infoLabel->setText(QStringLiteral("<p style='color:palette(placeholder-text)'>%1</p>").arg(i18n("Select an object to see its properties.")));
        return;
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
        html += QStringLiteral("<tr><td style='padding-right:8px; color:palette(placeholder-text)'>%1</td><td><span style='color:%2'>&#9632;</span> %3</td></tr>")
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
            // Spazio a larghezza zero dopo "_" per permettere l'a capo nel nome del cipher.
            QString tls = info.tls.isEmpty() ? i18n("None") : info.tls;
            html += row(i18n("Encryption"), tls).replace(QLatin1Char('_'), QStringLiteral("_&#8203;"));
        }
        html += row(i18n("Databases"), QString::number(info.databases.size()));
    }
    if (!m_navigator->currentDatabase().isEmpty()) {
        html += row(i18n("Database"), m_navigator->currentDatabase());
    }
    html += QStringLiteral("</table>");
    if (info.state == ConnectionManager::State::Closed && !info.lastError.isEmpty()) {
        html += QStringLiteral("<p style='color:#da4453'>%1</p>").arg(info.lastError.toHtmlEscaped());
    }
    m_infoLabel->setText(html);
}

void MainWindow::updateStatusBar()
{
    const auto &profiles = m_manager->store()->profiles();
    int open = 0;
    for (const auto &p : profiles) {
        if (m_manager->isOpen(p.id)) {
            ++open;
        }
    }
    if (profiles.isEmpty()) {
        m_statusLabel->setText(i18n("No connections. Use File ▸ New Connection to add one."));
    } else {
        m_statusLabel->setText(i18np("%1 connection", "%1 connections", profiles.size()) + QStringLiteral(", ") + i18np("%1 open", "%1 open", open));
    }
}

void MainWindow::showNavigatorMenu(const QPoint &globalPos)
{
    KActionCollection *ac = actionCollection();
    QMenu menu(this);
    if (!m_navigator->currentConnection().isNull()) {
        for (const char *name : {"open_connection", "close_connection"}) {
            menu.addAction(ac->action(QString::fromLatin1(name)));
        }
        menu.addSeparator();
        for (const char *name : {"edit_connection", "duplicate_connection", "delete_connection"}) {
            menu.addAction(ac->action(QString::fromLatin1(name)));
        }
        menu.addSeparator();
        menu.addAction(ac->action(QStringLiteral("refresh_connection")));
        menu.addSeparator();
    }
    menu.addAction(ac->action(QStringLiteral("new_connection")));
    menu.exec(globalPos);
}

} // namespace SQLNav::Ui
