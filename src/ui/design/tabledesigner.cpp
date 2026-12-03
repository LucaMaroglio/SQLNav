// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "ui/design/tabledesigner.h"

#include "core/connection/connectionstore.h"
#include "ui/connection/connectionmanager.h"
#include "ui/highlight.h"
#include "ui/icons.h"

#include <KLocalizedString>
#include <KMessageBox>
#include <KMessageWidget>

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QFontDatabase>
#include <QFormLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPointer>
#include <QRegularExpression>
#include <QRegularExpressionValidator>
#include <QSplitter>
#include <QTabWidget>
#include <QTableView>
#include <QToolBar>
#include <QVBoxLayout>

#include <memory>

using namespace SQLNav::Core;

namespace SQLNav::Ui
{

namespace
{

bool isMySql(Engine e)
{
    return e == Engine::MySQL || e == Engine::MariaDB;
}

QStringList defaultSuggestions(Engine e)
{
    switch (e) {
    case Engine::PostgreSQL:
        return {QStringLiteral("NULL"), QStringLiteral("CURRENT_TIMESTAMP"), QStringLiteral("CURRENT_DATE"), QStringLiteral("now()"), QStringLiteral("gen_random_uuid()"),
                QStringLiteral("''"), QStringLiteral("0"), QStringLiteral("false"), QStringLiteral("true")};
    case Engine::SQLite:
        return {QStringLiteral("NULL"), QStringLiteral("CURRENT_TIMESTAMP"), QStringLiteral("CURRENT_DATE"), QStringLiteral("CURRENT_TIME"), QStringLiteral("''"), QStringLiteral("0")};
    default:
        return {QStringLiteral("NULL"), QStringLiteral("CURRENT_TIMESTAMP"), QStringLiteral("''"), QStringLiteral("0")};
    }
}

QStringList collationSuggestions(Engine e)
{
    switch (e) {
    case Engine::SQLite:
        return {QString(), QStringLiteral("BINARY"), QStringLiteral("NOCASE"), QStringLiteral("RTRIM")};
    case Engine::PostgreSQL:
        return {QString(), QStringLiteral("C"), QStringLiteral("POSIX"), QStringLiteral("und-x-icu")};
    case Engine::MySQL:
        return {QString(), QStringLiteral("utf8mb4_0900_ai_ci"), QStringLiteral("utf8mb4_unicode_ci"), QStringLiteral("utf8mb4_general_ci"), QStringLiteral("utf8mb4_bin")};
    case Engine::MariaDB:
        return {QString(), QStringLiteral("utf8mb4_unicode_ci"), QStringLiteral("utf8mb4_general_ci"), QStringLiteral("utf8mb4_uca1400_ai_ci"), QStringLiteral("utf8mb4_bin")};
    }
    return {};
}

QStringList referentialActions()
{
    return {QString(), QStringLiteral("CASCADE"), QStringLiteral("SET NULL"), QStringLiteral("SET DEFAULT"), QStringLiteral("RESTRICT"), QStringLiteral("NO ACTION")};
}

QStringList indexMethods(Engine e)
{
    if (isMySql(e)) {
        return {QString(), QStringLiteral("BTREE"), QStringLiteral("HASH"), QStringLiteral("FULLTEXT"), QStringLiteral("SPATIAL")};
    }
    return {QString(), QStringLiteral("btree"), QStringLiteral("hash"), QStringLiteral("gin"), QStringLiteral("gist"), QStringLiteral("brin"), QStringLiteral("spgist")};
}

/// Nome del trigger dal testo CREATE TRIGGER (senza schema né virgolette).
QString triggerName(const QString &definition)
{
    static const QRegularExpression re(QStringLiteral("^\\s*CREATE\\s+(?:OR\\s+REPLACE\\s+)?(?:DEFINER\\s*=\\s*\\S+\\s+)?(?:CONSTRAINT\\s+)?(?:TEMP(?:ORARY)?\\s+)?"
                                                      "TRIGGER\\s+(?:IF\\s+NOT\\s+EXISTS\\s+)?((?:[`\"\\[][^`\"\\]]+[`\"\\]]|[^\\s.(]+)(?:\\s*\\.\\s*(?:[`\"\\[][^`\"\\]]+[`\"\\]]|[^\\s.(]+))?)"),
                                       QRegularExpression::CaseInsensitiveOption);
    const auto m = re.match(definition);
    if (!m.hasMatch()) {
        return {};
    }
    QString name = m.captured(1);
    // Ultima parte di schema.nome, senza virgolette.
    static const QRegularExpression part(QStringLiteral("[`\"\\[]([^`\"\\]]+)[`\"\\]]|([^\\s.]+)"));
    QString last;
    auto it = part.globalMatch(name);
    while (it.hasNext()) {
        const auto pm = it.next();
        last = pm.captured(1).isEmpty() ? pm.captured(2) : pm.captured(1);
    }
    return last;
}

QAction *makeAction(QWidget *parent, const QIcon &icon, const QString &text, const QKeySequence &shortcut = {})
{
    auto *a = new QAction(icon, text, parent);
    a->setToolTip(text);
    if (!shortcut.isEmpty()) {
        a->setShortcut(shortcut);
        a->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    }
    parent->addAction(a);
    return a;
}

void setupTable(QTableView *view, QAbstractItemModel *model, QWidget *owner)
{
    view->setModel(model);
    view->setItemDelegate(new DesignDelegate(view));
    view->setSelectionBehavior(QAbstractItemView::SelectRows);
    view->setSelectionMode(QAbstractItemView::SingleSelection);
    view->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed | QAbstractItemView::AnyKeyPressed | QAbstractItemView::SelectedClicked);
    view->setAlternatingRowColors(true);
    view->verticalHeader()->setDefaultSectionSize(view->fontMetrics().height() + 10);
    view->horizontalHeader()->setStretchLastSection(true);
    view->horizontalHeader()->setHighlightSections(false);
    view->setWordWrap(false);
    Q_UNUSED(owner);
}

} // namespace

TableDesigner::TableDesigner(ConnectionManager *manager, const QUuid &connection, const ObjectRef &object, QWidget *parent)
    : EditorTab(parent)
    , m_manager(manager)
    , m_connection(connection)
    , m_object(object)
    , m_engine(manager->engine(connection))
{
    m_object.kind = ObjectKind::Table;
    m_fields = new DesignListModel<DesignColumn>(this);
    m_indexes = new DesignListModel<DesignIndex>(this);
    m_foreignKeys = new DesignListModel<DesignForeignKey>(this);
    m_checks = new DesignListModel<DesignCheck>(this);
    m_triggers = new DesignListModel<DesignTrigger>(this);
    setupUi();
    setupColumns();
    for (DesignListModelBase *model : {static_cast<DesignListModelBase *>(m_fields), static_cast<DesignListModelBase *>(m_indexes),
                                       static_cast<DesignListModelBase *>(m_foreignKeys), static_cast<DesignListModelBase *>(m_checks),
                                       static_cast<DesignListModelBase *>(m_triggers)}) {
        connect(model, &DesignListModelBase::edited, this, &TableDesigner::onEdited);
    }
    if (m_object.name.isEmpty()) {
        const TableDesign d = newTableDesign(m_engine, m_object.database, m_object.schema);
        setDesign(d, d);
        m_loaded = true;
        updateActions();
        if (m_engine == Engine::MySQL || m_engine == Engine::MariaDB) {
            auto checks = std::make_shared<bool>(true);
            m_manager->run(
                m_connection,
                m_object.database,
                this,
                [checks](Connection *connection, DbError *) {
                    *checks = supportsCheckConstraints(connection);
                },
                [this, checks](const DbError &) {
                    setChecksSupported(*checks);
                });
        }
    } else {
        reload();
    }
}

