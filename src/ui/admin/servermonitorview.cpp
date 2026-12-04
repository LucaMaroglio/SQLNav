// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "ui/admin/servermonitorview.h"

#include "core/driver/connection.h"
#include "ui/connection/connectionmanager.h"
#include "ui/connection/connectionui.h"
#include "ui/icons.h"

#include <KConfigGroup>
#include <KLocalizedString>
#include <KMessageBox>
#include <KSharedConfig>
#include <QAction>
#include <QComboBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QSortFilterProxyModel>
#include <QSplitter>
#include <QStackedWidget>
#include <QStandardItemModel>
#include <QTabBar>
#include <QTimer>
#include <QToolBar>
#include <QTreeView>
#include <QTreeWidget>
#include <QVBoxLayout>

using namespace SQLNav::Core;

namespace SQLNav::Ui
{

namespace
{

constexpr int ServerRole = Qt::UserRole + 1; // QUuid del server (colonna 0)
constexpr int ProcessRole = Qt::UserRole + 2; // id del processo (colonna 0)
constexpr int PinnedRole = Qt::UserRole + 3; // processo fissato in cima
constexpr int SortRole = Qt::UserRole + 4;
const QString kDedicatedKey = QStringLiteral("server-monitor");

KConfigGroup monitorConfig()
{
    return KSharedConfig::openConfig()->group(QStringLiteral("ServerMonitor"));
}

bool inFamily(Engine family, Engine engine)
{
    return family == Engine::PostgreSQL ? engine == Engine::PostgreSQL : isMySqlFamily(engine);
}

QStandardItem *cell(const QString &text, const QVariant &sort = QVariant())
{
    auto *item = new QStandardItem(text);
    item->setEditable(false);
    item->setData(sort.isValid() ? sort : QVariant(text.toLower()), SortRole);
    // Istruzioni su più righe: una riga sola nella cella, il testo intero nel suggerimento.
    if (text.contains(QLatin1Char('\n'))) {
        item->setText(QString(text).replace(QLatin1Char('\n'), QLatin1Char(' ')));
        item->setToolTip(text.left(4000));
    }
    return item;
}

QString duration(qlonglong seconds)
{
    if (seconds < 0) {
        return QString();
    }
    return QString::number(seconds);
}

} // namespace

/// Ordinamento con i processi fissati sempre in cima, in qualunque verso.
class MonitorProxy : public QSortFilterProxyModel
{
public:
    using QSortFilterProxyModel::QSortFilterProxyModel;

protected:
    bool lessThan(const QModelIndex &left, const QModelIndex &right) const override
    {
        const bool lp = sourceModel()->index(left.row(), 0).data(PinnedRole).toBool();
        const bool rp = sourceModel()->index(right.row(), 0).data(PinnedRole).toBool();
        if (lp != rp) {
            return sortOrder() == Qt::AscendingOrder ? lp : rp;
        }
        return QSortFilterProxyModel::lessThan(left, right);
    }
};

ServerMonitorView::ServerMonitorView(ConnectionManager *manager, Engine family, const QUuid &checked, QWidget *parent)
    : QWidget(parent)
    , m_manager(manager)
    , m_family(family == Engine::PostgreSQL ? Engine::PostgreSQL : Engine::MySQL)
{
    // --- Barra: aggiorna, termina, aggiornamento automatico ------------------
    auto *toolbar = new QToolBar;
    toolbar->setToolButtonStyle(Qt::ToolButtonIconOnly);
    m_refreshAction = toolbar->addAction(QIcon::fromTheme(QStringLiteral("view-refresh")), i18n("Refresh"), this, &ServerMonitorView::refresh);
    m_refreshAction->setShortcut(QKeySequence::Refresh);
    m_refreshAction->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    m_endAction = toolbar->addAction(QIcon::fromTheme(QStringLiteral("process-stop")), i18n("End Process…"), this, [this] {
        endSelectedProcess(true);
    });
    toolbar->addSeparator();
    m_autoRefreshCombo = new QComboBox;
    m_autoRefreshCombo->setObjectName(QStringLiteral("monitor_auto_refresh"));
    m_autoRefreshCombo->setToolTip(i18n("Automatic refresh"));
    m_autoRefreshCombo->addItem(i18n("No auto refresh"), 0);
    for (int s : {2, 5, 10, 30, 60}) {
        m_autoRefreshCombo->addItem(i18np("Every second", "Every %1 seconds", s), s);
    }
    toolbar->addWidget(m_autoRefreshCombo);
    m_timer = new QTimer(this);
    connect(m_timer, &QTimer::timeout, this, [this] {
        // Solo i server già letti e non in lettura: un server lento non accumula richieste.
        for (const QUuid &id : checkedServers()) {
            if (m_manager->isOpen(id) && !m_data.value(id).loading) {
                refreshServer(id, false);
            }
        }
    });
    connect(m_autoRefreshCombo, &QComboBox::currentIndexChanged, this, [this] {
        setAutoRefresh(m_autoRefreshCombo->currentData().toInt());
    });

    // --- Server -------------------------------------------------------------
    m_servers = new QTreeWidget;
    m_servers->setObjectName(QStringLiteral("monitor_servers"));
    m_servers->setHeaderHidden(true);
    m_servers->setRootIsDecorated(false);
    m_servers->setSelectionMode(QAbstractItemView::NoSelection);
    m_serverSearch = new QLineEdit;
    m_serverSearch->setPlaceholderText(i18n("Search"));
    m_serverSearch->setClearButtonEnabled(true);
    connect(m_serverSearch, &QLineEdit::textChanged, this, [this](const QString &text) {
        for (int i = 0; i < m_servers->topLevelItemCount(); ++i) {
            QTreeWidgetItem *item = m_servers->topLevelItem(i);
            item->setHidden(!item->text(0).contains(text, Qt::CaseInsensitive));
        }
    });
    auto *left = new QWidget;
    auto *leftLayout = new QVBoxLayout(left);
    leftLayout->setContentsMargins(0, 0, 0, 0);
    leftLayout->addWidget(m_servers, 1);
    leftLayout->addWidget(m_serverSearch);

    // --- Pagine -------------------------------------------------------------
    m_pages = new QTabBar;
    m_pages->setObjectName(QStringLiteral("monitor_pages"));
    m_pages->setDocumentMode(true);
    m_pages->setDrawBase(false);
    m_pages->addTab(i18n("Process List"));
    m_pages->addTab(i18n("Variables"));
    m_pages->addTab(i18n("Status"));
    m_filter = new QLineEdit;
    m_filter->setObjectName(QStringLiteral("monitor_filter"));
    m_filter->setPlaceholderText(i18n("Filter"));
    m_filter->setClearButtonEnabled(true);
    m_filter->setMaximumWidth(fontMetrics().horizontalAdvance(QLatin1Char('M')) * 18);
    auto *pageBar = new QHBoxLayout;
    pageBar->addStretch();
    pageBar->addWidget(m_pages);
    pageBar->addStretch();
    pageBar->addWidget(m_filter);

    m_stack = new QStackedWidget;
    const QList<QStringList> headers = {
        {i18n("Server"), i18n("Id"), i18n("User"), i18n("Host"), i18n("Database"), i18n("Command"), i18nc("@title:column elapsed seconds", "Time"), i18n("State"), i18n("Info")},
        {i18n("Server"), i18n("Variable Name"), i18n("Value")},
        {i18n("Server"), i18n("Variable Name"), i18n("Value")},
    };
    for (int p = 0; p < 3; ++p) {
        m_models[p] = new QStandardItemModel(this);
        m_models[p]->setHorizontalHeaderLabels(headers.at(p));
        m_proxies[p] = new MonitorProxy(this);
        m_proxies[p]->setSourceModel(m_models[p]);
        m_proxies[p]->setSortRole(SortRole);
        m_proxies[p]->setFilterKeyColumn(-1);
        m_proxies[p]->setFilterCaseSensitivity(Qt::CaseInsensitive);
        auto *view = new QTreeView;
        view->setObjectName(QStringLiteral("monitor_view_%1").arg(p));
        view->setModel(m_proxies[p]);
        view->setRootIsDecorated(false);
        view->setUniformRowHeights(true);
        view->setAlternatingRowColors(true);
        view->setSortingEnabled(true);
        view->sortByColumn(p == ProcessPage ? IdColumn : 1, Qt::AscendingOrder);
        view->setSelectionBehavior(QAbstractItemView::SelectRows);
        view->setSelectionMode(QAbstractItemView::SingleSelection);
        view->setEditTriggers(QAbstractItemView::NoEditTriggers);
        view->header()->setStretchLastSection(true);
        m_views[p] = view;
        m_stack->addWidget(view);
    }
    QTreeView *processes = m_views[ProcessPage];
    processes->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(processes, &QWidget::customContextMenuRequested, this, &ServerMonitorView::showProcessMenu);
    connect(processes->selectionModel(), &QItemSelectionModel::selectionChanged, this, &ServerMonitorView::updateActions);
    for (int c : {IdColumn, TimeColumn}) {
        m_models[ProcessPage]->horizontalHeaderItem(c)->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
    }
    connect(m_pages, &QTabBar::currentChanged, this, [this](int page) {
        m_stack->setCurrentIndex(page);
        m_proxies[page]->setFilterFixedString(m_filter->text());
        // Variabili e stato si leggono la prima volta che servono.
        for (const QUuid &id : checkedServers()) {
            const ServerData &d = m_data.value(id);
            if (m_manager->isOpen(id) && !d.loading && ((page == VariablePage && !d.variablesLoaded) || (page == StatusPage && !d.statusLoaded))) {
                refreshServer(id, false);
            }
        }
        updateActions();
    });
    connect(m_filter, &QLineEdit::textChanged, this, [this](const QString &text) {
        m_proxies[m_stack->currentIndex()]->setFilterFixedString(text);
        Q_EMIT statusChanged();
        m_status->setText(statusText());
    });

    auto *right = new QWidget;
    auto *rightLayout = new QVBoxLayout(right);
    rightLayout->setContentsMargins(0, 0, 0, 0);
    rightLayout->addLayout(pageBar);
    rightLayout->addWidget(m_stack, 1);

    auto *splitter = new QSplitter;
    splitter->addWidget(left);
    splitter->addWidget(right);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes({220, 700});

    m_status = new QLabel;
    m_status->setObjectName(QStringLiteral("monitor_status"));
    m_status->setAlignment(Qt::AlignCenter);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(2);
    layout->addWidget(toolbar);
    layout->addWidget(splitter, 1);
    layout->addWidget(m_status);

    fillServers();
    connect(m_manager, &ConnectionManager::stateChanged, this, &ServerMonitorView::connectionStateChanged);
    connect(m_manager, &ConnectionManager::openFailed, this, [this](const QUuid &id, const QString &message) {
        if (m_data.contains(id)) {
            m_data[id].waitingOpen = false;
            m_data[id].error = message;
            updateServerItem(id);
            rebuild();
        }
    });
    connect(m_servers, &QTreeWidget::itemChanged, this, &ServerMonitorView::serverToggled);

    const int saved = monitorConfig().readEntry("AutoRefresh", 0);
    m_autoRefreshCombo->setCurrentIndex(std::max(0, m_autoRefreshCombo->findData(saved)));
    if (!checked.isNull()) {
        setServerChecked(checked, true);
    }
    rebuild();
}

ServerMonitorView::~ServerMonitorView()
{
    for (const QUuid &id : std::as_const(m_dedicated)) {
        m_manager->releaseDedicated(id, kDedicatedKey);
    }
}

Engine ServerMonitorView::family() const
{
    return m_family;
}

QString ServerMonitorView::title() const
{
    return m_family == Engine::PostgreSQL ? i18n("Server Monitor - PostgreSQL") : i18n("Server Monitor - MySQL");
}

void ServerMonitorView::fillServers()
{
    const QSignalBlocker block(m_servers);
    for (const ConnectionProfile &p : m_manager->store()->profiles()) {
        if (!inFamily(m_family, p.engine)) {
            continue;
        }
        auto *item = new QTreeWidgetItem(m_servers, {p.name});
        item->setData(0, ServerRole, p.id);
        item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable);
        item->setCheckState(0, Qt::Unchecked);
        item->setIcon(0, engineIcon(p.engine, m_manager->isOpen(p.id)));
    }
}

