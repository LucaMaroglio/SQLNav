// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "ui/query/queryview.h"

#include "platform/uiplatform.h"
#include "ui/query/querybuilderdialog.h"

#include "core/catalog/catalog.h"
#include "core/sql/queryhistory.h"
#include "core/sql/sqlscript.h"
#include "ui/connection/connectionmanager.h"
#include "ui/data/gridcopy.h"
#include "ui/data/tabledatamodel.h"
#include "ui/data/valueeditor.h"
#include "ui/icons.h"
#include "ui/query/sqlcompletionmodel.h"

#include <KActionCollection>
#include <KConfigGroup>
#include <KLocalizedString>
#include <KMessageBox>
#include <KMessageWidget>
#include <KSharedConfig>
#include <KStandardGuiItem>
#include <KTextEditor/Document>
#include <KTextEditor/Editor>
#include <KTextEditor/View>

#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QFontDatabase>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSplitter>
#include <QTabWidget>
#include <QTableView>
#include <QToolBar>
#include <QToolButton>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>

namespace SQLNav::Ui
{

using namespace SQLNav::Core;

namespace
{
constexpr int kBlockSize = 500;
int g_queryCounter = 0;

KConfigGroup queryConfig()
{
    return KSharedConfig::openConfig()->group(QStringLiteral("Query"));
}

QString formatElapsed(qint64 ms)
{
    return i18nc("@info elapsed time in seconds", "%1 s", QLocale().toString(double(ms) / 1000.0, 'f', 3));
}

/// Toglie dalle azioni dell'editor le scorciatoie usate dalla scheda o dalla
/// finestra (altrimenti Qt le considera ambigue e non le esegue).
void stripShortcuts(KTextEditor::View *view, const QList<QKeySequence> &keys)
{
    const auto actions = view->actionCollection()->actions();
    for (QAction *a : actions) {
        QList<QKeySequence> shortcuts = a->shortcuts();
        const auto removed = shortcuts.removeIf([&](const QKeySequence &k) {
            return keys.contains(k);
        });
        if (removed > 0) {
            a->setShortcuts(shortcuts);
        }
    }
}

QString firstLine(const QString &sql, int max = 120)
{
    QString s = sql.simplified();
    if (s.size() > max) {
        s = s.left(max - 1) + QChar(0x2026);
    }
    return s;
}
} // namespace

QueryView::QueryView(ConnectionManager *manager, const QUuid &connection, const QString &database, QWidget *parent)
    : QWidget(parent)
    , m_manager(manager)
    , m_connection(connection)
    , m_database(database)
    , m_engine(manager->engine(connection))
    , m_key(QUuid::createUuid().toString(QUuid::WithoutBraces))
    , m_number(++g_queryCounter)
{
    m_doc = KTextEditor::Editor::instance()->createDocument(this);
    m_completion = new SqlCompletionModel(this);
    m_completion->setEngine(m_engine);
    setupActions();
    setupUi();

    connect(m_doc, &KTextEditor::Document::modifiedChanged, this, &QueryView::titleChanged);
    connect(m_doc, &KTextEditor::Document::documentUrlChanged, this, &QueryView::titleChanged);
    connect(m_view, &KTextEditor::View::selectionChanged, this, &QueryView::updateState);
    connect(m_completion, &SqlCompletionModel::columnsNeeded, this, &QueryView::fetchColumns);
    connect(m_manager, &ConnectionManager::stateChanged, this, [this](const QUuid &id) {
        if (id == m_connection) {
            if (!m_manager->isOpen(id)) {
                m_inTransaction = false;
            }
            refreshDatabases();
            refreshCompletionObjects();
            updateState();
        }
    });
    connect(m_manager, &ConnectionManager::objectsChanged, this, [this](const QUuid &id, const QString &db) {
        if (id == m_connection && db == m_database) {
            refreshCompletionObjects();
        }
    });
    connect(m_manager->store(), &ConnectionStore::changed, this, &QueryView::refreshConnections);

    refreshConnections();
    refreshDatabases();
    refreshCompletionObjects();
    updateState();
}

QueryView::~QueryView()
{
    if (m_stopFlag) {
        *m_stopFlag = true;
    }
    if (m_manager) {
        m_manager->releaseDedicated(m_connection, m_key);
    }
    // La vista usa il modello di completamento: va distrutta prima.
    delete m_view;
    m_view = nullptr;
    delete m_doc;
    m_doc = nullptr;
}

// --- Azioni e interfaccia -----------------------------------------------------------

void QueryView::setupActions()
{
    const auto make = [this](const QString &name, const QIcon &icon, const QString &text, const QKeySequence &shortcut = {}) {
        auto *a = new QAction(icon, text, this);
        a->setObjectName(name);
        if (!shortcut.isEmpty()) {
            a->setShortcut(shortcut);
            a->setShortcutContext(Qt::WidgetWithChildrenShortcut);
            a->setToolTip(QStringLiteral("%1 (%2)").arg(text, shortcut.toString(QKeySequence::NativeText)));
        }
        addAction(a);
        return a;
    };
    m_runAction = make(QStringLiteral("run"), icon(QStringLiteral("sqlnav-run")), i18n("Run"), QKeySequence(Qt::CTRL | Qt::Key_R));
    m_runAction->setShortcuts({QKeySequence(Qt::CTRL | Qt::Key_R), QKeySequence(Qt::Key_F9)});
    connect(m_runAction, &QAction::triggered, this, &QueryView::runAll);
    m_runSelectedAction =
        make(QStringLiteral("run_selected"), icon(QStringLiteral("sqlnav-run-selected")), i18n("Run Selected"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_R));
    connect(m_runSelectedAction, &QAction::triggered, this, &QueryView::runSelected);
    m_runCurrentAction = make(QStringLiteral("run_current"),
                              icon(QStringLiteral("sqlnav-run-statement")),
                              i18n("Run Current Statement"),
                              QKeySequence(Qt::CTRL | Qt::Key_Return));
    m_runCurrentAction->setShortcuts({QKeySequence(Qt::CTRL | Qt::Key_Return), QKeySequence(Qt::CTRL | Qt::Key_Enter)});
    connect(m_runCurrentAction, &QAction::triggered, this, &QueryView::runCurrent);
    m_stopAction = make(QStringLiteral("stop"), QIcon::fromTheme(QStringLiteral("process-stop")), i18n("Stop"));
    connect(m_stopAction, &QAction::triggered, this, &QueryView::stop);
    m_explainAction = make(QStringLiteral("explain"), icon(QStringLiteral("sqlnav-explain")), i18n("Explain"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_X));
    connect(m_explainAction, &QAction::triggered, this, &QueryView::explain);
    m_formatAction = make(QStringLiteral("format"), icon(QStringLiteral("sqlnav-beautify")), i18n("Beautify SQL"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_F));
    connect(m_formatAction, &QAction::triggered, this, &QueryView::formatSql);
    m_minifyAction = make(QStringLiteral("minify"), QIcon::fromTheme(QStringLiteral("format-justify-fill")), i18n("Minify SQL"));
    connect(m_minifyAction, &QAction::triggered, this, &QueryView::minifySql);
    m_builderAction = make(QStringLiteral("query_builder"), icon(QStringLiteral("sqlnav-query-builder")), i18n("Query Builder"));
    connect(m_builderAction, &QAction::triggered, this, &QueryView::openQueryBuilder);
    m_openAction = make(QStringLiteral("open"), QIcon::fromTheme(QStringLiteral("document-open")), i18n("Open SQL File…"), QKeySequence(Qt::CTRL | Qt::Key_O));
    connect(m_openAction, &QAction::triggered, this, [this] {
        const QString path = QFileDialog::getOpenFileName(this, i18n("Open SQL File"), QString(), i18n("SQL files (*.sql);;All files (*)"));
        if (!path.isEmpty()) {
            openFile(path);
        }
    });
    m_continueOnErrorAction = make(QStringLiteral("continue_on_error"), QIcon(), i18n("Continue on Error"));
    m_continueOnErrorAction->setCheckable(true);
    m_continueOnErrorAction->setChecked(queryConfig().readEntry("ContinueOnError", false));
    connect(m_continueOnErrorAction, &QAction::toggled, this, [](bool on) {
        auto group = queryConfig();
        group.writeEntry("ContinueOnError", on);
        group.sync();
    });
    m_sidePanelAction = make(QStringLiteral("side_panel"), icon(QStringLiteral("sqlnav-snippet")), i18n("Snippets and History"));
    m_sidePanelAction->setCheckable(true);
    m_sidePanelAction->setChecked(queryConfig().readEntry("SidePanel", true));
    m_copyResultAction = new QAction(QIcon::fromTheme(QStringLiteral("edit-copy")), i18n("Copy"), this);
    m_copyResultAction->setObjectName(QStringLiteral("copy_result"));
    m_copyResultAction->setShortcut(QKeySequence::Copy);
    m_copyResultAction->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    connect(m_copyResultAction, &QAction::triggered, this, &QueryView::copyResultSelection);
}

void QueryView::setupUi()
{
    // Prima riga: file, formattazione, pannello laterale.
    auto *top = new QToolBar;
    top->setIconSize(QSize(16, 16));
    top->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    top->addAction(m_openAction);

    // La vista nasce già nel suo contenitore: il popup di completamento di
    // Kate si posiziona rispetto alla finestra che ha alla creazione.
    m_editorSplitter = new QSplitter(Qt::Vertical, this);
    m_view = m_doc->createView(m_editorSplitter);
    m_view->setContextMenu(m_view->defaultContextMenu());
    m_view->setConfigValue(QStringLiteral("line-numbers"), true);
    m_view->setConfigValue(QStringLiteral("folding-bar"), true);
    m_view->setConfigValue(QStringLiteral("scrollbar-minimap"), false);
    m_view->registerCompletionModel(m_completion);
    m_view->setAutomaticInvocationEnabled(true);
    // Scorciatoie della scheda (e F5/Ctrl+Y della finestra) hanno la precedenza.
    stripShortcuts(m_view,
                   {QKeySequence(Qt::CTRL | Qt::Key_R),
                    QKeySequence(Qt::Key_F9),
                    QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_R),
                    QKeySequence(Qt::CTRL | Qt::Key_Return),
                    QKeySequence(Qt::CTRL | Qt::Key_Enter),
                    QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_X),
                    QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_F),
                    QKeySequence(Qt::CTRL | Qt::Key_O),
                    QKeySequence(Qt::Key_F5),
                    QKeySequence(Qt::CTRL | Qt::Key_Y)});
    stripShortcuts(m_view, Platform::reservedShortcuts());
    Platform::setupTextEditor(m_view);
    QString mode = QStringLiteral("SQL");
    if (isMySqlFamily(m_engine)) {
        mode = QStringLiteral("SQL (MySQL)");
    } else if (m_engine == Engine::PostgreSQL) {
        mode = QStringLiteral("SQL (PostgreSQL)");
    }
    m_doc->setHighlightingMode(mode);

    for (const char *name : {"file_save", "file_save_as"}) {
        if (QAction *a = m_view->actionCollection()->action(QLatin1String(name))) {
            top->addAction(a);
        }
    }
    top->addSeparator();
    top->addAction(m_formatAction);
    top->addAction(m_minifyAction);
    top->addAction(m_builderAction);
    top->addSeparator();
    auto *configure = new QAction(QIcon::fromTheme(QStringLiteral("configure")), i18n("Configure Editor…"), this);
    connect(configure, &QAction::triggered, this, [this] {
        KTextEditor::Editor::instance()->configDialog(this);
    });
    top->addAction(configure);
    if (auto *button = qobject_cast<QToolButton *>(top->widgetForAction(configure))) {
        button->setToolButtonStyle(Qt::ToolButtonIconOnly);
    }

    // Seconda riga: connessione, database, esecuzione.
    auto *bottom = new QToolBar;
    bottom->setIconSize(QSize(16, 16));
    bottom->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_connectionCombo = new QComboBox;
    m_connectionCombo->setObjectName(QStringLiteral("connection"));
    m_connectionCombo->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    m_connectionCombo->setMinimumContentsLength(12);
    m_databaseCombo = new QComboBox;
    m_databaseCombo->setObjectName(QStringLiteral("database"));
    m_databaseCombo->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    m_databaseCombo->setMinimumContentsLength(12);
    bottom->addWidget(m_connectionCombo);
    bottom->addWidget(m_databaseCombo);
    bottom->addSeparator();
    auto *runButton = new QToolButton;
    runButton->setDefaultAction(m_runAction);
    runButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    runButton->setPopupMode(QToolButton::MenuButtonPopup);
    runButton->setAutoRaise(true);
    auto *runMenu = new QMenu(runButton);
    runMenu->addAction(m_runAction);
    runMenu->addAction(m_runSelectedAction);
    runMenu->addAction(m_runCurrentAction);
    runMenu->addSeparator();
    runMenu->addAction(m_continueOnErrorAction);
    runButton->setMenu(runMenu);
    bottom->addWidget(runButton);
    bottom->addAction(m_stopAction);
    bottom->addAction(m_explainAction);
    auto *spacer = new QWidget;
    spacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    bottom->addWidget(spacer);
    bottom->addAction(m_sidePanelAction);
    if (auto *button = qobject_cast<QToolButton *>(bottom->widgetForAction(m_sidePanelAction))) {
        button->setToolButtonStyle(Qt::ToolButtonIconOnly);
    }

    connect(m_connectionCombo, &QComboBox::activated, this, [this](int index) {
        const QUuid id = m_connectionCombo->itemData(index).toUuid();
        if (id != m_connection) {
            if (!confirmTransactionLoss()) {
                refreshConnections();
                return;
            }
            const ConnectionProfile *p = m_manager->store()->find(id);
            setConnection(id, p ? p->initialDatabase : QString());
        }
    });
    connect(m_databaseCombo, &QComboBox::activated, this, [this](int index) {
        const QString database = m_databaseCombo->itemText(index);
        // PostgreSQL cambia database riaprendo la connessione.
        if (m_engine == Engine::PostgreSQL && database != m_database && !confirmTransactionLoss()) {
            refreshDatabases();
            return;
        }
        setConnection(m_connection, database);
    });

    m_message = new KMessageWidget;
    m_message->setWordWrap(true);
    m_message->setCloseButtonVisible(true);
    m_message->hide();

    // Risultati: Messaggi + un risultato per ogni istruzione che restituisce righe.
    m_results = new QTabWidget;
    m_results->setDocumentMode(true);
    m_results->addAction(m_copyResultAction);
    m_messages = new QPlainTextEdit;
    m_messages->setObjectName(QStringLiteral("messages"));
    m_messages->setReadOnly(true);
    m_messages->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    m_messages->setLineWrapMode(QPlainTextEdit::NoWrap);
    m_results->addTab(m_messages, QIcon::fromTheme(QStringLiteral("dialog-messages")), i18n("Messages"));

    m_editorSplitter->setChildrenCollapsible(false);
    m_editorSplitter->addWidget(m_view);
    m_editorSplitter->addWidget(m_results);
    m_editorSplitter->setStretchFactor(0, 3);
    m_editorSplitter->setStretchFactor(1, 2);

    m_side = new QTabWidget;
    m_side->setDocumentMode(true);
    m_side->addTab(createSnippetPanel(), icon(QStringLiteral("sqlnav-snippet")), i18n("Snippets"));
    m_side->addTab(createHistoryPanel(), icon(QStringLiteral("sqlnav-history")), i18n("History"));
    m_side->setVisible(m_sidePanelAction->isChecked());
    m_side->setMinimumWidth(fontMetrics().horizontalAdvance(QLatin1Char('x')) * 30);
    connect(m_side, &QTabWidget::currentChanged, this, [this](int index) {
        if (index == 1) {
            reloadHistory();
        }
    });
    connect(m_sidePanelAction, &QAction::toggled, this, [this](bool on) {
        m_side->setVisible(on);
        auto group = queryConfig();
        group.writeEntry("SidePanel", on);
        group.sync();
    });

    m_mainSplitter = new QSplitter(Qt::Horizontal);
    m_mainSplitter->setChildrenCollapsible(false);
    m_mainSplitter->addWidget(m_editorSplitter);
    m_mainSplitter->addWidget(m_side);
    m_mainSplitter->setStretchFactor(0, 4);
    m_mainSplitter->setStretchFactor(1, 1);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(top);
    layout->addWidget(bottom);
    layout->addWidget(m_message);
    layout->addWidget(m_mainSplitter, 1);
    setFocusProxy(m_view);
}

