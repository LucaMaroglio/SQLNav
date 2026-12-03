// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "ui/data/dataview.h"

#include "ui/connection/connectionmanager.h"
#include "ui/data/filterpanel.h"
#include "ui/data/formview.h"
#include "ui/data/tabledatamodel.h"
#include "ui/data/valueeditor.h"
#include "ui/highlight.h"
#include "ui/icons.h"

#include <KConfigGroup>
#include <KLocalizedString>
#include <KMessageBox>
#include <KMessageWidget>
#include <KSharedConfig>

#include <QActionGroup>
#include <QApplication>
#include <QClipboard>
#include <QDialog>
#include <QDialogButtonBox>
#include <QEventLoop>
#include <QTimer>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QSpinBox>
#include <QStackedWidget>
#include <QTableView>
#include <QToolBar>
#include <QToolButton>
#include <QVBoxLayout>

namespace SQLNav::Ui
{

using namespace SQLNav::Core;

namespace
{
constexpr int kBlockSize = 250;
const QList<qint64> kPageSizes{100, 500, 1000, 5000, 10000, -1};

enum CopyFormat {
    CopyInsert,
    CopyUpdate,
    CopyTsvData,
    CopyTsvNames,
    CopyTsvBoth,
    CopyJson,
};

KConfigGroup recordsConfig()
{
    return KSharedConfig::openConfig()->group(QStringLiteral("Records"));
}

bool isNullValue(const QVariant &v)
{
    return !v.isValid() || v.isNull();
}

/// Valore come testo per TSV: NULL vuoto, binari in esadecimale, tab e a capo come spazi.
QString tsvValue(const QVariant &v)
{
    if (isNullValue(v)) {
        return {};
    }
    if (v.typeId() == QMetaType::QByteArray) {
        return QStringLiteral("0x") + QString::fromLatin1(v.toByteArray().toHex());
    }
    QString s = v.toString();
    s.replace(QLatin1Char('\t'), QLatin1Char(' '));
    s.replace(QLatin1String("\r\n"), QStringLiteral(" "));
    s.replace(QLatin1Char('\n'), QLatin1Char(' '));
    return s;
}

QToolButton *barButton(QAction *action)
{
    auto *b = new QToolButton;
    b->setDefaultAction(action);
    b->setAutoRaise(true);
    b->setToolButtonStyle(Qt::ToolButtonIconOnly);
    return b;
}
} // namespace

DataView::DataView(ConnectionManager *manager, const QUuid &connection, const ObjectRef &object, QWidget *parent)
    : QWidget(parent)
    , m_manager(manager)
    , m_connection(connection)
    , m_object(object)
    , m_engine(manager->engine(connection))
    , m_dialect(m_engine)
    , m_model(new TableDataModel(this))
{
    m_pageSize = recordsConfig().readEntry("PageSize", qint64(1000));
    if (!kPageSizes.contains(m_pageSize)) {
        m_pageSize = 1000;
    }
    setupActions();
    setupUi();
    connect(m_manager, &ConnectionManager::stateChanged, this, &DataView::onConnectionStateChanged);
    updateState();
}

DataView::~DataView()
{
    if (m_stopFlag) {
        *m_stopFlag = true;
    }
}

QUuid DataView::connectionId() const
{
    return m_connection;
}

const ObjectRef &DataView::object() const
{
    return m_object;
}

bool DataView::isTable() const
{
    return m_object.kind == ObjectKind::Table;
}

QString DataView::title() const
{
    const Core::ConnectionProfile *p = m_manager->store()->find(m_connection);
    QString where = m_object.database;
    if (!m_object.schema.isEmpty()) {
        where += QLatin1Char('.') + m_object.schema;
    }
    QString t = QStringLiteral("%1@%2 (%3)").arg(m_object.name, where, p ? p->name : QString());
    if (hasChanges()) {
        t.prepend(QStringLiteral("* "));
    }
    return t;
}

QString DataView::statusText() const
{
    const int rows = m_model->rowCount();
    QString text;
    if (m_loading) {
        text = i18np("Loading… %1 record", "Loading… %1 records", rows);
    } else if (m_pageSize < 0) {
        text = i18np("%1 record", "%1 records", rows);
    } else {
        text = i18np("%1 record in page %2", "%1 records in page %2", rows, QString::number(m_page + 1));
    }
    if (m_total >= 0) {
        text += QStringLiteral(" — ") + i18np("%1 in total", "%1 in total", m_total);
    }
    const int changed = m_model->changedRowCount();
    if (changed > 0) {
        text += QStringLiteral(" — ") + i18np("%1 row changed, not applied yet", "%1 rows changed, not applied yet", changed);
    }
    return text;
}

bool DataView::hasChanges() const
{
    return m_model->hasChanges();
}

// --- Interfaccia ------------------------------------------------------------------

void DataView::setupActions()
{
    const auto make = [this](const QIcon &icon, const QString &text, auto slot) {
        auto *a = new QAction(icon, text, this);
        connect(a, &QAction::triggered, this, slot);
        return a;
    };
    m_applyAction = make(icon(QStringLiteral("sqlnav-commit")), i18n("Apply Changes"), &DataView::applyChanges);
    m_applyAction->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_S));
    m_applyAction->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    m_applyAction->setToolTip(i18n("Apply the changes in a single transaction (Ctrl+S)"));
    addAction(m_applyAction);
    m_revertAction = make(icon(QStringLiteral("sqlnav-rollback")), i18n("Discard Changes"), &DataView::revertChanges);
    m_addAction = make(QIcon::fromTheme(QStringLiteral("list-add")), i18n("Add Record"), &DataView::addRecord);
    m_addAction->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_Insert));
    m_addAction->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    addAction(m_addAction);
    m_deleteAction = make(QIcon::fromTheme(QStringLiteral("list-remove")), i18n("Delete Record"), &DataView::deleteRecords);
    m_deleteAction->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_Delete));
    m_deleteAction->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    m_deleteAction->setToolTip(i18n("Mark the selected records for deletion, or restore them (Ctrl+Del)"));
    addAction(m_deleteAction);
    // F5 è della finestra principale, che lo inoltra a questa scheda.
    m_refreshAction = make(QIcon::fromTheme(QStringLiteral("view-refresh")), i18n("Refresh"), &DataView::reload);
    m_refreshAction->setToolTip(i18n("Reload the page (F5)"));
    m_stopAction = make(QIcon::fromTheme(QStringLiteral("process-stop")), i18n("Stop"), &DataView::stop);
    m_editValueAction = make(QIcon::fromTheme(QStringLiteral("document-edit")), i18n("Value Editor…"), [this] {
        editValue(currentRow(), currentColumn());
    });
    m_editValueAction->setToolTip(i18n("Edit the value as text, JSON, hexadecimal or image"));
    m_setNullAction = make(icon(QStringLiteral("sqlnav-null")), i18n("Set to NULL"), &DataView::setNull);
    m_setNullAction->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_0));
    m_setNullAction->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    addAction(m_setNullAction);
    m_filterAction = make(QIcon::fromTheme(QStringLiteral("view-filter")), i18n("Filter"), [this](bool on) {
        m_filterPanel->setVisible(on);
        if (on && m_filterPanel->filter().conditions.isEmpty()) {
            FilterCondition c;
            c.column = m_model->columns().value(qMax(0, currentColumn())).name;
            m_filterPanel->addCondition(c);
        }
    });
    m_filterAction->setCheckable(true);
    m_sortAction = make(QIcon::fromTheme(QStringLiteral("view-sort")), i18n("Sort"), [this](bool on) {
        m_sortPanel->setVisible(on);
    });
    m_sortAction->setCheckable(true);
    m_previewAction = make(QIcon::fromTheme(QStringLiteral("document-preview")), i18n("Preview SQL"), [](bool on) {
        recordsConfig().writeEntry("PreviewSql", on);
    });
    m_previewAction->setCheckable(true);
    m_previewAction->setChecked(recordsConfig().readEntry("PreviewSql", true));
    m_previewAction->setToolTip(i18n("Show the SQL statements before applying the changes"));

    m_autoApplyAction = make(QIcon::fromTheme(QStringLiteral("document-save"), icon(QStringLiteral("sqlnav-commit"))), i18n("Save on Record Change"), [this](bool on) {
        recordsConfig().writeEntry("AutoApply", on);
        if (on) {
            autoApplyOtherRows();
        }
        updateState();
    });
    m_autoApplyAction->setCheckable(true);
    m_autoApplyAction->setChecked(recordsConfig().readEntry("AutoApply", false));
    m_autoApplyAction->setToolTip(i18n("When enabled, the changes to a record are saved as soon as you move to another record, "
                                       "without SQL preview. When disabled, the changes are collected and applied together with Apply Changes."));
    m_firstAction = make(QIcon::fromTheme(QStringLiteral("go-first")), i18n("First Page"), [this] {
        if (confirmDiscard()) {
            loadPage(0);
        }
    });
    m_prevAction = make(QIcon::fromTheme(QStringLiteral("go-previous")), i18n("Previous Page"), [this] {
        if (confirmDiscard()) {
            loadPage(qMax<qint64>(0, m_page - 1));
        }
    });
    m_nextAction = make(QIcon::fromTheme(QStringLiteral("go-next")), i18n("Next Page"), [this] {
        if (confirmDiscard()) {
            loadPage(m_page + 1);
        }
    });
    m_lastAction = make(QIcon::fromTheme(QStringLiteral("go-last")), i18n("Last Page"), [this] {
        if (confirmDiscard()) {
            goToLastPage();
        }
    });
    m_gridAction = make(QIcon::fromTheme(QStringLiteral("view-grid"), icon(QStringLiteral("sqlnav-table"))), i18n("Grid View"), [this] {
        showForm(false);
    });
    m_formAction = make(icon(QStringLiteral("sqlnav-form-view")), i18n("Form View"), [this] {
        showForm(true);
    });
    m_gridAction->setCheckable(true);
    m_formAction->setCheckable(true);
    m_gridAction->setChecked(true);
    auto *group = new QActionGroup(this);
    group->addAction(m_gridAction);
    group->addAction(m_formAction);
    m_prevRecordAction = make(QIcon::fromTheme(QStringLiteral("go-up")), i18n("Previous Record"), [this] {
        moveRecord(-1);
    });
    m_prevRecordAction->setShortcut(QKeySequence(Qt::ALT | Qt::Key_Up));
    m_prevRecordAction->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    addAction(m_prevRecordAction);
    m_nextRecordAction = make(QIcon::fromTheme(QStringLiteral("go-down")), i18n("Next Record"), [this] {
        moveRecord(1);
    });
    m_nextRecordAction->setShortcut(QKeySequence(Qt::ALT | Qt::Key_Down));
    m_nextRecordAction->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    addAction(m_nextRecordAction);
    // Nomi stabili (indipendenti dalla lingua) per test e strumenti.
    const std::pair<QAction *, const char *> named[] = {
        {m_applyAction, "apply"},         {m_revertAction, "revert"},       {m_addAction, "add_record"},     {m_deleteAction, "delete_record"},
        {m_refreshAction, "refresh"},     {m_stopAction, "stop"},           {m_editValueAction, "edit_value"}, {m_setNullAction, "set_null"},
        {m_filterAction, "filter"},       {m_sortAction, "sort"},           {m_previewAction, "preview_sql"}, {m_firstAction, "first_page"},
        {m_prevAction, "previous_page"},  {m_nextAction, "next_page"},      {m_lastAction, "last_page"},     {m_gridAction, "grid_view"},
        {m_formAction, "form_view"},      {m_autoApplyAction, "auto_apply"},      {m_prevRecordAction, "previous_record"}, {m_nextRecordAction, "next_record"},
    };
    for (const auto &[action, name] : named) {
        action->setObjectName(QString::fromLatin1(name));
    }
    // Ctrl+C è di Modifica ▸ Copia, che lo inoltra: qui la scorciatoia è solo mostrata nel menu.
    m_copyAction = make(QIcon::fromTheme(QStringLiteral("edit-copy")), i18n("Copy"), &DataView::copySelection);
    m_copyAction->setShortcut(QKeySequence::Copy);
    m_copyAction->setShortcutContext(Qt::WidgetShortcut);
}

