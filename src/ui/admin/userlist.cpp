// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "ui/admin/userlist.h"

#include "ui/connection/connectionmanager.h"
#include "ui/icons.h"

#include <KLocalizedString>
#include <KMessageBox>
#include <QAction>
#include <QHeaderView>
#include <QLabel>
#include <QMenu>
#include <QSortFilterProxyModel>
#include <QStackedWidget>
#include <QStandardItemModel>
#include <QToolBar>
#include <QTreeView>
#include <QVBoxLayout>

using namespace SQLNav::Core;

namespace SQLNav::Ui
{

namespace
{
constexpr int IndexRole = Qt::UserRole + 1;
constexpr int SortRole = Qt::UserRole + 2;

QStandardItem *cell(const QString &text, const QVariant &sort = QVariant())
{
    auto *item = new QStandardItem(text);
    item->setEditable(false);
    item->setData(sort.isValid() ? sort : QVariant(text.toLower()), SortRole);
    return item;
}

QStandardItem *number(qint64 value)
{
    auto *item = cell(QString::number(value), value);
    item->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
    return item;
}

QString yesNo(bool value)
{
    return value ? i18nc("@item boolean", "Yes") : i18nc("@item boolean", "No");
}

QString expiry(int lifetime)
{
    if (lifetime < 0) {
        return QStringLiteral("DEFAULT");
    }
    return lifetime == 0 ? QStringLiteral("NEVER") : i18np("%1 day", "%1 days", lifetime);
}

QString sslType(const QString &type)
{
    return type.isEmpty() ? QStringLiteral("NONE") : type.toUpper();
}
} // namespace

UserList::UserList(ConnectionManager *manager, QWidget *parent)
    : QWidget(parent)
    , m_manager(manager)
{
    auto *toolbar = new QToolBar;
    toolbar->setToolButtonStyle(Qt::ToolButtonIconOnly);
    toolbar->setIconSize(QSize(16, 16));
    m_editAction = toolbar->addAction(QIcon::fromTheme(QStringLiteral("document-edit")), i18n("Edit User"), this, [this] {
        const QList<UserAccount> users = selectedUsers();
        if (!users.isEmpty()) {
            Q_EMIT editRequested(m_id, m_database, users.first().name, users.first().host, false);
        }
    });
    m_newAction = toolbar->addAction(QIcon::fromTheme(QStringLiteral("list-add-user")), i18n("New User"), this, [this] {
        Q_EMIT newRequested(m_id, m_database);
    });
    m_deleteAction = toolbar->addAction(QIcon::fromTheme(QStringLiteral("list-remove-user")), i18n("Delete User…"), this, [this] {
        deleteSelected(true);
    });
    toolbar->addSeparator();
    m_privilegesAction = toolbar->addAction(QIcon::fromTheme(QStringLiteral("object-locked")), i18n("Object Privileges"), this, [this] {
        const QList<UserAccount> users = selectedUsers();
        if (!users.isEmpty()) {
            Q_EMIT editRequested(m_id, m_database, users.first().name, users.first().host, true);
        }
    });
    toolbar->addSeparator();
    m_refreshAction = toolbar->addAction(QIcon::fromTheme(QStringLiteral("view-refresh")), i18n("Refresh"), this, &UserList::refresh);

    m_model = new QStandardItemModel(this);
    m_proxy = new QSortFilterProxyModel(this);
    m_proxy->setSourceModel(m_model);
    m_proxy->setSortRole(SortRole);
    m_proxy->setFilterCaseSensitivity(Qt::CaseInsensitive);
    m_proxy->setFilterKeyColumn(0);
    m_view = new QTreeView;
    m_view->setObjectName(QStringLiteral("user_list"));
    m_view->setModel(m_proxy);
    m_view->setRootIsDecorated(false);
    m_view->setUniformRowHeights(true);
    m_view->setAlternatingRowColors(true);
    m_view->setSortingEnabled(true);
    m_view->sortByColumn(0, Qt::AscendingOrder);
    m_view->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_view->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_view->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_view->setFrameShape(QFrame::NoFrame);
    m_view->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_view, &QTreeView::activated, m_editAction, &QAction::trigger);
    connect(m_view->selectionModel(), &QItemSelectionModel::selectionChanged, this, &UserList::updateActions);
    connect(m_view, &QWidget::customContextMenuRequested, this, [this](const QPoint &pos) {
        QMenu menu(this);
        menu.addAction(m_editAction);
        menu.addAction(m_newAction);
        menu.addAction(m_deleteAction);
        menu.addSeparator();
        menu.addAction(m_privilegesAction);
        menu.addSeparator();
        menu.addAction(m_refreshAction);
        menu.exec(m_view->viewport()->mapToGlobal(pos));
    });

