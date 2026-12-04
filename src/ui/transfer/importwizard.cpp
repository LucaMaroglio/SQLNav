// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "ui/transfer/importwizard.h"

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
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QSpinBox>
#include <QStackedWidget>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>

using namespace SQLNav::Core;

namespace SQLNav::Ui
{

namespace
{
KConfigGroup importConfig()
{
    return KSharedConfig::openConfig()->group(QStringLiteral("ImportWizard"));
}

QChar firstChar(const QString &text, QChar fallback)
{
    return text.isEmpty() ? fallback : text.front();
}

/// Nome di tabella proposto per un file: il nome senza estensione.
QString baseTableName(const QString &path)
{
    return QFileInfo(path).completeBaseName();
}

bool needsKey(ImportMode mode)
{
    return mode == ImportMode::Update || mode == ImportMode::AppendUpdate || mode == ImportMode::Delete;
}
} // namespace

ImportWizard::ImportWizard(ConnectionManager *manager,
                           const QUuid &connection,
                           const QString &database,
                           const QString &schema,
                           const QList<ObjectRef> &tables,
                           const QString &target,
                           QWidget *parent)
    : TransferWizard(manager, connection, i18n("Import Wizard"), parent)
    , m_database(database)
    , m_schema(schema)
    , m_tables(tables)
    , m_firstTarget(target)
{
    setObjectName(QStringLiteral("import_wizard"));
    setWindowIcon(icon(QStringLiteral("sqlnav-import-wizard")));

    addPage(i18n("Choose File Format"), i18n("Which format is the data to import in?"), createFormatPage());
    addPage(i18n("Choose Files"), i18n("Choose the files to import from: one table for each file."), createFilesPage());
    addPage(i18n("Choose File Options"), i18n("Choose the options that best describe your files."), createFileOptionsPage());
    addPage(i18n("Choose Format Options"), i18n("Rows to read, and how dates and numbers are written in the files."), createRowsPage());
    addPage(i18n("Map Tables"), i18n("Choose the target tables: an existing table, or a new name for a new table."), createTablesPage());
    addPage(i18n("Map Fields"), i18n("The wizard has matched the fields by name: you can change the mapping and the key fields."), createFieldsPage());
    addPage(i18n("Choose Import Mode"), i18n("Choose what to do with the records of the files."), createModePage());
    addRunPage(i18n("Start Import"),
               {i18n("Table:"), i18n("Processed:"), i18n("Added:"), i18n("Updated:"), i18n("Deleted:"), i18n("Errors:"), i18n("Time:")});

    m_clockTimer = new QTimer(this);
    m_clockTimer->setInterval(250);
    connect(m_clockTimer, &QTimer::timeout, this, [this] {
        setCounter(6, formatDuration(m_clock.elapsed()));
    });
    begin();
}

ImportWizard::~ImportWizard() = default;

QWidget *ImportWizard::createFormatPage()
{
    auto *page = new QWidget;
    auto *box = new QGroupBox(i18n("Import Type"));
    auto *boxLayout = new QVBoxLayout(box);
    m_formats = new QButtonGroup(this);
    const QList<std::tuple<DataFormat, QString, const char *>> labels = {
        {DataFormat::Text, i18n("Text file (*.txt)"), "txt"},
        {DataFormat::Csv, i18n("CSV file (*.csv)"), "csv"},
        {DataFormat::Json, i18n("JSON file (*.json, *.jsonl)"), "json"},
        {DataFormat::Xml, i18n("XML file (*.xml)"), "xml"},
        {DataFormat::Xlsx, i18n("Excel workbook (*.xlsx)"), "xlsx"},
    };
    const QString saved = importConfig().readEntry("Format", QStringLiteral("csv"));
    for (const auto &[format, label, id] : labels) {
        auto *radio = new QRadioButton(label);
        radio->setObjectName(QStringLiteral("format_") + QLatin1String(id));
        m_formats->addButton(radio, int(format));
        boxLayout->addWidget(radio);
        radio->setChecked(saved == QLatin1String(id));
    }
    if (m_formats->checkedId() < 0) {
        m_formats->button(int(DataFormat::Csv))->setChecked(true);
    }
    boxLayout->addStretch();
    connect(m_formats, &QButtonGroup::idToggled, this, [this](int id, bool checked) {
        if (!checked || !m_delimiter) {
            return;
        }
        updateFormatStates();
        updateButtons(); // il numero di pagine dipende dal formato
        // Delimitatore tipico del formato.
        const bool text = DataFormat(id) == DataFormat::Text;
        const QString key = text ? QStringLiteral("TextDelimiter") : QStringLiteral("CsvDelimiter");
        const QString fallback = text ? QStringLiteral("\t") : QStringLiteral(",");
        setComboChar(m_delimiter, firstChar(importConfig().readEntry(key, fallback), fallback.front()));
        for (Source &s : m_sources) {
            s.fieldsRead = false;
        }
    });
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(box);
    return page;
}

QWidget *ImportWizard::createFilesPage()
{
    auto *page = new QWidget;
    m_fileList = new QTreeWidget;
    m_fileList->setObjectName(QStringLiteral("import_files"));
    m_fileList->setHeaderLabels({i18n("Import Source")});
    m_fileList->setRootIsDecorated(false);
    m_fileList->setSelectionMode(QAbstractItemView::ExtendedSelection);
    auto *add = new QPushButton(QIcon::fromTheme(QStringLiteral("list-add")), i18n("Add Files…"));
    auto *remove = new QPushButton(QIcon::fromTheme(QStringLiteral("list-remove")), i18n("Remove"));
    remove->setEnabled(false);
    connect(add, &QPushButton::clicked, this, [this] {
        const QString dir = importConfig().readEntry("LastDirectory", QDir::homePath());
        const QStringList paths = QFileDialog::getOpenFileNames(this,
                                                                i18n("Import Wizard"),
                                                                dir,
                                                                i18n("Data files (*.txt *.csv *.tsv *.json *.jsonl *.xml *.xlsx);;All files (*)"));
        for (const QString &p : paths) {
            addFile(p);
        }
        if (!paths.isEmpty()) {
            KConfigGroup config = importConfig();
            config.writeEntry("LastDirectory", QFileInfo(paths.first()).absolutePath());
        }
    });
    connect(remove, &QPushButton::clicked, this, [this] {
        const QList<QTreeWidgetItem *> items = m_fileList->selectedItems();
        QList<int> rows;
        for (QTreeWidgetItem *item : items) {
            rows.append(m_fileList->indexOfTopLevelItem(item));
        }
        std::sort(rows.begin(), rows.end(), std::greater<int>());
        for (int r : rows) {
            delete m_fileList->takeTopLevelItem(r);
            m_sources.removeAt(r);
        }
        updateButtons();
    });
    connect(m_fileList, &QTreeWidget::itemSelectionChanged, this, [this, remove] {
        remove->setEnabled(!m_fileList->selectedItems().isEmpty());
    });
    m_encoding = new QComboBox;
    m_encoding->setObjectName(QStringLiteral("import_encoding"));
    fillEncodings(m_encoding, importConfig().readEntry("Encoding", QStringLiteral("UTF-8")));
    connect(m_encoding, &QComboBox::currentIndexChanged, this, [this] {
        for (Source &s : m_sources) {
            s.fieldsRead = false;
        }
    });
    auto *buttons = new QHBoxLayout;
    buttons->addWidget(add);
    buttons->addWidget(remove);
    buttons->addStretch();
    auto *form = new QFormLayout;
    form->addRow(i18n("Encoding:"), m_encoding);
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(m_fileList, 1);
    layout->addLayout(buttons);
    layout->addLayout(form);
    return page;
}

QWidget *ImportWizard::createFileOptionsPage()
{
    const KConfigGroup config = importConfig();
    auto *page = new QWidget;
    m_delimiter = new QComboBox;
    m_delimiter->setObjectName(QStringLiteral("opt_delimiter"));
    const bool text = format() == DataFormat::Text;
    const QString fallback = text ? QStringLiteral("\t") : QStringLiteral(",");
    fillDelimiters(m_delimiter, firstChar(config.readEntry(text ? "TextDelimiter" : "CsvDelimiter", fallback), fallback.front()));
    m_quote = new QComboBox;
    m_quote->setObjectName(QStringLiteral("opt_quote"));
    fillQuotes(m_quote, firstChar(config.readEntry("Quote", QStringLiteral("\"")), QLatin1Char('"')));
    m_nullText = new QLineEdit(config.readEntry("NullText", QString()));
    m_nullText->setObjectName(QStringLiteral("opt_null_text"));
    m_nullText->setPlaceholderText(i18n("Empty field"));
    m_nullText->setToolTip(i18n("Text that stands for NULL, without quotes. Empty: an empty field is NULL and \"\" is an empty string."));
    for (QWidget *w : std::initializer_list<QWidget *>{m_delimiter, m_quote}) {
        connect(qobject_cast<QComboBox *>(w), &QComboBox::currentIndexChanged, this, [this] {
            for (Source &s : m_sources) {
                s.fieldsRead = false;
            }
        });
    }
    const auto invalidate = [this] {
        for (Source &s : m_sources) {
            s.fieldsRead = false;
        }
    };
    auto *delimited = new QWidget;
    auto *form = new QFormLayout(delimited);
    form->setContentsMargins(0, 0, 0, 0);
    form->addRow(i18n("Record delimiter:"), new QLabel(i18n("Automatic (LF, CRLF or CR)")));
    form->addRow(i18n("Field delimiter:"), m_delimiter);
    form->addRow(i18n("Text qualifier:"), m_quote);
    form->addRow(i18n("NULL text:"), m_nullText);

    // XML: elemento che contiene un record; vuoto = i figli dell'elemento radice.
    auto *xml = new QWidget;
    m_xmlRowTag = new QLineEdit(config.readEntry("XmlRowTag", QString()));
    m_xmlRowTag->setObjectName(QStringLiteral("opt_xml_row_tag"));
    m_xmlRowTag->setPlaceholderText(i18n("Children of the root element"));
    m_xmlRowTag->setToolTip(i18n("Name of the element that holds one record, for example RECORD. Empty: every child of the root element is a record."));
    m_xmlAttributes = new QCheckBox(i18n("Read attributes as fields"));
    m_xmlAttributes->setObjectName(QStringLiteral("opt_xml_attributes"));
    m_xmlAttributes->setChecked(config.readEntry("XmlAttributes", false));
    connect(m_xmlRowTag, &QLineEdit::textChanged, this, invalidate);
    connect(m_xmlAttributes, &QCheckBox::toggled, this, invalidate);
    auto *xmlForm = new QFormLayout(xml);
    xmlForm->setContentsMargins(0, 0, 0, 0);
    xmlForm->addRow(i18n("Record element:"), m_xmlRowTag);
    xmlForm->addRow(QString(), m_xmlAttributes);
    xmlForm->addRow(QString(), new QLabel(i18n("Each child element of a record is a field; an element marked xsi:nil=\"true\" is NULL.")));

    // XLSX: foglio da leggere.
    auto *xlsx = new QWidget;
    m_sheet = new QComboBox;
    m_sheet->setObjectName(QStringLiteral("opt_sheet"));
    m_sheet->setMinimumContentsLength(24);
    connect(m_sheet, &QComboBox::currentIndexChanged, this, invalidate);
    m_sheetError = new QLabel;
    m_sheetError->setWordWrap(true);
    auto *xlsxForm = new QFormLayout(xlsx);
    xlsxForm->setContentsMargins(0, 0, 0, 0);
    xlsxForm->addRow(i18n("Sheet:"), m_sheet);
    xlsxForm->addRow(QString(), m_sheetError);

    m_fileOptions = new QStackedWidget;
    m_fileOptions->addWidget(delimited);
    m_fileOptions->addWidget(xml);
    m_fileOptions->addWidget(xlsx);
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(m_fileOptions);
    layout->addStretch();
    return page;
}

void ImportWizard::updateFormatStates()
{
    const DataFormat f = format();
    if (m_fileOptions) {
        m_fileOptions->setCurrentIndex(f == DataFormat::Xml ? 1 : f == DataFormat::Xlsx ? 2 : 0);
    }
    if (m_encoding) {
        m_encoding->setEnabled(f != DataFormat::Xlsx); // XLSX è sempre UTF-8
    }
    if (m_valuesBox) {
        // Le celle di XLSX hanno già il loro tipo: date e numeri non si interpretano.
        m_valuesBox->setEnabled(f != DataFormat::Xlsx);
    }
}

void ImportWizard::fillSheets()
{
    // Fogli del primo file; gli altri file usano lo stesso nome, se c'è.
    const QString current = m_sheet->currentIndex() > 0 ? m_sheet->currentText() : importConfig().readEntry("Sheet", QString());
    const QSignalBlocker block(m_sheet);
    m_sheet->clear();
    m_sheet->addItem(i18n("First sheet"));
    m_sheetError->clear();
    if (!m_sources.isEmpty()) {
        QString error;
        const QStringList sheets = DataReader::sheets(m_sources.first().path, &error);
        m_sheet->addItems(sheets);
        if (!error.isEmpty()) {
            m_sheetError->setText(error);
        }
    }
    m_sheet->setCurrentIndex(std::max(0, m_sheet->findText(current)));
    for (Source &s : m_sources) {
        s.fieldsRead = false;
    }
}

QWidget *ImportWizard::createRowsPage()
{
    const KConfigGroup config = importConfig();
    auto *page = new QWidget;
    m_hasFieldNames = new QCheckBox(i18n("Field name row:"));
    m_hasFieldNames->setObjectName(QStringLiteral("opt_has_field_names"));
    m_hasFieldNames->setChecked(config.readEntry("FieldNameRow", 1) > 0);
    m_fieldNameRow = new QSpinBox;
    m_fieldNameRow->setObjectName(QStringLiteral("opt_field_name_row"));
    m_fieldNameRow->setRange(1, 1000000);
    m_fieldNameRow->setValue(std::max(1, config.readEntry("FieldNameRow", 1)));
    m_fieldNameRow->setEnabled(m_hasFieldNames->isChecked());
    m_firstDataRow = new QSpinBox;
    m_firstDataRow->setObjectName(QStringLiteral("opt_first_data_row"));
    m_firstDataRow->setRange(1, 100000000);
    m_firstDataRow->setValue(std::max(1, config.readEntry("FirstDataRow", 2)));
    m_lastDataRow = new QSpinBox;
    m_lastDataRow->setObjectName(QStringLiteral("opt_last_data_row"));
    m_lastDataRow->setRange(0, 100000000);
    m_lastDataRow->setSpecialValueText(i18n("End of file"));
    m_lastDataRow->setValue(0);
    // La riga dei dati segue quella dei nomi.
    connect(m_hasFieldNames, &QCheckBox::toggled, this, [this](bool on) {
        m_fieldNameRow->setEnabled(on);
        m_firstDataRow->setValue(on ? m_fieldNameRow->value() + 1 : 1);
        for (Source &s : m_sources) {
            s.fieldsRead = false;
        }
    });
    connect(m_fieldNameRow, &QSpinBox::valueChanged, this, [this](int row) {
        if (m_firstDataRow->value() <= row) {
            m_firstDataRow->setValue(row + 1);
        }
        for (Source &s : m_sources) {
            s.fieldsRead = false;
        }
    });
    auto *rowsForm = new QFormLayout;
    auto *nameRow = new QHBoxLayout;
    nameRow->addWidget(new QLabel(i18n("Row")));
    nameRow->addWidget(m_fieldNameRow);
    nameRow->addStretch();
    rowsForm->addRow(m_hasFieldNames, nameRow);
    auto *dataRow = new QHBoxLayout;
    dataRow->addWidget(new QLabel(i18n("Row")));
    dataRow->addWidget(m_firstDataRow);
    dataRow->addWidget(new QLabel(QStringLiteral("~")));
    dataRow->addWidget(new QLabel(i18n("Row")));
    dataRow->addWidget(m_lastDataRow);
    dataRow->addStretch();
    rowsForm->addRow(i18n("Data rows:"), dataRow);

    auto *box = new QGroupBox(i18n("Dates, Times and Numbers"));
    m_valuesBox = box;
    m_dateOrder = new QComboBox;
    m_dateOrder->setObjectName(QStringLiteral("opt_date_order"));
    m_dateOrder->addItem(i18nc("@item date order", "YMD"), int(DateOrder::YMD));
    m_dateOrder->addItem(i18nc("@item date order", "DMY"), int(DateOrder::DMY));
    m_dateOrder->addItem(i18nc("@item date order", "MDY"), int(DateOrder::MDY));
    m_dateOrder->setCurrentIndex(std::max(0, m_dateOrder->findData(config.readEntry("DateOrder", 0))));
    m_fourDigitYears = new QCheckBox(i18n("Four digit years"));
    m_fourDigitYears->setObjectName(QStringLiteral("opt_four_digit_years"));
    m_fourDigitYears->setChecked(config.readEntry("FourDigitYears", true));
    m_dateDelimiter = new QLineEdit(config.readEntry("DateDelimiter", QStringLiteral("-")));
    m_dateDelimiter->setObjectName(QStringLiteral("opt_date_delimiter"));
    m_timeDelimiter = new QLineEdit(config.readEntry("TimeDelimiter", QStringLiteral(":")));
    m_timeDelimiter->setObjectName(QStringLiteral("opt_time_delimiter"));
    m_decimalSymbol = new QLineEdit(config.readEntry("DecimalSymbol", QStringLiteral(".")));
    m_decimalSymbol->setObjectName(QStringLiteral("opt_decimal_symbol"));
    m_thousandSeparator = new QLineEdit(config.readEntry("ThousandSeparator", QString()));
    m_thousandSeparator->setObjectName(QStringLiteral("opt_thousand_separator"));
    for (QLineEdit *e : {m_dateDelimiter, m_timeDelimiter, m_decimalSymbol, m_thousandSeparator}) {
        e->setMaxLength(3);
        e->setMaximumWidth(fontMetrics().horizontalAdvance(QStringLiteral("MMMMMM")));
    }
    auto *dates = new QFormLayout;
    dates->addRow(i18n("Date format:"), m_dateOrder);
    dates->addRow(QString(), m_fourDigitYears);
    dates->addRow(i18n("Date delimiter:"), m_dateDelimiter);
    dates->addRow(i18n("Time delimiter:"), m_timeDelimiter);
    auto *numbers = new QFormLayout;
    numbers->addRow(i18n("Decimal symbol:"), m_decimalSymbol);
    numbers->addRow(i18n("Thousand separator:"), m_thousandSeparator);
    auto *boxLayout = new QHBoxLayout(box);
    boxLayout->addLayout(dates);
    boxLayout->addSpacing(24);
    boxLayout->addLayout(numbers);
    boxLayout->addStretch();

    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addLayout(rowsForm);
    layout->addWidget(box);
    layout->addStretch();
    return page;
}

QWidget *ImportWizard::createTablesPage()
{
    auto *page = new QWidget;
    m_tableMap = new QTreeWidget;
    m_tableMap->setObjectName(QStringLiteral("import_tables"));
    m_tableMap->setHeaderLabels({i18n("Source File"), i18n("Target Table"), i18n("New")});
    m_tableMap->setRootIsDecorated(false);
    m_tableMap->header()->resizeSection(0, 220);
    m_tableMap->header()->resizeSection(1, 280);
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(m_tableMap);
    return page;
}

QWidget *ImportWizard::createFieldsPage()
{
    auto *page = new QWidget;
    m_mappingFor = new QComboBox;
    m_mappingFor->setObjectName(QStringLiteral("import_mapping_for"));
    connect(m_mappingFor, &QComboBox::currentIndexChanged, this, [this] {
        storeMapping();
        showMapping();
    });
    m_fieldMap = new QTreeWidget;
    m_fieldMap->setObjectName(QStringLiteral("import_fields"));
    m_fieldMap->setHeaderLabels({i18n("Source Field"), i18n("Target Field"), i18n("Primary Key")});
    m_fieldMap->setRootIsDecorated(false);
    m_fieldMap->header()->resizeSection(0, 220);
    m_fieldMap->header()->resizeSection(1, 260);
    connect(m_fieldMap, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem *, int column) {
        if (column == 2) {
            storeMapping();
            updateButtons();
        }
    });
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(m_mappingFor);
    layout->addWidget(m_fieldMap, 1);
    return page;
}