void DataView::setupUi()
{
    auto *toolbar = new QToolBar;
    toolbar->setIconSize(QSize(16, 16));
    toolbar->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    toolbar->addAction(m_applyAction);
    toolbar->addAction(m_revertAction);
    toolbar->addAction(m_autoApplyAction);
    toolbar->addSeparator();
    toolbar->addAction(m_editValueAction);
    toolbar->addAction(m_setNullAction);
    toolbar->addSeparator();
    toolbar->addAction(m_filterAction);
    toolbar->addAction(m_sortAction);
    toolbar->addSeparator();
    toolbar->addAction(m_previewAction);
    // Solo icona per le azioni di cella, per lasciare spazio a quelle di modalità.
    for (QAction *a : {m_editValueAction, m_setNullAction}) {
        if (auto *button = qobject_cast<QToolButton *>(toolbar->widgetForAction(a))) {
            button->setToolButtonStyle(Qt::ToolButtonIconOnly);
        }
    }

    m_message = new KMessageWidget;
    m_message->setWordWrap(true);
    m_message->setCloseButtonVisible(true);
    m_message->hide();

    m_filterPanel = new FilterPanel;
    m_filterPanel->hide();
    connect(m_filterPanel, &FilterPanel::applyRequested, this, [this] {
        if (!confirmDiscard()) {
            return;
        }
        m_filter = m_filterPanel->filter();
        m_total = -1;
        loadPage(0);
    });
    m_sortPanel = new SortPanel;
    m_sortPanel->hide();
    connect(m_sortPanel, &SortPanel::applyRequested, this, [this] {
        if (!confirmDiscard()) {
            return;
        }
        m_sort = m_sortPanel->sort();
        loadPage(0);
    });

    m_table = new QTableView;
    m_table->setModel(m_model);
    m_table->setSelectionBehavior(QAbstractItemView::SelectItems);
    m_table->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_table->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed | QAbstractItemView::AnyKeyPressed);
    m_table->setWordWrap(false);
    m_table->setContextMenuPolicy(Qt::CustomContextMenu);
    m_table->verticalHeader()->setDefaultSectionSize(fontMetrics().height() + 6);
    m_table->verticalHeader()->setSectionResizeMode(QHeaderView::Fixed);
    m_table->horizontalHeader()->setSortIndicatorShown(false);
    m_table->horizontalHeader()->setHighlightSections(true);
    m_table->horizontalHeader()->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_table, &QTableView::customContextMenuRequested, this, &DataView::showGridMenu);
    connect(m_table->horizontalHeader(), &QHeaderView::customContextMenuRequested, this, [this](const QPoint &pos) {
        const int column = m_table->horizontalHeader()->logicalIndexAt(pos);
        if (column < 0) {
            return;
        }
        QMenu menu;
        menu.addAction(QIcon::fromTheme(QStringLiteral("view-sort-ascending")), i18n("Sort Ascending"), this, [this, column] {
            sortByColumn(column, 1);
        });
        menu.addAction(QIcon::fromTheme(QStringLiteral("view-sort-descending")), i18n("Sort Descending"), this, [this, column] {
            sortByColumn(column, -1);
        });
        menu.addAction(i18n("Remove Sort"), this, [this, column] {
            sortByColumn(column, 0);
        })->setEnabled(!m_sort.isEmpty());
        menu.addSeparator();
        menu.addAction(QIcon::fromTheme(QStringLiteral("view-filter")), i18n("Filter This Column…"), this, [this, column] {
            FilterCondition c;
            c.column = m_model->columns().value(column).name;
            m_filterPanel->addCondition(c);
            m_filterAction->setChecked(true);
            m_filterPanel->show();
        });
        menu.exec(m_table->horizontalHeader()->mapToGlobal(pos));
    });
    connect(m_table, &QTableView::doubleClicked, this, [this](const QModelIndex &index) {
        // Binari e celle non modificabili in linea: editor del valore (anche in sola lettura).
        if (!(m_model->flags(index) & Qt::ItemIsEditable)) {
            editValue(index.row(), index.column());
        }
    });
    // Salvataggio automatico all'uscita dal record. Rinviato al ciclo di eventi:
    // la vista chiude prima l'editor di cella, che scrive il valore nel modello.
    connect(m_table->selectionModel(), &QItemSelectionModel::currentRowChanged, this, [this](const QModelIndex &current, const QModelIndex &previous) {
        if (isAutoApply() && previous.isValid() && current.row() != previous.row()) {
            QTimer::singleShot(0, this, &DataView::autoApplyOtherRows);
        }
    });
    connect(m_table->selectionModel(), &QItemSelectionModel::selectionChanged, this, &DataView::updateState);
    connect(m_table->selectionModel(), &QItemSelectionModel::currentChanged, this, &DataView::updateState);
    connect(m_model, &QAbstractItemModel::dataChanged, this, &DataView::updateState);
    connect(m_model, &QAbstractItemModel::rowsInserted, this, &DataView::updateState);
    connect(m_model, &QAbstractItemModel::rowsRemoved, this, &DataView::updateState);
    connect(m_model, &QAbstractItemModel::modelReset, this, &DataView::updateState);

    m_form = new FormView(m_model);
    connect(m_form, &FormView::editValueRequested, this, &DataView::editValue);

    m_stack = new QStackedWidget;
    m_stack->addWidget(m_table);
    m_stack->addWidget(m_form);

    // Barra inferiore: record, SQL generato, pagine, vista.
    m_sqlLine = new QLineEdit;
    m_sqlLine->setObjectName(QStringLiteral("sql"));
    m_sqlLine->setReadOnly(true);
    m_sqlLine->setFrame(false);
    m_sqlLine->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    m_sqlLine->setToolTip(i18n("The query SQLNav runs to read this page"));
    m_sqlLine->setStyleSheet(QStringLiteral("QLineEdit { background: transparent; }"));
    m_sqlLine->setMinimumWidth(160);

    m_pageSpin = new QSpinBox;
    m_pageSpin->setRange(1, 1);
    m_pageSpin->setToolTip(i18n("Page"));
    m_pageSpin->setKeyboardTracking(false);
    connect(m_pageSpin, &QSpinBox::valueChanged, this, [this](int value) {
        if (value - 1 != m_page && !m_loading) {
            if (confirmDiscard()) {
                loadPage(value - 1);
            } else {
                QSignalBlocker block(m_pageSpin);
                m_pageSpin->setValue(int(m_page + 1));
            }
        }
    });
    m_pageInfo = new QLabel;
    m_recordInfo = new QLabel;

    m_pageSizeButton = new QToolButton;
    m_pageSizeButton->setIcon(QIcon::fromTheme(QStringLiteral("configure")));
    m_pageSizeButton->setToolTip(i18n("Records per page"));
    m_pageSizeButton->setAutoRaise(true);
    m_pageSizeButton->setPopupMode(QToolButton::InstantPopup);
    auto *sizeMenu = new QMenu(m_pageSizeButton);
    auto *sizeGroup = new QActionGroup(sizeMenu);
    for (qint64 size : kPageSizes) {
        QAction *a = sizeMenu->addAction(size < 0 ? i18n("All Records (read in blocks)") : i18np("%1 record per page", "%1 records per page", size));
        a->setCheckable(true);
        a->setChecked(size == m_pageSize);
        sizeGroup->addAction(a);
        connect(a, &QAction::triggered, this, [this, size] {
            setPageSize(size);
        });
    }
    m_pageSizeButton->setMenu(sizeMenu);

    auto *bottom = new QHBoxLayout;
    bottom->setContentsMargins(2, 0, 2, 0);
    bottom->setSpacing(0);
    for (QAction *a : {m_addAction, m_deleteAction, m_applyAction, m_revertAction, m_refreshAction, m_stopAction}) {
        bottom->addWidget(barButton(a));
    }
    bottom->addSpacing(6);
    bottom->addWidget(m_sqlLine, 1);
    bottom->addSpacing(6);
    // Navigazione tra i record: solo nella vista Form (QToolButton non segue
    // la visibilità dell'azione, quindi si nasconde il contenitore).
    m_recordNav = new QWidget;
    auto *recordLayout = new QHBoxLayout(m_recordNav);
    recordLayout->setContentsMargins(0, 0, 0, 0);
    recordLayout->setSpacing(0);
    recordLayout->addWidget(barButton(m_prevRecordAction));
    recordLayout->addWidget(m_recordInfo);
    recordLayout->addWidget(barButton(m_nextRecordAction));
    bottom->addWidget(m_recordNav);
    bottom->addSpacing(6);
    for (QAction *a : {m_firstAction, m_prevAction}) {
        bottom->addWidget(barButton(a));
    }
    bottom->addWidget(m_pageSpin);
    bottom->addWidget(m_pageInfo);
    for (QAction *a : {m_nextAction, m_lastAction}) {
        bottom->addWidget(barButton(a));
    }
    bottom->addWidget(m_pageSizeButton);
    bottom->addSpacing(6);
    bottom->addWidget(barButton(m_gridAction));
    bottom->addWidget(barButton(m_formAction));

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(2);
    layout->addWidget(toolbar);
    layout->addWidget(m_message);
    layout->addWidget(m_filterPanel);
    layout->addWidget(m_sortPanel);
    layout->addWidget(m_stack, 1);
    layout->addLayout(bottom);
}

