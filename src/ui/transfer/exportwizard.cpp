// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "ui/transfer/exportwizard.h"

#include "core/catalog/catalog.h"
#include "core/driver/connection.h"
#include "ui/catalog/catalogui.h"
#include "ui/connection/connectionmanager.h"
#include "ui/icons.h"
#include "ui/transfer/dumpdialog.h"

#include <KConfigGroup>
#include <KLocalizedString>
#include <KMessageBox>
#include <KSharedConfig>

#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QRadioButton>
#include <QStyledItemDelegate>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>

using namespace SQLNav::Core;

namespace SQLNav::Ui
{

namespace
{
KConfigGroup exportConfig()
{
    return KSharedConfig::openConfig()->group(QStringLiteral("ExportWizard"));
}

/// Colonna in sola lettura in un albero modificabile.
class ReadOnlyDelegate : public QStyledItemDelegate
{
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    QWidget *createEditor(QWidget *, const QStyleOptionViewItem &, const QModelIndex &) const override
    {
        return nullptr;
    }
};

const QList<std::pair<DataFormat, const char *>> &formatIds()
{
    static const QList<std::pair<DataFormat, const char *>> ids = {
        {DataFormat::Text, "txt"},
        {DataFormat::Csv, "csv"},
        {DataFormat::Json, "json"},
        {DataFormat::Xml, "xml"},
        {DataFormat::Xlsx, "xlsx"},
        {DataFormat::SqlInsert, "sql"},
    };
    return ids;
}

QString formatId(DataFormat format)
{
    for (const auto &[f, id] : formatIds()) {
        if (f == format) {
            return QString::fromLatin1(id);
        }
    }
    return QStringLiteral("csv");
}

DataFormat formatFromId(const QString &id)
{
    for (const auto &[f, i] : formatIds()) {
        if (id == QLatin1String(i)) {
            return f;
        }
    }
    return DataFormat::Csv;
}

constexpr int RefRole = Qt::UserRole + 1;

QChar firstChar(const QString &text, QChar fallback)
{
    return text.isEmpty() ? fallback : text.front();
}
} // namespace

ExportWizard::ExportWizard(ConnectionManager *manager,
                           const QUuid &connection,
                           const QString &database,
                           const QString &schema,
                           const QList<ObjectRef> &objects,
                           const QList<ObjectRef> &selected,
                           QWidget *parent)
    : TransferWizard(manager, connection, i18n("Export Wizard"), parent)
    , m_database(database)
    , m_schema(schema)
    , m_objects(objects)
{
    setObjectName(QStringLiteral("export_wizard"));
    setWindowIcon(icon(QStringLiteral("sqlnav-export-wizard")));
    const KConfigGroup config = exportConfig();
    m_folder = config.readEntry("Folder", QDir::homePath());

    addPage(i18n("Choose File Format"), i18n("Which format do you want to export the data to?"), createFormatPage());
    addPage(i18n("Choose Saving Path"), i18n("One file for each object. You can change the file names."), createFilesPage());
    addPage(i18n("Choose Table Fields"), i18n("Select the fields to export."), createFieldsPage());
    addPage(i18n("Choose Additional Options"), i18n("Define some additional options."), createOptionsPage());
    addRunPage(i18n("Start Export"), {i18n("Source objects:"), i18n("Processed records:"), i18n("Errors:"), i18n("Time:")});

    for (const ObjectRef &o : selected) {
        setChecked(o.name, true);
    }
    m_clockTimer = new QTimer(this);
    m_clockTimer->setInterval(250);
    connect(m_clockTimer, &QTimer::timeout, this, [this] {
        setCounter(3, formatDuration(m_clock.elapsed()));
    });
    formatChanged();
    begin();
}

ExportWizard::~ExportWizard() = default;

QWidget *ExportWizard::createFormatPage()
{
    auto *page = new QWidget;
    auto *box = new QGroupBox(i18n("Export Type"));
    auto *boxLayout = new QVBoxLayout(box);
    m_formats = new QButtonGroup(this);
    const QList<std::pair<DataFormat, QString>> labels = {
        {DataFormat::Text, i18n("Text file (*.txt)")},
        {DataFormat::Csv, i18n("CSV file (*.csv)")},
        {DataFormat::Json, i18n("JSON file (*.json)")},
        {DataFormat::Xml, i18n("XML file (*.xml)")},
        {DataFormat::Xlsx, i18n("Excel workbook (*.xlsx)")},
        {DataFormat::SqlInsert, i18n("SQL script file (*.sql)")},
    };
    const DataFormat saved = formatFromId(exportConfig().readEntry("Format", QStringLiteral("csv")));
    for (const auto &[format, label] : labels) {
        auto *radio = new QRadioButton(label);
        radio->setObjectName(QStringLiteral("format_") + formatId(format));
        m_formats->addButton(radio, int(format));
        boxLayout->addWidget(radio);
        radio->setChecked(format == saved);
    }
    boxLayout->addStretch();
    m_lastFormat = saved;
    connect(m_formats, &QButtonGroup::idToggled, this, [this](int, bool checked) {
        if (checked) {
            formatChanged();
        }
    });
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(box);
    return page;
}

QWidget *ExportWizard::createFilesPage()
{
    auto *page = new QWidget;
    m_folderLabel = new QLabel;
    m_folderLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    auto *change = new QPushButton(QIcon::fromTheme(QStringLiteral("document-open-folder")), i18n("Change…"));
    change->setObjectName(QStringLiteral("change_folder"));
    connect(change, &QPushButton::clicked, this, [this] {
        const QString dir = QFileDialog::getExistingDirectory(this, i18n("Default Folder"), m_folder);
        if (!dir.isEmpty()) {
            setFolder(dir);
        }
    });
    auto *folderRow = new QHBoxLayout;
    folderRow->addWidget(new QLabel(i18n("Default folder:")));
    folderRow->addWidget(m_folderLabel, 1);
    folderRow->addWidget(change);

    m_files = new QTreeWidget;
    m_files->setObjectName(QStringLiteral("export_files"));
    m_files->setHeaderLabels({i18n("Source Object"), i18n("Output File")});
    m_files->setRootIsDecorated(false);
    m_files->setUniformRowHeights(true);
    m_files->setItemDelegateForColumn(0, new ReadOnlyDelegate(m_files));
    m_files->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed | QAbstractItemView::SelectedClicked);
    m_files->header()->setSectionResizeMode(0, QHeaderView::Interactive);
    m_files->header()->resizeSection(0, 260);
    for (const ObjectRef &o : std::as_const(m_objects)) {
        auto *item = new QTreeWidgetItem(m_files);
        item->setText(0, o.name);
        item->setIcon(0, objectKindIcon(o.kind));
        item->setCheckState(0, Qt::Unchecked);
        item->setText(1, DataExporter::suggestedFileName(o, m_lastFormat));
        item->setFlags(item->flags() | Qt::ItemIsEditable | Qt::ItemIsUserCheckable);
        item->setData(0, RefRole, QVariant::fromValue(m_objects.indexOf(o)));
    }
    connect(m_files, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem *, int column) {
        if (column == 0) {
            updateButtons();
        }
    });

    m_encoding = new QComboBox;
    m_encoding->setObjectName(QStringLiteral("export_encoding"));
    fillEncodings(m_encoding, exportConfig().readEntry("Encoding", QStringLiteral("UTF-8")));
    m_timestamp = new QCheckBox(i18n("Add timestamp:"));
    m_timestamp->setObjectName(QStringLiteral("export_timestamp"));
    m_timestamp->setChecked(exportConfig().readEntry("Timestamp", false));
    m_timestampFormat = new QComboBox;
    for (const char *f : {"yyyyMMdd", "yyyyMMdd_HHmmss", "yyyy-MM-dd", "yyyy-MM-dd_HH-mm-ss"}) {
        m_timestampFormat->addItem(QString::fromLatin1(f).toUpper().replace(QLatin1String("HHMMSS"), QLatin1String("HHmmss")).replace(QLatin1String("HH-MM-SS"), QLatin1String("HH-mm-ss")),
                                   QString::fromLatin1(f));
    }
    m_timestampFormat->setCurrentIndex(std::max(0, m_timestampFormat->findData(exportConfig().readEntry("TimestampFormat", QStringLiteral("yyyyMMdd")))));
    m_timestampFormat->setEnabled(m_timestamp->isChecked());
    connect(m_timestamp, &QCheckBox::toggled, m_timestampFormat, &QWidget::setEnabled);

    auto *form = new QFormLayout;
    form->addRow(i18n("Encoding:"), m_encoding);
    form->addRow(m_timestamp, m_timestampFormat);

    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addLayout(folderRow);
    layout->addWidget(m_files, 1);
    layout->addLayout(form);
    updateFolderLabel();
    return page;
}