QUuid TableDesigner::connectionId() const
{
    return m_connection;
}

const ObjectRef &TableDesigner::object() const
{
    return m_object;
}

const TableDesign &TableDesigner::design() const
{
    return m_design;
}

QString TableDesigner::title() const
{
    const ConnectionProfile *p = m_manager->store()->find(m_connection);
    QString where = m_object.database;
    if (!m_object.schema.isEmpty()) {
        where += QLatin1Char('.') + m_object.schema;
    }
    const QString name = m_object.name.isEmpty() ? i18nc("new table", "Untitled") : m_object.name;
    QString t = i18nc("tab title: table@database (connection)", "%1@%2 (%3)", name, where, p ? p->name : QString());
    if (hasChanges()) {
        t.prepend(QStringLiteral("* "));
    }
    return t;
}

QString TableDesigner::statusText() const
{
    if (m_loading) {
        return i18n("Loading the table structure…");
    }
    if (m_saving) {
        return i18n("Saving…");
    }
    return i18np("%1 field", "%1 fields", m_design.columns.size());
}

bool TableDesigner::hasChanges() const
{
    return m_loaded && !(m_design == m_original);
}

bool TableDesigner::confirmDiscard()
{
    commitEditors();
    if (!hasChanges()) {
        return true;
    }
    const QString name = m_design.name.isEmpty() ? i18nc("new table", "Untitled") : m_design.name;
    const auto answer = KMessageBox::warningTwoActionsCancel(this,
                                                             i18n("The design of %1 has unsaved changes. Save them now?", name),
                                                             i18nc("@title:window", "Unsaved Changes"),
                                                             KStandardGuiItem::save(),
                                                             KStandardGuiItem::discard());
    if (answer == KMessageBox::Cancel) {
        return false;
    }
    if (answer == KMessageBox::SecondaryAction) {
        setDesign(m_original, m_original);
        return true;
    }
    // Il salvataggio è asincrono: chi ha chiesto di procedere riproverà.
    save();
    return false;
}

void TableDesigner::setupUi()
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    auto *toolbar = new QToolBar(this);
    toolbar->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    toolbar->setIconSize(QSize(16, 16));
    m_saveAction = makeAction(this, QIcon::fromTheme(QStringLiteral("document-save")), i18n("Save"), QKeySequence::Save);
    m_addAction = makeAction(this, QIcon::fromTheme(QStringLiteral("list-add")), i18n("Add Field"));
    m_insertAction = makeAction(this, QIcon::fromTheme(QStringLiteral("edit-table-insert-row-above")), i18n("Insert Field"));
    m_deleteAction = makeAction(this, QIcon::fromTheme(QStringLiteral("list-remove")), i18n("Delete Field"));
    m_primaryKeyAction = makeAction(this, icon(QStringLiteral("sqlnav-primary-key")), i18n("Primary Key"));
    m_upAction = makeAction(this, QIcon::fromTheme(QStringLiteral("go-up")), i18n("Move Up"));
    m_downAction = makeAction(this, QIcon::fromTheme(QStringLiteral("go-down")), i18n("Move Down"));
    m_reloadAction = makeAction(this, QIcon::fromTheme(QStringLiteral("view-refresh")), i18n("Reload"));
    m_primaryKeyAction->setCheckable(true);
    m_saveAction->setObjectName(QStringLiteral("save"));
    m_addAction->setObjectName(QStringLiteral("add"));
    m_insertAction->setObjectName(QStringLiteral("insert"));
    m_deleteAction->setObjectName(QStringLiteral("delete"));
    m_primaryKeyAction->setObjectName(QStringLiteral("primary_key"));
    m_upAction->setObjectName(QStringLiteral("move_up"));
    m_downAction->setObjectName(QStringLiteral("move_down"));
    m_reloadAction->setObjectName(QStringLiteral("reload"));
    toolbar->addAction(m_saveAction);
    toolbar->addSeparator();
    toolbar->addAction(m_addAction);
    toolbar->addAction(m_insertAction);
    toolbar->addAction(m_deleteAction);
    toolbar->addSeparator();
    toolbar->addAction(m_primaryKeyAction);
    toolbar->addAction(m_upAction);
    toolbar->addAction(m_downAction);
    toolbar->addSeparator();
    toolbar->addAction(m_reloadAction);
    for (QAction *a : {m_insertAction, m_upAction, m_downAction, m_reloadAction}) {
        if (auto *button = toolbar->widgetForAction(a)) {
            button->setProperty("toolButtonStyle", int(Qt::ToolButtonIconOnly));
        }
    }
    connect(m_saveAction, &QAction::triggered, this, &TableDesigner::save);
    connect(m_addAction, &QAction::triggered, this, [this] {
        addItem(false);
    });
    connect(m_insertAction, &QAction::triggered, this, [this] {
        addItem(true);
    });
    connect(m_deleteAction, &QAction::triggered, this, &TableDesigner::deleteItem);
    connect(m_primaryKeyAction, &QAction::triggered, this, &TableDesigner::togglePrimaryKey);
    connect(m_upAction, &QAction::triggered, this, [this] {
        moveField(-1);
    });
    connect(m_downAction, &QAction::triggered, this, [this] {
        moveField(1);
    });
    connect(m_reloadAction, &QAction::triggered, this, [this] {
        commitEditors();
        if (hasChanges()
            && KMessageBox::warningContinueCancel(this, i18n("Discard the unsaved changes and read the structure again?"), i18nc("@title:window", "Reload"), KStandardGuiItem::discard())
                != KMessageBox::Continue) {
            return;
        }
        reload();
    });
    layout->addWidget(toolbar);

    m_message = new KMessageWidget(this);
    m_message->setWordWrap(true);
    m_message->setCloseButtonVisible(true);
    m_message->hide();
    layout->addWidget(m_message);

    m_tabs = new QTabWidget(this);
    m_tabs->setObjectName(QStringLiteral("pages"));
    m_tabs->setDocumentMode(true);
    m_tabs->addTab(createFieldsPage(), i18n("Fields"));
    m_tabs->addTab(createListPage(&m_indexesView, m_indexes), icon(QStringLiteral("sqlnav-index")), i18n("Indexes"));
    m_tabs->addTab(createListPage(&m_foreignKeysView, m_foreignKeys), icon(QStringLiteral("sqlnav-foreign-key")), i18n("Foreign Keys"));
    m_tabs->addTab(createListPage(&m_checksView, m_checks), icon(QStringLiteral("sqlnav-check")), i18n("Checks"));
    m_tabs->addTab(createTriggersPage(), icon(QStringLiteral("sqlnav-trigger")), i18n("Triggers"));
    m_tabs->addTab(createOptionsPage(), i18n("Options"));
    m_tabs->addTab(createPreviewPage(), i18n("SQL Preview"));
    connect(m_tabs, &QTabWidget::currentChanged, this, [this](int page) {
        commitEditors();
        if (page == PreviewPage) {
            updatePreview();
        }
        updateActions();
    });
    layout->addWidget(m_tabs, 1);
    m_fieldsView->setObjectName(QStringLiteral("fields"));
    m_indexesView->setObjectName(QStringLiteral("indexes"));
    m_foreignKeysView->setObjectName(QStringLiteral("foreign_keys"));
    m_checksView->setObjectName(QStringLiteral("checks"));
    m_triggersView->setObjectName(QStringLiteral("triggers"));
    m_message->setObjectName(QStringLiteral("message"));
}