QWidget *ImportWizard::createModePage()
{
    auto *page = new QWidget;
    auto *box = new QGroupBox(i18n("Import Mode"));
    auto *boxLayout = new QVBoxLayout(box);
    m_modes = new QButtonGroup(this);
    const QList<std::tuple<ImportMode, QString, const char *>> modes = {
        {ImportMode::Append, i18n("Append: add the records to the target table"), "mode_append"},
        {ImportMode::Update, i18n("Update: update the records of the target that match records of the source"), "mode_update"},
        {ImportMode::AppendUpdate, i18n("Append/Update: update the record if it exists in the target, otherwise add it"), "mode_append_update"},
        {ImportMode::Delete, i18n("Delete: delete the records of the target that match records of the source"), "mode_delete"},
        {ImportMode::Copy, i18n("Copy: delete all the records of the target, then add those of the source"), "mode_copy"},
    };
    for (const auto &[mode, label, name] : modes) {
        auto *radio = new QRadioButton(label);
        radio->setObjectName(QString::fromLatin1(name));
        m_modes->addButton(radio, int(mode));
        boxLayout->addWidget(radio);
    }
    // La modalità non si ricorda: Append è la sola senza effetti sui dati esistenti.
    m_modes->button(int(ImportMode::Append))->setChecked(true);
    connect(m_modes, &QButtonGroup::idToggled, this, [this] {
        updateButtons();
    });
    m_continueOnError = new QCheckBox(i18n("Continue on error"));
    m_continueOnError->setObjectName(QStringLiteral("opt_continue"));
    m_continueOnError->setToolTip(i18n("Records rejected by the server are counted and skipped. Otherwise the first error cancels the import of the table."));
    m_continueOnError->setChecked(importConfig().readEntry("ContinueOnError", false));
    auto *note = new QLabel(i18n("Each table is imported in a single transaction: if the import fails or is stopped, the table stays as it was."));
    note->setWordWrap(true);
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(box);
    layout->addWidget(m_continueOnError);
    layout->addWidget(note);
    layout->addStretch();
    return page;
}