QWidget *ExportWizard::createFieldsPage()
{
    auto *page = new QWidget;
    m_sourceTable = new QComboBox;
    m_sourceTable->setObjectName(QStringLiteral("export_source_table"));
    connect(m_sourceTable, &QComboBox::currentIndexChanged, this, [this] {
        storeFields();
        showFields();
    });
    m_fieldList = new QListWidget;
    m_fieldList->setObjectName(QStringLiteral("export_fields"));
    connect(m_fieldList, &QListWidget::itemChanged, this, [this] {
        storeFields();
        updateButtons();
    });
    m_fieldsStatus = new QLabel;
    auto *selectAll = new QPushButton(i18n("Select All"));
    auto *deselectAll = new QPushButton(i18n("Deselect All"));
    m_allFields = new QCheckBox(i18n("All fields"));
    m_allFields->setObjectName(QStringLiteral("export_all_fields"));
    auto setAll = [this](Qt::CheckState state) {
        const QSignalBlocker block(m_fieldList);
        for (int i = 0; i < m_fieldList->count(); ++i) {
            m_fieldList->item(i)->setCheckState(state);
        }
        storeFields();
        updateButtons();
    };
    connect(selectAll, &QPushButton::clicked, this, [setAll] {
        setAll(Qt::Checked);
    });
    connect(deselectAll, &QPushButton::clicked, this, [setAll] {
        setAll(Qt::Unchecked);
    });
    connect(m_allFields, &QCheckBox::toggled, this, [this, selectAll, deselectAll](bool all) {
        m_fieldList->setEnabled(!all);
        selectAll->setEnabled(!all);
        deselectAll->setEnabled(!all);
        storeFields();
        updateButtons();
    });
    m_allFields->setChecked(true);

    auto *top = new QFormLayout;
    top->addRow(i18n("Source object:"), m_sourceTable);
    auto *bottom = new QHBoxLayout;
    bottom->addWidget(selectAll);
    bottom->addWidget(deselectAll);
    bottom->addWidget(m_allFields);
    bottom->addStretch();
    bottom->addWidget(m_fieldsStatus);
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addLayout(top);
    layout->addWidget(m_fieldList, 1);
    layout->addLayout(bottom);
    return page;
}