QWidget *QueryView::createSnippetPanel()
{
    auto *panel = new QWidget;
    auto *layout = new QVBoxLayout(panel);
    layout->setContentsMargins(4, 4, 4, 4);
    m_snippetFilter = new QLineEdit;
    m_snippetFilter->setPlaceholderText(i18n("Search snippets…"));
    m_snippetFilter->setClearButtonEnabled(true);
    m_snippetLabel = new QComboBox;
    m_snippetList = new QListWidget;
    m_snippetList->setObjectName(QStringLiteral("snippets"));
    m_snippetList->setContextMenuPolicy(Qt::CustomContextMenu);
    layout->addWidget(m_snippetFilter);
    layout->addWidget(m_snippetLabel);
    layout->addWidget(m_snippetList, 1);

    const auto applyFilter = [this] {
        const QString text = m_snippetFilter->text();
        const QString label = m_snippetLabel->currentIndex() > 0 ? m_snippetLabel->currentText() : QString();
        for (int i = 0; i < m_snippetList->count(); ++i) {
            QListWidgetItem *item = m_snippetList->item(i);
            const Snippet &sn = m_snippets.at(item->data(Qt::UserRole).toInt());
            const bool match = (label.isEmpty() || sn.label == label)
                && (text.isEmpty() || sn.name.contains(text, Qt::CaseInsensitive) || sn.text.contains(text, Qt::CaseInsensitive));
            item->setHidden(!match);
        }
    };
    connect(m_snippetFilter, &QLineEdit::textChanged, this, applyFilter);
    connect(m_snippetLabel, &QComboBox::currentIndexChanged, this, applyFilter);
    connect(m_snippetList, &QListWidget::itemActivated, this, [this](QListWidgetItem *item) {
        insertSnippet(m_snippets.value(item->data(Qt::UserRole).toInt()));
    });
    connect(m_snippetList, &QListWidget::customContextMenuRequested, this, [this](const QPoint &pos) {
        QListWidgetItem *item = m_snippetList->itemAt(pos);
        QMenu menu;
        if (item) {
            const Snippet sn = m_snippets.value(item->data(Qt::UserRole).toInt());
            menu.addAction(QIcon::fromTheme(QStringLiteral("edit-paste")), i18n("Insert"), this, [this, sn] {
                insertSnippet(sn);
            });
            menu.addAction(QIcon::fromTheme(QStringLiteral("edit-delete")), i18n("Delete Snippet"), this, [this, sn] {
                deleteSnippet(sn.name);
            })->setEnabled(!sn.builtin);
            menu.addSeparator();
        }
        menu.addAction(QIcon::fromTheme(QStringLiteral("list-add")), i18n("New Snippet…"), this, &QueryView::newSnippet);
        menu.exec(m_snippetList->viewport()->mapToGlobal(pos));
    });
    reloadSnippets();
    return panel;
}

