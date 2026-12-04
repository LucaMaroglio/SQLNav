// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "ui/design/structuresyncdialog.h"

#include "core/sql/sqlscript.h"
#include "ui/catalog/catalogui.h"
#include "ui/connection/connectionmanager.h"
#include "ui/connection/connectionui.h"
#include "ui/highlight.h"
#include "ui/icons.h"

#include <KColorScheme>
#include <KConfigGroup>
#include <KLazyLocalizedString>
#include <KLocalizedString>
#include <KMessageBox>
#include <KSharedConfig>

#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QFontDatabase>
#include <QFormLayout>
#include <QFrame>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QSplitter>
#include <QStackedWidget>
#include <QTabBar>
#include <QTabWidget>
#include <QTextBlock>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

using namespace SQLNav::Core;

namespace SQLNav::Ui
{

namespace
{

constexpr int IndexRole = Qt::UserRole + 1; // indice in m_items (-1 = gruppo)
constexpr int GroupRole = Qt::UserRole + 2; // SyncOperation o ObjectKind del gruppo

const char *const kConfigGroup = "StructureSync";

struct OptionDef {
    const char *key;
    bool SyncOptions::*member;
    KLazyLocalizedString text;
};

const OptionDef kOptions[] = {
    {"tables", &SyncOptions::tables, kli18n("Tables")},
    {"views", &SyncOptions::views, kli18n("Views")},
    {"routines", &SyncOptions::routines, kli18n("Functions and procedures")},
    {"indexes", &SyncOptions::indexes, kli18n("Indexes")},
    {"foreignKeys", &SyncOptions::foreignKeys, kli18n("Foreign keys")},
    {"checks", &SyncOptions::checks, kli18n("Checks")},
    {"triggers", &SyncOptions::triggers, kli18n("Triggers")},
    {"comments", &SyncOptions::comments, kli18n("Comments")},
    {"collations", &SyncOptions::collations, kli18n("Character sets and collations")},
    {"tableOptions", &SyncOptions::tableOptions, kli18n("Table options (engine, WITHOUT ROWID, STRICT)")},
    {"autoIncrement", &SyncOptions::autoIncrement, kli18n("Auto increment value")},
};

QString operationText(SyncOperation op)
{
    switch (op) {
    case SyncOperation::Modify:
        return i18nc("@item sync operation", "Modify");
    case SyncOperation::Create:
        return i18nc("@item sync operation", "Create");
    case SyncOperation::Drop:
        return i18nc("@item sync operation", "Delete");
    case SyncOperation::None:
        break;
    }
    return QStringLiteral("=");
}

QIcon operationIcon(SyncOperation op)
{
    switch (op) {
    case SyncOperation::Modify:
        return QIcon::fromTheme(QStringLiteral("go-next"));
    case SyncOperation::Create:
        return QIcon::fromTheme(QStringLiteral("list-add"));
    case SyncOperation::Drop:
        return QIcon::fromTheme(QStringLiteral("edit-delete"));
    case SyncOperation::None:
        break;
    }
    return {};
}

QString kindGroupText(ObjectKind kind)
{
    switch (kind) {
    case ObjectKind::Table:
        return i18n("Tables");
    case ObjectKind::View:
        return i18n("Views");
    case ObjectKind::MaterializedView:
        return i18n("Materialized Views");
    case ObjectKind::Function:
        return i18n("Functions");
    case ObjectKind::Procedure:
        return i18n("Procedures");
    default:
        return objectKindId(kind);
    }
}

/// Righe in comune (LCS): per ciascun lato, quali righe mancano nell'altro.
void lineDiff(const QStringList &a, const QStringList &b, QList<bool> *onlyA, QList<bool> *onlyB)
{
    const int n = a.size();
    const int m = b.size();
    onlyA->fill(true, n);
    onlyB->fill(true, m);
    if (qint64(n) * m > 4'000'000) { // testi enormi: senza confronto riga per riga
        return;
    }
    QList<QList<int>> l(n + 1, QList<int>(m + 1, 0));
    for (int i = n - 1; i >= 0; --i) {
        for (int j = m - 1; j >= 0; --j) {
            l[i][j] = a.at(i).trimmed() == b.at(j).trimmed() ? l[i + 1][j + 1] + 1 : std::max(l[i + 1][j], l[i][j + 1]);
        }
    }
    int i = 0;
    int j = 0;
    while (i < n && j < m) {
        if (a.at(i).trimmed() == b.at(j).trimmed()) {
            (*onlyA)[i++] = false;
            (*onlyB)[j++] = false;
        } else if (l[i + 1][j] >= l[i][j + 1]) {
            ++i;
        } else {
            ++j;
        }
    }
}

void markLines(QPlainTextEdit *edit, const QList<bool> &lines, const QColor &color)
{
    QList<QTextEdit::ExtraSelection> selections;
    QTextBlock block = edit->document()->firstBlock();
    for (int i = 0; block.isValid(); ++i, block = block.next()) {
        if (i < lines.size() && lines.at(i)) {
            QTextEdit::ExtraSelection s;
            s.cursor = QTextCursor(block);
            s.format.setBackground(color);
            s.format.setProperty(QTextFormat::FullWidthSelection, true);
            selections.append(s);
        }
    }
    edit->setExtraSelections(selections);
}

QPlainTextEdit *codeView(Engine engine, bool readOnly = true)
{
    auto *edit = new QPlainTextEdit;
    edit->setReadOnly(readOnly);
    edit->setLineWrapMode(QPlainTextEdit::NoWrap);
    edit->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    highlightSql(edit, engine);
    return edit;
}

QLabel *valueLabel()
{
    auto *l = new QLabel(QStringLiteral("0"));
    l->setTextInteractionFlags(Qt::TextSelectableByMouse);
    return l;
}

} // namespace

StructureSyncDialog::StructureSyncDialog(ConnectionManager *manager, QWidget *parent)
    : QDialog(parent)
    , m_manager(manager)
    , m_key(QStringLiteral("structure-sync-") + QUuid::createUuid().toString(QUuid::WithoutBraces))
{
    setWindowTitle(i18n("Structure Synchronization"));
    setAttribute(Qt::WA_DeleteOnClose, false);
    resize(900, 720);

    auto *layout = new QVBoxLayout(this);
    m_header = new QLabel;
    m_header->setAlignment(Qt::AlignCenter);
    m_header->setTextFormat(Qt::RichText);
    QFont hf = m_header->font();
    hf.setPointSizeF(hf.pointSizeF() * 1.1);
    m_header->setFont(hf);
    layout->addWidget(m_header);
    auto *line = new QFrame;
    line->setFrameShape(QFrame::HLine);
    line->setFrameShadow(QFrame::Sunken);
    layout->addWidget(line);

    m_pages = new QStackedWidget;
    m_pages->addWidget(createSetupPage());
    m_pages->addWidget(createComparePage());
    m_pages->addWidget(createDeployPage());
    layout->addWidget(m_pages, 1);

    auto *buttons = new QHBoxLayout;
    m_close = new QPushButton(QIcon::fromTheme(QStringLiteral("dialog-close")), i18n("Close"));
    connect(m_close, &QPushButton::clicked, this, &QDialog::close);
    buttons->addWidget(m_close);
    buttons->addStretch();
    m_back = new QPushButton(QIcon::fromTheme(QStringLiteral("go-previous")), i18n("Back"));
    connect(m_back, &QPushButton::clicked, this, [this] {
        setPage(page() == DeployPage ? ComparePage : SetupPage);
    });
    m_recompare = new QPushButton(QIcon::fromTheme(QStringLiteral("view-refresh")), i18n("Recompare"));
    connect(m_recompare, &QPushButton::clicked, this, &StructureSyncDialog::compare);
    m_next = new QPushButton;
    m_next->setDefault(true);
    connect(m_next, &QPushButton::clicked, this, [this] {
        switch (page()) {
        case SetupPage:
            compare();
            break;
        case ComparePage:
            deploy();
            break;
        case DeployPage:
            execute();
            break;
        }
    });
    buttons->addWidget(m_back);
    buttons->addWidget(m_recompare);
    buttons->addWidget(m_next);
    layout->addLayout(buttons);

    // Opzioni salvate.
    const KConfigGroup group(KSharedConfig::openConfig(), QLatin1String(kConfigGroup));
    for (const OptionDef &o : kOptions) {
        m_optionBoxes.value(QLatin1String(o.key))->setChecked(group.readEntry(o.key, SyncOptions{}.*o.member));
    }

    connect(m_manager, &ConnectionManager::stateChanged, this, [this](const QUuid &id) {
        for (Side *side : {&m_source, &m_target}) {
            if (sideId(*side) == id) {
                fillDatabases(side);
                updateSideInfo(side);
            }
        }
        updateButtons();
    });
    connect(m_manager, &ConnectionManager::schemasChanged, this, [this](const QUuid &id, const QString &database) {
        for (Side *side : {&m_source, &m_target}) {
            if (sideId(*side) == id && sideDatabase(*side) == database) {
                fillSchemas(side);
            }
        }
    });
    fillConnections(&m_source);
    fillConnections(&m_target);
    setPage(SetupPage);
}

StructureSyncDialog::~StructureSyncDialog()
{
    saveOptions();
    QSet<QUuid> released;
    for (const QUuid &id : {m_comparedSource, m_comparedTarget, sideId(m_source), sideId(m_target)}) {
        if (!id.isNull() && !released.contains(id)) {
            released.insert(id);
            m_manager->releaseDedicated(id, m_key);
            m_manager->releaseDedicated(id, m_key + QStringLiteral("-target"));
        }
    }
}

// --- Pagina 1: origine, destinazione, opzioni ------------------------------------

QWidget *StructureSyncDialog::createSetupPage()
{
    auto *tabs = new QTabWidget;
    tabs->setDocumentMode(true);

    auto *general = new QWidget;
    auto *grid = new QGridLayout(general);
    grid->addWidget(createSide(&m_source, i18n("Source")), 0, 0);
    auto *swap = new QToolButton;
    swap->setIcon(QIcon::fromTheme(QStringLiteral("exchange-positions")));
    swap->setToolTip(i18n("Swap source and target"));
    swap->setObjectName(QStringLiteral("swap_sides"));
    connect(swap, &QToolButton::clicked, this, &StructureSyncDialog::swapSides);
    grid->addWidget(swap, 0, 1, Qt::AlignCenter);
    grid->addWidget(createSide(&m_target, i18n("Target")), 0, 2);
    grid->setColumnStretch(0, 1);
    grid->setColumnStretch(2, 1);
    m_engineWarning = new QLabel;
    m_engineWarning->setWordWrap(true);
    m_engineWarning->setAlignment(Qt::AlignCenter);
    QPalette p = m_engineWarning->palette();
    p.setColor(QPalette::WindowText, KColorScheme(QPalette::Active, KColorScheme::Window).foreground(KColorScheme::NegativeText).color());
    m_engineWarning->setPalette(p);
    grid->addWidget(m_engineWarning, 1, 0, 1, 3);
    grid->setRowStretch(2, 1);
    tabs->addTab(general, i18n("General"));
    tabs->addTab(createOptionsPage(), i18n("Options"));
    return tabs;
}

QWidget *StructureSyncDialog::createSide(Side *side, const QString &title)
{
    auto *box = new QGroupBox(title);
    auto *form = new QFormLayout(box);
    side->connection = new QComboBox;
    side->database = new QComboBox;
    side->schema = new QComboBox;
    side->schemaLabel = new QLabel(i18n("Schema:"));
    const QString prefix = side == &m_source ? QStringLiteral("source_") : QStringLiteral("target_");
    side->connection->setObjectName(prefix + QStringLiteral("connection"));
    side->database->setObjectName(prefix + QStringLiteral("database"));
    side->schema->setObjectName(prefix + QStringLiteral("schema"));
    form->addRow(i18n("Connection:"), side->connection);
    form->addRow(i18n("Database:"), side->database);
    form->addRow(side->schemaLabel, side->schema);
    side->info = new QLabel;
    side->info->setTextInteractionFlags(Qt::TextSelectableByMouse);
    side->info->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    auto *infoBox = new QGroupBox(i18n("Information"));
    auto *infoLayout = new QVBoxLayout(infoBox);
    infoLayout->addWidget(side->info);
    form->addRow(infoBox);

    connect(side->connection, &QComboBox::currentIndexChanged, this, [this, side] {
        if (!m_filling) {
            connectionChanged(side);
        }
    });
    connect(side->database, &QComboBox::currentIndexChanged, this, [this, side] {
        if (!m_filling) {
            fillSchemas(side);
            updateHeader();
            updateButtons();
        }
    });
    connect(side->schema, &QComboBox::currentIndexChanged, this, [this] {
        if (!m_filling) {
            updateHeader();
            updateButtons();
        }
    });
    return box;
}

QWidget *StructureSyncDialog::createOptionsPage()
{
    auto *page = new QWidget;
    auto *layout = new QVBoxLayout(page);
    auto *objects = new QGroupBox(i18n("Compare objects"));
    auto *objectsLayout = new QVBoxLayout(objects);
    auto *details = new QGroupBox(i18n("Compare in tables"));
    auto *detailsLayout = new QVBoxLayout(details);
    for (const OptionDef &o : kOptions) {
        auto *box = new QCheckBox(o.text.toString());
        box->setObjectName(QStringLiteral("option_") + QLatin1String(o.key));
        m_optionBoxes.insert(QLatin1String(o.key), box);
        const bool object = o.member == &SyncOptions::tables || o.member == &SyncOptions::views || o.member == &SyncOptions::routines;
        (object ? objectsLayout : detailsLayout)->addWidget(box);
        connect(box, &QCheckBox::toggled, this, &StructureSyncDialog::updateButtons);
    }
    auto *note = new QLabel(i18n("Objects that exist only in the target are listed for deletion but not selected: select them to delete them."));
    note->setWordWrap(true);
    layout->addWidget(objects);
    layout->addWidget(details);
    layout->addWidget(note);
    layout->addStretch();
    return page;
}

void StructureSyncDialog::fillConnections(Side *side)
{
    m_filling = true;
    side->connection->clear();
    side->connection->addItem(QString());
    for (const ConnectionProfile &p : m_manager->store()->profiles()) {
        side->connection->addItem(engineIcon(p.engine, m_manager->isOpen(p.id)), p.name, p.id);
    }
    m_filling = false;
    connectionChanged(side);
}

void StructureSyncDialog::connectionChanged(Side *side)
{
    const QUuid id = sideId(*side);
    if (!id.isNull() && m_manager->info(id).state == ConnectionManager::State::Closed) {
        m_manager->open(id, this);
    }
    fillDatabases(side);
    updateSideInfo(side);
    updateHeader();
    updateButtons();
}

void StructureSyncDialog::fillDatabases(Side *side)
{
    const QUuid id = sideId(*side);
    const QString current = side->pendingDatabase.isEmpty() ? sideDatabase(*side) : side->pendingDatabase;
    m_filling = true;
    side->database->clear();
    QStringList databases;
    if (!id.isNull() && m_manager->isOpen(id)) {
        databases = m_manager->engine(id) == Engine::SQLite ? QStringList{QStringLiteral("main")} : m_manager->info(id).databases;
    }
    for (const QString &db : std::as_const(databases)) {
        side->database->addItem(QIcon::fromTheme(QStringLiteral("server-database")), db);
    }
    int index = side->database->findText(current);
    if (index < 0 && !id.isNull()) {
        if (const ConnectionProfile *p = m_manager->store()->find(id)) {
            index = side->database->findText(p->initialDatabase);
        }
    }
    side->database->setCurrentIndex(std::max(0, index));
    if (!databases.isEmpty() && side->database->currentText() == side->pendingDatabase) {
        side->pendingDatabase.clear();
    }
    m_filling = false;
    fillSchemas(side);
}

void StructureSyncDialog::fillSchemas(Side *side)
{
    const QUuid id = sideId(*side);
    const bool pg = !id.isNull() && m_manager->engine(id) == Engine::PostgreSQL;
    side->schema->setVisible(pg);
    side->schemaLabel->setVisible(pg);
    const QString current = side->pendingSchema.isEmpty() ? sideSchema(*side) : side->pendingSchema;
    m_filling = true;
    side->schema->clear();
    if (pg && m_manager->isOpen(id) && !sideDatabase(*side).isEmpty()) {
        const QString db = sideDatabase(*side);
        // Alla prima scelta nel dialogo si rileggono (possono essere cambiati).
        const QString key = id.toString() + QLatin1Char('/') + db;
        if (!m_schemasRefreshed.contains(key)) {
            m_schemasRefreshed.insert(key);
            m_manager->loadSchemas(id, db, true);
        } else if (m_manager->schemasState(id, db) == ConnectionManager::LoadState::NotLoaded) {
            m_manager->loadSchemas(id, db);
        }
        for (const QString &s : m_manager->schemas(id, db)) {
            side->schema->addItem(icon(QStringLiteral("sqlnav-schema")), s);
        }
        int index = side->schema->findText(current);
        if (index < 0) {
            index = side->schema->findText(QStringLiteral("public"));
        }
        side->schema->setCurrentIndex(std::max(0, index));
        if (side->schema->currentText() == side->pendingSchema) {
            side->pendingSchema.clear();
        }
    }
    m_filling = false;
    updateHeader();
    updateButtons();
}

void StructureSyncDialog::updateSideInfo(Side *side)
{
    const QUuid id = sideId(*side);
    const ConnectionProfile *p = id.isNull() ? nullptr : m_manager->store()->find(id);
    if (!p) {
        side->info->clear();
        return;
    }
    QStringList lines;
    lines.append(i18n("Server type: %1", engineDisplayName(p->engine)));
    lines.append(i18n("Name: %1", p->name));
    if (p->engine == Engine::SQLite) {
        lines.append(i18n("File: %1", p->sqliteFile));
    } else {
        lines.append(i18n("Host: %1", p->host));
        lines.append(i18n("Port: %1", p->port > 0 ? p->port : defaultPort(p->engine)));
    }
    const ConnectionManager::Info info = m_manager->info(id);
    if (info.state == ConnectionManager::State::Open) {
        lines.append(i18n("Server version: %1", info.serverVersion));
    } else if (info.state == ConnectionManager::State::Opening) {
        lines.append(i18n("Opening the connection…"));
    } else if (!info.lastError.isEmpty()) {
        lines.append(i18n("Error: %1", info.lastError));
    }
    side->info->setText(lines.join(QLatin1Char('\n')));
}

QUuid StructureSyncDialog::sideId(const Side &side) const
{
    return side.connection ? side.connection->currentData().toUuid() : QUuid();
}

QString StructureSyncDialog::sideDatabase(const Side &side) const
{
    return side.database ? side.database->currentText() : QString();
}

QString StructureSyncDialog::sideSchema(const Side &side) const
{
    return side.schema ? side.schema->currentText() : QString();
}

void StructureSyncDialog::setSource(const QUuid &id, const QString &database, const QString &schema)
{
    m_source.pendingDatabase = database;
    m_source.pendingSchema = schema;
    const int index = m_source.connection->findData(id);
    if (index >= 0 && index != m_source.connection->currentIndex()) {
        m_source.connection->setCurrentIndex(index);
    } else {
        fillDatabases(&m_source);
    }
}

void StructureSyncDialog::setTarget(const QUuid &id, const QString &database, const QString &schema)
{
    m_target.pendingDatabase = database;
    m_target.pendingSchema = schema;
    const int index = m_target.connection->findData(id);
    if (index >= 0 && index != m_target.connection->currentIndex()) {
        m_target.connection->setCurrentIndex(index);
    } else {
        fillDatabases(&m_target);
    }
}

void StructureSyncDialog::swapSides()
{
    const QUuid sid = sideId(m_source);
    const QString sdb = sideDatabase(m_source);
    const QString ssc = sideSchema(m_source);
    const QUuid tid = sideId(m_target);
    const QString tdb = sideDatabase(m_target);
    const QString tsc = sideSchema(m_target);
    setSource(tid, tdb, tsc);
    setTarget(sid, sdb, ssc);
}

void StructureSyncDialog::updateHeader()
{
    auto describe = [this](const Side &side) {
        const QUuid id = sideId(side);
        const ConnectionProfile *p = id.isNull() ? nullptr : m_manager->store()->find(id);
        if (!p) {
            return QStringLiteral("—");
        }
        QString where = sideDatabase(side);
        if (p->engine == Engine::PostgreSQL && !sideSchema(side).isEmpty()) {
            where += QLatin1Char('.') + sideSchema(side);
        }
        return QStringLiteral("<b>%1</b><br>%2").arg(p->name.toHtmlEscaped(), where.toHtmlEscaped());
    };
    m_header->setText(QStringLiteral("<table align=\"center\"><tr><td align=\"right\">%1</td><td>&nbsp;&nbsp;→&nbsp;&nbsp;</td><td>%2</td></tr></table>")
                          .arg(describe(m_source), describe(m_target)));
}

bool StructureSyncDialog::canCompare() const
{
    const QUuid s = sideId(m_source);
    const QUuid t = sideId(m_target);
    if (s.isNull() || t.isNull() || !m_manager->isOpen(s) || !m_manager->isOpen(t) || sideDatabase(m_source).isEmpty() || sideDatabase(m_target).isEmpty()) {
        return false;
    }
    if (!canSynchronize(m_manager->engine(s), m_manager->engine(t))) {
        return false;
    }
    if (m_manager->engine(t) == Engine::PostgreSQL && (sideSchema(m_source).isEmpty() || sideSchema(m_target).isEmpty())) {
        return false;
    }
    const bool same = s == t && sideDatabase(m_source) == sideDatabase(m_target) && sideSchema(m_source) == sideSchema(m_target);
    const SyncOptions o = options();
    return !same && (o.tables || o.views || o.routines);
}

void StructureSyncDialog::updateButtons()
{
    if (!m_next) {
        return; // durante la costruzione
    }
    const QUuid s = sideId(m_source);
    const QUuid t = sideId(m_target);
    QString warning;
    if (!s.isNull() && !t.isNull() && !canSynchronize(m_manager->engine(s), m_manager->engine(t))) {
        warning = i18n("Source and target must be of the same type (MySQL and MariaDB can be mixed).");
    } else if (!s.isNull() && s == t && !sideDatabase(m_source).isEmpty() && sideDatabase(m_source) == sideDatabase(m_target)
               && sideSchema(m_source) == sideSchema(m_target)) {
        warning = i18n("Source and target are the same.");
    }
    if (m_engineWarning) {
        m_engineWarning->setText(warning);
    }
    const Page p = page();
    m_back->setVisible(p != SetupPage);
    m_back->setEnabled(!m_busy);
    m_recompare->setVisible(p == DeployPage);
    m_recompare->setEnabled(!m_busy);
    switch (p) {
    case SetupPage:
        m_next->setText(i18n("Compare"));
        m_next->setIcon(QIcon::fromTheme(QStringLiteral("view-split-left-right")));
        m_next->setEnabled(!m_busy && canCompare());
        break;
    case ComparePage: {
        m_next->setText(i18n("Deploy"));
        m_next->setIcon(QIcon::fromTheme(QStringLiteral("go-next")));
        bool any = false;
        for (const SyncItem &i : std::as_const(m_items)) {
            any = any || (i.selected && i.operation != SyncOperation::None && i.error.isEmpty() && !i.script.isEmpty());
        }
        m_next->setEnabled(!m_busy && any);
        break;
    }
    case DeployPage:
        m_next->setText(i18n("Execute"));
        m_next->setIcon(QIcon::fromTheme(QStringLiteral("system-run")));
        m_next->setEnabled(!m_busy && !m_executed && !m_script->toPlainText().trimmed().isEmpty());
        break;
    }
    m_close->setEnabled(!m_busy);
}

StructureSyncDialog::Page StructureSyncDialog::page() const
{
    return Page(m_pages->currentIndex());
}

void StructureSyncDialog::setPage(Page page)
{
    m_pages->setCurrentIndex(page);
    updateHeader();
    updateButtons();
}

SyncOptions StructureSyncDialog::options() const
{
    SyncOptions o;
    for (const OptionDef &d : kOptions) {
        if (QCheckBox *box = m_optionBoxes.value(QLatin1String(d.key))) {
            o.*d.member = box->isChecked();
        }
    }
    return o;
}

void StructureSyncDialog::setOptions(const SyncOptions &options)
{
    for (const OptionDef &d : kOptions) {
        m_optionBoxes.value(QLatin1String(d.key))->setChecked(options.*d.member);
    }
}

void StructureSyncDialog::saveOptions() const
{
    KConfigGroup group(KSharedConfig::openConfig(), QLatin1String(kConfigGroup));
    const SyncOptions o = options();
    for (const OptionDef &d : kOptions) {
        group.writeEntry(d.key, o.*d.member);
    }
}

QString StructureSyncDialog::targetKey() const
{
    // Vedi ConnectionManager::runDedicatedPair.
    return m_comparedSource == m_comparedTarget ? m_key + QStringLiteral("-target") : m_key;
}

// --- Pagina 2: confronto -------------------------------------------------------

QWidget *StructureSyncDialog::createComparePage()
{
    auto *page = new QWidget;
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    auto *top = new QHBoxLayout;
    m_grouping = new QComboBox;
    m_grouping->addItem(i18n("Group by Operation"));
    m_grouping->addItem(i18n("Group by Object Type"));
    connect(m_grouping, &QComboBox::currentIndexChanged, this, &StructureSyncDialog::fillTree);
    top->addWidget(m_grouping);
    top->addStretch();
    layout->addLayout(top);

    auto *splitter = new QSplitter(Qt::Vertical);
    m_tree = new QTreeWidget;
    m_tree->setHeaderLabels({i18n("Source Object"), i18n("Operation"), i18n("Target Object")});
    m_tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_tree->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_tree->header()->setSectionResizeMode(2, QHeaderView::Stretch);
    m_tree->setUniformRowHeights(true);
    connect(m_tree, &QTreeWidget::itemChanged, this, &StructureSyncDialog::itemChanged);
    connect(m_tree, &QTreeWidget::currentItemChanged, this, &StructureSyncDialog::currentItemChanged);
    splitter->addWidget(m_tree);

    auto *detail = new QWidget;
    auto *detailLayout = new QVBoxLayout(detail);
    detailLayout->setContentsMargins(0, 0, 0, 0);
    m_detailTabs = new QTabBar;
    m_detailTabs->addTab(i18n("DDL Comparison"));
    m_detailTabs->addTab(i18n("Deployment Script"));
    m_detailTabs->setDocumentMode(true);
    auto *tabRow = new QHBoxLayout;
    tabRow->addStretch();
    tabRow->addWidget(m_detailTabs);
    tabRow->addStretch();
    detailLayout->addLayout(tabRow);
    m_detailPages = new QStackedWidget;
    auto *ddl = new QSplitter(Qt::Horizontal);
    m_sourceDdl = codeView(Engine::MySQL);
    m_targetDdl = codeView(Engine::MySQL);
    m_sourceDdl->setObjectName(QStringLiteral("source_ddl"));
    m_targetDdl->setObjectName(QStringLiteral("target_ddl"));
    ddl->addWidget(m_sourceDdl);
    ddl->addWidget(m_targetDdl);
    m_detailPages->addWidget(ddl);
    m_itemScript = codeView(Engine::MySQL);
    m_detailPages->addWidget(m_itemScript);
    connect(m_detailTabs, &QTabBar::currentChanged, m_detailPages, &QStackedWidget::setCurrentIndex);
    detailLayout->addWidget(m_detailPages);
    splitter->addWidget(detail);
    splitter->setStretchFactor(0, 3);
    splitter->setStretchFactor(1, 2);
    layout->addWidget(splitter, 1);
    return page;
}

void StructureSyncDialog::compare()
{
    if (m_busy || !canCompare()) {
        return;
    }
    saveOptions();
    m_busy = true;
    m_lastError.clear();
    updateButtons();
    QApplication::setOverrideCursor(Qt::BusyCursor);
    m_comparedSource = sideId(m_source);
    m_comparedTarget = sideId(m_target);
    m_comparedTargetDatabase = sideDatabase(m_target);
    m_comparedTargetSchema = m_manager->engine(m_comparedTarget) == Engine::PostgreSQL ? sideSchema(m_target) : QString();
    m_targetEngine = m_manager->engine(m_comparedTarget);
    SyncSide from;
    from.database = sideDatabase(m_source);
    from.schema = m_manager->engine(m_comparedSource) == Engine::PostgreSQL ? sideSchema(m_source) : QString();
    SyncSide to;
    to.database = m_comparedTargetDatabase;
    to.schema = m_comparedTargetSchema;
    const SyncOptions opts = options();
    auto result = std::make_shared<QList<SyncItem>>();
    QPointer<StructureSyncDialog> guard(this);
    m_manager->runDedicatedPair(
        m_comparedSource,
        from.database,
        m_comparedTarget,
        to.database,
        m_key,
        this,
        [=](Connection *source, Connection *target, DbError *error) {
            if (source && target) {
                compareStructure(source, from, target, to, opts, result.get(), error);
            }
        },
        [this, guard, result](const DbError &error) {
            if (!guard) {
                return;
            }
            QApplication::restoreOverrideCursor();
            m_busy = false;
            if (!error.isEmpty()) {
                m_lastError = error.message;
                KMessageBox::error(this, i18n("Cannot compare the structure:\n%1", error.message));
                updateButtons();
                Q_EMIT compared();
                return;
            }
            m_items = *result;
            m_executed = false;
            fillTree();
            setPage(ComparePage);
            Q_EMIT compared();
        });
}

QString StructureSyncDialog::groupText(SyncOperation operation) const
{
    int total = 0;
    int selected = 0;
    for (const SyncItem &i : m_items) {
        if (i.operation == operation) {
            ++total;
            selected += i.selected && i.error.isEmpty() ? 1 : 0;
        }
    }
    switch (operation) {
    case SyncOperation::Modify:
        return i18n("Objects to be modified (%1 of %2 selected)", selected, total);
    case SyncOperation::Create:
        return i18n("Objects to be created (%1 of %2 selected)", selected, total);
    case SyncOperation::Drop:
        return i18n("Objects to be deleted (%1 of %2 selected)", selected, total);
    case SyncOperation::None:
        break;
    }
    return i18np("No operation (%1 object)", "No operation (%1 objects)", total);
}

void StructureSyncDialog::fillTree()
{
    m_filling = true;
    m_tree->clear();
    const Engine engine = m_targetEngine;
    for (QPlainTextEdit *edit : {m_sourceDdl, m_targetDdl, m_itemScript}) {
        highlightSql(edit, engine);
    }
    QHash<int, QTreeWidgetItem *> groups;
    const bool byOperation = m_grouping->currentIndex() == 0;
    auto groupFor = [&](const SyncItem &item) {
        const int key = byOperation ? int(item.operation) : int(item.kind);
        if (QTreeWidgetItem *g = groups.value(key)) {
            return g;
        }
        auto *g = new QTreeWidgetItem;
        g->setData(0, IndexRole, -1);
        g->setData(0, GroupRole, key);
        g->setFirstColumnSpanned(true);
        if (byOperation) {
            g->setIcon(0, operationIcon(item.operation));
        } else {
            g->setIcon(0, objectKindIcon(item.kind));
        }
        groups.insert(key, g);
        return g;
    };
    // Gruppi nell'ordine fisso.
    if (byOperation) {
        for (SyncOperation op : {SyncOperation::Modify, SyncOperation::Create, SyncOperation::Drop, SyncOperation::None}) {
            SyncItem probe;
            probe.operation = op;
            m_tree->addTopLevelItem(groupFor(probe));
        }
    }
    for (int i = 0; i < m_items.size(); ++i) {
        const SyncItem &item = m_items.at(i);
        QTreeWidgetItem *group = groupFor(item);
        if (!byOperation && !group->treeWidget()) {
            m_tree->addTopLevelItem(group);
        }
        auto *row = new QTreeWidgetItem(group);
        row->setData(0, IndexRole, i);
        const QIcon kindIcon = objectKindIcon(item.kind);
        if (item.operation != SyncOperation::Drop) {
            row->setText(0, item.displayName());
            row->setIcon(0, kindIcon);
        }
        row->setText(1, operationText(item.operation));
        row->setIcon(1, operationIcon(item.operation));
        row->setTextAlignment(1, Qt::AlignCenter);
        if (item.operation != SyncOperation::Create) {
            row->setText(2, item.displayName());
            row->setIcon(2, kindIcon);
        }
        Qt::ItemFlags flags = Qt::ItemIsEnabled | Qt::ItemIsSelectable;
        if (!item.error.isEmpty()) {
            row->setText(1, i18n("Error"));
            row->setIcon(1, QIcon::fromTheme(QStringLiteral("dialog-error")));
            for (int c = 0; c < 3; ++c) {
                row->setToolTip(c, item.error);
            }
        } else if (item.operation != SyncOperation::None && !item.script.isEmpty()) {
            flags |= Qt::ItemIsUserCheckable;
            row->setCheckState(0, item.selected ? Qt::Checked : Qt::Unchecked);
        }
        row->setFlags(flags);
    }
    for (QTreeWidgetItem *g : std::as_const(groups)) {
        bool checkable = false;
        for (int c = 0; c < g->childCount(); ++c) {
            checkable = checkable || (g->child(c)->flags() & Qt::ItemIsUserCheckable);
        }
        if (checkable) {
            g->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable | Qt::ItemIsAutoTristate);
        } else {
            g->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
        }
        if (byOperation && g->data(0, GroupRole).toInt() == int(SyncOperation::None)) {
            g->setForeground(0, palette().brush(QPalette::Disabled, QPalette::Text));
        }
    }
    // Stato dei gruppi dai figli (dopo, perché AutoTristate lo ricalcola).
    for (QTreeWidgetItem *g : std::as_const(groups)) {
        if (g->flags() & Qt::ItemIsUserCheckable) {
            int checked = 0;
            int total = 0;
            for (int c = 0; c < g->childCount(); ++c) {
                if (g->child(c)->flags() & Qt::ItemIsUserCheckable) {
                    ++total;
                    checked += g->child(c)->checkState(0) == Qt::Checked ? 1 : 0;
                }
            }
            g->setCheckState(0, checked == 0 ? Qt::Unchecked : checked == total ? Qt::Checked : Qt::PartiallyChecked);
        }
        if (byOperation && g->data(0, GroupRole).toInt() != int(SyncOperation::None)) {
            g->setExpanded(true);
        }
    }
    m_filling = false;
    updateGroupCounts();
    showDdl(QString(), QString());
    m_itemScript->clear();
    updateButtons();
}

