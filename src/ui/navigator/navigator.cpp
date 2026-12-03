// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "ui/navigator/navigator.h"

#include "ui/connection/connectionmanager.h"
#include "ui/connection/connectionui.h"
#include "ui/icons.h"

#include <KLocalizedString>

#include <QHeaderView>
#include <QLineEdit>
#include <QMap>
#include <QPainter>
#include <QSortFilterProxyModel>
#include <QStandardItemModel>
#include <QStyledItemDelegate>
#include <QTreeView>
#include <QVBoxLayout>

namespace SQLNav::Ui
{

using namespace SQLNav::Core;

namespace
{
constexpr int KindRole = Qt::UserRole + 1;
constexpr int IdRole = Qt::UserRole + 2;
constexpr int EnvColorRole = Qt::UserRole + 3;

/// Disegna una striscia verticale con il colore dell'ambiente a sinistra della connessione.
class EnvironmentDelegate : public QStyledItemDelegate
{
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        QStyledItemDelegate::paint(painter, option, index);
        const QColor color = index.data(EnvColorRole).value<QColor>();
        if (color.isValid()) {
            const QRect r = option.rect;
            painter->fillRect(QRect(r.left(), r.top() + 2, 3, r.height() - 4), color);
        }
    }
};
} // namespace

Navigator::Navigator(ConnectionManager *manager, QWidget *parent)
    : QWidget(parent)
    , m_manager(manager)
    , m_model(new QStandardItemModel(this))
    , m_proxy(new QSortFilterProxyModel(this))
    , m_view(new QTreeView(this))
    , m_search(new QLineEdit(this))
{
    m_proxy->setSourceModel(m_model);
    m_proxy->setRecursiveFilteringEnabled(true);
    m_proxy->setFilterCaseSensitivity(Qt::CaseInsensitive);
    m_proxy->setSortCaseSensitivity(Qt::CaseInsensitive);
    m_proxy->setSortLocaleAware(true);

    m_view->setModel(m_proxy);
    m_view->setHeaderHidden(true);
    m_view->setFrameShape(QFrame::NoFrame);
    m_view->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_view->setContextMenuPolicy(Qt::CustomContextMenu);
    m_view->setItemDelegate(new EnvironmentDelegate(m_view));
    m_view->setSortingEnabled(true);
    m_view->sortByColumn(0, Qt::AscendingOrder);

    m_search->setPlaceholderText(i18n("Search…"));
    m_search->setClearButtonEnabled(true);
    connect(m_search, &QLineEdit::textChanged, m_proxy, &QSortFilterProxyModel::setFilterFixedString);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(m_view, 1);
    layout->addWidget(m_search);

    connect(m_view->selectionModel(), &QItemSelectionModel::currentChanged, this, &Navigator::selectionChanged);
    connect(m_view, &QTreeView::activated, this, [this](const QModelIndex &index) {
        if (Kind(index.data(KindRole).toInt()) == Kind::Connection) {
            Q_EMIT connectionActivated(QUuid::fromString(index.data(IdRole).toString()));
        }
    });
    connect(m_view, &QTreeView::customContextMenuRequested, this, [this](const QPoint &pos) {
        Q_EMIT contextMenuRequested(m_view->viewport()->mapToGlobal(pos));
    });

    connect(m_manager->store(), &ConnectionStore::changed, this, &Navigator::rebuild);
    connect(m_manager, &ConnectionManager::stateChanged, this, &Navigator::updateConnection);
    rebuild();
}

QTreeView *Navigator::view() const
{
    return m_view;
}