void ImportWizard::setFormat(DataFormat format)
{
    if (QAbstractButton *b = m_formats->button(int(format))) {
        b->setChecked(true);
    }
}

DataFormat ImportWizard::format() const
{
    return m_formats->checkedId() < 0 ? DataFormat::Csv : DataFormat(m_formats->checkedId());
}

void ImportWizard::addFile(const QString &path)
{
    const QString absolute = QFileInfo(path).absoluteFilePath();
    for (const Source &s : std::as_const(m_sources)) {
        if (s.path == absolute) {
            return;
        }
    }
    Source s;
    s.path = absolute;
    s.target = m_sources.isEmpty() && !m_firstTarget.isEmpty() ? m_firstTarget : baseTableName(absolute);
    // Tabella esistente con lo stesso nome (maiuscole/minuscole a parte).
    for (const ObjectRef &t : std::as_const(m_tables)) {
        if (t.name.compare(s.target, Qt::CaseInsensitive) == 0) {
            s.target = t.name;
        }
    }
    m_sources.append(s);
    auto *item = new QTreeWidgetItem(m_fileList);
    item->setText(0, QDir::toNativeSeparators(absolute));
    item->setToolTip(0, item->text(0));
    updateButtons();
}

QStringList ImportWizard::files() const
{
    QStringList out;
    for (const Source &s : m_sources) {
        out.append(s.path);
    }
    return out;
}

