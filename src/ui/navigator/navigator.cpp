// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "ui/navigator/navigator.h"

#include "platform/uiplatform.h"
#include "ui/appearance.h"

#include "ui/connection/connectionmanager.h"
#include "ui/connection/connectionui.h"
#include "ui/icons.h"

#include <KLocalizedString>

#include <QHeaderView>
#include <QLineEdit>
#include <QMimeData>
#include <QMap>
#include <QPainter>
#include <QSortFilterProxyModel>
#include <QStandardItemModel>
#include <QStyledItemDelegate>
#include <QTreeView>
#include <QVBoxLayout>

#include <functional>

namespace SQLNav::Ui
{

using namespace SQLNav::Core;

namespace
{
constexpr int KindRole = Qt::UserRole + 1;
constexpr int IdRole = Qt::UserRole + 2;
constexpr int EnvColorRole = Qt::UserRole + 3;
constexpr int DatabaseRole = Qt::UserRole + 4;
constexpr int SchemaRole = Qt::UserRole + 5;
constexpr int CategoryRole = Qt::UserRole + 6;
constexpr int ObjectKindRole = Qt::UserRole + 7;
constexpr int NameRole = Qt::UserRole + 8;
constexpr int TableRole = Qt::UserRole + 9;
constexpr int ArgsRole = Qt::UserRole + 10;
constexpr int SortRole = Qt::UserRole + 11;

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

/// Filtro di ricerca: i segnaposto ("Caricamento…") non corrispondono mai.
class NavigatorFilter : public QSortFilterProxyModel
{
public:
    using QSortFilterProxyModel::QSortFilterProxyModel;

protected:
    bool filterAcceptsRow(int row, const QModelIndex &parent) const override
    {
        const QModelIndex idx = sourceModel()->index(row, 0, parent);
        if (!filterRegularExpression().pattern().isEmpty() && Navigator::Kind(idx.data(KindRole).toInt()) == Navigator::Kind::Placeholder) {
            return false;
        }
        return QSortFilterProxyModel::filterAcceptsRow(row, parent);
    }
};

/// Modello dell'albero con il trascinamento delle tabelle: si trascinano le
/// tabelle e si rilasciano su un database (MySQL, SQLite), uno schema
/// (PostgreSQL), una categoria o un oggetto del contenitore di destinazione.
class NavigatorModel : public QStandardItemModel
{
public:
    NavigatorModel(ConnectionManager *manager, QObject *parent)
        : QStandardItemModel(parent)
        , m_manager(manager)
    {
    }

    std::function<void(const QUuid &source, const QList<ObjectRef> &tables, const QUuid &target, const QString &database, const QString &schema)> onDrop;