void Navigator::decorate(QStandardItem *item, const QUuid &id) const
{
    const ConnectionProfile *p = m_manager->store()->find(id);
    if (!p) {
        return;
    }
    const auto info = m_manager->info(id);
    item->setText(p->name);
    item->setIcon(engineIcon(p->engine, info.state == ConnectionManager::State::Open));
    item->setData(environmentColor(p->environment), EnvColorRole);

    QStringList tip{QStringLiteral("<b>%1</b>").arg(p->name.toHtmlEscaped()), engineDisplayName(p->engine)};
    if (isNetworkEngine(p->engine)) {
        tip.append(QStringLiteral("%1@%2:%3").arg(p->user, p->host).arg(p->effectivePort()).toHtmlEscaped());
        if (p->ssh.enabled) {
            tip.append(i18n("via SSH %1", p->ssh.host.toHtmlEscaped()));
        }
    } else {
        tip.append(p->sqliteFile.toHtmlEscaped());
    }
    if (p->environment != Environment::None) {
        tip.append(i18n("Environment: %1", environmentName(p->environment)));
    }
    if (info.state == ConnectionManager::State::Opening) {
        tip.append(i18n("Connecting…"));
    }
    item->setToolTip(tip.join(QStringLiteral("<br/>")));

    // Figli: i database, solo a connessione aperta.
    item->removeRows(0, item->rowCount());
    if (info.state == ConnectionManager::State::Open) {
        for (const QString &db : info.databases) {
            auto *child = new QStandardItem(icon(QStringLiteral("sqlnav-database")), db);
            child->setData(int(Kind::Database), KindRole);
            child->setData(id.toString(), IdRole);
            item->appendRow(child);
        }
    }
}

void Navigator::rebuild()
{
    const QUuid selected = currentConnection();
    m_model->clear();

    QMap<QString, QStandardItem *> groups;
    for (const auto &p : m_manager->store()->profiles()) {
        auto *item = new QStandardItem;
        item->setData(int(Kind::Connection), KindRole);
        item->setData(p.id.toString(), IdRole);
        decorate(item, p.id);
        if (p.group.isEmpty()) {
            m_model->appendRow(item);
            continue;
        }
        QStandardItem *&group = groups[p.group];
        if (!group) {
            group = new QStandardItem(QIcon::fromTheme(QStringLiteral("folder")), p.group);
            group->setData(int(Kind::Group), KindRole);
            m_model->appendRow(group);
        }
        group->appendRow(item);
    }
    m_view->expandAll();
    for (int i = 0; i < m_model->rowCount(); ++i) {
        // Le connessioni aperte mostrano i database, quelle chiuse no.
        QStandardItem *top = m_model->item(i);
        if (Kind(top->data(KindRole).toInt()) == Kind::Connection && top->rowCount() == 0) {
            m_view->collapse(m_proxy->mapFromSource(top->index()));
        }
    }
    if (!selected.isNull()) {
        selectConnection(selected);
    }
    Q_EMIT selectionChanged();
}

QStandardItem *Navigator::findConnectionItem(const QUuid &id) const
{
    const QString key = id.toString();
    const auto matches = m_model->match(m_model->index(0, 0), IdRole, key, -1, Qt::MatchExactly | Qt::MatchRecursive);
    for (const QModelIndex &idx : matches) {
        if (Kind(idx.data(KindRole).toInt()) == Kind::Connection) {
            return m_model->itemFromIndex(idx);
        }
    }
    return nullptr;
}

void Navigator::updateConnection(const QUuid &id)
{
    if (QStandardItem *item = findConnectionItem(id)) {
        decorate(item, id);
        if (m_manager->isOpen(id)) {
            m_view->expand(m_proxy->mapFromSource(item->index()));
        }
    }
    Q_EMIT selectionChanged();
}

void Navigator::selectConnection(const QUuid &id)
{
    if (QStandardItem *item = findConnectionItem(id)) {
        m_view->setCurrentIndex(m_proxy->mapFromSource(item->index()));
    }
}

QModelIndex Navigator::currentSourceIndex() const
{
    return m_proxy->mapToSource(m_view->currentIndex());
}

Navigator::Kind Navigator::currentKind() const
{
    const QModelIndex idx = currentSourceIndex();
    return idx.isValid() ? Kind(idx.data(KindRole).toInt()) : Kind::None;
}

QUuid Navigator::currentConnection() const
{
    const QModelIndex idx = currentSourceIndex();
    if (!idx.isValid() || currentKind() == Kind::Group) {
        return {};
    }
    return QUuid::fromString(idx.data(IdRole).toString());
}

QString Navigator::currentDatabase() const
{
    return currentKind() == Kind::Database ? currentSourceIndex().data(Qt::DisplayRole).toString() : QString();
}

} // namespace SQLNav::Ui