void StructureSyncDialog::updateGroupCounts()
{
    const bool byOperation = m_grouping->currentIndex() == 0;
    const bool wasFilling = m_filling;
    m_filling = true;
    for (int i = 0; i < m_tree->topLevelItemCount(); ++i) {
        QTreeWidgetItem *g = m_tree->topLevelItem(i);
        const int key = g->data(0, GroupRole).toInt();
        if (byOperation) {
            g->setText(0, groupText(SyncOperation(key)));
        } else {
            int selected = 0;
            for (const SyncItem &item : std::as_const(m_items)) {
                selected += int(item.kind) == key && item.selected && item.error.isEmpty() && item.operation != SyncOperation::None ? 1 : 0;
            }
            g->setText(0, i18n("%1 (%2 of %3 selected)", kindGroupText(ObjectKind(key)), selected, g->childCount()));
        }
    }
    m_filling = wasFilling;
}

void StructureSyncDialog::itemChanged(QTreeWidgetItem *item)
{
    if (m_filling) {
        return;
    }
    const int index = item->data(0, IndexRole).toInt();
    if (index >= 0 && index < m_items.size() && (item->flags() & Qt::ItemIsUserCheckable)) {
        m_items[index].selected = item->checkState(0) == Qt::Checked;
    } else if (index < 0) {
        // Gruppo: AutoTristate aggiorna i figli, che arrivano qui uno per uno.
        for (int c = 0; c < item->childCount(); ++c) {
            QTreeWidgetItem *child = item->child(c);
            const int i = child->data(0, IndexRole).toInt();
            if (i >= 0 && (child->flags() & Qt::ItemIsUserCheckable)) {
                m_items[i].selected = child->checkState(0) == Qt::Checked;
            }
        }
    }
    updateGroupCounts();
    updateButtons();
}

