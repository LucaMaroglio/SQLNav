// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "ui/objects/objectlist.h"

#include "core/admin/useradmin.h"
#include "ui/admin/userlist.h"
#include "ui/icons.h"
#include "ui/objects/erdiagramview.h"

#include "ui/connection/connectionmanager.h"

#include <KConfigGroup>
#include <KLocalizedString>
#include <KSharedConfig>

#include <QDragEnterEvent>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMimeData>
#include <QSortFilterProxyModel>
#include <QStackedWidget>
#include <QStandardItemModel>
#include <QMenu>
#include <QToolBar>
#include <QToolButton>
#include <QTreeView>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>

namespace SQLNav::Ui
{

using namespace SQLNav::Core;

namespace
{
constexpr int IndexRole = Qt::UserRole + 1; // posizione in m_shown
constexpr int SortRole = Qt::UserRole + 2;

/// Modello della lista: trascinando le tabelle si producono i dati del
/// navigatore (tablesMimeData), da rilasciare su un altro database.
class ObjectListModel : public QStandardItemModel
{
public:
    using QStandardItemModel::QStandardItemModel;

    std::function<QMimeData *(const QModelIndexList &)> makeMimeData;

    QStringList mimeTypes() const override
    {
        return {tablesMimeType()};
    }
    Qt::DropActions supportedDragActions() const override
    {
        return Qt::CopyAction;
    }
    QMimeData *mimeData(const QModelIndexList &indexes) const override
    {
        return makeMimeData ? makeMimeData(indexes) : nullptr;
    }
};
} // namespace

ObjectList::ObjectList(ConnectionManager *manager, QWidget *parent)
    : QWidget(parent)
    , m_manager(manager)
    , m_path(new QLabel(this))
    , m_toolbar(new QToolBar(this))
    , m_search(new QLineEdit(this))
    , m_stack(new QStackedWidget(this))
    , m_message(new QLabel(this))
    , m_view(new QTreeView(this))
    , m_model(new ObjectListModel(this))
    , m_proxy(new QSortFilterProxyModel(this))
    , m_users(new UserList(manager, this))
    , m_diagram(new ErDiagramView(manager, this))
    , m_listButton(new QToolButton(this))
    , m_diagramButton(new QToolButton(this))
{
    m_path->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_search->setPlaceholderText(i18n("Search…"));
    m_search->setClearButtonEnabled(true);
    m_search->setMaximumWidth(220);
    m_search->setMinimumWidth(120);

    // Toolbar degli oggetti: riempita da setToolbarActions(). Il percorso si
    // restringe per primo quando lo spazio manca.
    m_toolbar->setObjectName(QStringLiteral("object_toolbar"));
    // Solo icone (come la toolbar degli Utenti); Importa ed Esporta con il testo.
    m_toolbar->setToolButtonStyle(Qt::ToolButtonIconOnly);
    m_toolbar->setIconSize(QSize(16, 16));
    m_toolbar->setFloatable(false);
    m_toolbar->setMovable(false);
    m_toolbar->hide();
    m_path->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_path->setMinimumWidth(40);

    auto *bar = new QHBoxLayout;
    bar->setContentsMargins(6, 4, 6, 4);
    bar->addWidget(m_toolbar);
    bar->addSpacing(6);
    bar->addWidget(m_path, 1);
    // Modalità: elenco o diagramma ER (tabelle).
    m_listButton->setObjectName(QStringLiteral("view_list"));
    m_listButton->setIcon(QIcon::fromTheme(QStringLiteral("view-list-details")));
    m_listButton->setToolTip(i18n("List"));
    m_diagramButton->setObjectName(QStringLiteral("view_diagram"));
    m_diagramButton->setIcon(icon(QStringLiteral("sqlnav-er-diagram")));
    m_diagramButton->setToolTip(i18n("ER Diagram (read-only)"));
    for (QToolButton *b : {m_listButton, m_diagramButton}) {
        b->setCheckable(true);
        b->setAutoRaise(true);
        bar->addWidget(b);
    }
    bar->addSpacing(6);
    connect(m_listButton, &QToolButton::clicked, this, [this] {
        setViewMode(ViewMode::List);
    });
    connect(m_diagramButton, &QToolButton::clicked, this, [this] {
        setViewMode(ViewMode::Diagram);
    });
    m_viewMode = KConfigGroup(KSharedConfig::openConfig(), QStringLiteral("ObjectList")).readEntry("ViewMode", QString()) == QLatin1String("diagram")
        ? ViewMode::Diagram
        : ViewMode::List;
    bar->addWidget(m_search);

    m_proxy->setSourceModel(m_model);
    m_proxy->setFilterCaseSensitivity(Qt::CaseInsensitive);
    m_proxy->setFilterKeyColumn(0);
    m_proxy->setSortRole(SortRole);
    m_proxy->setSortCaseSensitivity(Qt::CaseInsensitive);
    m_proxy->setSortLocaleAware(true);
    connect(m_search, &QLineEdit::textChanged, m_proxy, &QSortFilterProxyModel::setFilterFixedString);

    m_view->setModel(m_proxy);
    m_view->setRootIsDecorated(false);
    m_view->setUniformRowHeights(true);
    m_view->setAlternatingRowColors(true);
    m_view->setSortingEnabled(true);
    m_view->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_view->setSelectionBehavior(QAbstractItemView::SelectRows);
    // Ctrl/Maiusc+clic; le tabelle si trascinano su un altro database (nel
    // navigatore o nella lista Oggetti di un'altra finestra). Il rilascio sulla
    // lista lo gestisce ObjectList (anche quando mostra un messaggio).
    m_view->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_view->setDragDropMode(QAbstractItemView::DragOnly);
    m_view->setDefaultDropAction(Qt::CopyAction);
    m_view->setContextMenuPolicy(Qt::CustomContextMenu);
    m_message->setContextMenuPolicy(Qt::CustomContextMenu);
    setAcceptDrops(true);
    static_cast<ObjectListModel *>(m_model)->makeMimeData = [this](const QModelIndexList &indexes) -> QMimeData * {
        QList<ObjectRef> tables;
        for (const QModelIndex &idx : indexes) {
            const int i = idx.column() == 0 ? idx.data(IndexRole).toInt() : -1;
            if (i >= 0 && i < m_shown.size() && m_shown.at(i).ref.kind == ObjectKind::Table && !tables.contains(m_shown.at(i).ref)) {
                tables.append(m_shown.at(i).ref);
            }
        }
        return tablesMimeData(m_id, tables);
    };
    m_view->setFrameShape(QFrame::NoFrame);
    m_view->header()->setStretchLastSection(true);
    m_view->header()->setSortIndicator(0, Qt::AscendingOrder);

    m_message->setAlignment(Qt::AlignCenter);
    m_message->setWordWrap(true);
    m_message->setEnabled(false);
    m_message->setTextInteractionFlags(Qt::TextSelectableByMouse);

    m_stack->addWidget(m_message);
    m_stack->addWidget(m_view);
    m_stack->addWidget(m_users);
    m_stack->addWidget(m_diagram);
    connect(m_search, &QLineEdit::textChanged, m_users, &UserList::setFilter);
    connect(m_search, &QLineEdit::textChanged, m_diagram, &ErDiagramView::setFilter);
    connect(m_diagram, &ErDiagramView::currentTableChanged, this, &ObjectList::currentObjectChanged);
    connect(m_diagram, &ErDiagramView::selectionChanged, this, &ObjectList::selectionChanged);
    connect(m_diagram, &ErDiagramView::contextMenuRequested, this, &ObjectList::contextMenuRequested);
    connect(m_diagram, &ErDiagramView::tableActivated, this, [this](const QString &name) {
        if (const auto ref = tableRef(name)) {
            Q_EMIT objectActivated(m_id, *ref);
        }
    });
    connect(m_users, &UserList::summaryChanged, this, &ObjectList::summaryChanged);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addLayout(bar);
    layout->addWidget(m_stack, 1);

    connect(m_view->selectionModel(), &QItemSelectionModel::currentChanged, this, &ObjectList::currentObjectChanged);
    connect(m_view->selectionModel(), &QItemSelectionModel::selectionChanged, this, &ObjectList::selectionChanged);
    connect(m_view, &QTreeView::customContextMenuRequested, this, [this](const QPoint &pos) {
        Q_EMIT contextMenuRequested(m_view->viewport()->mapToGlobal(pos));
    });
    connect(m_message, &QLabel::customContextMenuRequested, this, [this](const QPoint &pos) {
        Q_EMIT contextMenuRequested(m_message->mapToGlobal(pos));
    });
    connect(m_view, &QTreeView::activated, this, [this] {
        if (const auto obj = currentObject()) {
            Q_EMIT objectActivated(m_id, *obj);
        }
    });
    connect(m_manager, &ConnectionManager::objectsChanged, this, [this](const QUuid &id, const QString &db, const QString &schema) {
        if (id == m_id && db == m_database && schema == m_schema) {
            reload();
        }
    });
    connect(m_manager, &ConnectionManager::stateChanged, this, [this](const QUuid &id) {
        if (id == m_id) {
            reload();
        }
    });
    reload();
}

void ObjectList::setContainer(const QUuid &id, const QString &database, const QString &schema, bool needSchema)
{
    if (id == m_id && database == m_database && schema == m_schema && needSchema == m_needSchema) {
        return;
    }
    m_id = id;
    m_database = database;
    m_schema = schema;
    m_needSchema = needSchema;
    if (!id.isNull() && !database.isEmpty() && !needSchema) {
        m_manager->loadObjects(id, database, schema); // no-op se già in cache
    }
    reload();
}

void ObjectList::setCategory(ObjectCategory category)
{
    if (category == ObjectCategory::Triggers) {
        category = ObjectCategory::Others;
    }
    if (category != m_category) {
        m_category = category;
        reload();
    }
}

ObjectCategory ObjectList::category() const
{
    return m_category;
}

void ObjectList::showMessage(const QString &text)
{
    m_model->clear();
    m_shown.clear();
    m_message->setText(text);
    m_stack->setCurrentWidget(m_message);
    Q_EMIT currentObjectChanged();
    Q_EMIT summaryChanged();
}

void ObjectList::setToolbarActions(const ToolbarActions &actions)
{
    m_actions = actions;
    m_toolbar->clear();
    m_newButton = nullptr;
    auto add = [this](QAction *a) {
        if (a) {
            m_toolbar->addAction(a);
        }
    };
    add(actions.open);
    add(actions.design);
    if (!actions.create.isEmpty()) {
        m_newButton = new QToolButton(m_toolbar);
        m_newButton->setObjectName(QStringLiteral("object_new"));
        m_newButton->setAutoRaise(true);
        m_newButton->setPopupMode(QToolButton::MenuButtonPopup);
        auto *menu = new QMenu(m_newButton);
        menu->addActions(actions.create);
        m_newButton->setMenu(menu);
        m_toolbar->addWidget(m_newButton);
    }
    add(actions.remove);
    m_toolbar->addSeparator();
    for (QAction *a : {actions.importData, actions.exportData}) {
        if (a) {
            m_toolbar->addAction(a);
            if (auto *button = qobject_cast<QToolButton *>(m_toolbar->widgetForAction(a))) {
                button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
            }
        }
    }
    if (actions.refresh) {
        m_toolbar->addSeparator();
        add(actions.refresh);
    }
    updateToolbar();
}

QToolBar *ObjectList::toolBar() const
{
    return m_toolbar;
}

void ObjectList::updateToolbar()
{
    m_toolbar->setVisible(!m_toolbar->actions().isEmpty() && m_category != ObjectCategory::Users);
    if (!m_newButton) {
        return;
    }
    // Nuovo: l'oggetto della categoria (tabella, vista, funzione).
    int index = 0;
    switch (m_category) {
    case ObjectCategory::Views:
        index = 1;
        break;
    case ObjectCategory::Functions:
        index = 2;
        break;
    default:
        break;
    }
    if (QAction *a = m_actions.create.value(index, m_actions.create.first()); a != m_newButton->defaultAction()) {
        m_newButton->setDefaultAction(a);
    }
}

void ObjectList::reload()
{
    updateModeButtons();
    updateToolbar();
    // Percorso mostrato sopra la lista.
    QStringList path;
    if (!m_database.isEmpty()) {
        path.append(m_database);
    }
    if (!m_schema.isEmpty()) {
        path.append(m_schema);
    }
    path.append(categoryName(m_category));
    m_path->setText(path.join(QStringLiteral(" › ")));

    if (m_category == ObjectCategory::Users) {
        if (m_id.isNull() || !m_manager->isOpen(m_id)) {
            showMessage(i18n("Open a connection to list its users."));
            return;
        }
        if (!Core::UserAdmin::supports(m_manager->engine(m_id))) {
            showMessage(i18n("SQLite databases have no users."));
            return;
        }
        m_model->clear();
        m_shown.clear();
        m_users->setConnection(m_id, m_database);
        m_stack->setCurrentWidget(m_users);
        Q_EMIT currentObjectChanged();
        Q_EMIT summaryChanged();
        return;
    }
    if (m_category == ObjectCategory::Queries) {
        showMessage(i18n("Not implemented yet."));
        return;
    }
    if (m_id.isNull() || !m_manager->isOpen(m_id)) {
        showMessage(i18n("Open a connection to list its objects."));
        return;
    }
    if (m_database.isEmpty()) {
        showMessage(i18n("Select a database to list its objects."));
        return;
    }
    if (m_needSchema) {
        showMessage(i18n("Select a schema to list its objects."));
        return;
    }
    switch (m_manager->objectsState(m_id, m_database, m_schema)) {
    case ConnectionManager::LoadState::NotLoaded:
    case ConnectionManager::LoadState::Loading:
        if ((m_stack->currentWidget() != m_view && m_stack->currentWidget() != m_diagram) || m_shown.isEmpty()) {
            showMessage(i18n("Loading…"));
        }
        return;
    case ConnectionManager::LoadState::Failed:
        showMessage(m_manager->catalogError(m_id, m_database, m_schema));
        return;
    case ConnectionManager::LoadState::Loaded:
        break;
    }

    const auto previous = currentObject();
    QList<ObjectInfo> shown;
    for (const ObjectInfo &o : m_manager->objects(m_id, m_database, m_schema)) {
        if (categoryContains(m_category, o.ref.kind)) {
            shown.append(o);
        }
    }

    // Colonne: nome + proprietà presenti in almeno un oggetto. "Tipo" solo se
    // la categoria contiene più tipi.
    QSet<ObjectKind> kinds;
    for (const ObjectInfo &o : std::as_const(shown)) {
        kinds.insert(o.ref.kind);
    }
    QStringList columns;
    for (const QString &key : listColumns(m_category)) {
        if (key == QLatin1String("type")) {
            if (kinds.size() > 1) {
                columns.append(key);
            }
            continue;
        }
        const bool present = std::any_of(shown.cbegin(), shown.cend(), [&key](const ObjectInfo &o) {
            return !o.property(key).isNull() && !o.property(key).toString().isEmpty();
        });
        if (present) {
            columns.append(key);
        }
    }

    m_model->clear();
    QStringList headers{i18nc("object property", "Name")};
    for (const QString &key : std::as_const(columns)) {
        headers.append(propertyLabel(key));
    }
    m_model->setHorizontalHeaderLabels(headers);
    for (qsizetype i = 0; i < shown.size(); ++i) {
        const ObjectInfo &o = shown.at(i);
        QList<QStandardItem *> row;
        auto *name = new QStandardItem(objectKindIcon(o.ref.kind), o.ref.displayName());
        name->setData(int(i), IndexRole);
        name->setData(o.ref.displayName(), SortRole);
        name->setDragEnabled(o.ref.kind == ObjectKind::Table);
        name->setDropEnabled(false);
        row.append(name);
        for (const QString &key : std::as_const(columns)) {
            auto *cell = new QStandardItem;
            cell->setDragEnabled(o.ref.kind == ObjectKind::Table);
            cell->setDropEnabled(false);
            if (key == QLatin1String("type")) {
                cell->setText(objectKindName(o.ref.kind));
                cell->setData(cell->text(), SortRole);
            } else {
                const QVariant v = o.property(key);
                cell->setText(formatProperty(key, v).simplified());
                if (isNumericProperty(key)) {
                    cell->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
                    cell->setData(v.isNull() ? QVariant(-1.0) : QVariant(v.toDouble()), SortRole);
                } else {
                    cell->setData(cell->text(), SortRole);
                }
            }
            row.append(cell);
        }
        m_model->appendRow(row);
    }
    m_shown = shown;
    // Riapplica l'ordinamento scelto dall'utente (l'indicatore non cambia, quindi
    // QTreeView non riordina da solo dopo il reset del modello).
    const int sortColumn = m_view->header()->sortIndicatorSection();
    m_proxy->sort(sortColumn >= 0 && sortColumn < m_model->columnCount() ? sortColumn : 0, m_view->header()->sortIndicatorOrder());
    for (int c = 0; c < m_model->columnCount(); ++c) {
        m_view->resizeColumnToContents(c);
        m_view->setColumnWidth(c, std::min(m_view->columnWidth(c) + 12, 320));
    }
    m_stack->setCurrentWidget(m_view);
    if (shown.isEmpty()) {
        showMessage(i18n("No objects of this kind."));
        return;
    }
    if (isShowingDiagram()) {
        QStringList tables;
        for (const ObjectInfo &o : std::as_const(shown)) {
            if (o.ref.kind == ObjectKind::Table) {
                tables.append(o.ref.name);
            }
        }
        m_diagram->setTables(m_id, m_database, m_schema, tables);
        m_stack->setCurrentWidget(m_diagram);
    }
    if (previous) {
        selectObject(*previous);
    }
    Q_EMIT currentObjectChanged();
    Q_EMIT summaryChanged();
}

void ObjectList::selectObject(const ObjectRef &object)
{
    if (m_stack->currentWidget() == m_diagram) {
        m_diagram->selectTable(object.name);
        return;
    }
    for (int r = 0; r < m_model->rowCount(); ++r) {
        const int i = m_model->item(r, 0)->data(IndexRole).toInt();
        if (m_shown.value(i).ref == object) {
            const QModelIndex idx = m_proxy->mapFromSource(m_model->index(r, 0));
            if (m_view->currentIndex() != idx) {
                m_view->setCurrentIndex(idx);
            }
            m_view->scrollTo(idx);
            return;
        }
    }
}

std::optional<ObjectRef> ObjectList::currentObject() const
{
    if (m_stack->currentWidget() == m_diagram) {
        const auto name = m_diagram->currentTable();
        return name ? tableRef(*name) : std::nullopt;
    }
    const QModelIndex idx = m_proxy->mapToSource(m_view->currentIndex());
    if (!idx.isValid() || m_stack->currentWidget() != m_view) {
        return std::nullopt;
    }
    const int i = m_model->item(idx.row(), 0)->data(IndexRole).toInt();
    if (i < 0 || i >= m_shown.size()) {
        return std::nullopt;
    }
    return m_shown.at(i).ref;
}

UserList *ObjectList::userList() const
{
    return m_users;
}

QString ObjectList::summary() const
{
    if (m_stack->currentWidget() == m_users) {
        return m_users->summary();
    }
    if (m_stack->currentWidget() != m_view && m_stack->currentWidget() != m_diagram) {
        return {};
    }
    return i18ncp("objects shown in the list, %2 = category", "%1 object in %2", "%1 objects in %2", m_shown.size(), categoryName(m_category));
}

QList<ObjectRef> ObjectList::selectedObjects() const
{
    if (m_stack->currentWidget() == m_diagram) {
        QList<ObjectRef> objects;
        for (const QString &name : m_diagram->selectedTables()) {
            if (const auto ref = tableRef(name)) {
                objects.append(*ref);
            }
        }
        return objects;
    }
    if (m_stack->currentWidget() != m_view) {
        return {};
    }
    QModelIndexList rows = m_view->selectionModel()->selectedRows();
    std::sort(rows.begin(), rows.end(), [](const QModelIndex &a, const QModelIndex &b) {
        return a.row() < b.row();
    });
    QList<ObjectRef> objects;
    for (const QModelIndex &proxy : std::as_const(rows)) {
        const int i = proxy.data(IndexRole).toInt();
        if (i >= 0 && i < m_shown.size()) {
            objects.append(m_shown.at(i).ref);
        }
    }
    if (const auto current = currentObject()) {
        if (const qsizetype i = objects.indexOf(*current); i > 0) {
            objects.move(i, 0);
        }
    }
    return objects;
}

ErDiagramView *ObjectList::diagram() const
{
    return m_diagram;
}

void ObjectList::setViewMode(ViewMode mode)
{
    if (mode != m_viewMode) {
        m_viewMode = mode;
        KConfigGroup g(KSharedConfig::openConfig(), QStringLiteral("ObjectList"));
        g.writeEntry("ViewMode", mode == ViewMode::Diagram ? QStringLiteral("diagram") : QStringLiteral("list"));
        reload();
    }
    updateModeButtons();
}

ObjectList::ViewMode ObjectList::viewMode() const
{
    return m_viewMode;
}

bool ObjectList::isShowingDiagram() const
{
    return m_viewMode == ViewMode::Diagram && m_category == ObjectCategory::Tables;
}

void ObjectList::updateModeButtons()
{
    const bool tables = m_category == ObjectCategory::Tables;
    m_listButton->setVisible(m_category != ObjectCategory::Users);
    m_diagramButton->setVisible(m_category != ObjectCategory::Users);
    m_diagramButton->setEnabled(tables);
    m_listButton->setChecked(!isShowingDiagram());
    m_diagramButton->setChecked(isShowingDiagram());
}

std::optional<ObjectRef> ObjectList::tableRef(const QString &name) const
{
    for (const ObjectInfo &o : m_shown) {
        if (o.ref.kind == ObjectKind::Table && o.ref.name == name) {
            return o.ref;
        }
    }
    return std::nullopt;
}

QTreeView *ObjectList::view() const
{
    return m_view;
}

bool ObjectList::acceptsTables(const QMimeData *data, QUuid *source, QList<ObjectRef> *tables) const
{
    QUuid from;
    QList<ObjectRef> list;
    if (m_id.isNull() || m_database.isEmpty() || m_needSchema || !m_manager->isOpen(m_id) || !decodeTablesMimeData(data, &from, &list)) {
        return false;
    }
    // Dallo stesso database/schema: per duplicare c'è il menu contestuale.
    const bool pg = m_manager->engine(m_id) == Engine::PostgreSQL;
    if (from == m_id && list.first().database == m_database && (!pg || list.first().schema == m_schema)) {
        return false;
    }
    if (source) {
        *source = from;
    }
    if (tables) {
        *tables = list;
    }
    return true;
}

void ObjectList::dragEnterEvent(QDragEnterEvent *event)
{
    if (acceptsTables(event->mimeData())) {
        event->setDropAction(Qt::CopyAction);
        event->accept();
    } else {
        event->ignore();
    }
}

void ObjectList::dragMoveEvent(QDragMoveEvent *event)
{
    if (acceptsTables(event->mimeData())) {
        event->setDropAction(Qt::CopyAction);
        event->accept();
    } else {
        event->ignore();
    }
}

void ObjectList::dropEvent(QDropEvent *event)
{
    QUuid source;
    QList<ObjectRef> tables;
    if (!acceptsTables(event->mimeData(), &source, &tables)) {
        event->ignore();
        return;
    }
    event->setDropAction(Qt::CopyAction);
    event->accept();
    // Dopo il rilascio: il menu non si apre dentro l'evento di trascinamento.
    QMetaObject::invokeMethod(
        this,
        [this, source, tables, id = m_id, database = m_database, schema = m_schema] {
            Q_EMIT tablesDropped(source, tables, id, database, schema);
        },
        Qt::QueuedConnection);
}

} // namespace SQLNav::Ui