void ImportWizard::setTarget(int file, const QString &table)
{
    if (file < 0 || file >= m_sources.size()) {
        return;
    }
    m_sources[file].target = table.trimmed();
    if (auto *combo = qobject_cast<QComboBox *>(m_tableMap->itemWidget(m_tableMap->topLevelItem(file), 1))) {
        const QSignalBlocker block(combo);
        combo->setCurrentText(table.trimmed());
    }
    if (QTreeWidgetItem *item = m_tableMap->topLevelItem(file)) {
        item->setText(2, tableExists(table.trimmed()) ? QString() : i18nc("@item new table", "Yes"));
    }
    updateButtons();
}

QString ImportWizard::target(int file) const
{
    return m_sources.value(file).target;
}

bool ImportWizard::isNewTable(int file) const
{
    return !tableExists(target(file));
}

bool ImportWizard::tableExists(const QString &table) const
{
    for (const ObjectRef &t : m_tables) {
        if (t.name == table) {
            return true;
        }
    }
    return false;
}

ObjectRef ImportWizard::tableRef(const QString &name) const
{
    ObjectRef r;
    r.database = m_database;
    r.schema = m_schema;
    r.kind = ObjectKind::Table;
    r.name = name;
    return r;
}

void ImportWizard::fillTables()
{
    m_tableMap->clear();
    for (int i = 0; i < m_sources.size(); ++i) {
        const Source &s = m_sources.at(i);
        auto *item = new QTreeWidgetItem(m_tableMap);
        item->setText(0, QFileInfo(s.path).fileName());
        item->setToolTip(0, QDir::toNativeSeparators(s.path));
        item->setText(2, tableExists(s.target) ? QString() : i18nc("@item new table", "Yes"));
        auto *combo = new QComboBox;
        combo->setEditable(true);
        combo->setInsertPolicy(QComboBox::NoInsert);
        for (const ObjectRef &t : std::as_const(m_tables)) {
            combo->addItem(icon(QStringLiteral("sqlnav-table")), t.name);
        }
        combo->setCurrentText(s.target);
        connect(combo, &QComboBox::currentTextChanged, this, [this, i](const QString &text) {
            if (i < m_sources.size()) {
                m_sources[i].target = text.trimmed();
                m_tableMap->topLevelItem(i)->setText(2, tableExists(text.trimmed()) ? QString() : i18nc("@item new table", "Yes"));
            }
            updateButtons();
        });
        m_tableMap->setItemWidget(item, 1, combo);
    }
}