void DataView::updateState()
{
    const bool busy = m_loading || m_applying;
    const bool connected = !m_connectionLost && m_manager->isOpen(m_connection);
    const bool changes = m_model->hasChanges();
    const int row = currentRow();
    const int column = currentColumn();
    const bool formMode = m_stack->currentWidget() == m_form;

    m_applyAction->setEnabled(changes && !busy && connected);
    m_revertAction->setEnabled(changes && !busy);
    m_previewAction->setEnabled(!isAutoApply());
    m_addAction->setEnabled(m_model->canInsert() && !busy);
    m_deleteAction->setEnabled(!busy && !selectedRows().isEmpty() && (m_model->canUpdate() || m_model->rowState(row) == TableDataModel::RowState::Inserted));
    m_refreshAction->setEnabled(!busy && connected);
    m_stopAction->setEnabled(m_loading);
    m_editValueAction->setEnabled(row >= 0 && column >= 0);
    const GridColumn col = m_model->columns().value(column);
    m_setNullAction->setEnabled(!busy && row >= 0 && column >= 0 && col.nullable && m_model->isCellEditable(row, column));

    const bool paged = m_pageSize > 0;
    const qint64 lastPage = (paged && m_total >= 0) ? qMax<qint64>(0, (m_total - 1) / m_pageSize) : -1;
    const bool mayHaveMore = paged && (lastPage >= 0 ? m_page < lastPage : m_model->rowCount() >= m_pageSize);
    m_firstAction->setEnabled(!busy && connected && paged && m_page > 0);
    m_prevAction->setEnabled(!busy && connected && paged && m_page > 0);
    m_nextAction->setEnabled(!busy && connected && mayHaveMore);
    m_lastAction->setEnabled(!busy && connected && paged && (lastPage < 0 ? mayHaveMore : m_page < lastPage));
    m_pageSpin->setEnabled(!busy && connected && paged);
    {
        QSignalBlocker block(m_pageSpin);
        m_pageSpin->setMaximum(lastPage >= 0 ? int(lastPage + 1) : 999999999);
        m_pageSpin->setValue(int(m_page + 1));
    }
    m_pageInfo->setText(lastPage >= 0 ? QStringLiteral(" / %1 ").arg(lastPage + 1) : QStringLiteral(" "));

    m_recordNav->setVisible(formMode);
    m_prevRecordAction->setEnabled(formMode && row > 0);
    m_nextRecordAction->setEnabled(formMode && row >= 0 && row < m_model->rowCount() - 1);
    m_recordInfo->setText(row >= 0 ? i18nc("record N of M", " %1 of %2 ", QString::number(row + 1), QString::number(m_model->rowCount())) : QString());

    Q_EMIT statusChanged();
    Q_EMIT titleChanged();
}