    Qt::ItemFlags flags(const QModelIndex &index) const override
    {
        Qt::ItemFlags f = QStandardItemModel::flags(index) & ~(Qt::ItemIsDragEnabled | Qt::ItemIsDropEnabled);
        if (isTable(index)) {
            f |= Qt::ItemIsDragEnabled;
        }
        if (target(index)) {
            f |= Qt::ItemIsDropEnabled;
        }
        return f;
    }
    Qt::DropActions supportedDropActions() const override
    {
        return Qt::CopyAction;
    }
    Qt::DropActions supportedDragActions() const override
    {
        return Qt::CopyAction;
    }
    QStringList mimeTypes() const override
    {
        return {tablesMimeType()};
    }
    QMimeData *mimeData(const QModelIndexList &indexes) const override
    {
        QString source;
        QList<ObjectRef> tables;
        for (const QModelIndex &i : indexes) {
            if (i.column() != 0 || !isTable(i)) {
                continue;
            }
            if (!source.isEmpty() && i.data(IdRole).toString() != source) {
                return nullptr; // tabelle di più connessioni
            }
            source = i.data(IdRole).toString();
            ObjectRef ref;
            ref.database = i.data(DatabaseRole).toString();
            ref.schema = i.data(SchemaRole).toString();
            ref.name = i.data(NameRole).toString();
            tables.append(ref);
        }
        return tablesMimeData(QUuid::fromString(source), tables);
    }
    bool canDropMimeData(const QMimeData *data, Qt::DropAction, int, int, const QModelIndex &parent) const override
    {
        return data && data->hasFormat(tablesMimeType()) && target(parent).has_value();
    }
    bool dropMimeData(const QMimeData *data, Qt::DropAction action, int row, int column, const QModelIndex &parent) override
    {
        QUuid source;
        QList<ObjectRef> tables;
        if (!canDropMimeData(data, action, row, column, parent) || !onDrop || !decodeTablesMimeData(data, &source, &tables)) {
            return false;
        }
        const auto [id, database, schema] = *target(parent);
        // Dopo il rilascio: il menu non si apre dentro l'evento di trascinamento.
        QMetaObject::invokeMethod(
            this,
            [this, source, tables, id, database, schema] {
                onDrop(source, tables, id, database, schema);
            },
            Qt::QueuedConnection);
        return false; // l'albero non cambia: lo aggiorna il catalogo
    }

private:
    static bool isTable(const QModelIndex &index)
    {
        return Navigator::Kind(index.data(KindRole).toInt()) == Navigator::Kind::Object && ObjectKind(index.data(ObjectKindRole).toInt()) == ObjectKind::Table;
    }
    /// Connessione, database e schema di destinazione del nodo.
    std::optional<std::tuple<QUuid, QString, QString>> target(const QModelIndex &index) const
    {
        const auto kind = Navigator::Kind(index.data(KindRole).toInt());
        const QUuid id = QUuid::fromString(index.data(IdRole).toString());
        const QString database = index.data(DatabaseRole).toString();
        const QString schema = index.data(SchemaRole).toString();
        const bool postgres = m_manager->engine(id) == Engine::PostgreSQL;
        switch (kind) {
        case Navigator::Kind::Database:
            if (postgres) {
                return std::nullopt; // si rilascia su uno schema
            }
            return std::make_tuple(id, database, QString());
        case Navigator::Kind::Schema:
        case Navigator::Kind::Category:
        case Navigator::Kind::Object:
            if (database.isEmpty() || (postgres && schema.isEmpty())) {
                return std::nullopt;
            }
            return std::make_tuple(id, database, schema);
        default:
            return std::nullopt;
        }
    }