QWidget *TableDesigner::createFieldsPage()
{
    auto *splitter = new QSplitter(Qt::Vertical, this);
    splitter->setChildrenCollapsible(false);
    m_fieldsView = new QTableView(splitter);
    setupTable(m_fieldsView, m_fields, this);
    connect(m_fieldsView->selectionModel(), &QItemSelectionModel::currentRowChanged, this, [this] {
        updateFieldPanel();
        updateActions();
    });

    // Proprietà del campo selezionato.
    m_fieldPanel = new QWidget(splitter);
    auto *form = new QFormLayout(m_fieldPanel);
    form->setFieldGrowthPolicy(QFormLayout::ExpandingFieldsGrow);
    m_collation = new QComboBox(m_fieldPanel);
    m_collation->setEditable(true);
    m_collation->addItems(collationSuggestions(m_engine));
    form->addRow(i18n("Collation:"), m_collation);
    m_onUpdate = new QComboBox(m_fieldPanel);
    m_onUpdate->setEditable(true);
    m_onUpdate->addItems({QString(), QStringLiteral("CURRENT_TIMESTAMP")});
    if (isMySql(m_engine)) {
        form->addRow(i18n("On update:"), m_onUpdate);
    } else {
        m_onUpdate->hide();
    }
    m_generated = new QLineEdit(m_fieldPanel);
    m_generated->setPlaceholderText(i18n("Expression of a generated field"));
    form->addRow(i18n("Generated as:"), m_generated);
    m_generatedStored = new QCheckBox(i18n("Stored"), m_fieldPanel);
    form->addRow(QString(), m_generatedStored);
    m_identityAlways = new QCheckBox(i18n("GENERATED ALWAYS (values cannot be written)"), m_fieldPanel);
    if (m_engine == Engine::PostgreSQL) {
        form->addRow(i18n("Identity:"), m_identityAlways);
    } else {
        m_identityAlways->hide();
    }

    auto edit = [this](const std::function<void(DesignColumn &)> &change) {
        if (m_updatingPanels) {
            return;
        }
        const int row = m_fieldsView->currentIndex().row();
        if (row < 0 || row >= m_design.columns.size()) {
            return;
        }
        change(m_design.columns[row]);
        m_fields->refresh();
        onEdited();
    };
    connect(m_collation, &QComboBox::currentTextChanged, this, [edit](const QString &text) {
        edit([&](DesignColumn &c) {
            c.collation = text;
        });
    });
    connect(m_onUpdate, &QComboBox::currentTextChanged, this, [edit](const QString &text) {
        edit([&](DesignColumn &c) {
            c.onUpdate = text;
        });
    });
    connect(m_generated, &QLineEdit::textEdited, this, [edit](const QString &text) {
        edit([&](DesignColumn &c) {
            c.generated = text;
        });
    });
    connect(m_generatedStored, &QCheckBox::toggled, this, [edit](bool on) {
        edit([&](DesignColumn &c) {
            c.generatedStored = on;
        });
    });
    connect(m_identityAlways, &QCheckBox::toggled, this, [edit](bool on) {
        edit([&](DesignColumn &c) {
            c.identityAlways = on;
        });
    });
    splitter->setStretchFactor(0, 1);
    splitter->setStretchFactor(1, 0);
    return splitter;
}

QWidget *TableDesigner::createListPage(QTableView **view, DesignListModelBase *model)
{
    *view = new QTableView(this);
    setupTable(*view, model, this);
    connect((*view)->selectionModel(), &QItemSelectionModel::currentRowChanged, this, &TableDesigner::updateActions);
    return *view;
}

QWidget *TableDesigner::createTriggersPage()
{
    auto *splitter = new QSplitter(Qt::Horizontal, this);
    splitter->setChildrenCollapsible(false);
    m_triggersView = new QTableView(splitter);
    setupTable(m_triggersView, m_triggers, this);
    m_triggersView->horizontalHeader()->hide();
    connect(m_triggersView->selectionModel(), &QItemSelectionModel::currentRowChanged, this, [this] {
        updateTriggerEditor();
        updateActions();
    });
    m_triggerEdit = new QPlainTextEdit(splitter);
    m_triggerEdit->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    m_triggerEdit->setLineWrapMode(QPlainTextEdit::NoWrap);
    m_triggerEdit->setPlaceholderText(i18n("Complete CREATE TRIGGER statement"));
    highlightSql(m_triggerEdit, m_engine);
    connect(m_triggerEdit, &QPlainTextEdit::textChanged, this, [this] {
        if (m_updatingPanels) {
            return;
        }
        const int row = m_triggersView->currentIndex().row();
        if (row < 0 || row >= m_design.triggers.size()) {
            return;
        }
        DesignTrigger &t = m_design.triggers[row];
        t.definition = m_triggerEdit->toPlainText();
        const QString name = triggerName(t.definition);
        if (!name.isEmpty()) {
            t.name = name;
        }
        m_triggers->refresh();
        onEdited();
    });
    splitter->setStretchFactor(0, 0);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes({200, 600});
    return splitter;
}