QWidget *ExportWizard::createOptionsPage()
{
    const KConfigGroup config = exportConfig();
    auto *page = new QWidget;
    auto named = [](auto *w, const char *name) {
        w->setObjectName(QString::fromLatin1(name));
        return w;
    };
    m_header = named(new QCheckBox(i18n("Include column titles")), "opt_header");
    m_header->setChecked(config.readEntry("Header", true));
    m_blankIfZero = named(new QCheckBox(i18n("Blank if zero")), "opt_blank_if_zero");
    m_blankIfZero->setChecked(config.readEntry("BlankIfZero", false));
    m_append = named(new QCheckBox(i18n("Append to output files")), "opt_append");
    m_append->setChecked(config.readEntry("Append", false));
    m_continueOnError = named(new QCheckBox(i18n("Continue on error")), "opt_continue");
    m_continueOnError->setChecked(config.readEntry("ContinueOnError", true));
    m_continueOnError->setToolTip(i18n("If an object cannot be exported, go on with the next ones."));

    m_lineEnd = named(new QComboBox, "opt_line_end");
    m_lineEnd->addItem(QStringLiteral("LF"), QStringLiteral("\n"));
    m_lineEnd->addItem(QStringLiteral("CRLF"), QStringLiteral("\r\n"));
    m_lineEnd->addItem(QStringLiteral("CR"), QStringLiteral("\r"));
    m_lineEnd->setCurrentIndex(std::max(0, m_lineEnd->findText(config.readEntry("LineEnd", QStringLiteral("LF")))));
    m_delimiter = named(new QComboBox, "opt_delimiter");
    fillDelimiters(m_delimiter, QLatin1Char(','));
    m_quote = named(new QComboBox, "opt_quote");
    fillQuotes(m_quote, firstChar(config.readEntry("Quote", QStringLiteral("\"")), QLatin1Char('"')));

    auto *checks = new QVBoxLayout;
    for (QCheckBox *c : {m_header, m_blankIfZero, m_append, m_continueOnError}) {
        checks->addWidget(c);
    }
    auto *top = new QFormLayout;
    top->addRow(QString(), checks);
    top->addRow(i18n("Record delimiter:"), m_lineEnd);
    top->addRow(i18n("Field delimiter:"), m_delimiter);
    top->addRow(i18n("Text qualifier:"), m_quote);

    m_formatBox = new QGroupBox(i18nc("@title:group date and number format", "Format"));
    m_dateOrder = named(new QComboBox, "opt_date_order");
    m_dateOrder->addItem(i18nc("@item date order", "YMD"), int(DateOrder::YMD));
    m_dateOrder->addItem(i18nc("@item date order", "DMY"), int(DateOrder::DMY));
    m_dateOrder->addItem(i18nc("@item date order", "MDY"), int(DateOrder::MDY));
    m_dateOrder->setCurrentIndex(std::max(0, m_dateOrder->findData(config.readEntry("DateOrder", 0))));
    m_dateDelimiter = named(new QLineEdit(config.readEntry("DateDelimiter", QStringLiteral("-"))), "opt_date_delimiter");
    m_zeroPadding = named(new QComboBox, "opt_zero_padding");
    m_zeroPadding->addItem(i18n("Yes"), true);
    m_zeroPadding->addItem(i18n("No"), false);
    m_zeroPadding->setCurrentIndex(config.readEntry("ZeroPadding", true) ? 0 : 1);
    m_timeDelimiter = named(new QLineEdit(config.readEntry("TimeDelimiter", QStringLiteral(":"))), "opt_time_delimiter");
    m_decimalSymbol = named(new QLineEdit(config.readEntry("DecimalSymbol", QStringLiteral("."))), "opt_decimal_symbol");
    for (QLineEdit *e : {m_dateDelimiter, m_timeDelimiter, m_decimalSymbol}) {
        e->setMaxLength(3);
        e->setMaximumWidth(fontMetrics().horizontalAdvance(QStringLiteral("MMMMMM")));
    }
    m_binary = named(new QComboBox, "opt_binary");
    m_binary->addItem(QStringLiteral("Base64"), int(BinaryEncoding::Base64));
    m_binary->addItem(i18n("Hexadecimal"), int(BinaryEncoding::Hex));
    m_binary->setCurrentIndex(std::max(0, m_binary->findData(config.readEntry("Binary", 0))));
    auto *formatForm = new QFormLayout(m_formatBox);
    formatForm->addRow(i18n("Date order:"), m_dateOrder);
    formatForm->addRow(i18n("Date delimiter:"), m_dateDelimiter);
    formatForm->addRow(i18n("Zero padding date:"), m_zeroPadding);
    formatForm->addRow(i18n("Time delimiter:"), m_timeDelimiter);
    formatForm->addRow(i18n("Decimal symbol:"), m_decimalSymbol);
    formatForm->addRow(i18n("Binary data encoding:"), m_binary);

    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addLayout(top);
    layout->addWidget(m_formatBox);
    layout->addStretch();
    return page;
}