void StructureSyncDialog::setItemChecked(int index, bool checked)
{
    QTreeWidgetItemIterator it(m_tree);
    for (; *it; ++it) {
        if ((*it)->data(0, IndexRole).toInt() == index && index >= 0) {
            (*it)->setCheckState(0, checked ? Qt::Checked : Qt::Unchecked);
            return;
        }
    }
}

void StructureSyncDialog::setGrouping(Grouping grouping)
{
    m_grouping->setCurrentIndex(grouping == Grouping::Operation ? 0 : 1);
}

void StructureSyncDialog::currentItemChanged()
{
    QTreeWidgetItem *current = m_tree->currentItem();
    showItem(current ? current->data(0, IndexRole).toInt() : -1);
}

void StructureSyncDialog::showItem(int index)
{
    if (index < 0 || index >= m_items.size()) {
        showDdl(QString(), QString());
        m_itemScript->clear();
        return;
    }
    const SyncItem &item = m_items.at(index);
    showDdl(item.sourceDdl, item.targetDdl);
    m_itemScript->setPlainText(!item.error.isEmpty() ? QStringLiteral("-- ") + item.error : item.script.text());
}

void StructureSyncDialog::showDdl(const QString &source, const QString &target)
{
    m_sourceDdl->setPlainText(source);
    m_targetDdl->setPlainText(target);
    QList<bool> onlySource;
    QList<bool> onlyTarget;
    lineDiff(source.split(QLatin1Char('\n')), target.split(QLatin1Char('\n')), &onlySource, &onlyTarget);
    if (source.isEmpty() || target.isEmpty()) {
        onlySource.fill(false);
        onlyTarget.fill(false);
    }
    const KColorScheme scheme(QPalette::Active, KColorScheme::View);
    markLines(m_sourceDdl, onlySource, scheme.background(KColorScheme::PositiveBackground).color());
    markLines(m_targetDdl, onlyTarget, scheme.background(KColorScheme::NegativeBackground).color());
}