QWidget *TableDesigner::createOptionsPage()
{
    auto *page = new QWidget(this);
    auto *form = new QFormLayout(page);
    form->setFieldGrowthPolicy(QFormLayout::ExpandingFieldsGrow);
    m_name = new QLineEdit(page);
    m_name->setObjectName(QStringLiteral("table_name"));
    form->addRow(i18n("Table name:"), m_name);
    m_mysqlEngine = new QComboBox(page);
    m_mysqlEngine->setEditable(true);
    m_mysqlEngine->addItems({QStringLiteral("InnoDB"), QStringLiteral("MyISAM"), QStringLiteral("MEMORY"), QStringLiteral("ARCHIVE")});
    if (m_engine == Engine::MariaDB) {
        m_mysqlEngine->addItem(QStringLiteral("Aria"));
    }
    m_tableCollation = new QComboBox(page);
    m_tableCollation->setEditable(true);
    m_tableCollation->addItems(collationSuggestions(m_engine));
    m_autoIncrement = new QLineEdit(page);
    m_autoIncrement->setValidator(new QRegularExpressionValidator(QRegularExpression(QStringLiteral("\\d*")), m_autoIncrement));
    m_autoIncrement->setPlaceholderText(i18n("Next value of the AUTO_INCREMENT field"));
    m_comment = new QLineEdit(page);
    m_primaryKeyName = new QLineEdit(page);
    m_primaryKeyName->setPlaceholderText(i18n("Chosen by the server"));
    m_withoutRowid = new QCheckBox(QStringLiteral("WITHOUT ROWID"), page);
    m_strict = new QCheckBox(QStringLiteral("STRICT"), page);
    if (isMySql(m_engine)) {
        form->addRow(i18n("Engine:"), m_mysqlEngine);
        form->addRow(i18n("Collation:"), m_tableCollation);
        form->addRow(i18n("Auto increment:"), m_autoIncrement);
        form->addRow(i18n("Comment:"), m_comment);
    } else {
        m_mysqlEngine->hide();
        m_tableCollation->hide();
        m_autoIncrement->hide();
    }
    if (m_engine == Engine::PostgreSQL) {
        form->addRow(i18n("Comment:"), m_comment);
        form->addRow(i18n("Primary key name:"), m_primaryKeyName);
    } else {
        m_primaryKeyName->hide();
    }
    if (m_engine == Engine::SQLite) {
        m_comment->hide();
        form->addRow(QString(), m_withoutRowid);
        form->addRow(QString(), m_strict);
    } else {
        m_withoutRowid->hide();
        m_strict->hide();
    }

    auto edit = [this](const std::function<void()> &change) {
        if (!m_updatingPanels) {
            change();
            onEdited();
        }
    };
    connect(m_name, &QLineEdit::textEdited, this, [this, edit](const QString &text) {
        edit([&] {
            m_design.name = text.trimmed();
        });
    });
    connect(m_mysqlEngine, &QComboBox::currentTextChanged, this, [this, edit](const QString &text) {
        edit([&] {
            m_design.mysqlEngine = text.trimmed();
        });
    });
    connect(m_tableCollation, &QComboBox::currentTextChanged, this, [this, edit](const QString &text) {
        edit([&] {
            m_design.collation = text.trimmed();
        });
    });
    connect(m_autoIncrement, &QLineEdit::textEdited, this, [this, edit](const QString &text) {
        edit([&] {
            m_design.autoIncrementValue = text.trimmed();
        });
    });
    connect(m_comment, &QLineEdit::textEdited, this, [this, edit](const QString &text) {
        edit([&] {
            m_design.comment = text;
        });
    });
    connect(m_primaryKeyName, &QLineEdit::textEdited, this, [this, edit](const QString &text) {
        edit([&] {
            m_design.primaryKeyName = text.trimmed();
        });
    });
    connect(m_withoutRowid, &QCheckBox::toggled, this, [this, edit](bool on) {
        edit([&] {
            m_design.withoutRowid = on;
        });
    });
    connect(m_strict, &QCheckBox::toggled, this, [this, edit](bool on) {
        edit([&] {
            m_design.strict = on;
        });
    });
    return page;
}

QWidget *TableDesigner::createPreviewPage()
{
    auto *page = new QWidget(this);
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    m_previewMessage = new KMessageWidget(page);
    m_previewMessage->setWordWrap(true);
    m_previewMessage->setCloseButtonVisible(false);
    m_previewMessage->hide();
    layout->addWidget(m_previewMessage);
    m_preview = new QPlainTextEdit(page);
    m_preview->setReadOnly(true);
    m_preview->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    m_preview->setLineWrapMode(QPlainTextEdit::NoWrap);
    highlightSql(m_preview, m_engine);
    layout->addWidget(m_preview, 1);
    return page;
}