QList<QUuid> ServerMonitorView::servers() const
{
    QList<QUuid> out;
    for (int i = 0; i < m_servers->topLevelItemCount(); ++i) {
        out.append(m_servers->topLevelItem(i)->data(0, ServerRole).toUuid());
    }
    return out;
}

void ServerMonitorView::setServerChecked(const QUuid &id, bool checked)
{
    for (int i = 0; i < m_servers->topLevelItemCount(); ++i) {
        QTreeWidgetItem *item = m_servers->topLevelItem(i);
        if (item->data(0, ServerRole).toUuid() == id) {
            item->setCheckState(0, checked ? Qt::Checked : Qt::Unchecked);
        }
    }
}

QList<QUuid> ServerMonitorView::checkedServers() const
{
    QList<QUuid> out;
    for (int i = 0; i < m_servers->topLevelItemCount(); ++i) {
        QTreeWidgetItem *item = m_servers->topLevelItem(i);
        if (item->checkState(0) == Qt::Checked) {
            out.append(item->data(0, ServerRole).toUuid());
        }
    }
    return out;
}

void ServerMonitorView::serverToggled(QTreeWidgetItem *item)
{
    const QUuid id = item->data(0, ServerRole).toUuid();
    if (item->checkState(0) != Qt::Checked) {
        m_data.remove(id);
        updateServerItem(id);
        rebuild();
        return;
    }
    ServerData &d = m_data[id];
    d = ServerData();
    if (m_manager->isOpen(id)) {
        refreshServer(id, true);
    } else {
        // Si apre la connessione (con le richieste di password del caso); la
        // lettura parte quando è aperta.
        d.waitingOpen = true;
        if (m_manager->info(id).state != ConnectionManager::State::Opening) {
            m_manager->open(id, window());
        }
    }
    updateServerItem(id);
    rebuild();
}