void ExportWizard::setFormat(DataFormat format)
{
    if (QAbstractButton *b = m_formats->button(int(format))) {
        b->setChecked(true);
    }
}

DataFormat ExportWizard::format() const
{
    return DataFormat(m_formats->checkedId() < 0 ? int(DataFormat::Csv) : m_formats->checkedId());
}

void ExportWizard::formatChanged()
{
    const DataFormat f = format();
    // Estensione dei file secondo il formato (solo dove è quella di prima).
    const QString oldExt = QLatin1Char('.') + DataExporter::extension(m_lastFormat);
    const QString newExt = QLatin1Char('.') + DataExporter::extension(f);
    if (m_files) {
        const QSignalBlocker block(m_files);
        for (int i = 0; i < m_files->topLevelItemCount(); ++i) {
            QTreeWidgetItem *item = m_files->topLevelItem(i);
            QString name = item->text(1);
            if (name.endsWith(oldExt, Qt::CaseInsensitive)) {
                name.chop(oldExt.size());
                item->setText(1, name + newExt);
            }
        }
    }
    // Delimitatore tipico del formato (l'ultimo usato con quel formato).
    if (m_delimiter && isDelimited(f) && (f != m_lastFormat || !m_delimiterInitialized)) {
        const QString key = f == DataFormat::Text ? QStringLiteral("TextDelimiter") : QStringLiteral("CsvDelimiter");
        const QString fallback = f == DataFormat::Text ? QStringLiteral("\t") : QStringLiteral(",");
        setComboChar(m_delimiter, firstChar(exportConfig().readEntry(key, fallback), fallback.front()));
        m_delimiterInitialized = true;
    }
    m_lastFormat = f;
    updateOptionStates();
}