void TableDesigner::setupColumns()
{
    using F = DesignListModel<DesignColumn>;
    const Engine engine = m_engine;
    QList<F::Column> fields;
    fields.append({i18n("Name"),
                   F::Kind::Text,
                   [](const DesignColumn &c) {
                       return QVariant(c.name);
                   },
                   [this](DesignColumn &c, const QVariant &v) {
                       const QString old = c.name;
                       c.name = v.toString();
                       renameColumnReferences(old, c.name);
                   },
                   {},
                   {},
                   {}});
    fields.append({i18n("Type"),
                   F::Kind::Text,
                   [](const DesignColumn &c) {
                       return QVariant(c.type);
                   },
                   [](DesignColumn &c, const QVariant &v) {
                       c.type = v.toString();
                   },
                   [engine](const DesignColumn &) {
                       return commonTypes(engine);
                   },
                   {},
                   i18n("Complete type, with size and attributes: varchar(100), numeric(10,2), int unsigned")});
    fields.append({i18n("Not Null"),
                   F::Kind::Check,
                   [](const DesignColumn &c) {
                       return QVariant(c.notNull);
                   },
                   [](DesignColumn &c, const QVariant &v) {
                       c.notNull = v.toBool();
                   },
                   {},
                   [engine](const DesignColumn &c) {
                       // PostgreSQL: l'identità è già NOT NULL.
                       return !(engine == Engine::PostgreSQL && c.autoIncrement);
                   },
                   {}});
    fields.append({i18n("Key"),
                   F::Kind::Check,
                   [this](const DesignColumn &c) {
                       return QVariant(m_design.primaryKey.contains(c.name));
                   },
                   [this](DesignColumn &c, const QVariant &v) {
                       if (v.toBool()) {
                           m_design.primaryKey.append(c.name);
                       } else {
                           m_design.primaryKey.removeAll(c.name);
                       }
                   },
                   {},
                   [](const DesignColumn &c) {
                       return !c.name.isEmpty();
                   },
                   i18n("Part of the primary key")});
    fields.append({engine == Engine::PostgreSQL ? i18n("Identity") : i18n("Auto Inc."),
                   F::Kind::Check,
                   [](const DesignColumn &c) {
                       return QVariant(c.autoIncrement);
                   },
                   [engine](DesignColumn &c, const QVariant &v) {
                       c.autoIncrement = v.toBool();
                       if (c.autoIncrement && engine == Engine::PostgreSQL) {
                           c.notNull = false;
                           c.defaultValue.clear();
                       }
                   },
                   {},
                   [this, engine](const DesignColumn &c) {
                       // SQLite: AUTOINCREMENT solo sull'unica chiave INTEGER.
                       return engine != Engine::SQLite
                           || (m_design.primaryKey == QStringList{c.name} && c.type.compare(QLatin1String("INTEGER"), Qt::CaseInsensitive) == 0) || c.autoIncrement;
                   },
                   engine == Engine::SQLite ? i18n("AUTOINCREMENT: values of deleted records are never reused (only for an INTEGER primary key)")
                                            : QString()});
    fields.append({i18n("Default"),
                   F::Kind::Text,
                   [](const DesignColumn &c) {
                       return QVariant(c.defaultValue);
                   },
                   [](DesignColumn &c, const QVariant &v) {
                       c.defaultValue = v.toString();
                   },
                   [engine](const DesignColumn &) {
                       return defaultSuggestions(engine);
                   },
                   [engine](const DesignColumn &c) {
                       return c.generated.isEmpty() && !(engine == Engine::PostgreSQL && c.autoIncrement);
                   },
                   i18n("SQL expression: strings go between single quotes ('text')")});
    if (engine != Engine::SQLite) {
        fields.append({i18n("Comment"),
                       F::Kind::Text,
                       [](const DesignColumn &c) {
                           return QVariant(c.comment);
                       },
                       [](DesignColumn &c, const QVariant &v) {
                           c.comment = v.toString();
                       },
                       {},
                       {},
                       {}});
    }
    m_fields->setColumns(fields);
    m_fields->factory = [this] {
        DesignColumn c;
        c.name = uniqueName(QStringLiteral("campo"), columnNames());
        c.type = isMySql(m_engine) ? QStringLiteral("varchar(255)") : (m_engine == Engine::PostgreSQL ? QStringLiteral("text") : QStringLiteral("TEXT"));
        return c;
    };
    m_fields->aboutToRemove = [this](const DesignColumn &c) {
        removeColumnReferences(c.name);
    };

    // Indici.
    using I = DesignListModel<DesignIndex>;
    QList<I::Column> indexes;
    indexes.append({i18n("Name"),
                    I::Kind::Text,
                    [](const DesignIndex &i) {
                        return QVariant(i.name);
                    },
                    [](DesignIndex &i, const QVariant &v) {
                        i.name = v.toString();
                    },
                    {},
                    {},
                    {}});
    indexes.append({i18n("Fields"),
                    I::Kind::Text,
                    [](const DesignIndex &i) {
                        return QVariant(i.columns.join(QStringLiteral(", ")));
                    },
                    [](DesignIndex &i, const QVariant &v) {
                        i.columns = splitDesignList(v.toString());
                    },
                    [this](const DesignIndex &) {
                        return columnNames();
                    },
                    {},
                    i18n("Field names separated by commas; expressions and options are allowed (lower(name), name DESC, name(10))")});
    indexes.append({i18n("Unique"),
                    I::Kind::Check,
                    [](const DesignIndex &i) {
                        return QVariant(i.unique || i.constraint);
                    },
                    [](DesignIndex &i, const QVariant &v) {
                        i.unique = v.toBool();
                        if (!i.unique) {
                            i.constraint = false;
                        }
                    },
                    {},
                    {},
                    {}});
    if (engine != Engine::SQLite) {
        indexes.append({i18n("Method"),
                        I::Kind::Text,
                        [](const DesignIndex &i) {
                            return QVariant(i.method);
                        },
                        [](DesignIndex &i, const QVariant &v) {
                            i.method = v.toString();
                        },
                        [engine](const DesignIndex &) {
                            return indexMethods(engine);
                        },
                        [](const DesignIndex &i) {
                            return !i.constraint;
                        },
                        {}});
    }
    if (!isMySql(engine)) {
        indexes.append({i18n("Constraint"),
                        I::Kind::Check,
                        [](const DesignIndex &i) {
                            return QVariant(i.constraint);
                        },
                        [](DesignIndex &i, const QVariant &v) {
                            i.constraint = v.toBool();
                            if (i.constraint) {
                                i.unique = true;
                                i.method.clear();
                                i.where.clear();
                            }
                        },
                        {},
                        {},
                        i18n("UNIQUE constraint of the table instead of a separate index")});
        indexes.append({i18n("Where"),
                        I::Kind::Text,
                        [](const DesignIndex &i) {
                            return QVariant(i.where);
                        },
                        [](DesignIndex &i, const QVariant &v) {
                            i.where = v.toString();
                        },
                        {},
                        [](const DesignIndex &i) {
                            return !i.constraint;
                        },
                        i18n("Condition of a partial index")});
    }
    m_indexes->setColumns(indexes);
    m_indexes->factory = [this] {
        DesignIndex i;
        QStringList taken;
        for (const DesignIndex &x : std::as_const(m_design.indexes)) {
            taken.append(x.name);
        }
        i.name = uniqueName(QStringLiteral("ix_") + (m_design.name.isEmpty() ? QStringLiteral("tabella") : m_design.name), taken);
        return i;
    };

    // Chiavi esterne.
    using K = DesignListModel<DesignForeignKey>;
    QList<K::Column> fks;
    fks.append({i18n("Name"),
                K::Kind::Text,
                [](const DesignForeignKey &f) {
                    return QVariant(f.name);
                },
                [](DesignForeignKey &f, const QVariant &v) {
                    f.name = v.toString();
                },
                {},
                {},
                {}});
    fks.append({i18n("Fields"),
                K::Kind::Text,
                [](const DesignForeignKey &f) {
                    return QVariant(f.columns.join(QStringLiteral(", ")));
                },
                [](DesignForeignKey &f, const QVariant &v) {
                    f.columns = splitDesignList(v.toString());
                },
                [this](const DesignForeignKey &) {
                    return columnNames();
                },
                {},
                {}});
    if (engine == Engine::PostgreSQL) {
        fks.append({i18n("Referenced Schema"),
                    K::Kind::Text,
                    [](const DesignForeignKey &f) {
                        return QVariant(f.refSchema);
                    },
                    [](DesignForeignKey &f, const QVariant &v) {
                        f.refSchema = v.toString();
                    },
                    [this](const DesignForeignKey &) {
                        return QStringList{QString()} + m_manager->schemas(m_connection, m_object.database);
                    },
                    {},
                    i18n("Empty: the schema of this table")});
    }
    fks.append({i18n("Referenced Table"),
                K::Kind::Text,
                [](const DesignForeignKey &f) {
                    return QVariant(f.refTable);
                },
                [](DesignForeignKey &f, const QVariant &v) {
                    f.refTable = v.toString();
                },
                [this](const DesignForeignKey &) {
                    return tableNames();
                },
                {},
                {}});
    fks.append({i18n("Referenced Fields"),
                K::Kind::Text,
                [](const DesignForeignKey &f) {
                    return QVariant(f.refColumns.join(QStringLiteral(", ")));
                },
                [](DesignForeignKey &f, const QVariant &v) {
                    f.refColumns = splitDesignList(v.toString());
                },
                {},
                {},
                {}});
    for (const bool del : {true, false}) {
        fks.append({del ? i18n("On Delete") : i18n("On Update"),
                    K::Kind::Text,
                    [del](const DesignForeignKey &f) {
                        return QVariant(del ? f.onDelete : f.onUpdate);
                    },
                    [del](DesignForeignKey &f, const QVariant &v) {
                        (del ? f.onDelete : f.onUpdate) = v.toString().toUpper();
                    },
                    [](const DesignForeignKey &) {
                        return referentialActions();
                    },
                    {},
                    i18n("Empty: NO ACTION")});
    }
    m_foreignKeys->setColumns(fks);
    m_foreignKeys->factory = [this] {
        DesignForeignKey f;
        QStringList taken;
        for (const DesignForeignKey &x : std::as_const(m_design.foreignKeys)) {
            taken.append(x.name);
        }
        f.name = uniqueName(QStringLiteral("fk_") + (m_design.name.isEmpty() ? QStringLiteral("tabella") : m_design.name), taken);
        return f;
    };

    // Check.
    using C = DesignListModel<DesignCheck>;
    m_checks->setColumns({{i18n("Name"),
                           C::Kind::Text,
                           [](const DesignCheck &c) {
                               return QVariant(c.name);
                           },
                           [](DesignCheck &c, const QVariant &v) {
                               c.name = v.toString();
                           },
                           {},
                           {},
                           {}},
                          {i18n("Expression"),
                           C::Kind::Text,
                           [](const DesignCheck &c) {
                               return QVariant(c.expression);
                           },
                           [](DesignCheck &c, const QVariant &v) {
                               c.expression = v.toString();
                           },
                           {},
                           {},
                           i18n("Condition that every record must satisfy, without CHECK ( )")}});
    m_checks->factory = [this] {
        DesignCheck c;
        QStringList taken;
        for (const DesignCheck &x : std::as_const(m_design.checks)) {
            taken.append(x.name);
        }
        c.name = uniqueName(QStringLiteral("ck_") + (m_design.name.isEmpty() ? QStringLiteral("tabella") : m_design.name), taken);
        return c;
    };

    // Trigger: solo il nome (letto dal testo); il testo si scrive a destra.
    using T = DesignListModel<DesignTrigger>;
    m_triggers->setColumns({{i18n("Name"),
                             T::Kind::Text,
                             [](const DesignTrigger &t) {
                                 return QVariant(t.name);
                             },
                             [](DesignTrigger &, const QVariant &) {},
                             {},
                             [](const DesignTrigger &) {
                                 return false;
                             },
                             {}}});
    m_triggers->factory = [this] {
        DesignTrigger t;
        QStringList taken;
        for (const DesignTrigger &x : std::as_const(m_design.triggers)) {
            taken.append(x.name);
        }
        const QString table = m_design.name.isEmpty() ? QStringLiteral("tabella") : m_design.name;
        t.name = uniqueName(QStringLiteral("trg_") + table, taken);
        const SqlDialect q(m_engine);
        switch (m_engine) {
        case Engine::PostgreSQL:
            t.definition = QStringLiteral("CREATE TRIGGER %1\n    BEFORE INSERT OR UPDATE ON %2.%3\n    FOR EACH ROW\n    EXECUTE FUNCTION nome_funzione()")
                               .arg(q.identifier(t.name), q.identifier(m_design.schema), q.identifier(table));
            break;
        case Engine::SQLite:
            t.definition = QStringLiteral("CREATE TRIGGER %1\n    AFTER INSERT ON %2\nBEGIN\n    SELECT 1;\nEND").arg(q.identifier(t.name), q.identifier(table));
            break;
        default:
            t.definition = QStringLiteral("CREATE TRIGGER %1\n    BEFORE INSERT ON %2\n    FOR EACH ROW\nBEGIN\n    SET NEW.campo = NEW.campo;\nEND").arg(q.identifier(t.name), q.identifier(table));
            break;
        }
        return t;
    };

    // Larghezze iniziali.
    m_fieldsView->setColumnWidth(0, 180);
    m_fieldsView->setColumnWidth(1, 170);
    for (int col = 2; col <= 4; ++col) {
        m_fieldsView->setColumnWidth(col, 80);
    }
    m_fieldsView->setColumnWidth(5, 160);
    m_indexesView->setColumnWidth(0, 200);
    m_indexesView->setColumnWidth(1, 240);
    {
        int col = 0;
        m_foreignKeysView->setColumnWidth(col++, 180); // nome
        m_foreignKeysView->setColumnWidth(col++, 140); // campi
        if (engine == Engine::PostgreSQL) {
            m_foreignKeysView->setColumnWidth(col++, 140); // schema
        }
        m_foreignKeysView->setColumnWidth(col++, 160); // tabella
        m_foreignKeysView->setColumnWidth(col++, 150); // campi
        m_foreignKeysView->setColumnWidth(col++, 110); // on delete
    }
    m_checksView->setColumnWidth(0, 200);
}