QString StructureSyncDialog::sourceDdlText() const
{
    return m_sourceDdl->toPlainText();
}

QString StructureSyncDialog::targetDdlText() const
{
    return m_targetDdl->toPlainText();
}

// --- Pagina 3: script ed esecuzione --------------------------------------------

QWidget *StructureSyncDialog::createDeployPage()
{
    auto *page = new QWidget;
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    m_deployTabs = new QTabBar;
    m_deployTabs->addTab(i18n("Deployment Script"));
    m_deployTabs->addTab(i18n("Message Log"));
    m_deployTabs->setDocumentMode(true);
    auto *tabRow = new QHBoxLayout;
    tabRow->addStretch();
    tabRow->addWidget(m_deployTabs);
    tabRow->addStretch();
    layout->addLayout(tabRow);
    m_deployPages = new QStackedWidget;
    m_script = codeView(Engine::MySQL);
    m_script->setObjectName(QStringLiteral("deployment_script"));
    connect(m_script, &QPlainTextEdit::textChanged, this, &StructureSyncDialog::updateButtons);
    m_deployPages->addWidget(m_script);

    auto *logPage = new QWidget;
    auto *logLayout = new QVBoxLayout(logPage);
    logLayout->setContentsMargins(0, 0, 0, 0);
    auto *form = new QFormLayout;
    m_progress = valueLabel();
    m_success = valueLabel();
    m_errorCount = valueLabel();
    m_time = valueLabel();
    form->addRow(i18n("Progress:"), m_progress);
    form->addRow(i18n("Success:"), m_success);
    form->addRow(i18n("Errors:"), m_errorCount);
    form->addRow(i18n("Time:"), m_time);
    logLayout->addLayout(form);
    m_log = new QPlainTextEdit;
    m_log->setReadOnly(true);
    m_log->setLineWrapMode(QPlainTextEdit::NoWrap);
    m_log->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    logLayout->addWidget(m_log, 1);
    m_deployPages->addWidget(logPage);
    connect(m_deployTabs, &QTabBar::currentChanged, m_deployPages, &QStackedWidget::setCurrentIndex);
    layout->addWidget(m_deployPages, 1);

    auto *bottom = new QHBoxLayout;
    m_continueOnError = new QCheckBox(i18n("Continue on error"));
    m_continueOnError->setToolTip(i18n("Without this option the execution stops at the first failed statement."));
    bottom->addWidget(m_continueOnError);
    bottom->addStretch();
    m_scriptMenuButton = new QToolButton;
    m_scriptMenuButton->setText(i18n("Deployment Script"));
    m_scriptMenuButton->setPopupMode(QToolButton::InstantPopup);
    m_scriptMenuButton->setToolButtonStyle(Qt::ToolButtonTextOnly);
    auto *menu = new QMenu(m_scriptMenuButton);
    QAction *edit = menu->addAction(QIcon::fromTheme(QStringLiteral("document-edit")), i18n("Edit"));
    connect(edit, &QAction::triggered, this, [this] {
        m_deployTabs->setCurrentIndex(0);
        m_script->setReadOnly(false);
        m_script->setFocus();
    });
    QAction *open = menu->addAction(icon(QStringLiteral("sqlnav-query")), i18n("Open in Query Editor"));
    connect(open, &QAction::triggered, this, [this] {
        Q_EMIT openInQueryEditor(m_comparedTarget, m_comparedTargetDatabase, m_script->toPlainText());
    });
    m_scriptMenuButton->setMenu(menu);
    bottom->addWidget(m_scriptMenuButton);
    layout->addLayout(bottom);
    return page;
}