void ImportWizard::readFields(Source &source)
{
    if (source.fieldsRead) {
        return;
    }
    DataImportOptions o = options();
    QStringList fields;
    QString error;
    source.fieldsError.clear();
    if (!DataReader::preview(source.path, o.readOptions(), 1, &fields, nullptr, &error)) {
        source.fieldsError = error;
        fields.clear();
    }
    if (fields != source.fields) {
        source.fields = fields;
        source.mapped = false;
    }
    source.fieldsRead = true;
}

void ImportWizard::loadColumns(const QString &table)
{
    if (!m_manager || !tableExists(table) || m_columns.contains(table)) {
        return;
    }
    m_columns[table].loading = true;
    const Engine engine = m_manager->engine(m_connection);
    const ObjectRef ref = tableRef(table);
    auto result = std::make_shared<QList<ColumnInfo>>();
    m_manager->run(
        m_connection,
        m_database,
        this,
        [engine, ref, result](Connection *connection, DbError *error) {
            if (connection) {
                *result = Catalog::create(engine)->columns(connection, ref, error);
            }
        },
        [this, table, result](const DbError &error) {
            TableColumns &t = m_columns[table];
            t.loading = false;
            t.error = error.isEmpty() ? QString() : error.message;
            for (const ColumnInfo &c : std::as_const(*result)) {
                t.columns.append(c.name);
                if (c.primaryKey) {
                    t.primaryKey.append(c.name);
                }
            }
            for (Source &s : m_sources) {
                if (s.target == table) {
                    s.mapped = false;
                    proposeMapping(s);
                }
            }
            if (currentPage() == FieldsPage) {
                showMapping();
            }
            updateButtons();
        });
}

void ImportWizard::proposeMapping(Source &source)
{
    if (source.mapped && source.mappedTable == source.target) {
        return;
    }
    source.mapping.clear();
    source.keys.clear();
    if (tableExists(source.target)) {
        const TableColumns &t = m_columns.value(source.target);
        if (t.loading) {
            return;
        }
        for (const FieldMapping &m : DataImporter::mapByName(source.fields, t.columns)) {
            source.mapping.insert(m.source, m.target);
        }
        source.keys = t.primaryKey;
    } else {
        // Tabella nuova: le colonne si chiamano come i campi.
        for (const QString &f : std::as_const(source.fields)) {
            source.mapping.insert(f, f);
        }
    }
    source.mapped = true;
    source.mappedTable = source.target;
}

void ImportWizard::showMapping()
{
    m_shownMapping = m_mappingFor->currentIndex();
    m_fieldMap->clear();
    if (m_shownMapping < 0 || m_shownMapping >= m_sources.size()) {
        return;
    }
    Source &s = m_sources[m_shownMapping];
    readFields(s);
    const bool exists = tableExists(s.target);
    if (exists) {
        loadColumns(s.target);
    }
    proposeMapping(s);
    const TableColumns columns = m_columns.value(s.target);
    if (!s.fieldsError.isEmpty() || (exists && (columns.loading || !columns.error.isEmpty()))) {
        auto *item = new QTreeWidgetItem(m_fieldMap);
        item->setText(0, !s.fieldsError.isEmpty() ? s.fieldsError : columns.loading ? i18n("Loading fields…") : columns.error);
        item->setFirstColumnSpanned(true);
        updateButtons();
        return;
    }
    const QSignalBlocker block(m_fieldMap);
    for (const QString &field : std::as_const(s.fields)) {
        auto *item = new QTreeWidgetItem(m_fieldMap);
        item->setText(0, field);
        const QString target = s.mapping.value(field);
        auto *combo = new QComboBox;
        combo->setObjectName(QStringLiteral("target_") + field);
        if (exists) {
            // Colonne della tabella; la voce vuota = campo non importato.
            combo->addItem(QString());
            combo->addItems(columns.columns);
            combo->setCurrentIndex(std::max(0, combo->findText(target)));
        } else {
            combo->setEditable(true);
            combo->addItem(field);
            combo->setCurrentText(target);
            combo->lineEdit()->setPlaceholderText(i18n("Not imported"));
        }
        connect(combo, &QComboBox::currentTextChanged, this, [this] {
            storeMapping();
            updateButtons();
        });
        m_fieldMap->setItemWidget(item, 1, combo);
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
        item->setCheckState(2, !target.isEmpty() && s.keys.contains(target) ? Qt::Checked : Qt::Unchecked);
    }
    updateButtons();
}