    m_message = new QLabel;
    m_message->setAlignment(Qt::AlignCenter);
    m_message->setWordWrap(true);
    m_message->setEnabled(false);
    m_stack = new QStackedWidget;
    m_stack->addWidget(m_message);
    m_stack->addWidget(m_view);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(toolbar);
    layout->addWidget(m_stack, 1);
    // Connessione chiusa: alla riapertura l'elenco si rilegge.
    connect(m_manager, &ConnectionManager::stateChanged, this, [this](const QUuid &id) {
        if (id == m_id && !m_manager->isOpen(id)) {
            m_loaded = false;
            m_loading = false;
            ++m_request;
            m_users.clear();
            showMessage(i18n("Open a connection to list its users."));
        }
    });
    updateActions();
}

void UserList::setConnection(const QUuid &id, const QString &database)
{
    // MySQL/MariaDB: gli utenti sono del server, il database non conta.
    const Engine engine = m_manager->engine(id);
    const QString db = engine == Engine::PostgreSQL ? database : QString();
    if (id == m_id && db == m_database && (m_loaded || m_loading)) {
        return;
    }
    const bool sameServer = id == m_id;
    m_id = id;
    m_database = db;
    m_engine = engine;
    if (!sameServer || !m_loaded) {
        refresh();
    }
}

QUuid UserList::connectionId() const
{
    return m_id;
}

void UserList::setFilter(const QString &text)
{
    m_proxy->setFilterFixedString(text);
}

void UserList::refresh()
{
    if (m_id.isNull() || !m_manager->isOpen(m_id)) {
        m_loaded = false;
        m_users.clear();
        showMessage(i18n("Open a connection to list its users."));
        return;
    }
    if (!m_loaded) {
        showMessage(i18n("Loading…"));
    }
    m_loading = true;
    const quint64 request = ++m_request;
    auto result = std::make_shared<QList<UserAccount>>();
    m_manager->run(
        m_id,
        m_database,
        this,
        [result](Connection *c, DbError *error) {
            if (c) {
                UserAdmin::users(c, result.get(), error);
            }
        },
        [this, request, result](const DbError &error) {
            if (request != m_request) {
                return; // richiesta superata
            }
            m_loading = false;
            if (!error.isEmpty()) {
                m_loaded = false;
                m_users.clear();
                showMessage(i18n("Cannot read the users: %1", error.message));
            } else {
                m_loaded = true;
                m_users = *result;
                fill();
            }
            Q_EMIT loaded();
            Q_EMIT summaryChanged();
        });
}

bool UserList::isLoading() const
{
    return m_loading;
}

void UserList::showMessage(const QString &text)
{
    m_model->clear();
    m_message->setText(text);
    m_stack->setCurrentWidget(m_message);
    updateActions();
}

void UserList::fill()
{
    const QList<UserAccount> selected = selectedUsers();
    m_model->clear();
    const bool pg = m_engine == Engine::PostgreSQL;
    if (pg) {
        m_model->setHorizontalHeaderLabels({i18n("Name"),
                                            i18n("Can Login"),
                                            i18n("Superuser"),
                                            i18n("Create Databases"),
                                            i18n("Create Roles"),
                                            i18n("Replication"),
                                            i18n("Connection Limit"),
                                            i18n("Valid Until")});
    } else {
        m_model->setHorizontalHeaderLabels({i18n("Name"),
                                            i18n("User"),
                                            i18n("Host"),
                                            i18n("Plugin"),
                                            i18n("Expire Password Policy"),
                                            i18n("Locked"),
                                            i18n("Maximum Queries"),
                                            i18n("Maximum Updates"),
                                            i18n("Maximum Connections"),
                                            i18n("Maximum User Connections"),
                                            i18n("SSL Type"),
                                            i18n("SSL Cipher"),
                                            i18n("Issuer"),
                                            i18n("Subject")});
    }
    const QIcon userIcon = icon(QStringLiteral("sqlnav-user"));
    for (int i = 0; i < m_users.size(); ++i) {
        const UserAccount &u = m_users.at(i);
        QList<QStandardItem *> row;
        auto *name = cell(u.displayName());
        name->setIcon(userIcon);
        name->setData(i, IndexRole);
        row.append(name);
        if (pg) {
            const auto has = [&u](const char *attr) {
                return yesNo(u.serverPrivileges.contains(QLatin1String(attr)));
            };
            row << cell(has("LOGIN")) << cell(has("SUPERUSER")) << cell(has("CREATEDB")) << cell(has("CREATEROLE")) << cell(has("REPLICATION"))
                << (u.connectionLimit < 0 ? cell(i18n("No limit"), -1) : number(u.connectionLimit)) << cell(u.validUntil);
        } else {
            row << cell(u.name) << cell(u.host) << cell(u.plugin) << cell(expiry(u.passwordLifetime), u.passwordLifetime) << cell(yesNo(u.locked))
                << number(u.maxQueries) << number(u.maxUpdates) << number(u.maxConnections) << number(u.maxUserConnections) << cell(sslType(u.sslType))
                << cell(u.sslCipher) << cell(u.x509Issuer) << cell(u.x509Subject);
        }
        m_model->appendRow(row);
    }
    m_view->header()->resizeSections(QHeaderView::ResizeToContents);
    m_stack->setCurrentWidget(m_view);
    for (const UserAccount &u : selected) {
        selectUser(u.name, u.host);
    }
    updateActions();
}