void ServerMonitorView::connectionStateChanged(const QUuid &id)
{
    if (!m_data.contains(id)) {
        updateServerItem(id);
        return;
    }
    ServerData &d = m_data[id];
    if (m_manager->isOpen(id)) {
        if (d.waitingOpen || !d.loaded) {
            d.waitingOpen = false;
            refreshServer(id, true);
        }
    } else if (m_manager->info(id).state == ConnectionManager::State::Closed) {
        // Connessione chiusa dall'utente: i dati non valgono più.
        d = ServerData();
        d.error = m_manager->info(id).lastError.isEmpty() ? i18n("The connection is closed.") : m_manager->info(id).lastError;
        m_dedicated.remove(id);
        rebuild();
    }
    updateServerItem(id);
}

void ServerMonitorView::updateServerItem(const QUuid &id)
{
    for (int i = 0; i < m_servers->topLevelItemCount(); ++i) {
        QTreeWidgetItem *item = m_servers->topLevelItem(i);
        if (item->data(0, ServerRole).toUuid() != id) {
            continue;
        }
        const QSignalBlocker block(m_servers);
        const ServerData d = m_data.value(id);
        const bool checked = item->checkState(0) == Qt::Checked;
        if (checked && !d.error.isEmpty()) {
            item->setIcon(0, QIcon::fromTheme(QStringLiteral("dialog-warning")));
            item->setToolTip(0, d.error);
        } else {
            const auto *p = m_manager->store()->find(id);
            item->setIcon(0, engineIcon(p ? p->engine : m_family, m_manager->isOpen(id)));
            item->setToolTip(0, checked && (d.loading || d.waitingOpen) ? i18n("Loading…") : QString());
        }
    }
}