void TableDesigner::reload()
{
    if (m_object.name.isEmpty() || m_loading) {
        return;
    }
    m_loading = true;
    m_message->animatedHide();
    updateActions();
    Q_EMIT statusChanged();
    auto result = std::make_shared<TableDesign>();
    auto checks = std::make_shared<bool>(true);
    const ObjectRef object = m_object;
    m_manager->run(
        m_connection,
        m_object.database,
        this,
        [object, result, checks](Connection *connection, DbError *error) {
            if (connection && loadTableDesign(connection, object.database, object.schema, object.name, result.get(), error)) {
                *checks = supportsCheckConstraints(connection);
            }
        },
        [this, result, checks](const DbError &error) {
            m_loading = false;
            setChecksSupported(*checks);
            if (!error.isEmpty()) {
                showError(i18n("Cannot read the structure of %1: %2", m_object.name, error.message));
            } else {
                setDesign(*result, *result);
                m_loaded = true;
            }
            updateActions();
            Q_EMIT statusChanged();
        });
}

void TableDesigner::setChecksSupported(bool supported)
{
    m_tabs->setTabEnabled(ChecksPage, supported);
    m_tabs->setTabToolTip(ChecksPage, supported ? QString() : i18n("This server version accepts CHECK constraints but does not enforce them."));
}

void TableDesigner::setDesign(const TableDesign &original, const TableDesign &design)
{
    m_original = original;
    m_design = design;
    m_fields->setList(&m_design.columns);
    m_indexes->setList(&m_design.indexes);
    m_foreignKeys->setList(&m_design.foreignKeys);
    m_checks->setList(&m_design.checks);
    m_triggers->setList(&m_design.triggers);
    if (m_fields->rowCount() > 0) {
        m_fieldsView->setCurrentIndex(m_fields->index(0, 0));
    }
    if (m_triggers->rowCount() > 0) {
        m_triggersView->setCurrentIndex(m_triggers->index(0, 0));
    }
    updateFieldPanel();
    updateTriggerEditor();
    updateOptions();
    if (m_tabs->currentIndex() == PreviewPage) {
        updatePreview();
    }
    Q_EMIT titleChanged();
    Q_EMIT statusChanged();
}

void TableDesigner::onEdited()
{
    if (m_tabs->currentIndex() == PreviewPage) {
        updatePreview();
    }
    updateFieldPanel();
    updateActions();
    Q_EMIT titleChanged();
    Q_EMIT statusChanged();
}