void StructureSyncDialog::deploy()
{
    const QString script = deploymentScript(m_targetEngine, m_items);
    if (script.isEmpty()) {
        return;
    }
    highlightSql(m_script, m_targetEngine);
    m_script->setPlainText(script);
    m_script->setReadOnly(true);
    m_log->clear();
    m_executed = false;
    m_total = int(splitSql(script, m_targetEngine).size());
    m_done = 0;
    m_errors = 0;
    m_progress->setText(QStringLiteral("0/%1").arg(m_total));
    m_success->setText(QStringLiteral("0"));
    m_errorCount->setText(QStringLiteral("0"));
    m_time->setText(QStringLiteral("0.00 s"));
    m_deployTabs->setCurrentIndex(0);
    setPage(DeployPage);
}

QString StructureSyncDialog::scriptText() const
{
    return m_script->toPlainText();
}

void StructureSyncDialog::setScriptText(const QString &text)
{
    m_script->setPlainText(text);
}

void StructureSyncDialog::setContinueOnError(bool on)
{
    m_continueOnError->setChecked(on);
}

QString StructureSyncDialog::logText() const
{
    return m_log->toPlainText();
}

void StructureSyncDialog::appendLog(const QString &text)
{
    m_log->appendPlainText(text);
}

void StructureSyncDialog::updateProgress()
{
    const double pct = m_total > 0 ? 100.0 * (m_done + m_errors) / m_total : 0.0;
    m_progress->setText(QStringLiteral("%1/%2 (%3%)").arg(m_done + m_errors).arg(m_total).arg(QLocale().toString(pct, 'f', 2)));
    m_success->setText(QLocale().toString(m_done));
    m_errorCount->setText(QLocale().toString(m_errors));
    m_time->setText(i18nc("@info elapsed time in seconds", "%1 s", QLocale().toString(m_timer.elapsed() / 1000.0, 'f', 2)));
}