void ServerMonitorView::refresh()
{
    for (const QUuid &id : checkedServers()) {
        if (m_manager->isOpen(id)) {
            refreshServer(id, true);
        } else if (m_manager->info(id).state != ConnectionManager::State::Opening) {
            m_data[id].waitingOpen = true;
            m_manager->open(id, window());
        }
    }
}

void ServerMonitorView::refreshServer(const QUuid &id, bool all)
{
    ServerData &d = m_data[id];
    d.loading = true;
    updateServerItem(id);
    updateActions();
    const Page current = page();
    const bool variables = all || current == VariablePage || !d.variablesLoaded;
    const bool status = all || current == StatusPage || !d.statusLoaded;
    // Variabili e stato solo per la pagina mostrata, se non richiesti tutti.
    const bool wantVariables = variables && (all || current == VariablePage);
    const bool wantStatus = status && (all || current == StatusPage);
    auto result = std::make_shared<ServerData>();
    m_dedicated.insert(id);
    m_manager->runDedicated(
        id,
        kDedicatedKey,
        QString(),
        this,
        [result, wantVariables, wantStatus](Connection *c, DbError *error) {
            if (!c) {
                return;
            }
            if (result->own < 0) {
                result->own = ServerMonitor::ownProcessId(c, error);
            }
            if (!ServerMonitor::processes(c, &result->processes, error)) {
                return;
            }
            if (wantVariables && !ServerMonitor::variables(c, &result->variables, error)) {
                return;
            }
            result->variablesLoaded = wantVariables;
            if (wantStatus && !ServerMonitor::status(c, &result->status, error)) {
                return;
            }
            result->statusLoaded = wantStatus;
            result->loaded = true;
        },
        [this, id, result](const DbError &error) {
            if (!m_data.contains(id)) {
                return; // server tolto nel frattempo
            }
            ServerData &d = m_data[id];
            d.loading = false;
            if (!error.isEmpty() || !result->loaded) {
                d.error = error.message.isEmpty() ? i18n("The connection is closed.") : error.message;
            } else {
                d.error.clear();
                d.loaded = true;
                d.own = result->own;
                d.processes = result->processes;
                if (result->variablesLoaded) {
                    d.variables = result->variables;
                    d.variablesLoaded = true;
                }
                if (result->statusLoaded) {
                    d.status = result->status;
                    d.statusLoaded = true;
                }
            }
            updateServerItem(id);
            rebuild();
            Q_EMIT serverRefreshed(id);
        });
}