// --- Caricamento ------------------------------------------------------------------

TableQuery DataView::currentQuery(qint64 page) const
{
    TableQuery q;
    q.object = m_object;
    q.withRowid = m_withRowid;
    q.filter = m_filter;
    q.sort = m_sort;
    q.limit = m_pageSize;
    q.offset = m_pageSize > 0 ? page * m_pageSize : 0;
    return q;
}

void DataView::reload()
{
    if (confirmDiscard()) {
        loadPage(m_page);
    }
}

void DataView::loadPage(qint64 page)
{
    if (m_stopFlag) {
        *m_stopFlag = true; // un caricamento precedente si ferma al prossimo blocco
    }
    if (!m_manager->isOpen(m_connection)) {
        m_connectionLost = true;
        showError(i18n("The connection is closed: open it again to load the data."));
        updateState();
        return;
    }
    m_page = qMax<qint64>(0, page);
    const quint64 generation = ++m_generation;
    auto stopFlag = std::make_shared<std::atomic_bool>(false);
    m_stopFlag = stopFlag;
    m_loading = true;
    m_lastError.clear();
    if (m_message->messageType() == KMessageWidget::Error) {
        m_message->animatedHide();
    }

    const bool needInit = !m_initialized;
    const Engine engine = m_engine;
    const ObjectRef object = m_object;
    const TableQuery query = currentQuery(m_page);
    QPointer<DataView> guard(this);
    // Le consegne passano da qApp (vive nel thread principale): il QPointer si
    // controlla solo lì.
    const auto post = [guard](std::function<void(DataView *)> fn) {
        QMetaObject::invokeMethod(
            qApp,
            [guard, fn = std::move(fn)]() {
                if (guard) {
                    fn(guard.data());
                }
            },
            Qt::QueuedConnection);
    };

    m_manager->run(
        m_connection,
        m_object.database,
        this,
        [=](Connection *connection, DbError *error) {
            if (!connection) {
                return;
            }
            const SqlDialect dialect = connection->dialect();
            TableQuery q = query;
            if (needInit) {
                QList<ColumnInfo> columns = Catalog::create(engine)->columns(connection, object, error);
                if (!error->isEmpty()) {
                    return;
                }
                const bool hasPk = std::any_of(columns.cbegin(), columns.cend(), [](const ColumnInfo &c) {
                    return c.primaryKey;
                });
                q.withRowid = engine == Engine::SQLite && object.kind == ObjectKind::Table && !hasPk;
                post([columns, dialect, withRowid = q.withRowid](DataView *v) {
                    v->m_columnInfo = columns;
                    v->m_dialect = dialect;
                    v->m_withRowid = withRowid;
                    v->m_initialized = true;
                });
            }
            const QString sql = q.selectSql(dialect);
            post([generation, sql](DataView *v) {
                if (generation == v->m_generation) {
                    v->m_sql = sql;
                    v->m_sqlLine->setText(sql);
                    v->m_sqlLine->setCursorPosition(0);
                    v->m_sqlLine->setToolTip(sql);
                }
            });
            bool first = true;
            connection->query(
                sql,
                kBlockSize,
                [&](const QList<ColumnMeta> &meta, QList<QVariantList> &&rows) {
                    if (*stopFlag) {
                        return false;
                    }
                    post([generation, meta, rows = std::move(rows), isFirst = first](DataView *v) mutable {
                        if (generation != v->m_generation) {
                            return;
                        }
                        if (isFirst) {
                            v->onFirstBlock(meta);
                        }
                        v->m_model->appendRows(std::move(rows));
                    });
                    first = false;
                    return !*stopFlag;
                },
                error);
        },
        [this, generation, stopFlag](const DbError &error) {
            if (generation != m_generation) {
                return;
            }
            m_loading = false;
            if (!error.isEmpty() && !*stopFlag) {
                showError(error.message);
            } else if (*stopFlag) {
                m_message->setMessageType(KMessageWidget::Information);
                m_message->setText(i18n("Loading stopped: the grid shows only the records read so far."));
                m_message->animatedShow();
            }
            onLoadFinished(error);
        });
    updateState();
}