void ExportWizard::updateOptionStates()
{
    if (!m_header) {
        return;
    }
    const DataFormat f = format();
    const bool delimited = isDelimited(f);
    for (QWidget *w : std::initializer_list<QWidget *>{m_blankIfZero, m_lineEnd, m_delimiter, m_quote, m_formatBox}) {
        w->setEnabled(delimited);
    }
    m_header->setEnabled(delimited || f == DataFormat::Xlsx);
    // Si accodano solo testo delimitato e SQL: JSON, XML e XLSX hanno una
    // struttura chiusa.
    m_append->setEnabled(delimited || f == DataFormat::SqlInsert);
    if (m_encoding) {
        m_encoding->setEnabled(f != DataFormat::Xlsx); // XLSX è sempre UTF-8
    }
}

void ExportWizard::setFolder(const QString &folder)
{
    m_folder = folder;
    updateFolderLabel();
}

QString ExportWizard::folder() const
{
    return m_folder;
}

void ExportWizard::updateFolderLabel()
{
    if (m_folderLabel) {
        const QString path = QDir::toNativeSeparators(m_folder);
        m_folderLabel->setText(fontMetrics().elidedText(path, Qt::ElideMiddle, 420));
        m_folderLabel->setToolTip(path);
    }
}

QList<std::pair<ObjectRef, QString>> ExportWizard::checkedFiles() const
{
    QList<std::pair<ObjectRef, QString>> out;
    for (int i = 0; i < m_files->topLevelItemCount(); ++i) {
        const QTreeWidgetItem *item = m_files->topLevelItem(i);
        if (item->checkState(0) == Qt::Checked) {
            out.append({m_objects.value(item->data(0, RefRole).toInt()), item->text(1).trimmed()});
        }
    }
    return out;
}

void ExportWizard::setChecked(const QString &name, bool checked)
{
    for (int i = 0; i < m_files->topLevelItemCount(); ++i) {
        if (m_files->topLevelItem(i)->text(0) == name) {
            m_files->topLevelItem(i)->setCheckState(0, checked ? Qt::Checked : Qt::Unchecked);
        }
    }
}

void ExportWizard::setFileName(const QString &name, const QString &file)
{
    for (int i = 0; i < m_files->topLevelItemCount(); ++i) {
        if (m_files->topLevelItem(i)->text(0) == name) {
            m_files->topLevelItem(i)->setText(1, file);
        }
    }
}

void ExportWizard::setFields(const QString &name, const QStringList &fields)
{
    Fields &f = m_fields[name];
    f.allFields = fields.isEmpty();
    f.chosen = fields;
    if (m_shownFields == name) {
        showFields();
    }
}

QString ExportWizard::filePath(const QString &fileName) const
{
    QString name = fileName;
    if (m_timestamp->isChecked()) {
        const QString stamp = QDateTime::currentDateTime().toString(m_timestampFormat->currentData().toString());
        const QFileInfo info(name);
        const QString suffix = info.suffix();
        name = suffix.isEmpty() ? QString(name + QLatin1Char('_') + stamp) : QString(name.left(name.size() - suffix.size() - 1) + QLatin1Char('_') + stamp + QLatin1Char('.') + suffix);
    }
    return QDir::isAbsolutePath(name) ? name : QDir(m_folder).filePath(name);
}