QWidget *QueryView::createHistoryPanel()
{
    auto *panel = new QWidget;
    auto *layout = new QVBoxLayout(panel);
    layout->setContentsMargins(4, 4, 4, 4);
    m_historyFilter = new QLineEdit;
    m_historyFilter->setPlaceholderText(i18n("Search history…"));
    m_historyFilter->setClearButtonEnabled(true);
    m_historyTree = new QTreeWidget;
    m_historyTree->setObjectName(QStringLiteral("history"));
    m_historyTree->setRootIsDecorated(false);
    m_historyTree->setHeaderLabels({i18n("Time"), i18n("SQL")});
    m_historyTree->setContextMenuPolicy(Qt::CustomContextMenu);
    m_historyTree->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    layout->addWidget(m_historyFilter);
    layout->addWidget(m_historyTree, 1);

    connect(m_historyFilter, &QLineEdit::textChanged, this, [this](const QString &text) {
        for (int i = 0; i < m_historyTree->topLevelItemCount(); ++i) {
            QTreeWidgetItem *item = m_historyTree->topLevelItem(i);
            item->setHidden(!text.isEmpty() && !item->data(1, Qt::UserRole).toString().contains(text, Qt::CaseInsensitive));
        }
    });
    connect(m_historyTree, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem *item) {
        m_view->insertText(item->data(1, Qt::UserRole).toString());
        m_view->setFocus();
    });
    connect(m_historyTree, &QTreeWidget::customContextMenuRequested, this, [this](const QPoint &pos) {
        QTreeWidgetItem *item = m_historyTree->itemAt(pos);
        QMenu menu;
        if (item) {
            const QString sql = item->data(1, Qt::UserRole).toString();
            menu.addAction(QIcon::fromTheme(QStringLiteral("edit-paste")), i18n("Insert in Editor"), this, [this, sql] {
                m_view->insertText(sql);
            });
            menu.addAction(QIcon::fromTheme(QStringLiteral("edit-copy")), i18n("Copy"), this, [sql] {
                QApplication::clipboard()->setText(sql);
            });
            menu.addSeparator();
        }
        menu.addAction(QIcon::fromTheme(QStringLiteral("edit-clear-history")), i18n("Clear History…"), this, [this] {
            if (KMessageBox::warningContinueCancel(this,
                                                   i18n("Delete the whole query history? This cannot be undone."),
                                                   i18n("Clear History"),
                                                   KStandardGuiItem::del())
                == KMessageBox::Continue) {
                QueryHistory(QueryHistory::defaultPath()).clear();
                reloadHistory();
            }
        });
        menu.exec(m_historyTree->viewport()->mapToGlobal(pos));
    });
    return panel;
}