void DataView::onFirstBlock(const QList<ColumnMeta> &meta)
{
    const int visible = int(meta.size()) - (m_withRowid ? 1 : 0);
    QList<GridColumn> columns;
    for (int i = 0; i < visible; ++i) {
        const ColumnMeta &m = meta.at(i);
        GridColumn c;
        c.name = m.name;
        c.type = m.typeName;
        c.binary = m.binary;
        c.numeric = m.numeric;
        for (const ColumnInfo &info : std::as_const(m_columnInfo)) {
            if (info.name == m.name) {
                c.type = info.type;
                c.nullable = info.nullable;
                c.primaryKey = info.primaryKey;
                c.defaultValue = info.defaultValue;
                c.extra = info.extra;
                const QString t = info.type.toLower();
                if (t.contains(QLatin1String("blob")) || t.contains(QLatin1String("bytea")) || t.contains(QLatin1String("binary"))) {
                    c.binary = true;
                }
                break;
            }
        }
        columns.append(c);
    }

    QStringList oldNames;
    for (const auto &c : m_model->columns()) {
        oldNames.append(c.name);
    }
    QStringList names;
    for (const auto &c : columns) {
        names.append(c.name);
    }
    const bool sameColumns = names == oldNames;
    if (sameColumns) {
        m_model->clearRows();
    } else {
        m_model->setColumns(columns, m_withRowid);
        m_filterPanel->setColumns(names);
        m_sortPanel->setColumns(names);
        m_form->rebuild();
    }

    // Chiave per le modifiche: chiave primaria, o rowid per SQLite.
    QList<int> keys;
    m_keyNames.clear();
    for (int i = 0; i < columns.size(); ++i) {
        if (columns.at(i).primaryKey) {
            keys.append(i);
            m_keyNames.append(columns.at(i).name);
        }
    }
    if (m_withRowid) {
        keys = {visible};
        m_keyNames = {QStringLiteral("rowid")};
    }
    m_model->setKeyColumns(keys);
    m_model->setEditable(isTable() && !keys.isEmpty(), isTable());
    m_model->setRowOffset(m_pageSize > 0 ? m_page * m_pageSize : 0);

    if (!sameColumns) {
        // Larghezze iniziali secondo il contenuto del primo blocco, con un massimo.
        QMetaObject::invokeMethod(
            this,
            [this] {
                m_table->resizeColumnsToContents();
                for (int c = 0; c < m_model->columnCount(); ++c) {
                    m_table->setColumnWidth(c, qMin(m_table->columnWidth(c), 320));
                }
            },
            Qt::QueuedConnection);
        if (!isTable()) {
            m_message->setMessageType(KMessageWidget::Information);
            m_message->setText(i18n("Views are shown read-only."));
            m_message->animatedShow();
        } else if (keys.isEmpty()) {
            m_message->setMessageType(KMessageWidget::Information);
            m_message->setText(i18n("The table has no primary key: you can add records, but not change or delete them."));
            m_message->animatedShow();
        }
    }

    // Indicatore di ordinamento sulla prima colonna ordinata.
    QHeaderView *header = m_table->horizontalHeader();
    const int sortColumn = m_sort.isEmpty() ? -1 : int(names.indexOf(m_sort.first().column));
    header->setSortIndicatorShown(sortColumn >= 0);
    if (sortColumn >= 0) {
        header->setSortIndicator(sortColumn, m_sort.first().ascending ? Qt::AscendingOrder : Qt::DescendingOrder);
    }
}

void DataView::onLoadFinished(const DbError &error)
{
    Q_UNUSED(error)
    // Pagina incompleta: il totale è noto senza COUNT(*).
    if (m_pageSize > 0 && m_model->rowCount() < m_pageSize && m_lastError.isEmpty() && !(m_stopFlag && *m_stopFlag)) {
        m_total = m_page * m_pageSize + m_model->rowCount();
    } else if (m_pageSize < 0 && m_lastError.isEmpty() && !(m_stopFlag && *m_stopFlag)) {
        m_total = m_model->rowCount();
    }
    if (m_restoreRow >= 0 && m_model->rowCount() > 0) {
        const QModelIndex index = m_model->index(qMin(m_restoreRow, m_model->rowCount() - 1), qMax(0, m_restoreColumn));
        {
            // Il ripristino non è un'uscita dal record.
            QSignalBlocker block(m_table->selectionModel());
            m_table->setCurrentIndex(index);
        }
        m_table->selectionModel()->select(index, QItemSelectionModel::ClearAndSelect);
        m_table->scrollTo(index);
    }
    m_restoreRow = -1;
    m_restoreColumn = -1;
    if (m_stack->currentWidget() == m_form) {
        m_form->setCurrentRow(qMin(qMax(0, currentRow()), m_model->rowCount() - 1));
    }
    updateState();
}

void DataView::stop()
{
    if (m_stopFlag) {
        *m_stopFlag = true;
    }
    // Interrompe anche l'istruzione in corso sul server (es. COUNT o ORDER BY lenti).
    m_manager->cancelRunning(m_connection);
}

void DataView::goToLastPage()
{
    if (m_pageSize <= 0) {
        return;
    }
    if (m_total >= 0) {
        loadPage(qMax<qint64>(0, (m_total - 1) / m_pageSize));
        return;
    }
    // Serve il numero di righe: COUNT(*) con lo stesso filtro.
    const QString sql = currentQuery(m_page).countSql(m_dialect);
    auto count = std::make_shared<qint64>(-1);
    m_loading = true;
    updateState();
    m_manager->run(
        m_connection,
        m_object.database,
        this,
        [sql, count](Connection *connection, DbError *error) {
            if (!connection) {
                return;
            }
            QueryResult r;
            if (connection->execute(sql, &r, error) && !r.rows.isEmpty()) {
                *count = r.rows.first().value(0).toLongLong();
            }
        },
        [this, count](const DbError &error) {
            m_loading = false;
            if (!error.isEmpty()) {
                showError(error.message);
                updateState();
                return;
            }
            m_total = *count;
            loadPage(qMax<qint64>(0, (m_total - 1) / m_pageSize));
        });
}