QString ServerMonitorView::serverName(const QUuid &id) const
{
    const auto *p = m_manager->store()->find(id);
    return p ? p->name : id.toString();
}

void ServerMonitorView::rebuild()
{
    rebuildProcesses();
    rebuildVariables(VariablePage);
    rebuildVariables(StatusPage);
    updateActions();
}

void ServerMonitorView::rebuildProcesses()
{
    // Selezione e posizione si conservano fra un aggiornamento e l'altro.
    QUuid selServer;
    qlonglong selId = 0;
    const bool hadSelection = selectedProcess(&selServer, &selId);
    QStandardItemModel *model = m_models[ProcessPage];
    model->removeRows(0, model->rowCount());
    for (const QUuid &id : checkedServers()) {
        const ServerData d = m_data.value(id);
        const QString name = serverName(id);
        for (const ServerProcess &p : d.processes) {
            const bool pinned = m_pinned.contains({id, p.id});
            QList<QStandardItem *> row = {
                cell(name),
                cell(QString::number(p.id), p.id),
                cell(p.user),
                cell(p.host),
                cell(p.database),
                cell(p.command),
                cell(duration(p.seconds), p.seconds),
                cell(p.state),
                cell(p.info),
            };
            row[0]->setData(id, ServerRole);
            row[0]->setData(p.id, ProcessRole);
            row[0]->setData(pinned, PinnedRole);
            if (pinned) {
                row[0]->setIcon(QIcon::fromTheme(QStringLiteral("window-pin")));
            }
            row[IdColumn]->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
            row[TimeColumn]->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
            if (p.id == d.own) {
                // La connessione del monitor stesso: non si termina da qui.
                for (QStandardItem *c : row) {
                    QFont f = c->font();
                    f.setItalic(true);
                    c->setFont(f);
                    c->setToolTip(i18n("Connection used by this monitor"));
                }
            }
            model->appendRow(row);
        }
    }
    if (hadSelection) {
        selectProcess(selServer, selId);
    }
}