void ImportWizard::storeMapping()
{
    if (m_shownMapping < 0 || m_shownMapping >= m_sources.size()) {
        return;
    }
    Source &s = m_sources[m_shownMapping];
    if (!s.mapped || m_fieldMap->topLevelItemCount() != s.fields.size()) {
        return;
    }
    s.mapping.clear();
    s.keys.clear();
    for (int i = 0; i < m_fieldMap->topLevelItemCount(); ++i) {
        QTreeWidgetItem *item = m_fieldMap->topLevelItem(i);
        auto *combo = qobject_cast<QComboBox *>(m_fieldMap->itemWidget(item, 1));
        const QString target = combo ? combo->currentText().trimmed() : QString();
        s.mapping.insert(item->text(0), target);
        if (!target.isEmpty() && item->checkState(2) == Qt::Checked && !s.keys.contains(target)) {
            s.keys.append(target);
        }
    }
}

QList<FieldMapping> ImportWizard::mapping(int file) const
{
    QList<FieldMapping> out;
    const Source s = m_sources.value(file);
    for (const QString &field : s.fields) {
        const QString target = s.mapping.value(field);
        if (!target.isEmpty()) {
            out.append({field, target});
        }
    }
    return out;
}

QStringList ImportWizard::keys(int file) const
{
    return m_sources.value(file).keys;
}

void ImportWizard::setMapping(int file, const QString &source, const QString &target)
{
    if (file < 0 || file >= m_sources.size()) {
        return;
    }
    if (m_shownMapping == file) {
        for (int i = 0; i < m_fieldMap->topLevelItemCount(); ++i) {
            QTreeWidgetItem *item = m_fieldMap->topLevelItem(i);
            if (item->text(0) == source) {
                if (auto *combo = qobject_cast<QComboBox *>(m_fieldMap->itemWidget(item, 1))) {
                    combo->setCurrentText(target);
                }
            }
        }
    }
    m_sources[file].mapping.insert(source, target);
}

void ImportWizard::setKey(int file, const QString &target, bool key)
{
    if (file < 0 || file >= m_sources.size()) {
        return;
    }
    if (m_shownMapping == file) {
        for (int i = 0; i < m_fieldMap->topLevelItemCount(); ++i) {
            QTreeWidgetItem *item = m_fieldMap->topLevelItem(i);
            auto *combo = qobject_cast<QComboBox *>(m_fieldMap->itemWidget(item, 1));
            if (combo && combo->currentText() == target) {
                item->setCheckState(2, key ? Qt::Checked : Qt::Unchecked);
            }
        }
    }
    QStringList &keys = m_sources[file].keys;
    keys.removeAll(target);
    if (key) {
        keys.append(target);
    }
}

void ImportWizard::setMode(ImportMode mode)
{
    if (QAbstractButton *b = m_modes->button(int(mode))) {
        b->setChecked(true);
    }
}

QWidget *ImportWizard::optionWidget(const QString &objectName) const
{
    return findChild<QWidget *>(objectName);
}

DataImportOptions ImportWizard::options() const
{
    DataImportOptions o;
    o.format = format();
    o.csv.delimiter = comboChar(m_delimiter);
    o.csv.quote = comboChar(m_quote);
    o.csv.nullText = m_nullText->text();
    o.csv.encoding = m_encoding->currentText();
    o.xmlRowTag = m_xmlRowTag->text().trimmed();
    o.xmlAttributes = m_xmlAttributes->isChecked();
    o.sheet = m_sheet->currentIndex() > 0 ? m_sheet->currentText() : QString();
    o.rows.fieldNameRow = m_hasFieldNames->isChecked() ? m_fieldNameRow->value() : 0;
    o.rows.firstDataRow = m_firstDataRow->value();
    o.rows.lastDataRow = m_lastDataRow->value();
    o.values.dateOrder = DateOrder(m_dateOrder->currentData().toInt());
    o.values.fourDigitYears = m_fourDigitYears->isChecked();
    o.values.dateDelimiter = m_dateDelimiter->text();
    o.values.timeDelimiter = m_timeDelimiter->text();
    o.values.decimalSymbol = m_decimalSymbol->text().isEmpty() ? QStringLiteral(".") : m_decimalSymbol->text();
    o.values.thousandSeparator = m_thousandSeparator->text();
    o.mode = m_modes->checkedId() < 0 ? ImportMode::Append : ImportMode(m_modes->checkedId());
    o.continueOnError = m_continueOnError->isChecked();
    return o;
}

bool ImportWizard::isPageSkipped(int page) const
{
    // JSON: niente opzioni del file; JSON e XML: niente righe o formati di
    // date e numeri (i campi hanno un nome, i valori sono testo).
    const DataFormat f = format();
    return (page == FileOptionsPage && f == DataFormat::Json) || (page == RowsPage && (f == DataFormat::Json || f == DataFormat::Xml));
}

bool ImportWizard::canContinue(int page) const
{
    switch (page) {
    case FilesPage:
        return !m_sources.isEmpty();
    case TablesPage:
        return std::all_of(m_sources.cbegin(), m_sources.cend(), [](const Source &s) {
            return !s.target.isEmpty();
        });
    case FieldsPage:
    case ModePage:
    case RunPage: {
        if (m_sources.isEmpty()) {
            return false;
        }
        const ImportMode mode = m_modes->checkedId() < 0 ? ImportMode::Append : ImportMode(m_modes->checkedId());
        for (int i = 0; i < m_sources.size(); ++i) {
            const Source &s = m_sources.at(i);
            if (!s.mapped || !s.fieldsError.isEmpty() || mapping(i).isEmpty()) {
                return false;
            }
            if (page != FieldsPage && needsKey(mode) && s.keys.isEmpty()) {
                return false;
            }
        }
        return true;
    }
    default:
        return true;
    }
}