void StructureSyncDialog::execute()
{
    if (m_busy || m_executed) {
        return;
    }
    const QList<SqlStatement> statements = splitSql(m_script->toPlainText(), m_targetEngine);
    if (statements.isEmpty()) {
        return;
    }
    if (!m_manager->isOpen(m_comparedTarget)) {
        KMessageBox::error(this, i18n("The target connection is closed."));
        return;
    }
    m_busy = true;
    m_script->setReadOnly(true);
    m_total = int(statements.size());
    m_done = 0;
    m_errors = 0;
    m_log->clear();
    m_deployTabs->setCurrentIndex(1);
    m_timer.start();
    updateProgress();
    updateButtons();

    QPointer<StructureSyncDialog> guard(this);
    const auto post = [guard](std::function<void(StructureSyncDialog *)> fn) {
        QMetaObject::invokeMethod(
            qApp,
            [guard, fn = std::move(fn)]() {
                if (guard) {
                    fn(guard.data());
                }
            },
            Qt::QueuedConnection);
    };
    const bool continueOnError = m_continueOnError->isChecked();
    const QString schema = m_comparedTargetSchema;
    const Engine engine = m_targetEngine;
    auto stopped = std::make_shared<QString>();
    const QString separator(60, QLatin1Char('-'));
    m_manager->runDedicated(
        m_comparedTarget,
        targetKey(),
        m_comparedTargetDatabase,
        this,
        [=](Connection *c, DbError *error) {
            Q_UNUSED(error)
            if (!c) {
                return;
            }
            if (engine == Engine::PostgreSQL && !schema.isEmpty()) {
                DbError e;
                c->execute(QStringLiteral("SET search_path TO %1, public").arg(c->quoteIdentifier(schema)), nullptr, &e);
            }
            for (const SqlStatement &s : statements) {
                DbError e;
                const bool ok = c->execute(s.text, nullptr, &e);
                const QString entry = separator + QLatin1Char('\n') + i18n("Query:") + QLatin1Char('\n') + s.text + QLatin1Char('\n')
                    + (ok ? i18n("Result: OK") : i18n("Result: %1", e.message));
                post([ok, entry](StructureSyncDialog *d) {
                    (ok ? d->m_done : d->m_errors) += 1;
                    d->appendLog(entry);
                    d->updateProgress();
                });
                if (!ok && !continueOnError) {
                    *stopped = e.message;
                    break;
                }
            }
        },
        [this, guard, stopped](const DbError &error) {
            QMetaObject::invokeMethod(
                this,
                [this, stopped, error] {
                    finishExecution(error.isEmpty() && stopped->isEmpty() && m_errors == 0, error.isEmpty() ? *stopped : error.message);
                },
                Qt::QueuedConnection);
        });
}

void StructureSyncDialog::finishExecution(bool ok, const QString &fatal)
{
    m_busy = false;
    m_executed = true;
    updateProgress();
    appendLog(QString(60, QLatin1Char('-')));
    if (!fatal.isEmpty() && m_errors > 0 && m_done + m_errors < m_total) {
        appendLog(i18n("Stopped at the first error. The statements before it were applied."));
    } else if (!fatal.isEmpty() && m_errors == 0) {
        appendLog(i18n("Error: %1", fatal));
    }
    appendLog(i18n("--End--"));
    // La destinazione è cambiata: il navigatore la rilegge.
    m_manager->refreshDatabase(m_comparedTarget, m_comparedTargetDatabase);
    updateButtons();
    Q_EMIT executed(ok);
}

void StructureSyncDialog::closeEvent(QCloseEvent *event)
{
    if (m_busy) {
        event->ignore();
        return;
    }
    QDialog::closeEvent(event);
}

} // namespace SQLNav::Ui