// --- Stato ------------------------------------------------------------------------

QUuid QueryView::connectionId() const
{
    return m_connection;
}

QString QueryView::database() const
{
    return m_database;
}

KTextEditor::Document *QueryView::document() const
{
    return m_doc;
}

KTextEditor::View *QueryView::editor() const
{
    return m_view;
}

SqlCompletionModel *QueryView::completionModel() const
{
    return m_completion;
}

bool QueryView::isModified() const
{
    return m_doc->isModified();
}

bool QueryView::isRunning() const
{
    return m_running;
}

QString QueryView::title() const
{
    QString name = m_doc->url().isEmpty() ? i18n("Query %1", m_number) : m_doc->url().fileName();
    if (m_doc->isModified()) {
        name += QLatin1Char('*');
    }
    const ConnectionProfile *p = m_manager ? m_manager->store()->find(m_connection) : nullptr;
    const QString connName = p ? p->name : QString();
    if (m_database.isEmpty()) {
        return QStringLiteral("%1 (%2)").arg(name, connName);
    }
    return QStringLiteral("%1@%2 (%3)").arg(name, m_database, connName);
}

QString QueryView::statusText() const
{
    return m_status;
}

void QueryView::setText(const QString &text)
{
    m_doc->setText(text);
}

bool QueryView::openFile(const QString &path)
{
    if (!confirmSave()) {
        return false;
    }
    const bool ok = m_doc->openUrl(QUrl::fromLocalFile(path));
    Q_EMIT titleChanged();
    return ok;
}

bool QueryView::hasOpenTransaction() const
{
    return m_inTransaction;
}

bool QueryView::confirmClose()
{
    // Prima la transazione: annullando, le modifiche al testo restano da salvare.
    return confirmTransactionLoss() && confirmSave();
}

bool QueryView::confirmTransactionLoss()
{
    return !m_inTransaction
        || KMessageBox::warningContinueCancel(this,
                                              i18n("The query “%1” has an open transaction. The changes not yet committed will be lost.", title()),
                                              i18n("Open Transaction"),
                                              KGuiItem(i18n("Roll Back and Continue"), QStringLiteral("edit-undo")),
                                              KStandardGuiItem::cancel(),
                                              QString(),
                                              KMessageBox::Dangerous)
        == KMessageBox::Continue;
}

bool QueryView::confirmSave()
{
    if (!m_doc->isModified()) {
        return true;
    }
    const auto answer = KMessageBox::warningTwoActionsCancel(this,
                                                             i18n("The query “%1” has unsaved changes. Do you want to save them?", title()),
                                                             i18n("Close Query"),
                                                             KStandardGuiItem::save(),
                                                             KStandardGuiItem::discard());
    if (answer == KMessageBox::PrimaryAction) {
        return m_doc->documentSave();
    }
    if (answer == KMessageBox::SecondaryAction) {
        m_doc->setModified(false);
        return true;
    }
    return false;
}

void QueryView::setConnection(const QUuid &connection, const QString &database)
{
    if (connection == m_connection && database == m_database) {
        return;
    }
    if (m_running) {
        stop();
    }
    if (connection != m_connection) {
        m_manager->releaseDedicated(m_connection, m_key);
        m_inTransaction = false;
        m_connection = connection;
        m_engine = m_manager->engine(connection);
        m_completion->setEngine(m_engine);
        QString mode = QStringLiteral("SQL");
        if (isMySqlFamily(m_engine)) {
            mode = QStringLiteral("SQL (MySQL)");
        } else if (m_engine == Engine::PostgreSQL) {
            mode = QStringLiteral("SQL (PostgreSQL)");
        }
        m_doc->setHighlightingMode(mode);
        reloadSnippets();
    }
    m_database = database;
    m_completion->clearColumns();
    m_columnsRequested.clear();
    refreshConnections();
    refreshDatabases();
    refreshCompletionObjects();
    updateState();
    Q_EMIT titleChanged();
}