    ConnectionManager *m_manager;
};

QStandardItem *makeItem(Navigator::Kind kind, const QUuid &id, const QIcon &icon, const QString &text)
{
    auto *item = new QStandardItem(icon, text);
    item->setData(int(kind), KindRole);
    item->setData(id.toString(), IdRole);
    item->setData(text, SortRole);
    return item;
}
} // namespace

Navigator::Navigator(ConnectionManager *manager, QWidget *parent)
    : QWidget(parent)
    , m_manager(manager)
    , m_model(new NavigatorModel(manager, this))
    , m_proxy(new NavigatorFilter(this))
    , m_view(new QTreeView(this))
    , m_search(new QLineEdit(this))
{
    m_proxy->setSourceModel(m_model);
    m_proxy->setRecursiveFilteringEnabled(true);
    m_proxy->setFilterCaseSensitivity(Qt::CaseInsensitive);
    m_proxy->setSortCaseSensitivity(Qt::CaseInsensitive);
    m_proxy->setSortLocaleAware(true);
    m_proxy->setSortRole(SortRole);

    m_view->setModel(m_proxy);
    m_view->setHeaderHidden(true);
    m_view->setFrameShape(QFrame::NoFrame);
    m_view->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_view->setContextMenuPolicy(Qt::CustomContextMenu);
    m_view->setItemDelegate(new EnvironmentDelegate(m_view));
    m_view->setSortingEnabled(true);
    m_view->sortByColumn(0, Qt::AscendingOrder);
    m_view->setUniformRowHeights(true);
    Platform::setupSidebar(m_view);
    // Trascinamento di tabelle (anche più d'una) su un altro database.
    m_view->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_view->setDragEnabled(true);
    m_view->setAcceptDrops(true);
    m_view->setDropIndicatorShown(true);
    m_view->setDragDropMode(QAbstractItemView::DragDrop);
    m_view->setDefaultDropAction(Qt::CopyAction);
    static_cast<NavigatorModel *>(m_model)->onDrop = [this](const QUuid &source, const QList<ObjectRef> &tables, const QUuid &target, const QString &database, const QString &schema) {
        Q_EMIT tablesDropped(source, tables, target, database, schema);
    };

    m_search->setPlaceholderText(i18n("Search…"));
    m_search->setClearButtonEnabled(true);
    connect(m_search, &QLineEdit::textChanged, m_proxy, &QSortFilterProxyModel::setFilterFixedString);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(m_view, 1);
    layout->addWidget(m_search);

    connect(m_view->selectionModel(), &QItemSelectionModel::currentChanged, this, &Navigator::selectionChanged);
    // Selezione multipla (Ctrl/Maiusc): cambiano le azioni (Elimina tabelle…).
    connect(m_view->selectionModel(), &QItemSelectionModel::selectionChanged, this, &Navigator::selectionChanged);
    connect(m_view, &QTreeView::activated, this, [this](const QModelIndex &index) {
        const Kind kind = Kind(index.data(KindRole).toInt());
        const QUuid id = QUuid::fromString(index.data(IdRole).toString());
        if (kind == Kind::Connection) {
            Q_EMIT connectionActivated(id);
        } else if (kind == Kind::Object) {
            if (const auto obj = currentObject()) {
                Q_EMIT objectActivated(id, *obj);
            }
        }
    });
    connect(m_view, &QTreeView::customContextMenuRequested, this, [this](const QPoint &pos) {
        Q_EMIT contextMenuRequested(m_view->viewport()->mapToGlobal(pos));
    });
    connect(m_view, &QTreeView::expanded, this, &Navigator::onExpanded);
    connect(m_view, &QTreeView::collapsed, this, [this](const QModelIndex &proxyIndex) {
        m_expanded.remove(pathOf(m_proxy->mapToSource(proxyIndex)));
    });

    connect(m_manager->store(), &ConnectionStore::changed, this, &Navigator::rebuild);
    connect(m_manager, &ConnectionManager::stateChanged, this, &Navigator::updateConnection);
    connect(m_manager, &ConnectionManager::schemasChanged, this, &Navigator::updateSchemas);
    connect(m_manager, &ConnectionManager::objectsChanged, this, &Navigator::updateObjects);
    rebuild();
}

QTreeView *Navigator::view() const
{
    return m_view;
}

// --- Costruzione dell'albero -------------------------------------------------

void Navigator::setPlaceholder(QStandardItem *parent, const QString &text, bool error) const
{
    parent->removeRows(0, parent->rowCount());
    auto *item = new QStandardItem(text);
    item->setData(int(Kind::Placeholder), KindRole);
    item->setData(parent->data(IdRole), IdRole);
    item->setFlags(Qt::ItemIsEnabled);
    item->setToolTip(text);
    if (error) {
        item->setForeground(semanticColor(SemanticColor::Negative));
        item->setIcon(QIcon::fromTheme(QStringLiteral("dialog-error")));
    } else {
        item->setForeground(m_view->palette().placeholderText());
    }
    parent->appendRow(item);
}

void Navigator::decorate(QStandardItem *item, const QUuid &id) const
{
    const ConnectionProfile *p = m_manager->store()->find(id);
    if (!p) {
        return;
    }
    const auto info = m_manager->info(id);
    const bool opening = info.state == ConnectionManager::State::Opening;
    item->setText(opening ? i18nc("connection name while connecting", "%1 (connecting…)", p->name) : p->name);
    item->setData(p->name, SortRole);
    QFont font = item->font();
    font.setItalic(opening);
    item->setFont(font);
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

    // Figli: i database, solo a connessione aperta. Il contenuto si carica
    // quando il database viene espanso (segnaposto fino ad allora).
    item->removeRows(0, item->rowCount());
    if (info.state == ConnectionManager::State::Open) {
        for (const QString &db : info.databases) {
            QStandardItem *child = makeItem(Kind::Database, id, icon(QStringLiteral("sqlnav-database")), db);
            child->setData(db, DatabaseRole);
            setPlaceholder(child, i18n("Loading…"), false);
            item->appendRow(child);
        }
    }
}

void Navigator::rebuild()
{
    saveExpanded();
    const QUuid selected = currentConnection();
    m_model->clear();

    QMap<QString, QStandardItem *> groups;
    for (const auto &p : m_manager->store()->profiles()) {
        QStandardItem *item = makeItem(Kind::Connection, p.id, QIcon(), p.name);
        decorate(item, p.id);
        if (p.group.isEmpty()) {
            m_model->appendRow(item);
            continue;
        }
        QStandardItem *&group = groups[p.group];
        if (!group) {
            group = makeItem(Kind::Group, QUuid(), QIcon::fromTheme(QStringLiteral("folder")), p.group);
            m_model->appendRow(group);
        }
        group->appendRow(item);
    }
    // Gruppi espansi; connessioni aperte espanse; il resto come prima.
    for (int i = 0; i < m_model->rowCount(); ++i) {
        QStandardItem *top = m_model->item(i);
        if (Kind(top->data(KindRole).toInt()) == Kind::Group) {
            m_view->expand(m_proxy->mapFromSource(top->index()));
        }
    }
    for (const auto &p : m_manager->store()->profiles()) {
        if (m_manager->isOpen(p.id)) {
            if (QStandardItem *item = findConnectionItem(p.id)) {
                m_view->expand(m_proxy->mapFromSource(item->index()));
            }
        }
    }
    restoreExpanded(m_model->invisibleRootItem());
    if (!selected.isNull()) {
        selectConnection(selected);
    }
    Q_EMIT selectionChanged();
}

void Navigator::updateConnection(const QUuid &id)
{
    if (QStandardItem *item = findConnectionItem(id)) {
        saveExpanded();
        decorate(item, id);
        if (m_manager->isOpen(id)) {
            m_view->expand(m_proxy->mapFromSource(item->index()));
            restoreExpanded(item);
        }
    }
    Q_EMIT selectionChanged();
}

void Navigator::onExpanded(const QModelIndex &proxyIndex)
{
    const QModelIndex src = m_proxy->mapToSource(proxyIndex);
    m_expanded.insert(pathOf(src));
    const Kind kind = Kind(src.data(KindRole).toInt());
    const QUuid id = QUuid::fromString(src.data(IdRole).toString());
    const QString db = src.data(DatabaseRole).toString();
    if (kind == Kind::Database) {
        if (m_manager->hasSchemas(id)) {
            if (m_manager->schemasState(id, db) == ConnectionManager::LoadState::Loaded) {
                updateSchemas(id, db);
            } else {
                m_manager->loadSchemas(id, db);
            }
        } else if (m_manager->objectsState(id, db, QString()) == ConnectionManager::LoadState::Loaded) {
            updateObjects(id, db, QString());
        } else {
            m_manager->loadObjects(id, db, QString());
        }
    } else if (kind == Kind::Schema) {
        const QString schema = src.data(SchemaRole).toString();
        if (m_manager->objectsState(id, db, schema) == ConnectionManager::LoadState::Loaded) {
            updateObjects(id, db, schema);
        } else {
            m_manager->loadObjects(id, db, schema);
        }
    }
}

void Navigator::updateSchemas(const QUuid &id, const QString &database)
{
    QStandardItem *dbItem = findContainer(id, database, QString());
    if (!dbItem) {
        return;
    }
    switch (m_manager->schemasState(id, database)) {
    case ConnectionManager::LoadState::NotLoaded:
    case ConnectionManager::LoadState::Loading:
        setPlaceholder(dbItem, i18n("Loading…"), false);
        return;
    case ConnectionManager::LoadState::Failed:
        setPlaceholder(dbItem, m_manager->catalogError(id, database), true);
        return;
    case ConnectionManager::LoadState::Loaded:
        break;
    }
    // Già popolato con gli stessi schemi: non toccare (conserva l'espansione).
    QStringList current;
    for (int i = 0; i < dbItem->rowCount(); ++i) {
        if (Kind(dbItem->child(i)->data(KindRole).toInt()) == Kind::Schema) {
            current.append(dbItem->child(i)->data(SchemaRole).toString());
        }
    }
    const QStringList schemas = m_manager->schemas(id, database);
    if (current == schemas && !schemas.isEmpty()) {
        return;
    }
    saveExpanded();
    dbItem->removeRows(0, dbItem->rowCount());
    for (const QString &schema : schemas) {
        QStandardItem *item = makeItem(Kind::Schema, id, icon(QStringLiteral("sqlnav-schema")), schema);
        item->setData(database, DatabaseRole);
        item->setData(schema, SchemaRole);
        setPlaceholder(item, i18n("Loading…"), false);
        dbItem->appendRow(item);
    }
    restoreExpanded(dbItem);
}

void Navigator::updateObjects(const QUuid &id, const QString &database, const QString &schema)
{
    QStandardItem *container = findContainer(id, database, schema);
    if (!container) {
        return;
    }
    switch (m_manager->objectsState(id, database, schema)) {
    case ConnectionManager::LoadState::NotLoaded:
    case ConnectionManager::LoadState::Loading:
        // Durante un aggiornamento si lascia il contenuto attuale.
        if (container->rowCount() == 0 || Kind(container->child(0)->data(KindRole).toInt()) == Kind::Placeholder) {
            setPlaceholder(container, i18n("Loading…"), false);
        }
        return;
    case ConnectionManager::LoadState::Failed:
        setPlaceholder(container, m_manager->catalogError(id, database, schema), true);
        return;
    case ConnectionManager::LoadState::Loaded:
        break;
    }

    // Selezione corrente da ripristinare dopo la ricostruzione.
    const auto selectedObject = currentObject();
    const QUuid selectedId = currentConnection();
    saveExpanded();
    container->removeRows(0, container->rowCount());

    const QList<ObjectKind> kinds = m_manager->objectKinds(id);
    QMap<int, QStandardItem *> categories;
    auto categoryItem = [&](ObjectCategory cat) {
        QStandardItem *&item = categories[int(cat)];
        if (!item) {
            item = makeItem(Kind::Category, id, categoryIcon(cat), categoryName(cat));
            item->setData(database, DatabaseRole);
            item->setData(schema, SchemaRole);
            item->setData(int(cat), CategoryRole);
            item->setData(QStringLiteral("%1").arg(int(cat), 2, 10, QLatin1Char('0')), SortRole);
        }
        return item;
    };
    // Le categorie del motore compaiono anche se vuote (come nel riferimento).
    for (ObjectKind k : kinds) {
        ObjectCategory cat;
        if (navigatorCategory(k, &cat)) {
            categoryItem(cat);
        }
    }
    const auto objects = m_manager->objects(id, database, schema);
    for (const ObjectInfo &o : objects) {
        ObjectCategory cat;
        if (!navigatorCategory(o.ref.kind, &cat)) {
            continue;
        }
        QStandardItem *item = makeItem(Kind::Object, id, objectKindIcon(o.ref.kind), o.ref.displayName());
        item->setData(database, DatabaseRole);
        item->setData(schema, SchemaRole);
        item->setData(int(cat), CategoryRole);
        item->setData(int(o.ref.kind), ObjectKindRole);
        item->setData(o.ref.name, NameRole);
        item->setData(o.ref.table, TableRole);
        item->setData(o.ref.arguments, ArgsRole);
        if (!o.ref.table.isEmpty()) {
            item->setToolTip(i18nc("trigger or index on table", "%1 on %2", o.ref.name, o.ref.table));
        }
        categoryItem(cat)->appendRow(item);
    }
    for (QStandardItem *cat : std::as_const(categories)) {
        container->appendRow(cat);
    }
    restoreExpanded(container);
    if (selectedObject && selectedId == id && selectedObject->database == database && selectedObject->schema == schema) {
        selectObject(id, *selectedObject);
    }
}

// --- Ricerca dei nodi --------------------------------------------------------

QStandardItem *Navigator::findConnectionItem(const QUuid &id) const
{
    const QString key = id.toString();
    for (int i = 0; i < m_model->rowCount(); ++i) {
        QStandardItem *top = m_model->item(i);
        if (Kind(top->data(KindRole).toInt()) == Kind::Connection && top->data(IdRole).toString() == key) {
            return top;
        }
        for (int j = 0; j < top->rowCount(); ++j) {
            QStandardItem *child = top->child(j);
            if (Kind(child->data(KindRole).toInt()) == Kind::Connection && child->data(IdRole).toString() == key) {
                return child;
            }
        }
    }
    return nullptr;
}

QStandardItem *Navigator::findChild(QStandardItem *parent, Kind kind, const QString &name) const
{
    if (!parent) {
        return nullptr;
    }
    const int role = kind == Kind::Database ? DatabaseRole : (kind == Kind::Schema ? SchemaRole : Qt::DisplayRole);
    for (int i = 0; i < parent->rowCount(); ++i) {
        QStandardItem *child = parent->child(i);
        if (Kind(child->data(KindRole).toInt()) == kind && child->data(role).toString() == name) {
            return child;
        }
    }
    return nullptr;
}

QStandardItem *Navigator::findContainer(const QUuid &id, const QString &database, const QString &schema) const
{
    QStandardItem *db = findChild(findConnectionItem(id), Kind::Database, database);
    if (!db || schema.isEmpty()) {
        return db;
    }
    return findChild(db, Kind::Schema, schema);
}

void Navigator::selectConnection(const QUuid &id)
{
    if (QStandardItem *item = findConnectionItem(id)) {
        m_view->setCurrentIndex(m_proxy->mapFromSource(item->index()));
    }
}

void Navigator::selectDatabase(const QUuid &id, const QString &database)
{
    if (QStandardItem *item = findContainer(id, database, QString())) {
        const QModelIndex idx = m_proxy->mapFromSource(item->index());
        m_view->setCurrentIndex(idx);
        m_view->scrollTo(idx);
    }
}

void Navigator::selectObject(const QUuid &id, const ObjectRef &object)
{
    ObjectCategory cat;
    if (!navigatorCategory(object.kind, &cat)) {
        return;
    }
    QStandardItem *container = findContainer(id, object.database, object.schema);
    if (!container) {
        return;
    }
    for (int i = 0; i < container->rowCount(); ++i) {
        QStandardItem *catItem = container->child(i);
        if (Kind(catItem->data(KindRole).toInt()) != Kind::Category || catItem->data(CategoryRole).toInt() != int(cat)) {
            continue;
        }
        for (int j = 0; j < catItem->rowCount(); ++j) {
            QStandardItem *o = catItem->child(j);
            if (o->data(ObjectKindRole).toInt() == int(object.kind) && o->data(NameRole).toString() == object.name
                && o->data(TableRole).toString() == object.table && o->data(ArgsRole).toString() == object.arguments) {
                const QModelIndex idx = m_proxy->mapFromSource(o->index());
                m_view->setCurrentIndex(idx);
                m_view->scrollTo(idx);
                return;
            }
        }
    }
}

// --- Stato espanso -------------------------------------------------------------

QString Navigator::pathOf(const QModelIndex &sourceIndex) const
{
    QStringList parts;
    for (QModelIndex i = sourceIndex; i.isValid(); i = i.parent()) {
        const Kind kind = Kind(i.data(KindRole).toInt());
        QString key;
        switch (kind) {
        case Kind::Connection:
            key = i.data(IdRole).toString();
            break;
        case Kind::Category:
            key = QString::number(i.data(CategoryRole).toInt());
            break;
        default:
            key = i.data(Qt::DisplayRole).toString();
            break;
        }
        parts.prepend(QString::number(int(kind)) + QLatin1Char(':') + key);
    }
    return parts.join(QLatin1Char('/'));
}

void Navigator::saveExpanded()
{
    // m_expanded è aggiornato da expanded/collapsed; qui si registrano anche i
    // nodi espansi prima di un cambio del filtro di ricerca.
    std::function<void(const QModelIndex &)> walk = [&](const QModelIndex &proxyParent) {
        for (int i = 0; i < m_proxy->rowCount(proxyParent); ++i) {
            const QModelIndex idx = m_proxy->index(i, 0, proxyParent);
            if (m_view->isExpanded(idx)) {
                m_expanded.insert(pathOf(m_proxy->mapToSource(idx)));
                walk(idx);
            }
        }
    };
    walk(QModelIndex());
}

void Navigator::restoreExpanded(QStandardItem *from)
{
    if (!from) {
        return;
    }
    for (int i = 0; i < from->rowCount(); ++i) {
        QStandardItem *child = from->child(i);
        if (child->rowCount() == 0) {
            continue;
        }
        if (m_expanded.contains(pathOf(child->index()))) {
            const QModelIndex idx = m_proxy->mapFromSource(child->index());
            if (!m_view->isExpanded(idx)) {
                m_view->expand(idx); // onExpanded carica il contenuto se serve
            }
            restoreExpanded(child);
        }
    }
}

// --- Selezione -----------------------------------------------------------------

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
    return currentSourceIndex().data(DatabaseRole).toString();
}