void ExportWizard::showFields()
{
    const QString name = m_sourceTable->currentText();
    m_shownFields = name;
    const QSignalBlocker block(m_fieldList);
    const QSignalBlocker blockAll(m_allFields);
    m_fieldList->clear();
    if (name.isEmpty()) {
        return;
    }
    Fields &f = m_fields[name];
    if (f.all.isEmpty() && !f.loading && f.error.isEmpty()) {
        loadFields(name);
    }
    m_fieldsStatus->setText(f.loading ? i18n("Loading fields…") : f.error);
    for (const QString &column : std::as_const(f.all)) {
        auto *item = new QListWidgetItem(column, m_fieldList);
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
        item->setCheckState(f.allFields || f.chosen.contains(column) ? Qt::Checked : Qt::Unchecked);
    }
    m_allFields->setChecked(f.allFields);
    m_fieldList->setEnabled(!f.allFields);
    updateButtons();
}

void ExportWizard::storeFields()
{
    if (m_shownFields.isEmpty() || !m_fields.contains(m_shownFields)) {
        return;
    }
    Fields &f = m_fields[m_shownFields];
    if (f.loading) {
        return;
    }
    f.allFields = m_allFields->isChecked();
    if (!f.allFields) {
        f.chosen.clear();
        for (int i = 0; i < m_fieldList->count(); ++i) {
            if (m_fieldList->item(i)->checkState() == Qt::Checked) {
                f.chosen.append(m_fieldList->item(i)->text());
            }
        }
    }
}

void ExportWizard::loadFields(const QString &name)
{
    if (!m_manager) {
        return;
    }
    ObjectRef ref;
    for (const ObjectRef &o : std::as_const(m_objects)) {
        if (o.name == name) {
            ref = o;
        }
    }
    m_fields[name].loading = true;
    const Engine engine = m_manager->engine(m_connection);
    auto result = std::make_shared<QList<ColumnInfo>>();
    QPointer<ExportWizard> guard(this);
    m_manager->run(
        m_connection,
        m_database,
        this,
        [engine, ref, result](Connection *connection, DbError *error) {
            if (connection) {
                *result = Catalog::create(engine)->columns(connection, ref, error);
            }
        },
        [this, name, result](const DbError &error) {
            Fields &f = m_fields[name];
            f.loading = false;
            f.error = error.isEmpty() ? QString() : error.message;
            f.all.clear();
            for (const ColumnInfo &c : std::as_const(*result)) {
                f.all.append(c.name);
            }
            if (m_shownFields == name) {
                showFields();
            }
        });
}

bool ExportWizard::canContinue(int page) const
{
    switch (page) {
    case FilesPage:
    case RunPage: {
        const auto files = checkedFiles();
        if (files.isEmpty()) {
            return false;
        }
        for (const auto &[ref, file] : files) {
            if (file.isEmpty()) {
                return false;
            }
            const auto it = m_fields.constFind(ref.name);
            if (page == RunPage && it != m_fields.cend() && !it->allFields && it->chosen.isEmpty()) {
                return false;
            }
        }
        return true;
    }
    case FieldsPage: {
        for (auto it = m_fields.cbegin(); it != m_fields.cend(); ++it) {
            if (!it->allFields && it->chosen.isEmpty()) {
                return false;
            }
        }
        return true;
    }
    default:
        return true;
    }
}

bool ExportWizard::validatePage(int page)
{
    if (page == FilesPage) {
        QStringList seen;
        for (const auto &[ref, file] : checkedFiles()) {
            const QString path = QFileInfo(filePath(file)).absoluteFilePath();
            if (seen.contains(path)) {
                KMessageBox::error(this, i18n("Two objects are exported to the same file: %1", file));
                return false;
            }
            seen.append(path);
        }
        if (!QFileInfo(m_folder).isDir()) {
            KMessageBox::error(this, i18n("The folder %1 does not exist.", QDir::toNativeSeparators(m_folder)));
            return false;
        }
    }
    return true;
}