void DataView::setPageSize(qint64 size)
{
    if (size == m_pageSize || !confirmDiscard()) {
        return;
    }
    m_pageSize = size;
    recordsConfig().writeEntry("PageSize", size);
    loadPage(0);
}

void DataView::showError(const QString &message)
{
    m_lastError = message;
    m_message->setMessageType(KMessageWidget::Error);
    m_message->setText(message);
    m_message->animatedShow();
}

void DataView::onConnectionStateChanged(const QUuid &id)
{
    if (id != m_connection) {
        return;
    }
    const auto state = m_manager->info(id).state;
    if (state == ConnectionManager::State::Closed && !m_connectionLost) {
        if (m_stopFlag) {
            *m_stopFlag = true;
        }
        m_connectionLost = true;
        m_loading = false;
        m_applying = false;
        m_message->setMessageType(KMessageWidget::Warning);
        m_message->setText(i18n("The connection is closed. The changes not applied are kept: open the connection again to apply them or to reload the data."));
        m_message->animatedShow();
    } else if (state == ConnectionManager::State::Open && m_connectionLost) {
        m_connectionLost = false;
        m_message->animatedHide();
        if (!m_model->hasChanges()) {
            loadPage(m_page);
        }
    }
    updateState();
}

bool DataView::confirmDiscard()
{
    if (!m_model->hasChanges()) {
        return true;
    }
    if (isAutoApply()) {
        // Come uscire dal record: si salva senza chiedere.
        m_form->commitAll();
        return applyRowsNow(m_model->changedRows());
    }
    const auto answer = KMessageBox::warningTwoActionsCancel(this,
                                                             i18n("There are changes not applied yet to %1. Apply them now?", m_object.name),
                                                             i18nc("@title:window", "Changes Not Applied"),
                                                             KGuiItem(i18n("Apply"), icon(QStringLiteral("sqlnav-commit"))),
                                                             KStandardGuiItem::discard());
    if (answer == KMessageBox::Cancel) {
        return false;
    }
    if (answer == KMessageBox::SecondaryAction) {
        m_model->revertAll();
        return true;
    }
    // Applica: l'operazione è asincrona e al termine ricarica la pagina; chi ha
    // chiesto di procedere riproverà.
    applyChanges();
    return false;
}

// --- Modifiche --------------------------------------------------------------------

EditTarget DataView::editTarget() const
{
    EditTarget t;
    t.object = m_object;
    t.keyColumns = m_keyNames;
    return t;
}

void DataView::applyChanges()
{
    // Chiude l'editor di cella aperto (il cambio di fuoco ne salva il contenuto).
    if (QWidget *focus = QApplication::focusWidget(); focus && m_stack->isAncestorOf(focus)) {
        m_sqlLine->setFocus();
    }
    if (!m_model->hasChanges() || m_applying) {
        return;
    }
    const QStringList statements = buildEditStatements(m_dialect, editTarget(), m_model->edits());
    if (statements.isEmpty()) {
        return;
    }
    if (m_previewAction->isChecked()) {
        QDialog dialog(this);
        dialog.setWindowTitle(i18nc("@title:window", "Apply Changes — SQL Preview"));
        dialog.resize(760, 420);
        auto *intro = new QLabel(i18np("This statement will run in a single transaction.",
                                       "These %1 statements will run in a single transaction: if one fails, no change is applied.",
                                       statements.size()));
        intro->setWordWrap(true);
        auto *text = new QPlainTextEdit;
        text->setReadOnly(true);
        text->setLineWrapMode(QPlainTextEdit::NoWrap);
        text->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
        text->setPlainText(m_dialect.beginTransaction() + QStringLiteral(";\n") + statements.join(QLatin1Char('\n')) + QStringLiteral("\nCOMMIT;"));
        highlightSql(text, m_engine);
        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
        buttons->button(QDialogButtonBox::Ok)->setText(i18n("Apply"));
        buttons->button(QDialogButtonBox::Ok)->setIcon(icon(QStringLiteral("sqlnav-commit")));
        connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        auto *layout = new QVBoxLayout(&dialog);
        layout->addWidget(intro);
        layout->addWidget(text, 1);
        layout->addWidget(buttons);
        if (dialog.exec() != QDialog::Accepted) {
            return;
        }
    }

    m_applying = true;
    updateState();
    auto result = std::make_shared<ApplyResult>();
    m_manager->run(
        m_connection,
        m_object.database,
        this,
        [statements, result](Connection *connection, DbError *) {
            if (connection) {
                *result = applyEdits(connection, statements);
            }
        },
        [this, statements, result](const DbError &error) {
            m_applying = false;
            if (!error.isEmpty() || !result->ok) {
                const QString message = !error.isEmpty() ? error.message : result->error.message;
                const QString statement = statements.value(result->failedStatement);
                // Messaggio nella scheda (non modale): le modifiche restano nella
                // griglia, da correggere e riapplicare.
                QString text = i18n("The changes have not been applied (the transaction was rolled back): %1", message.toHtmlEscaped());
                if (!statement.isEmpty()) {
                    text += QStringLiteral("<br><code>%1</code>").arg(statement.left(500).toHtmlEscaped());
                }
                showError(text);
                updateState();
                return;
            }
            m_model->revertAll(); // le modifiche sono nel database: si rilegge la pagina
            m_restoreRow = currentRow();
            m_restoreColumn = currentColumn();
            m_total = -1;
            loadPage(m_page);
        });
}

void DataView::revertChanges()
{
    if (m_model->hasChanges()) {
        m_model->revertAll();
        m_form->setCurrentRow(qMin(currentRow(), m_model->rowCount() - 1));
    }
}

void DataView::addRecord()
{
    const int row = m_model->addRow();
    if (row < 0) {
        return;
    }
    const QModelIndex index = m_model->index(row, 0);
    m_table->setCurrentIndex(index);
    m_table->scrollTo(index);
    if (m_stack->currentWidget() == m_form) {
        m_form->setCurrentRow(row);
    } else {
        m_table->setFocus();
    }
}