void QueryView::refreshConnections()
{
    if (!m_manager) {
        return;
    }
    m_connectionCombo->clear();
    for (const ConnectionProfile &p : m_manager->store()->profiles()) {
        m_connectionCombo->addItem(p.name, p.id);
    }
    m_connectionCombo->setCurrentIndex(m_connectionCombo->findData(m_connection));
}

void QueryView::refreshDatabases()
{
    m_databaseCombo->clear();
    const auto info = m_manager->info(m_connection);
    QStringList databases = info.databases;
    if (!m_database.isEmpty() && !databases.contains(m_database)) {
        databases.prepend(m_database);
    }
    m_databaseCombo->addItems(databases);
    m_databaseCombo->setCurrentIndex(int(databases.indexOf(m_database)));
    m_databaseCombo->setEnabled(m_engine != Engine::SQLite || databases.size() > 1);
}

void QueryView::refreshCompletionObjects()
{
    if (!m_manager->isOpen(m_connection) || m_database.isEmpty()) {
        m_completion->setObjects({});
        return;
    }
    const bool schemas = m_manager->hasSchemas(m_connection);
    QStringList schemaList;
    if (schemas) {
        schemaList = m_manager->schemas(m_connection, m_database);
        if (!schemaList.contains(QStringLiteral("public"))) {
            schemaList.prepend(QStringLiteral("public"));
        }
    } else {
        schemaList = {QString()};
    }
    QList<ObjectInfo> objects;
    for (const QString &schema : std::as_const(schemaList)) {
        const auto state = m_manager->objectsState(m_connection, m_database, schema);
        if (state == ConnectionManager::LoadState::Loaded) {
            objects += m_manager->objects(m_connection, m_database, schema);
        } else if (state == ConnectionManager::LoadState::NotLoaded && (schema.isEmpty() || schema == QLatin1String("public"))) {
            m_manager->loadObjects(m_connection, m_database, schema);
        }
    }
    m_completion->setObjects(objects);
}

void QueryView::fetchColumns(const QStringList &tables)
{
    if (!m_manager->isOpen(m_connection)) {
        return;
    }
    // Riferimenti completi (schema compreso) dagli oggetti noti.
    QList<ObjectRef> refs;
    const bool schemas = m_manager->hasSchemas(m_connection);
    QStringList schemaList = schemas ? m_manager->schemas(m_connection, m_database) : QStringList{QString()};
    if (schemas && !schemaList.contains(QStringLiteral("public"))) {
        schemaList.prepend(QStringLiteral("public"));
    }
    for (const QString &table : tables) {
        if (m_columnsRequested.contains(table)) {
            continue;
        }
        for (const QString &schema : std::as_const(schemaList)) {
            const auto objects = m_manager->objects(m_connection, m_database, schema);
            const auto it = std::find_if(objects.cbegin(), objects.cend(), [&](const ObjectInfo &o) {
                return o.ref.name == table && o.ref.kind != ObjectKind::Function;
            });
            if (it != objects.cend()) {
                refs.append(it->ref);
                break;
            }
        }
        m_columnsRequested.append(table);
    }
    if (refs.isEmpty()) {
        return;
    }
    const Engine engine = m_engine;
    QPointer<QueryView> guard(this);
    m_manager->run(
        m_connection,
        m_database,
        this,
        [refs, engine, guard](Connection *connection, DbError *error) {
            if (!connection) {
                return;
            }
            auto catalog = Catalog::create(engine);
            for (const ObjectRef &ref : refs) {
                DbError e;
                const auto columns = catalog->columns(connection, ref, &e);
                if (!e.isEmpty()) {
                    continue;
                }
                QMetaObject::invokeMethod(
                    qApp,
                    [guard, name = ref.name, columns] {
                        if (guard) {
                            guard->m_completion->setColumns(name, columns);
                        }
                    },
                    Qt::QueuedConnection);
            }
            Q_UNUSED(error)
        },
        [](const DbError &) {});
}

void QueryView::updateState()
{
    const bool open = m_manager && m_manager->isOpen(m_connection);
    const bool hasSelection = m_view && m_view->selection();
    m_runAction->setEnabled(open && !m_running);
    m_runSelectedAction->setEnabled(open && !m_running && hasSelection);
    m_runCurrentAction->setEnabled(open && !m_running);
    m_explainAction->setEnabled(open && !m_running);
    m_builderAction->setEnabled(open);
    m_stopAction->setEnabled(m_running);
    m_connectionCombo->setEnabled(!m_running);
    m_databaseCombo->setEnabled(!m_running && (m_engine != Engine::SQLite || m_databaseCombo->count() > 1));
}

void QueryView::showError(const QString &message)
{
    m_message->setMessageType(KMessageWidget::Error);
    m_message->setText(message);
    m_message->animatedShow();
}

// --- Formattazione ------------------------------------------------------------------

void QueryView::formatSql()
{
    const bool selection = m_view->selection();
    const KTextEditor::Range range = selection ? m_view->selectionRange() : m_doc->documentRange();
    const QString text = m_doc->text(range);
    if (text.trimmed().isEmpty()) {
        return;
    }
    const QString formatted = Core::formatSql(text, m_engine);
    if (formatted != text) {
        KTextEditor::Document::EditingTransaction transaction(m_doc);
        m_doc->replaceText(range, formatted);
    }
}

void QueryView::minifySql()
{
    const bool selection = m_view->selection();
    const KTextEditor::Range range = selection ? m_view->selectionRange() : m_doc->documentRange();
    const QString text = m_doc->text(range);
    if (text.trimmed().isEmpty()) {
        return;
    }
    const QString minified = Core::minifySql(text, m_engine);
    if (minified != text) {
        KTextEditor::Document::EditingTransaction transaction(m_doc);
        m_doc->replaceText(range, minified);
    }
}

// --- Esecuzione ---------------------------------------------------------------------

namespace
{
QStringList statementTexts(const QList<SqlStatement> &list)
{
    QStringList out;
    for (const SqlStatement &st : list) {
        out.append(st.text);
    }
    return out;
}

/// Posizione del cursore come indice nel testo del documento.
int cursorOffset(const KTextEditor::Document *doc, const KTextEditor::Cursor &cursor)
{
    int offset = 0;
    for (int line = 0; line < cursor.line(); ++line) {
        offset += doc->lineLength(line) + 1;
    }
    return offset + cursor.column();
}
} // namespace

void QueryView::runAll()
{
    execute(statementTexts(splitSql(m_doc->text(), m_engine)), false);
}

void QueryView::runSelected()
{
    if (!m_view->selection()) {
        return;
    }
    execute(statementTexts(splitSql(m_view->selectionText(), m_engine)), false);
}