void ExportWizard::pageShown(int page)
{
    if (page == FieldsPage) {
        const QString current = m_sourceTable->currentText();
        const QSignalBlocker block(m_sourceTable);
        m_sourceTable->clear();
        for (const auto &[ref, file] : checkedFiles()) {
            m_sourceTable->addItem(objectKindIcon(ref.kind), ref.name);
        }
        m_sourceTable->setCurrentIndex(std::max(0, m_sourceTable->findText(current)));
        showFields();
    } else if (page == OptionsPage) {
        updateOptionStates();
    } else if (page == RunPage) {
        setCounter(0, QStringLiteral("0 / %1").arg(checkedFiles().size()));
    }
}

DataExportOptions ExportWizard::options() const
{
    DataExportOptions o;
    o.format = format();
    o.csv.header = m_header->isChecked();
    o.csv.lineEnd = m_lineEnd->currentData().toString();
    o.csv.delimiter = comboChar(m_delimiter);
    o.csv.quote = comboChar(m_quote);
    o.csv.encoding = m_encoding->currentText();
    o.blankIfZero = m_blankIfZero->isChecked();
    o.append = m_append->isEnabled() && m_append->isChecked();
    o.binary = BinaryEncoding(m_binary->currentData().toInt());
    o.values.dateOrder = DateOrder(m_dateOrder->currentData().toInt());
    o.values.dateDelimiter = m_dateDelimiter->text();
    o.values.zeroPaddingDate = m_zeroPadding->currentData().toBool();
    o.values.timeDelimiter = m_timeDelimiter->text();
    o.values.decimalSymbol = m_decimalSymbol->text().isEmpty() ? QStringLiteral(".") : m_decimalSymbol->text();
    return o;
}

QWidget *ExportWizard::optionWidget(const QString &objectName) const
{
    return findChild<QWidget *>(objectName);
}

void ExportWizard::saveSettings() const
{
    KConfigGroup config = exportConfig();
    const DataFormat f = format();
    config.writeEntry("Format", formatId(f));
    config.writeEntry("Folder", m_folder);
    config.writeEntry("Encoding", m_encoding->currentText());
    config.writeEntry("Timestamp", m_timestamp->isChecked());
    config.writeEntry("TimestampFormat", m_timestampFormat->currentData().toString());
    config.writeEntry("Header", m_header->isChecked());
    config.writeEntry("BlankIfZero", m_blankIfZero->isChecked());
    config.writeEntry("Append", m_append->isChecked());
    config.writeEntry("ContinueOnError", m_continueOnError->isChecked());
    config.writeEntry("LineEnd", m_lineEnd->currentText());
    if (isDelimited(f)) {
        config.writeEntry(f == DataFormat::Text ? "TextDelimiter" : "CsvDelimiter", QString(comboChar(m_delimiter)));
    }
    config.writeEntry("Quote", QString(comboChar(m_quote)));
    config.writeEntry("DateOrder", m_dateOrder->currentData().toInt());
    config.writeEntry("DateDelimiter", m_dateDelimiter->text());
    config.writeEntry("ZeroPadding", m_zeroPadding->currentData().toBool());
    config.writeEntry("TimeDelimiter", m_timeDelimiter->text());
    config.writeEntry("DecimalSymbol", m_decimalSymbol->text());
    config.writeEntry("Binary", m_binary->currentData().toInt());
}