void TableDesigner::updateActions()
{
    const bool ready = m_loaded && !m_loading && !m_saving;
    const int page = m_tabs->currentIndex();
    const bool listPage = page <= TriggersPage;
    QTableView *view = currentView();
    const int row = view ? view->currentIndex().row() : -1;
    m_saveAction->setEnabled(ready && (hasChanges() || m_design.isNew()));
    m_reloadAction->setEnabled(!m_object.name.isEmpty() && !m_loading && !m_saving);
    m_addAction->setEnabled(ready && listPage);
    m_insertAction->setEnabled(ready && listPage && row >= 0);
    m_deleteAction->setEnabled(ready && listPage && row >= 0);
    m_primaryKeyAction->setEnabled(ready && page == FieldsPage && row >= 0);
    m_primaryKeyAction->setChecked(page == FieldsPage && row >= 0 && row < m_design.columns.size() && m_design.primaryKey.contains(m_design.columns.at(row).name));
    m_upAction->setEnabled(ready && page == FieldsPage && row > 0);
    m_downAction->setEnabled(ready && page == FieldsPage && row >= 0 && row < m_design.columns.size() - 1);
    m_tabs->setEnabled(m_loaded);

    QString add = i18n("Add Field"), insert = i18n("Insert Field"), del = i18n("Delete Field");
    switch (page) {
    case IndexesPage:
        add = i18n("Add Index");
        insert = i18n("Insert Index");
        del = i18n("Delete Index");
        break;
    case ForeignKeysPage:
        add = i18n("Add Foreign Key");
        insert = i18n("Insert Foreign Key");
        del = i18n("Delete Foreign Key");
        break;
    case ChecksPage:
        add = i18n("Add Check");
        insert = i18n("Insert Check");
        del = i18n("Delete Check");
        break;
    case TriggersPage:
        add = i18n("Add Trigger");
        insert = i18n("Insert Trigger");
        del = i18n("Delete Trigger");
        break;
    default:
        break;
    }
    m_addAction->setText(add);
    m_insertAction->setText(insert);
    m_deleteAction->setText(del);
}

void TableDesigner::updateFieldPanel()
{
    const int row = m_fieldsView->currentIndex().row();
    const bool valid = row >= 0 && row < m_design.columns.size();
    m_fieldPanel->setEnabled(valid);
    const QSignalBlocker b1(m_collation), b2(m_onUpdate), b3(m_generated), b4(m_generatedStored), b5(m_identityAlways);
    const DesignColumn c = valid ? m_design.columns.at(row) : DesignColumn();
    if (m_collation->currentText() != c.collation) {
        m_collation->setEditText(c.collation);
    }
    if (m_onUpdate->currentText() != c.onUpdate) {
        m_onUpdate->setEditText(c.onUpdate);
    }
    if (m_generated->text() != c.generated) {
        m_generated->setText(c.generated);
    }
    m_generatedStored->setChecked(c.generatedStored);
    m_generatedStored->setEnabled(!c.generated.isEmpty());
    m_identityAlways->setChecked(c.identityAlways);
    m_identityAlways->setEnabled(c.autoIncrement);
}

void TableDesigner::updateTriggerEditor()
{
    const int row = m_triggersView->currentIndex().row();
    const bool valid = row >= 0 && row < m_design.triggers.size();
    m_updatingPanels = true;
    const QString text = valid ? m_design.triggers.at(row).definition : QString();
    if (m_triggerEdit->toPlainText() != text) {
        m_triggerEdit->setPlainText(text);
    }
    m_triggerEdit->setEnabled(valid);
    m_updatingPanels = false;
}

void TableDesigner::updateOptions()
{
    m_updatingPanels = true;
    m_name->setText(m_design.name);
    m_mysqlEngine->setEditText(m_design.mysqlEngine);
    m_tableCollation->setEditText(m_design.collation);
    m_autoIncrement->setText(m_design.autoIncrementValue);
    m_comment->setText(m_design.comment);
    m_primaryKeyName->setText(m_design.primaryKeyName);
    m_withoutRowid->setChecked(m_design.withoutRowid);
    m_strict->setChecked(m_design.strict);
    m_updatingPanels = false;
}

void TableDesigner::updatePreview()
{
    const QStringList problems = validateDesign(m_design);
    if (!problems.isEmpty()) {
        m_previewMessage->setMessageType(KMessageWidget::Error);
        m_previewMessage->setText(problems.join(QLatin1Char('\n')));
        m_previewMessage->show();
        m_preview->setPlainText(QString());
        return;
    }
    const DesignScript script = designScript(m_original, m_design);
    const QStringList messages = script.warnings + script.notes;
    if (messages.isEmpty()) {
        m_previewMessage->hide();
    } else {
        m_previewMessage->setMessageType(script.warnings.isEmpty() ? KMessageWidget::Information : KMessageWidget::Warning);
        m_previewMessage->setText(messages.join(QLatin1Char('\n')));
        m_previewMessage->show();
    }
    m_preview->setPlainText(script.isEmpty() ? QStringLiteral("-- ") + i18n("No changes") : script.text());
}

QString TableDesigner::previewText() const
{
    return m_preview->toPlainText();
}

void TableDesigner::showError(const QString &message)
{
    m_message->setMessageType(KMessageWidget::Error);
    m_message->setText(message);
    m_message->animatedShow();
}

void TableDesigner::commitEditors()
{
    // Il delegato salva il valore in modifica quando l'editor perde il fuoco.
    QWidget *focus = QApplication::focusWidget();
    if (focus && isAncestorOf(focus)) {
        for (QTableView *view : {m_fieldsView, m_indexesView, m_foreignKeysView, m_checksView}) {
            if (view->isAncestorOf(focus)) {
                focus->clearFocus();
                view->setFocus();
                break;
            }
        }
    }
}

QTableView *TableDesigner::currentView() const
{
    switch (m_tabs->currentIndex()) {
    case FieldsPage:
        return m_fieldsView;
    case IndexesPage:
        return m_indexesView;
    case ForeignKeysPage:
        return m_foreignKeysView;
    case ChecksPage:
        return m_checksView;
    case TriggersPage:
        return m_triggersView;
    default:
        return nullptr;
    }
}

DesignListModelBase *TableDesigner::currentModel() const
{
    QTableView *view = currentView();
    return view ? static_cast<DesignListModelBase *>(view->model()) : nullptr;
}

void TableDesigner::addItem(bool insert)
{
    commitEditors();
    QTableView *view = currentView();
    DesignListModelBase *model = currentModel();
    if (!view || !model) {
        return;
    }
    const int current = view->currentIndex().row();
    const int row = insert && current >= 0 ? current : model->rowCount();
    model->insertItem(row);
    const QModelIndex index = model->index(row, 0);
    view->setCurrentIndex(index);
    view->scrollTo(index);
    if (view == m_triggersView) {
        updateTriggerEditor();
        m_triggerEdit->setFocus();
    } else {
        view->setFocus();
        view->edit(index);
    }
}