void QueryView::runCurrent()
{
    const auto statements = splitSql(m_doc->text(), m_engine);
    const int index = statementIndexAt(statements, cursorOffset(m_doc, m_view->cursorPosition()));
    if (index >= 0) {
        execute({statements.at(index).text}, false);
    }
}

void QueryView::explain()
{
    QString sql;
    if (m_view->selection()) {
        sql = splitSql(m_view->selectionText(), m_engine).value(0).text;
    } else {
        const auto statements = splitSql(m_doc->text(), m_engine);
        const int index = statementIndexAt(statements, cursorOffset(m_doc, m_view->cursorPosition()));
        sql = index >= 0 ? statements.at(index).text : QString();
    }
    if (sql.isEmpty()) {
        return;
    }
    const QString prefix = m_engine == Engine::SQLite ? QStringLiteral("EXPLAIN QUERY PLAN ") : QStringLiteral("EXPLAIN ");
    execute({prefix + sql}, true);
}

void QueryView::stop()
{
    if (!m_running) {
        return;
    }
    if (m_stopFlag) {
        *m_stopFlag = true;
    }
    m_manager->cancelDedicated(m_connection, m_key);
}

void QueryView::clearResults()
{
    for (const Result &r : std::as_const(m_resultTabs)) {
        m_results->removeTab(m_results->indexOf(r.page));
        r.page->deleteLater();
    }
    m_resultTabs.clear();
    m_messages->clear();
    m_results->setCurrentWidget(m_messages);
}

void QueryView::execute(const QStringList &statements, bool explainMode)
{
    Q_UNUSED(explainMode)
    if (m_running || statements.isEmpty()) {
        return;
    }
    if (!m_manager->isOpen(m_connection)) {
        showError(i18n("The connection is closed: open it from the navigation pane to run queries."));
        return;
    }
    if (m_message->isVisible()) {
        m_message->animatedHide();
    }
    clearResults();
    m_okCount = 0;
    m_errorCount = 0;
    m_totalMs = 0;
    m_status = i18n("Running…");
    Q_EMIT statusChanged();

    const quint64 generation = ++m_generation;
    auto stopFlag = std::make_shared<std::atomic_bool>(false);
    m_stopFlag = stopFlag;
    m_running = true;
    updateState();

    const bool continueOnError = m_continueOnErrorAction->isChecked();
    const qint64 maxRows = qMax<qint64>(1, queryConfig().readEntry("MaxRows", qint64(100000)));
    QPointer<QueryView> guard(this);
    const auto post = [guard, generation](std::function<void(QueryView *)> fn) {
        QMetaObject::invokeMethod(
            qApp,
            [guard, generation, fn = std::move(fn)]() {
                if (guard && guard->m_generation == generation) {
                    fn(guard.data());
                }
            },
            Qt::QueuedConnection);
    };

    m_manager->runDedicated(
        m_connection,
        m_key,
        m_database,
        this,
        [=](Connection *connection, DbError *error) {
            Q_UNUSED(error)
            if (!connection) {
                return;
            }
            for (int i = 0; i < statements.size() && !*stopFlag; ++i) {
                const QString sql = statements.at(i);
                QElapsedTimer timer;
                timer.start();
                qint64 affected = -1;
                qint64 rows = 0;
                bool truncated = false;
                bool first = true;
                DbError e;
                const bool ok = connection->query(
                    sql,
                    kBlockSize,
                    [&](const QList<ColumnMeta> &columns, QList<QVariantList> &&block) {
                        if (*stopFlag) {
                            return false;
                        }
                        // Oltre il limite le righe si leggono (per non interrompere
                        // l'istruzione) ma non si tengono.
                        if (rows + block.size() > maxRows) {
                            block.resize(qMax<qint64>(0, maxRows - rows));
                            truncated = true;
                        }
                        rows += block.size();
                        const bool isFirst = first;
                        first = false;
                        if (isFirst || !block.isEmpty()) {
                            post([i, sql, columns, isFirst, block = std::move(block)](QueryView *v) mutable {
                                if (isFirst) {
                                    v->addResult(i, sql, columns);
                                }
                                for (Result &r : v->m_resultTabs) {
                                    if (r.statement == i) {
                                        r.model->appendRows(std::move(block));
                                        break;
                                    }
                                }
                            });
                        }
                        return !*stopFlag;
                    },
                    &e,
                    &affected);
                const qint64 elapsed = timer.elapsed();
                const bool failed = !ok || (!e.isEmpty() && !*stopFlag);
                post([i, sql, failed, e, elapsed, affected, rows, truncated, hadResult = !first, open = connection->inTransaction()](QueryView *v) {
                    v->m_inTransaction = open && v->m_manager && v->m_manager->isOpen(v->m_connection);
                    v->statementFinished(i, sql, !failed, e, elapsed, hadResult ? -1 : affected, hadResult ? rows : -1, truncated);
                });
                if (failed && !continueOnError) {
                    break;
                }
            }
        },
        [this, generation, stopFlag](const DbError &error) {
            if (generation != m_generation) {
                return;
            }
            m_running = false;
            if (!error.isEmpty()) {
                appendMessage(i18n("[Error] %1", error.message));
                showError(error.message);
            }
            if (*stopFlag) {
                appendMessage(i18n("Execution stopped."));
            }
            if (m_errorCount > 0) {
                m_status = i18np("%1 statement completed, %2 with errors (%3)",
                                 "%1 statements completed, %2 with errors (%3)",
                                 m_okCount,
                                 m_errorCount,
                                 formatElapsed(m_totalMs));
                m_results->setCurrentWidget(m_messages);
            } else {
                m_status = i18np("%1 statement completed (%2)", "%1 statements completed (%2)", m_okCount, formatElapsed(m_totalMs));
            }
            if (m_side->currentIndex() == 1 && m_side->isVisible()) {
                reloadHistory();
            }
            updateState();
            Q_EMIT statusChanged();
            Q_EMIT executionFinished();
        });
}