void ExportWizard::startTransfer()
{
    storeFields();
    const auto files = checkedFiles();
    if (files.isEmpty()) {
        return;
    }
    const DataExportOptions base = options();
    // File già presenti (senza accodare): si sostituiscono solo con conferma.
    struct Job {
        DataExportOptions options;
        QString path;
    };
    QList<Job> jobs;
    QStringList existing;
    for (const auto &[ref, file] : files) {
        Job job;
        job.options = base;
        job.options.table = ref;
        const auto it = m_fields.constFind(ref.name);
        if (it != m_fields.cend() && !it->allFields) {
            job.options.columns = it->chosen;
        }
        job.path = filePath(file);
        if (!job.options.append && QFileInfo::exists(job.path)) {
            existing.append(QDir::toNativeSeparators(job.path));
        }
        jobs.append(job);
    }
    if (!existing.isEmpty()
        && KMessageBox::warningContinueCancelList(this,
                                                  i18np("This file already exists and will be replaced:", "These %1 files already exist and will be replaced:", existing.size()),
                                                  existing,
                                                  i18n("Export Wizard"),
                                                  KGuiItem(i18n("Replace"), QStringLiteral("document-save")))
            != KMessageBox::Continue) {
        return;
    }
    saveSettings();
    m_doneRows = 0;
    m_failed = 0;
    setCounter(0, QStringLiteral("0 / %1").arg(jobs.size()));
    setCounter(1, QStringLiteral("0"));
    setCounter(2, QStringLiteral("0"));
    m_clock.start();
    m_clockTimer->start();
    const bool continueOnError = m_continueOnError->isChecked();
    appendLog(i18n("Export started: %1 objects.", jobs.size()));

    runJob(m_database, [jobs, continueOnError](Connection *connection, const Post &post, const std::atomic_bool *stop, QString *fatal) {
        qint64 total = 0;
        int failed = 0;
        for (int i = 0; i < jobs.size(); ++i) {
            if (stop && *stop) {
                *fatal = i18n("Stopped.");
                return false;
            }
            const Job &job = jobs.at(i);
            const QString name = job.options.table.name;
            post([i, n = jobs.size(), name](TransferWizard *w) {
                auto *self = static_cast<ExportWizard *>(w);
                self->setCounter(0, QStringLiteral("%1 / %2").arg(i + 1).arg(n));
                self->appendLog(i18n("Exporting %1…", name));
                self->setProgress(i, n);
            });
            DataExporter exporter;
            exporter.onProgress = [post, total](const DataExportStatus &s) {
                post([rows = total + s.rows](TransferWizard *w) {
                    static_cast<ExportWizard *>(w)->setCounter(1, QLocale().toString(rows));
                });
            };
            DataExportStatus status;
            QString error;
            const bool ok = exporter.run(connection, job.options, job.path, stop, &status, &error);
            total += status.rows;
            if (!ok) {
                if (stop && *stop) {
                    *fatal = i18n("Stopped.");
                    return false;
                }
                ++failed;
                post([name, error, failed](TransferWizard *w) {
                    auto *self = static_cast<ExportWizard *>(w);
                    self->setCounter(2, QString::number(failed));
                    self->appendLog(i18n("[ERR] %1: %2", name, error));
                });
                if (!continueOnError) {
                    *fatal = i18n("Export of %1 failed.", name);
                    return false;
                }
                continue;
            }
            post([name, status, total, path = job.path](TransferWizard *w) {
                auto *self = static_cast<ExportWizard *>(w);
                self->setCounter(1, QLocale().toString(total));
                self->appendLog(i18np("%2: %1 record → %3 (%4)",
                                      "%2: %1 records → %3 (%4)",
                                      status.rows,
                                      name,
                                      QDir::toNativeSeparators(path),
                                      QLocale().formattedDataSize(QFileInfo(path).size())));
            });
        }
        if (failed > 0) {
            *fatal = i18np("%1 object was not exported.", "%1 objects were not exported.", failed);
            return false;
        }
        return true;
    });
}

void ExportWizard::jobFinished(bool ok, const QString &fatal)
{
    Q_UNUSED(ok)
    Q_UNUSED(fatal)
    m_clockTimer->stop();
    setCounter(3, formatDuration(m_clock.elapsed()));
}

ExportWizard *ExportWizard::exportData(QWidget *parent,
                                       ConnectionManager *manager,
                                       const QUuid &connection,
                                       const QString &database,
                                       const QString &schema,
                                       const QList<ObjectRef> &selected)
{
    QList<ObjectRef> objects;
    for (const ObjectInfo &info : manager->objects(connection, database, schema)) {
        const ObjectKind k = info.ref.kind;
        if (k == ObjectKind::Table || k == ObjectKind::View || k == ObjectKind::MaterializedView) {
            objects.append(info.ref);
        }
    }
    // Oggetti selezionati non ancora in cache (per sicurezza).
    for (const ObjectRef &o : selected) {
        if (!objects.contains(o)) {
            objects.append(o);
        }
    }
    auto *wizard = new ExportWizard(manager, connection, database, schema, objects, selected, parent);
    wizard->show();
    return wizard;
}

} // namespace SQLNav::Ui