void TableDesigner::deleteItem()
{
    commitEditors();
    QTableView *view = currentView();
    DesignListModelBase *model = currentModel();
    if (!view || !model) {
        return;
    }
    const int row = view->currentIndex().row();
    if (row < 0) {
        return;
    }
    model->removeItem(row);
    if (model->rowCount() > 0) {
        view->setCurrentIndex(model->index(qMin(row, model->rowCount() - 1), 0));
    }
    if (view == m_fieldsView) {
        // Gli indici e le chiavi che usavano il campo sono cambiati.
        m_indexes->refresh();
        m_foreignKeys->refresh();
    }
    if (view == m_triggersView) {
        updateTriggerEditor();
    }
}

void TableDesigner::moveField(int delta)
{
    commitEditors();
    const int row = m_fieldsView->currentIndex().row();
    const int to = row + delta;
    if (row < 0 || to < 0 || to >= m_fields->rowCount()) {
        return;
    }
    m_fields->moveItem(row, to);
    m_fieldsView->setCurrentIndex(m_fields->index(to, 0));
    if (m_engine == Engine::PostgreSQL && !m_design.isNew()) {
        m_message->setMessageType(KMessageWidget::Information);
        m_message->setText(i18n("PostgreSQL cannot change the order of existing fields: only new fields follow the order shown."));
        m_message->animatedShow();
    }
}

void TableDesigner::togglePrimaryKey()
{
    commitEditors();
    const int row = m_fieldsView->currentIndex().row();
    if (row < 0 || row >= m_design.columns.size()) {
        return;
    }
    const QModelIndex key = m_fields->index(row, 3);
    const bool on = m_design.primaryKey.contains(m_design.columns.at(row).name);
    m_fields->setData(key, on ? Qt::Unchecked : Qt::Checked, Qt::CheckStateRole);
}

void TableDesigner::renameColumnReferences(const QString &from, const QString &to)
{
    if (from.isEmpty() || from == to) {
        return;
    }
    auto rename = [&](QStringList &list) {
        for (QString &name : list) {
            if (name == from) {
                name = to;
            }
        }
    };
    rename(m_design.primaryKey);
    for (DesignIndex &i : m_design.indexes) {
        rename(i.columns);
    }
    for (DesignForeignKey &f : m_design.foreignKeys) {
        rename(f.columns);
    }
    m_indexes->refresh();
    m_foreignKeys->refresh();
}

void TableDesigner::removeColumnReferences(const QString &name)
{
    m_design.primaryKey.removeAll(name);
    for (DesignIndex &i : m_design.indexes) {
        i.columns.removeAll(name);
    }
    for (DesignForeignKey &f : m_design.foreignKeys) {
        const qsizetype pos = f.columns.indexOf(name);
        if (pos >= 0) {
            f.columns.removeAt(pos);
            if (pos < f.refColumns.size()) {
                f.refColumns.removeAt(pos);
            }
        }
    }
}

QStringList TableDesigner::columnNames() const
{
    QStringList names;
    for (const DesignColumn &c : m_design.columns) {
        names.append(c.name);
    }
    return names;
}

QStringList TableDesigner::tableNames() const
{
    QStringList names;
    const QList<ObjectInfo> objects = m_manager->objects(m_connection, m_object.database, m_engine == Engine::PostgreSQL ? m_object.schema : QString());
    for (const ObjectInfo &o : objects) {
        if (o.ref.kind == ObjectKind::Table) {
            names.append(o.ref.name);
        }
    }
    if (!m_design.name.isEmpty() && !names.contains(m_design.name)) {
        names.append(m_design.name);
    }
    names.sort(Qt::CaseInsensitive);
    return names;
}

QString TableDesigner::uniqueName(const QString &base, const QStringList &taken) const
{
    if (!taken.contains(base)) {
        return base;
    }
    for (int i = 2;; ++i) {
        const QString name = base + QLatin1Char('_') + QString::number(i);
        if (!taken.contains(name)) {
            return name;
        }
    }
}

void TableDesigner::save()
{
    commitEditors();
    if (m_saving || m_loading || !m_loaded) {
        return;
    }
    if (m_design.name.isEmpty()) {
        bool ok = false;
        const QString name = QInputDialog::getText(this, i18nc("@title:window", "Save Table"), i18n("Table name:"), QLineEdit::Normal, QString(), &ok).trimmed();
        if (!ok || name.isEmpty()) {
            return;
        }
        m_design.name = name;
        updateOptions();
    }
    const QStringList problems = validateDesign(m_design);
    if (!problems.isEmpty()) {
        showError(problems.join(QLatin1Char('\n')));
        return;
    }
    const DesignScript script = designScript(m_original, m_design);
    if (script.isEmpty()) {
        return;
    }
    if (!script.warnings.isEmpty()
        && KMessageBox::warningContinueCancelList(this,
                                                  i18n("Saving %1 has these effects:", m_design.name),
                                                  script.warnings,
                                                  i18nc("@title:window", "Save Table"),
                                                  KStandardGuiItem::save())
            != KMessageBox::Continue) {
        return;
    }
    m_saving = true;
    m_message->animatedHide();
    updateActions();
    Q_EMIT statusChanged();
    auto reloaded = std::make_shared<TableDesign>();
    auto failed = std::make_shared<QString>();
    const TableDesign design = m_design;
    const Engine engine = m_engine;
    m_manager->run(
        m_connection,
        m_object.database,
        this,
        [script, design, engine, reloaded, failed](Connection *connection, DbError *error) {
            if (!connection) {
                return;
            }
            // MySQL: i trigger scritti senza database vanno nel database della tabella.
            if (isMySql(engine) && !design.database.isEmpty()) {
                QueryResult r;
                if (!connection->execute(QStringLiteral("USE ") + connection->quoteIdentifier(design.database), &r, error)) {
                    return;
                }
            }
            if (!runDesignScript(connection, script, error, failed.get())) {
                return;
            }
            DbError loadError;
            if (!loadTableDesign(connection, design.database, design.schema, design.name, reloaded.get(), &loadError)) {
                *reloaded = design; // salvata, ma non riletta: si tiene il progetto
                reloaded->originalName = design.name;
            }
        },
        [this, reloaded, failed](const DbError &error) {
            m_saving = false;
            if (!error.isEmpty()) {
                QString text = i18n("The table was not saved: %1", error.message);
                if (!failed->isEmpty()) {
                    text += QStringLiteral("\n\n") + failed->left(500);
                }
                if (m_engine != Engine::SQLite && m_engine != Engine::PostgreSQL) {
                    text += QStringLiteral("\n\n") + i18n("MySQL applies each statement immediately: the statements before the failed one are already applied.");
                }
                showError(text);
                updateActions();
                Q_EMIT statusChanged();
                return;
            }
            const ObjectRef previous = m_object;
            m_object.name = reloaded->name;
            setDesign(*reloaded, *reloaded);
            m_loaded = true;
            m_message->setMessageType(KMessageWidget::Positive);
            m_message->setText(i18n("Table %1 saved.", m_object.name));
            m_message->animatedShow();
            updateActions();
            Q_EMIT saved(m_connection, m_object, previous);
        });
}

} // namespace SQLNav::Ui