void QueryView::addResult(int statement, const QString &sql, const QList<ColumnMeta> &columns)
{
    Result r;
    r.statement = statement;
    r.sql = sql;
    r.page = new QWidget;
    auto *layout = new QVBoxLayout(r.page);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    r.model = new TableDataModel(r.page);
    QList<GridColumn> grid;
    for (const ColumnMeta &m : columns) {
        GridColumn c;
        c.name = m.name;
        c.type = m.typeName;
        c.binary = m.binary;
        c.numeric = m.numeric;
        grid.append(c);
    }
    r.model->setColumns(grid, false);
    r.model->setEditable(false, false);
    r.table = new QTableView;
    r.table->setModel(r.model);
    r.table->setSelectionMode(QAbstractItemView::ExtendedSelection);
    r.table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    r.table->setWordWrap(false);
    r.table->setContextMenuPolicy(Qt::CustomContextMenu);
    r.table->verticalHeader()->setDefaultSectionSize(fontMetrics().height() + 6);
    r.table->verticalHeader()->setSectionResizeMode(QHeaderView::Fixed);
    r.info = new QLabel;
    r.info->setContentsMargins(6, 3, 6, 3);
    r.info->setTextInteractionFlags(Qt::TextSelectableByMouse);
    r.info->setToolTip(sql);
    layout->addWidget(r.table, 1);
    layout->addWidget(r.info);

    m_resultTabs.append(r);
    const int number = int(m_resultTabs.size());
    m_results->addTab(r.page, i18n("Result %1", number));
    if (number == 1) {
        m_results->setCurrentWidget(r.page);
    }

    QTableView *table = r.table;
    TableDataModel *model = r.model;
    connect(table, &QTableView::doubleClicked, this, [this, model](const QModelIndex &index) {
        const GridColumn col = model->columns().value(index.column());
        ValueEditorDialog::Options options;
        options.column = col.name;
        options.type = col.type;
        options.binary = col.binary;
        options.readOnly = true;
        ValueEditorDialog dialog(model->value(index.row(), index.column()), options, this);
        dialog.exec();
    });
    connect(table, &QTableView::customContextMenuRequested, this, [this, page = r.page](const QPoint &pos) {
        for (Result &res : m_resultTabs) {
            if (res.page == page) {
                showResultMenu(&res, pos);
                return;
            }
        }
    });
    // Larghezze iniziali secondo il primo blocco, con un massimo.
    QMetaObject::invokeMethod(
        table,
        [table, model] {
            table->resizeColumnsToContents();
            for (int c = 0; c < model->columnCount(); ++c) {
                table->setColumnWidth(c, qMin(table->columnWidth(c), 320));
            }
        },
        Qt::QueuedConnection);
}

void QueryView::appendMessage(const QString &text)
{
    m_messages->appendPlainText(text);
}

void QueryView::statementFinished(int statement, const QString &sql, bool ok, const DbError &error, qint64 elapsedMs, qint64 affected, qint64 rows, bool truncated)
{
    m_totalMs += elapsedMs;
    QStringList lines;
    lines << sql.trimmed();
    if (ok) {
        ++m_okCount;
        if (rows >= 0) {
            lines << QStringLiteral("> ") + i18np("OK, %1 record", "OK, %1 records", rows);
        } else if (affected >= 0) {
            lines << QStringLiteral("> ") + i18n("Affected rows: %1", affected);
        } else {
            lines << QStringLiteral("> ") + i18n("OK");
        }
        if (truncated) {
            lines << QStringLiteral("> ") + i18n("Only the first %1 records are shown.", rows);
        }
    } else {
        ++m_errorCount;
        QString message = error.message;
        if (error.code != 0) {
            message = QStringLiteral("%1 - %2").arg(error.code).arg(message);
        }
        lines << QStringLiteral("> ") + i18n("Error: %1", message);
    }
    lines << QStringLiteral("> ") + i18n("Time: %1", formatElapsed(elapsedMs));
    if (!m_messages->document()->isEmpty()) {
        appendMessage(QString());
    }
    appendMessage(lines.join(QLatin1Char('\n')));

    for (Result &r : m_resultTabs) {
        if (r.statement == statement) {
            r.truncated = truncated;
            QString info = i18np("%1 record", "%1 records", rows) + QStringLiteral("   ") + i18n("Time: %1", formatElapsed(elapsedMs));
            if (truncated) {
                info += QStringLiteral("   ") + i18n("(limited)");
            }
            r.info->setText(firstLine(sql, 80) + QStringLiteral("   ") + info);
            break;
        }
    }

    HistoryEntry entry;
    entry.time = QDateTime::currentDateTime();
    const ConnectionProfile *p = m_manager->store()->find(m_connection);
    entry.connection = p ? p->name : QString();
    entry.database = m_database;
    entry.sql = sql;
    entry.ok = ok;
    entry.elapsedMs = elapsedMs;
    entry.rows = rows >= 0 ? rows : affected;
    entry.error = ok ? QString() : error.message;
    QueryHistory(QueryHistory::defaultPath()).append(entry);
}

QueryView::Result *QueryView::currentResult()
{
    for (Result &r : m_resultTabs) {
        if (r.page == m_results->currentWidget()) {
            return &r;
        }
    }
    return nullptr;
}

void QueryView::copyResultSelection()
{
    Result *r = currentResult();
    if (!r) {
        if (m_results->currentWidget() == m_messages) {
            m_messages->copy();
        }
        return;
    }
    QList<int> rows;
    QList<int> columns;
    const auto indexes = r->table->selectionModel()->selectedIndexes();
    for (const QModelIndex &index : indexes) {
        if (!rows.contains(index.row())) {
            rows.append(index.row());
        }
        if (!columns.contains(index.column())) {
            columns.append(index.column());
        }
    }
    std::sort(rows.begin(), rows.end());
    std::sort(columns.begin(), columns.end());
    if (!rows.isEmpty()) {
        QApplication::clipboard()->setText(gridToTsv(r->model, rows, columns, false, true));
    }
}

void QueryView::showResultMenu(Result *result, const QPoint &pos)
{
    TableDataModel *model = result->model;
    QTableView *table = result->table;
    const auto selection = [table]() {
        QList<int> rows;
        QList<int> columns;
        const auto indexes = table->selectionModel()->selectedIndexes();
        for (const QModelIndex &index : indexes) {
            if (!rows.contains(index.row())) {
                rows.append(index.row());
            }
            if (!columns.contains(index.column())) {
                columns.append(index.column());
            }
        }
        std::sort(rows.begin(), rows.end());
        std::sort(columns.begin(), columns.end());
        return std::make_pair(rows, columns);
    };
    QMenu menu;
    menu.addAction(m_copyResultAction);
    QMenu *copyAs = menu.addMenu(i18n("Copy As"));
    copyAs->addAction(i18n("Tab-Separated Values (Field Names)"), this, [=] {
        const auto [rows, columns] = selection();
        QApplication::clipboard()->setText(gridToTsv(model, rows, columns, true, false));
    });
    copyAs->addAction(i18n("Tab-Separated Values (Field Names and Data)"), this, [=] {
        const auto [rows, columns] = selection();
        QApplication::clipboard()->setText(gridToTsv(model, rows, columns, true, true));
    });
    copyAs->addAction(i18n("JSON"), this, [=] {
        const auto [rows, columns] = selection();
        QApplication::clipboard()->setText(gridToJson(model, rows, columns));
    });
    menu.addSeparator();
    menu.addAction(QIcon::fromTheme(QStringLiteral("edit-copy")), i18n("Copy SQL"), this, [sql = result->sql] {
        QApplication::clipboard()->setText(sql);
    });
    menu.exec(table->viewport()->mapToGlobal(pos));
}