bool ImportWizard::validatePage(int page)
{
    if (page == RowsPage && m_lastDataRow->value() > 0 && m_lastDataRow->value() < m_firstDataRow->value()) {
        KMessageBox::error(this, i18n("The last data row comes before the first one."));
        return false;
    }
    if (page == TablesPage) {
        // Due file sulla stessa tabella nuova non si possono creare due volte.
        QStringList created;
        for (const Source &s : std::as_const(m_sources)) {
            if (!tableExists(s.target)) {
                if (created.contains(s.target, Qt::CaseInsensitive)) {
                    KMessageBox::error(this, i18n("Two files would create the same new table %1.", s.target));
                    return false;
                }
                created.append(s.target);
            }
        }
    }
    if (page == FieldsPage) {
        storeMapping();
        // Mappature di file non ancora mostrati: si propongono ora.
        for (Source &s : m_sources) {
            readFields(s);
            if (tableExists(s.target) && m_columns.value(s.target).loading) {
                return false;
            }
            proposeMapping(s);
        }
        for (int i = 0; i < m_sources.size(); ++i) {
            QStringList targets;
            for (const FieldMapping &m : mapping(i)) {
                if (targets.contains(m.target, Qt::CaseInsensitive)) {
                    KMessageBox::error(this, i18n("%1: two fields are imported into the column %2.", QFileInfo(m_sources.at(i).path).fileName(), m.target));
                    return false;
                }
                targets.append(m.target);
            }
        }
    }
    if (page == ModePage) {
        const ImportMode mode = options().mode;
        if (needsKey(mode)) {
            for (int i = 0; i < m_sources.size(); ++i) {
                if (m_sources.at(i).keys.isEmpty()) {
                    KMessageBox::error(this,
                                       i18n("%1: choose the key fields (Primary Key) in the field mapping: this mode looks for the records by key.",
                                            QFileInfo(m_sources.at(i).path).fileName()));
                    return false;
                }
            }
        }
    }
    return true;
}

void ImportWizard::pageShown(int page)
{
    switch (page) {
    case FileOptionsPage:
        updateFormatStates();
        if (format() == DataFormat::Xlsx) {
            fillSheets();
        }
        break;
    case RowsPage:
        updateFormatStates();
        break;
    case TablesPage:
        fillTables();
        break;
    case FieldsPage: {
        for (Source &s : m_sources) {
            readFields(s);
            if (tableExists(s.target)) {
                loadColumns(s.target);
            }
            proposeMapping(s);
        }
        const int current = std::max(0, m_mappingFor->currentIndex());
        const QSignalBlocker block(m_mappingFor);
        m_mappingFor->clear();
        for (const Source &s : std::as_const(m_sources)) {
            m_mappingFor->addItem(icon(QStringLiteral("sqlnav-table")), QStringLiteral("%1 ← %2").arg(s.target, QFileInfo(s.path).fileName()));
        }
        m_mappingFor->setCurrentIndex(std::min(current, int(m_sources.size()) - 1));
        showMapping();
        break;
    }
    case RunPage:
        setCounter(0, QStringLiteral("0 / %1").arg(m_sources.size()));
        break;
    default:
        break;
    }
}

void ImportWizard::saveSettings() const
{
    KConfigGroup config = importConfig();
    const DataFormat f = format();
    for (QAbstractButton *b : m_formats->buttons()) {
        if (b->isChecked()) {
            config.writeEntry("Format", b->objectName().mid(QStringLiteral("format_").size()));
        }
    }
    config.writeEntry("Encoding", m_encoding->currentText());
    if (isDelimited(f)) {
        config.writeEntry(f == DataFormat::Text ? "TextDelimiter" : "CsvDelimiter", QString(comboChar(m_delimiter)));
    }
    config.writeEntry("Quote", QString(comboChar(m_quote)));
    config.writeEntry("NullText", m_nullText->text());
    config.writeEntry("XmlRowTag", m_xmlRowTag->text().trimmed());
    config.writeEntry("XmlAttributes", m_xmlAttributes->isChecked());
    if (f == DataFormat::Xlsx) {
        config.writeEntry("Sheet", m_sheet->currentIndex() > 0 ? m_sheet->currentText() : QString());
    }
    config.writeEntry("FieldNameRow", m_hasFieldNames->isChecked() ? m_fieldNameRow->value() : 0);
    config.writeEntry("FirstDataRow", m_firstDataRow->value());
    config.writeEntry("DateOrder", m_dateOrder->currentData().toInt());
    config.writeEntry("FourDigitYears", m_fourDigitYears->isChecked());
    config.writeEntry("DateDelimiter", m_dateDelimiter->text());
    config.writeEntry("TimeDelimiter", m_timeDelimiter->text());
    config.writeEntry("DecimalSymbol", m_decimalSymbol->text());
    config.writeEntry("ThousandSeparator", m_thousandSeparator->text());
    config.writeEntry("ContinueOnError", m_continueOnError->isChecked());
}