void ServerMonitorView::rebuildVariables(Page page)
{
    QStandardItemModel *model = m_models[page];
    model->removeRows(0, model->rowCount());
    for (const QUuid &id : checkedServers()) {
        const ServerData d = m_data.value(id);
        const QString name = serverName(id);
        for (const ServerVariable &v : page == VariablePage ? d.variables : d.status) {
            QList<QStandardItem *> row = {cell(name), cell(v.name), cell(v.value)};
            row[0]->setData(id, ServerRole);
            model->appendRow(row);
        }
    }
}

QString ServerMonitorView::statusText() const
{
    const QList<QUuid> checked = checkedServers();
    QString text = i18np("%1 server selected", "%1 servers selected", checked.size());
    const Page p = page();
    const int rows = m_proxies[p]->rowCount();
    if (p == ProcessPage) {
        text += QStringLiteral(", ") + i18np("%1 process", "%1 processes", rows);
    } else {
        text += QStringLiteral(", ") + i18np("%1 variable", "%1 variables", rows);
    }
    text += QStringLiteral(", ")
        + (m_autoRefresh > 0 ? i18np("auto refresh every second", "auto refresh every %1 seconds", m_autoRefresh) : i18n("no auto refresh"));
    QStringList errors;
    for (const QUuid &id : checked) {
        if (!m_data.value(id).error.isEmpty()) {
            errors.append(serverName(id));
        }
    }
    if (!errors.isEmpty()) {
        text += QStringLiteral(" — ") + i18n("Error on %1 (see the tooltip of the server)", errors.join(QStringLiteral(", ")));
    }
    return text;
}

void ServerMonitorView::updateActions()
{
    QUuid server;
    qlonglong id = 0;
    const bool selected = page() == ProcessPage && selectedProcess(&server, &id);
    m_endAction->setEnabled(selected && id != m_data.value(server).own && m_manager->isOpen(server));
    m_refreshAction->setEnabled(!checkedServers().isEmpty());
    m_status->setText(statusText());
    Q_EMIT statusChanged();
}

void ServerMonitorView::setPage(Page page)
{
    m_pages->setCurrentIndex(int(page));
}

ServerMonitorView::Page ServerMonitorView::page() const
{
    return Page(m_pages->currentIndex() < 0 ? 0 : m_pages->currentIndex());
}

QTreeView *ServerMonitorView::view(Page page) const
{
    return m_views[page];
}

void ServerMonitorView::setFilter(const QString &text)
{
    m_filter->setText(text);
}

int ServerMonitorView::processRow(const QUuid &server, qlonglong id) const
{
    const QSortFilterProxyModel *proxy = m_proxies[ProcessPage];
    for (int r = 0; r < proxy->rowCount(); ++r) {
        const QModelIndex i = proxy->index(r, 0);
        if (i.data(ServerRole).toUuid() == server && i.data(ProcessRole).toLongLong() == id) {
            return r;
        }
    }
    return -1;
}