int QueryView::resultCount() const
{
    return int(m_resultTabs.size());
}

TableDataModel *QueryView::resultModel(int index) const
{
    return index >= 0 && index < m_resultTabs.size() ? m_resultTabs.at(index).model : nullptr;
}

QString QueryView::messagesText() const
{
    return m_messages->toPlainText();
}

// --- Snippet e cronologia -------------------------------------------------------------

void QueryView::reloadSnippets()
{
    m_snippets = SnippetStore(SnippetStore::defaultPath()).load() + builtinSnippets(m_engine);
    const QString currentLabel = m_snippetLabel->currentIndex() > 0 ? m_snippetLabel->currentText() : QString();
    QStringList labels;
    for (const Snippet &sn : std::as_const(m_snippets)) {
        if (!sn.label.isEmpty() && !labels.contains(sn.label)) {
            labels.append(sn.label);
        }
    }
    labels.sort(Qt::CaseInsensitive);
    m_snippetLabel->blockSignals(true);
    m_snippetLabel->clear();
    m_snippetLabel->addItem(i18n("All Labels"));
    m_snippetLabel->addItems(labels);
    m_snippetLabel->setCurrentIndex(qMax(0, m_snippetLabel->findText(currentLabel)));
    m_snippetLabel->blockSignals(false);

    m_snippetList->clear();
    for (int i = 0; i < m_snippets.size(); ++i) {
        const Snippet &sn = m_snippets.at(i);
        auto *item = new QListWidgetItem(icon(QStringLiteral("sqlnav-snippet")), sn.name, m_snippetList);
        item->setData(Qt::UserRole, i);
        item->setToolTip(QStringLiteral("<pre>%1</pre>").arg(snippetPlainText(sn.text).toHtmlEscaped()));
        if (!sn.builtin) {
            QFont f = item->font();
            f.setBold(true);
            item->setFont(f);
        }
    }
    Q_EMIT m_snippetFilter->textChanged(m_snippetFilter->text());
}

void QueryView::insertSnippet(const Snippet &snippet)
{
    if (snippet.text.isEmpty()) {
        return;
    }
    if (m_view->selection()) {
        m_view->removeSelectionText();
    }
    m_view->insertTemplate(m_view->cursorPosition(), snippet.text);
    m_view->setFocus();
}

void QueryView::newSnippet()
{
    QDialog dialog(this);
    dialog.setWindowTitle(i18n("New Snippet"));
    auto *form = new QFormLayout(&dialog);
    auto *name = new QLineEdit;
    auto *label = new QLineEdit;
    auto *text = new QPlainTextEdit;
    text->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    text->setPlainText(m_view->selection() ? m_view->selectionText() : QString());
    form->addRow(i18n("Name:"), name);
    form->addRow(i18n("Label:"), label);
    form->addRow(i18n("SQL:"), text);
    auto *hint = new QLabel(i18n("Use ${name} for a field to fill in and ${cursor} for the final cursor position."));
    hint->setWordWrap(true);
    form->addRow(hint);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    form->addRow(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    const auto validate = [&] {
        buttons->button(QDialogButtonBox::Save)->setEnabled(!name->text().trimmed().isEmpty() && !text->toPlainText().trimmed().isEmpty());
    };
    connect(name, &QLineEdit::textChanged, &dialog, validate);
    connect(text, &QPlainTextEdit::textChanged, &dialog, validate);
    validate();
    dialog.resize(480, 360);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    SnippetStore store(SnippetStore::defaultPath());
    QList<Snippet> user = store.load();
    user.removeIf([&](const Snippet &sn) {
        return sn.name == name->text().trimmed();
    });
    user.append({name->text().trimmed(), label->text().trimmed(), text->toPlainText(), false});
    QString error;
    if (!store.save(user, &error)) {
        showError(i18n("Cannot save the snippet: %1", error));
        return;
    }
    reloadSnippets();
}

void QueryView::deleteSnippet(const QString &name)
{
    SnippetStore store(SnippetStore::defaultPath());
    QList<Snippet> user = store.load();
    user.removeIf([&](const Snippet &sn) {
        return sn.name == name;
    });
    QString error;
    if (!store.save(user, &error)) {
        showError(i18n("Cannot save the snippets: %1", error));
        return;
    }
    reloadSnippets();
}

void QueryView::reloadHistory()
{
    m_historyTree->clear();
    const auto entries = QueryHistory(QueryHistory::defaultPath()).load(500);
    for (const HistoryEntry &e : entries) {
        auto *item = new QTreeWidgetItem(m_historyTree);
        item->setText(0, QLocale().toString(e.time, QLocale::ShortFormat));
        item->setText(1, firstLine(e.sql));
        item->setData(1, Qt::UserRole, e.sql);
        item->setIcon(0, QIcon::fromTheme(e.ok ? QStringLiteral("dialog-ok") : QStringLiteral("dialog-error")));
        QString tip = QStringLiteral("<b>%1</b> — %2<br/>").arg(e.connection.toHtmlEscaped(), e.database.toHtmlEscaped());
        tip += QStringLiteral("<pre>%1</pre>").arg(e.sql.left(2000).toHtmlEscaped());
        if (!e.ok) {
            tip += e.error.toHtmlEscaped();
        }
        item->setToolTip(1, tip);
    }
    Q_EMIT m_historyFilter->textChanged(m_historyFilter->text());
}

void QueryView::openQueryBuilder()
{
    if (m_connection.isNull() || !m_manager->isOpen(m_connection)) {
        return;
    }
    QueryBuilderDialog dialog(m_manager, m_connection, database(), this);
    if (dialog.exec() == QDialog::Accepted && !dialog.sql().isEmpty()) {
        insertBuiltQuery(dialog.sql());
    }
}

void QueryView::insertBuiltQuery(const QString &sql)
{
    if (m_view->selection()) {
        m_doc->replaceText(m_view->selectionRange(), sql);
    } else {
        // Un solo passo di annullamento.
        KTextEditor::Document::EditingTransaction transaction(m_doc);
        m_doc->setText(sql);
    }
}

} // namespace SQLNav::Ui