QString UserList::summary() const
{
    if (!m_loaded) {
        return QString();
    }
    const int shown = m_proxy->rowCount();
    const QString total = m_engine == Engine::PostgreSQL ? i18np("%1 role", "%1 roles", m_users.size()) : i18np("%1 user", "%1 users", m_users.size());
    return shown == m_users.size() ? total : i18nc("users: total, shown", "%1, %2 shown", total, shown);
}

QList<UserAccount> UserList::selectedUsers() const
{
    QList<UserAccount> out;
    if (m_stack->currentWidget() != m_view) {
        return out;
    }
    for (const QModelIndex &index : m_view->selectionModel()->selectedRows(0)) {
        const int i = index.data(IndexRole).toInt();
        if (i >= 0 && i < m_users.size()) {
            out.append(m_users.at(i));
        }
    }
    return out;
}

void UserList::selectUser(const QString &name, const QString &host)
{
    for (int r = 0; r < m_proxy->rowCount(); ++r) {
        const QModelIndex index = m_proxy->index(r, 0);
        const int i = index.data(IndexRole).toInt();
        if (i >= 0 && i < m_users.size() && m_users.at(i).name == name && m_users.at(i).host == host) {
            m_view->selectionModel()->select(index, QItemSelectionModel::Select | QItemSelectionModel::Rows);
            m_view->setCurrentIndex(index);
        }
    }
}

QTreeView *UserList::view() const
{
    return m_view;
}

QAction *UserList::editAction() const
{
    return m_editAction;
}

QAction *UserList::newAction() const
{
    return m_newAction;
}

QAction *UserList::deleteAction() const
{
    return m_deleteAction;
}

QAction *UserList::privilegesAction() const
{
    return m_privilegesAction;
}

void UserList::updateActions()
{
    const bool open = !m_id.isNull() && m_manager->isOpen(m_id);
    const int selected = selectedUsers().size();
    m_editAction->setEnabled(open && selected == 1);
    m_privilegesAction->setEnabled(open && selected == 1);
    m_deleteAction->setEnabled(open && selected > 0);
    m_newAction->setEnabled(open);
    m_refreshAction->setEnabled(open);
}

void UserList::deleteSelected(bool confirm)
{
    const QList<UserAccount> users = selectedUsers();
    if (users.isEmpty()) {
        return;
    }
    QStringList names;
    for (const UserAccount &u : users) {
        names.append(u.displayName());
    }
    if (confirm
        && KMessageBox::warningContinueCancelList(this,
                                                  i18np("Delete this user? Its privileges are removed too.",
                                                        "Delete these %1 users? Their privileges are removed too.",
                                                        users.size()),
                                                  names,
                                                  i18nc("@title:window", "Delete Users"),
                                                  KStandardGuiItem::del(),
                                                  KStandardGuiItem::cancel(),
                                                  QString(),
                                                  KMessageBox::Dangerous)
            != KMessageBox::Continue) {
        return;
    }
    auto failures = std::make_shared<QStringList>();
    m_manager->run(
        m_id,
        m_database,
        this,
        [users, failures](Connection *c, DbError *error) {
            if (!c) {
                return;
            }
            const UserServer server = UserServer::of(c);
            for (const UserAccount &u : users) {
                // Si rilegge l'account: PostgreSQL revoca prima i privilegi.
                UserAccount full;
                DbError e;
                if (!UserAdmin::load(c, u.name, u.host, &full, &e)) {
                    full = u;
                }
                for (const QString &sql : UserAdmin::dropScript(server, full)) {
                    if (!c->execute(sql, nullptr, &e)) {
                        failures->append(QStringLiteral("%1: %2").arg(u.displayName(), e.message));
                        break;
                    }
                }
            }
            Q_UNUSED(error)
        },
        [this, failures](const DbError &error) {
            if (!error.isEmpty()) {
                failures->append(error.message);
            }
            if (!failures->isEmpty()) {
                KMessageBox::errorList(this, i18n("Some users were not deleted."), *failures);
            }
            refresh();
        });
}

} // namespace SQLNav::Ui