void ServerMonitorView::selectProcess(const QUuid &server, qlonglong id)
{
    const int row = processRow(server, id);
    QTreeView *view = m_views[ProcessPage];
    if (row < 0) {
        view->clearSelection();
        return;
    }
    view->setCurrentIndex(m_proxies[ProcessPage]->index(row, 0));
    view->selectionModel()->select(m_proxies[ProcessPage]->index(row, 0), QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
}

bool ServerMonitorView::selectedProcess(QUuid *server, qlonglong *id) const
{
    const QModelIndexList rows = m_views[ProcessPage]->selectionModel()->selectedRows(0);
    if (rows.isEmpty()) {
        return false;
    }
    *server = rows.first().data(ServerRole).toUuid();
    *id = rows.first().data(ProcessRole).toLongLong();
    return true;
}

void ServerMonitorView::endSelectedProcess(bool confirm)
{
    QUuid server;
    qlonglong id = 0;
    if (!selectedProcess(&server, &id) || id == m_data.value(server).own) {
        return;
    }
    if (confirm
        && KMessageBox::warningContinueCancel(this,
                                              i18n("Are you sure you want to end the process %1 on %2?", id, serverName(server)),
                                              i18n("End Process"),
                                              KGuiItem(i18n("End Process"), QStringLiteral("process-stop")),
                                              KStandardGuiItem::cancel(),
                                              QString(),
                                              KMessageBox::Dangerous)
            != KMessageBox::Continue) {
        return;
    }
    auto failure = std::make_shared<QString>();
    m_manager->runDedicated(
        server,
        kDedicatedKey,
        QString(),
        this,
        [id, failure](Connection *c, DbError *error) {
            if (c && !ServerMonitor::endProcess(c, id, error)) {
                *failure = error->message;
            }
        },
        [this, server, id, failure](const DbError &error) {
            const QString message = failure->isEmpty() ? error.message : *failure;
            if (!message.isEmpty()) {
                KMessageBox::error(this, i18n("Cannot end the process %1 on %2:\n%3", id, serverName(server), message));
            }
            m_pinned.remove({server, id});
            if (m_data.contains(server)) {
                refreshServer(server, false);
            }
        });
}

void ServerMonitorView::setPinned(const QUuid &server, qlonglong id, bool pinned)
{
    if (pinned) {
        m_pinned.insert({server, id});
    } else {
        m_pinned.remove({server, id});
    }
    rebuildProcesses();
    m_proxies[ProcessPage]->invalidate();
}

void ServerMonitorView::clearPinned()
{
    m_pinned.clear();
    rebuildProcesses();
    m_proxies[ProcessPage]->invalidate();
}

bool ServerMonitorView::isPinned(const QUuid &server, qlonglong id) const
{
    return m_pinned.contains({server, id});
}

void ServerMonitorView::showProcessMenu(const QPoint &pos)
{
    QTreeView *view = m_views[ProcessPage];
    const QModelIndex index = view->indexAt(pos);
    if (index.isValid()) {
        selectProcess(index.siblingAtColumn(0).data(ServerRole).toUuid(), index.siblingAtColumn(0).data(ProcessRole).toLongLong());
    }
    QUuid server;
    qlonglong id = 0;
    const bool selected = selectedProcess(&server, &id);
    QMenu menu(this);
    menu.addAction(m_endAction);
    QMenu *top = menu.addMenu(QIcon::fromTheme(QStringLiteral("window-pin")), i18n("Set Always on Top"));
    QAction *pin = top->addAction(i18n("Always on Top"), this, [this, server, id] {
        setPinned(server, id, true);
    });
    pin->setCheckable(true);
    pin->setChecked(selected && isPinned(server, id));
    pin->setEnabled(selected && !isPinned(server, id));
    top->addAction(i18n("Cancel"), this, [this, server, id] {
        setPinned(server, id, false);
    })->setEnabled(selected && isPinned(server, id));
    top->addAction(i18n("Cancel All"), this, &ServerMonitorView::clearPinned)->setEnabled(!m_pinned.isEmpty());
    menu.addSeparator();
    menu.addAction(m_refreshAction);
    menu.exec(view->viewport()->mapToGlobal(pos));
}

void ServerMonitorView::setAutoRefresh(int seconds)
{
    m_autoRefresh = std::max(0, seconds);
    if (m_autoRefreshCombo->currentData().toInt() != m_autoRefresh) {
        const QSignalBlocker block(m_autoRefreshCombo);
        m_autoRefreshCombo->setCurrentIndex(std::max(0, m_autoRefreshCombo->findData(m_autoRefresh)));
    }
    if (m_autoRefresh > 0) {
        m_timer->start(m_autoRefresh * 1000);
    } else {
        m_timer->stop();
    }
    KConfigGroup config = monitorConfig();
    config.writeEntry("AutoRefresh", m_autoRefresh);
    updateActions();
}

int ServerMonitorView::autoRefresh() const
{
    return m_autoRefresh;
}

bool ServerMonitorView::isBusy() const
{
    for (const ServerData &d : std::as_const(m_data)) {
        if (d.loading || d.waitingOpen) {
            return true;
        }
    }
    return false;
}

QString ServerMonitorView::serverError(const QUuid &id) const
{
    return m_data.value(id).error;
}

QAction *ServerMonitorView::refreshAction() const
{
    return m_refreshAction;
}

QAction *ServerMonitorView::endProcessAction() const
{
    return m_endAction;
}

} // namespace SQLNav::Ui