QString Navigator::currentSchema() const
{
    return currentSourceIndex().data(SchemaRole).toString();
}

std::optional<ObjectCategory> Navigator::currentCategory() const
{
    const Kind kind = currentKind();
    if (kind != Kind::Category && kind != Kind::Object) {
        return std::nullopt;
    }
    return ObjectCategory(currentSourceIndex().data(CategoryRole).toInt());
}

namespace
{
ObjectRef objectAt(const QModelIndex &idx)
{
    ObjectRef ref;
    ref.database = idx.data(DatabaseRole).toString();
    ref.schema = idx.data(SchemaRole).toString();
    ref.kind = ObjectKind(idx.data(ObjectKindRole).toInt());
    ref.name = idx.data(NameRole).toString();
    ref.table = idx.data(TableRole).toString();
    ref.arguments = idx.data(ArgsRole).toString();
    return ref;
}
} // namespace

QList<ObjectRef> Navigator::selectedObjects() const
{
    const auto current = currentObject();
    if (!current) {
        return {};
    }
    const QString id = currentSourceIndex().data(IdRole).toString();
    QList<ObjectRef> objects;
    for (const QModelIndex &proxy : m_view->selectionModel()->selectedRows()) {
        const QModelIndex idx = m_proxy->mapToSource(proxy);
        if (Kind(idx.data(KindRole).toInt()) != Kind::Object || idx.data(IdRole).toString() != id) {
            continue;
        }
        const ObjectRef ref = objectAt(idx);
        if (ref.database == current->database && ref.schema == current->schema && !objects.contains(ref)) {
            objects.append(ref);
        }
    }
    // Il corrente per primo; se Ctrl+clic l'ha deselezionato, non c'è.
    if (const qsizetype i = objects.indexOf(*current); i > 0) {
        objects.move(i, 0);
    } else if (objects.isEmpty()) {
        objects.append(*current);
    }
    return objects;
}

std::optional<ObjectRef> Navigator::currentObject() const
{
    if (currentKind() != Kind::Object) {
        return std::nullopt;
    }
    return objectAt(currentSourceIndex());
}

} // namespace SQLNav::Ui