void ImportWizard::startTransfer()
{
    storeMapping();
    const DataImportOptions base = options();
    struct Job {
        DataImportOptions options;
        QString path;
        QString label;
    };
    QList<Job> jobs;
    QStringList replaced;
    for (int i = 0; i < m_sources.size(); ++i) {
        const Source &s = m_sources.at(i);
        Job job;
        job.options = base;
        job.options.table = tableRef(s.target);
        job.options.createTable = !tableExists(s.target);
        job.options.mapping = mapping(i);
        job.options.keyColumns = s.keys;
        job.path = s.path;
        job.label = QStringLiteral("%1 ← %2").arg(s.target, QFileInfo(s.path).fileName());
        if (!job.options.createTable && (base.mode == ImportMode::Copy || base.mode == ImportMode::Delete)) {
            replaced.append(s.target);
        }
        jobs.append(job);
    }
    if (jobs.isEmpty()) {
        return;
    }
    // Modalità che eliminano record: conferma esplicita.
    if (!replaced.isEmpty()) {
        const QString question = base.mode == ImportMode::Copy
            ? i18np("All the records of this table will be deleted and replaced with those of the file:",
                    "All the records of these %1 tables will be deleted and replaced with those of the files:",
                    replaced.size())
            : i18np("The records of this table that match the file will be deleted:",
                    "The records of these %1 tables that match the files will be deleted:",
                    replaced.size());
        if (KMessageBox::warningContinueCancelList(this,
                                                   question,
                                                   replaced,
                                                   i18n("Import Wizard"),
                                                   KGuiItem(i18n("Delete Records"), QStringLiteral("edit-delete")),
                                                   KStandardGuiItem::cancel(),
                                                   QString(),
                                                   KMessageBox::Dangerous)
            != KMessageBox::Continue) {
            return;
        }
    }
    saveSettings();
    for (int c = 1; c <= 5; ++c) {
        setCounter(c, QStringLiteral("0"));
    }
    setCounter(0, QStringLiteral("0 / %1").arg(jobs.size()));
    m_created.clear();
    m_clock.start();
    m_clockTimer->start();
    appendLog(i18np("Import started: %1 file.", "Import started: %1 files.", jobs.size()));
    const bool continueOnError = base.continueOnError;

    runJob(m_database, [jobs, continueOnError](Connection *connection, const Post &post, const std::atomic_bool *stop, QString *fatal) {
        DataImportStatus total;
        int failed = 0;
        auto show = [post](const DataImportStatus &s) {
            post([s](TransferWizard *w) {
                auto *self = static_cast<ImportWizard *>(w);
                self->setCounter(1, QLocale().toString(s.read));
                self->setCounter(2, QLocale().toString(s.inserted));
                self->setCounter(3, QLocale().toString(s.updated));
                self->setCounter(4, QLocale().toString(s.deleted));
                self->setCounter(5, QLocale().toString(s.errors));
            });
        };
        for (int i = 0; i < jobs.size(); ++i) {
            if (stop && *stop) {
                *fatal = i18n("Stopped.");
                return false;
            }
            const Job &job = jobs.at(i);
            post([i, n = jobs.size(), label = job.label, created = job.options.createTable](TransferWizard *w) {
                auto *self = static_cast<ImportWizard *>(w);
                self->setCounter(0, QStringLiteral("%1 / %2").arg(i + 1).arg(n));
                self->appendLog(created ? i18n("Importing %1 (new table)…", label) : i18n("Importing %1…", label));
            });
            DataImporter importer;
            const DataImportStatus before = total;
            importer.onProgress = [post, show, before, i, n = jobs.size()](const DataImportStatus &s) {
                DataImportStatus sum = before;
                sum.read += s.read;
                sum.inserted += s.inserted;
                sum.updated += s.updated;
                sum.deleted += s.deleted;
                sum.errors += s.errors;
                show(sum);
                // Avanzamento: file finiti più la parte letta di quello in corso.
                const qint64 part = s.bytesTotal > 0 ? s.bytesRead * 1000 / s.bytesTotal : 0;
                post([value = i * 1000 + part, max = qint64(n) * 1000](TransferWizard *w) {
                    static_cast<ImportWizard *>(w)->setProgress(value, max);
                });
            };
            importer.onLog = [post, label = job.label](const QString &line) {
                post([label, line](TransferWizard *w) {
                    static_cast<ImportWizard *>(w)->appendLog(i18n("[ERR] %1: %2", label, line));
                });
            };
            DataImportStatus status;
            QString error;
            const bool ok = importer.run(connection, job.options, job.path, stop, &status, &error);
            if (!ok) {
                if (stop && *stop) {
                    *fatal = i18n("Stopped: the table %1 is unchanged.", job.options.table.name);
                    return false;
                }
                ++failed;
                post([label = job.label, error](TransferWizard *w) {
                    static_cast<ImportWizard *>(w)->appendLog(i18n("[ERR] %1: %2 The table is unchanged.", label, error));
                });
                if (!continueOnError) {
                    *fatal = i18n("Import of %1 failed.", job.label);
                    return false;
                }
                continue;
            }
            total.read += status.read;
            total.inserted += status.inserted;
            total.updated += status.updated;
            total.deleted += status.deleted;
            total.errors += status.errors;
            total.ignored += status.ignored;
            show(total);
            post([label = job.label, status, created = job.options.createTable, table = job.options.table.name](TransferWizard *w) {
                auto *self = static_cast<ImportWizard *>(w);
                if (created) {
                    self->m_created.append(table);
                }
                QString line = i18n("%1: %2 read, %3 added, %4 updated, %5 deleted",
                                    label,
                                    QLocale().toString(status.read),
                                    QLocale().toString(status.inserted),
                                    QLocale().toString(status.updated),
                                    QLocale().toString(status.deleted));
                if (status.ignored > 0) {
                    line += i18n(", %1 not found", QLocale().toString(status.ignored));
                }
                if (status.errors > 0) {
                    line += i18n(", %1 rejected", QLocale().toString(status.errors));
                }
                self->appendLog(line + QLatin1Char('.'));
            });
        }
        if (failed > 0) {
            *fatal = i18np("%1 file was not imported.", "%1 files were not imported.", failed);
            return false;
        }
        return true;
    });
}

void ImportWizard::jobFinished(bool ok, const QString &fatal)
{
    Q_UNUSED(ok)
    Q_UNUSED(fatal)
    m_clockTimer->stop();
    setCounter(6, formatDuration(m_clock.elapsed()));
    // Tabelle nuove: da qui in poi sono esistenti (anche per un secondo avvio).
    for (const QString &name : std::as_const(m_created)) {
        if (!tableExists(name)) {
            m_tables.append(tableRef(name));
        }
    }
    if (m_manager) {
        m_manager->loadObjects(m_connection, m_database, m_schema, true);
    }
}

ImportWizard *ImportWizard::importData(QWidget *parent,
                                       ConnectionManager *manager,
                                       const QUuid &connection,
                                       const QString &database,
                                       const QString &schema,
                                       const QString &target)
{
    QList<ObjectRef> tables;
    for (const ObjectInfo &info : manager->objects(connection, database, schema)) {
        if (info.ref.kind == ObjectKind::Table) {
            tables.append(info.ref);
        }
    }
    auto *wizard = new ImportWizard(manager, connection, database, schema, tables, target, parent);
    wizard->show();
    return wizard;
}

} // namespace SQLNav::Ui