void DataView::deleteRecords()
{
    QList<int> rows = selectedRows();
    if (m_stack->currentWidget() == m_form) {
        rows = {m_form->currentRow()};
    }
    if (!isAutoApply()) {
        m_model->toggleDelete(rows);
        return;
    }
    // Salvataggio automatico: le righe si eliminano subito, dopo conferma.
    int existing = 0;
    for (int row : std::as_const(rows)) {
        if (m_model->rowState(row) != TableDataModel::RowState::Inserted) {
            ++existing;
        }
    }
    if (existing > 0
        && KMessageBox::warningContinueCancel(this,
                                              i18np("Delete %1 record from %2?", "Delete %1 records from %2?", existing, m_object.name),
                                              i18nc("@title:window", "Delete Records"),
                                              KStandardGuiItem::del())
            != KMessageBox::Continue) {
        return;
    }
    m_model->toggleDelete(rows);
    QList<int> deleted;
    for (int row : m_model->changedRows()) {
        if (m_model->rowState(row) == TableDataModel::RowState::Deleted) {
            deleted.append(row);
        }
    }
    applyRowsNow(deleted);
}

bool DataView::isAutoApply() const
{
    return m_autoApplyAction->isChecked();
}

void DataView::autoApplyOtherRows()
{
    if (!isAutoApply() || m_applying || m_loading || m_connectionLost) {
        return;
    }
    const int current = currentRow();
    QList<int> rows;
    for (int row : m_model->changedRows()) {
        if (row != current) {
            rows.append(row);
        }
    }
    applyRowsNow(rows);
}

bool DataView::applyRowsNow(const QList<int> &rows)
{
    const QList<RowEdit> edits = m_model->edits(rows);
    const QStringList statements = buildEditStatements(m_dialect, editTarget(), edits);
    if (statements.isEmpty() || m_applying) {
        return statements.isEmpty();
    }
    const bool needsReload = std::any_of(edits.cbegin(), edits.cend(), [](const RowEdit &e) {
        return e.kind != RowEdit::Kind::Update;
    });

    m_applying = true;
    updateState();
    QApplication::setOverrideCursor(Qt::BusyCursor);
    auto result = std::make_shared<ApplyResult>();
    bool finished = false;
    DbError runError;
    QEventLoop loop;
    m_manager->run(
        m_connection,
        m_object.database,
        this,
        [statements, result](Connection *connection, DbError *) {
            if (connection) {
                *result = applyEdits(connection, statements);
            }
        },
        [&](const DbError &error) {
            runError = error;
            finished = true;
            loop.quit();
        });
    if (!finished) {
        // Attesa breve (una transazione di poche righe): l'input dell'utente
        // resta in coda, così le righe non cambiano sotto i piedi.
        loop.exec(QEventLoop::ExcludeUserInputEvents);
    }
    QApplication::restoreOverrideCursor();
    m_applying = false;

    if (!runError.isEmpty() || !result->ok) {
        const QString message = !runError.isEmpty() ? runError.message : result->error.message;
        const QString statement = statements.value(result->failedStatement);
        QString text = i18n("The changes have not been applied (the transaction was rolled back): %1", message.toHtmlEscaped());
        if (!statement.isEmpty()) {
            text += QStringLiteral("<br><code>%1</code>").arg(statement.left(500).toHtmlEscaped());
        }
        showError(text);
        updateState();
        return false;
    }
    if (m_message->messageType() == KMessageWidget::Error) {
        m_message->animatedHide();
    }
    if (needsReload) {
        // Righe nuove (chiavi generate dal server) o eliminate: si rilegge la
        // pagina restando sulla stessa posizione. Le altre modifiche in sospeso
        // (la riga corrente) andrebbero perse: si salvano prima.
        const QList<int> others = m_model->changedRows();
        if (!others.isEmpty() && others != rows) {
            QList<int> pending;
            for (int row : others) {
                if (!rows.contains(row)) {
                    pending.append(row);
                }
            }
            if (!pending.isEmpty() && !applyRowsNow(pending)) {
                return true;
            }
        }
        m_model->revertAll();
        m_restoreRow = currentRow();
        m_restoreColumn = currentColumn();
        m_total = -1;
        loadPage(m_page);
    } else {
        m_model->acceptUpdatedRows(rows);
    }
    updateState();
    return true;
}

void DataView::editValue(int row, int column)
{
    if (row < 0 || column < 0 || row >= m_model->rowCount() || column >= m_model->columnCount()) {
        return;
    }
    const GridColumn col = m_model->columns().at(column);
    ValueEditorDialog::Options options;
    options.column = col.name;
    options.type = col.type;
    options.binary = col.binary;
    options.nullable = col.nullable;
    options.readOnly = !m_model->isCellEditable(row, column);
    ValueEditorDialog dialog(m_model->value(row, column), options, this);
    if (dialog.exec() == QDialog::Accepted && !options.readOnly) {
        m_model->setValue(row, column, dialog.value());
    }
}

void DataView::setNull()
{
    if (m_stack->currentWidget() == m_form) {
        m_model->setValue(currentRow(), currentColumn(), QVariant());
        return;
    }
    const auto indexes = m_table->selectionModel()->selectedIndexes();
    for (const QModelIndex &index : indexes) {
        if (m_model->columns().value(index.column()).nullable) {
            m_model->setValue(index.row(), index.column(), QVariant());
        }
    }
}

// --- Selezione, copia, menu -------------------------------------------------------

QList<int> DataView::selectedRows() const
{
    QList<int> rows;
    const auto indexes = m_table->selectionModel()->selectedIndexes();
    for (const QModelIndex &index : indexes) {
        if (!rows.contains(index.row())) {
            rows.append(index.row());
        }
    }
    if (rows.isEmpty() && m_table->currentIndex().isValid()) {
        rows.append(m_table->currentIndex().row());
    }
    std::sort(rows.begin(), rows.end());
    return rows;
}

int DataView::currentRow() const
{
    if (m_stack->currentWidget() == m_form) {
        return m_form->currentRow();
    }
    return m_table->currentIndex().isValid() ? m_table->currentIndex().row() : -1;
}

int DataView::currentColumn() const
{
    if (m_stack->currentWidget() == m_form) {
        // Nella vista Form il campo con il fuoco indica la colonna.
        return m_table->currentIndex().isValid() ? m_table->currentIndex().column() : 0;
    }
    return m_table->currentIndex().isValid() ? m_table->currentIndex().column() : -1;
}

void DataView::copySelection()
{
    copyAs(CopyTsvData);
}

void DataView::copyAs(int format)
{
    const auto indexes = m_table->selectionModel()->selectedIndexes();
    QList<int> rows = selectedRows();
    QList<int> columns;
    for (const QModelIndex &index : indexes) {
        if (!columns.contains(index.column())) {
            columns.append(index.column());
        }
    }
    if (columns.isEmpty() && m_table->currentIndex().isValid()) {
        columns.append(m_table->currentIndex().column());
    }
    std::sort(columns.begin(), columns.end());
    if (rows.isEmpty()) {
        return;
    }
    const auto &cols = m_model->columns();
    QString out;
    switch (format) {
    case CopyInsert:
    case CopyUpdate: {
        QList<RowEdit> edits;
        for (int row : std::as_const(rows)) {
            RowEdit e;
            e.kind = format == CopyInsert ? RowEdit::Kind::Insert : RowEdit::Kind::Update;
            for (int c = 0; c < cols.size(); ++c) {
                e.values.append({cols.at(c).name, m_model->value(row, c)});
            }
            for (int k : m_model->keyColumns()) {
                e.key.append(m_model->originalValue(row, k));
            }
            edits.append(e);
        }
        out = buildEditStatements(m_dialect, editTarget(), edits).join(QLatin1Char('\n'));
        break;
    }
    case CopyTsvData:
    case CopyTsvNames:
    case CopyTsvBoth: {
        QStringList lines;
        if (format != CopyTsvData) {
            QStringList names;
            for (int c : std::as_const(columns)) {
                names.append(cols.at(c).name);
            }
            lines.append(names.join(QLatin1Char('\t')));
        }
        if (format != CopyTsvNames) {
            for (int row : std::as_const(rows)) {
                QStringList values;
                for (int c : std::as_const(columns)) {
                    values.append(tsvValue(m_model->value(row, c)));
                }
                lines.append(values.join(QLatin1Char('\t')));
            }
        }
        out = lines.join(QLatin1Char('\n'));
        break;
    }
    case CopyJson: {
        QJsonArray array;
        for (int row : std::as_const(rows)) {
            QJsonObject obj;
            for (int c : std::as_const(columns)) {
                const QVariant v = m_model->value(row, c);
                if (isNullValue(v)) {
                    obj.insert(cols.at(c).name, QJsonValue::Null);
                } else if (v.typeId() == QMetaType::QByteArray) {
                    obj.insert(cols.at(c).name, QString::fromLatin1(v.toByteArray().toBase64()));
                } else if (cols.at(c).numeric) {
                    bool ok = false;
                    const double d = v.toString().toDouble(&ok);
                    obj.insert(cols.at(c).name, ok ? QJsonValue(d) : QJsonValue(v.toString()));
                } else {
                    obj.insert(cols.at(c).name, v.toString());
                }
            }
            array.append(obj);
        }
        out = QString::fromUtf8(QJsonDocument(array).toJson(QJsonDocument::Indented)).trimmed();
        break;
    }
    }
    QApplication::clipboard()->setText(out);
}

void DataView::filterByCurrentValue()
{
    const int row = currentRow();
    const int column = currentColumn();
    if (row < 0 || column < 0 || !confirmDiscard()) {
        return;
    }
    const QVariant v = m_model->value(row, column);
    FilterCondition c;
    c.column = m_model->columns().at(column).name;
    if (isNullValue(v)) {
        c.op = FilterOperator::IsNull;
    } else {
        c.op = FilterOperator::Equal;
        c.value = v.toString();
    }
    m_filter = m_filterPanel->filter();
    m_filter.conditions.append(c);
    m_filterPanel->setFilter(m_filter);
    m_filterAction->setChecked(true);
    m_filterPanel->show();
    m_total = -1;
    loadPage(0);
}

void DataView::sortByColumn(int column, int direction)
{
    if (!confirmDiscard()) {
        return;
    }
    if (direction == 0) {
        m_sort.clear();
    } else {
        m_sort = {{m_model->columns().value(column).name, direction > 0}};
    }
    m_sortPanel->setSort(m_sort);
    loadPage(0);
}

void DataView::showGridMenu(const QPoint &pos)
{
    const QModelIndex index = m_table->indexAt(pos);
    QMenu menu;
    menu.addAction(m_addAction);
    menu.addAction(m_deleteAction);
    menu.addSeparator();
    menu.addAction(m_setNullAction);
    menu.addAction(m_editValueAction);
    menu.addSeparator();
    menu.addAction(m_copyAction);
    QMenu *copyAs = menu.addMenu(i18n("Copy As"));
    copyAs->addAction(i18n("Insert Statement"), this, [this] {
        DataView::copyAs(CopyInsert);
    });
    copyAs->addAction(i18n("Update Statement"), this, [this] {
        DataView::copyAs(CopyUpdate);
    })->setEnabled(!m_keyNames.isEmpty());
    copyAs->addSeparator();
    copyAs->addAction(i18n("Tab-Separated Values (Data Only)"), this, [this] {
        DataView::copyAs(CopyTsvData);
    });
    copyAs->addAction(i18n("Tab-Separated Values (Field Names Only)"), this, [this] {
        DataView::copyAs(CopyTsvNames);
    });
    copyAs->addAction(i18n("Tab-Separated Values (Field Names and Data)"), this, [this] {
        DataView::copyAs(CopyTsvBoth);
    });
    copyAs->addSeparator();
    copyAs->addAction(QStringLiteral("JSON"), this, [this] {
        DataView::copyAs(CopyJson);
    });
    menu.addSeparator();
    menu.addAction(QIcon::fromTheme(QStringLiteral("view-filter")), i18n("Filter by This Value"), this, &DataView::filterByCurrentValue)->setEnabled(index.isValid());
    QMenu *sort = menu.addMenu(QIcon::fromTheme(QStringLiteral("view-sort")), i18n("Sort"));
    sort->setEnabled(index.isValid());
    sort->addAction(QIcon::fromTheme(QStringLiteral("view-sort-ascending")), i18n("Sort Ascending"), this, [this, index] {
        sortByColumn(index.column(), 1);
    });
    sort->addAction(QIcon::fromTheme(QStringLiteral("view-sort-descending")), i18n("Sort Descending"), this, [this, index] {
        sortByColumn(index.column(), -1);
    });
    sort->addAction(i18n("Remove Sort"), this, [this, index] {
        sortByColumn(index.column(), 0);
    })->setEnabled(!m_sort.isEmpty());
    menu.addSeparator();
    menu.addAction(m_refreshAction);
    menu.exec(m_table->viewport()->mapToGlobal(pos));
}

void DataView::showForm(bool form)
{
    if (form) {
        int row = currentRow();
        if (row < 0 && m_model->rowCount() > 0) {
            row = 0;
            m_table->setCurrentIndex(m_model->index(0, 0));
        }
        m_stack->setCurrentWidget(m_form);
        m_form->setCurrentRow(row);
    } else {
        const int row = m_form->currentRow();
        m_stack->setCurrentWidget(m_table);
        if (row >= 0 && row < m_model->rowCount()) {
            const QModelIndex index = m_model->index(row, qMax(0, m_table->currentIndex().column()));
            m_table->setCurrentIndex(index);
            m_table->scrollTo(index);
        }
    }
    m_gridAction->setChecked(!form);
    m_formAction->setChecked(form);
    updateState();
}

void DataView::moveRecord(int delta)
{
    if (m_stack->currentWidget() != m_form) {
        return;
    }
    const int row = qBound(0, m_form->currentRow() + delta, m_model->rowCount() - 1);
    m_form->setCurrentRow(row);
    m_table->setCurrentIndex(m_model->index(row, qMax(0, m_table->currentIndex().column())));
    updateState();
}

} // namespace SQLNav::Ui
