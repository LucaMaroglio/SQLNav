// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "ui/settings/settingsdialog.h"

#include "platform/uiplatform.h"
#include "ui/appearance.h"
#include "ui/icons.h"

#include <KConfigGroup>
#include <KLocalizedString>
#include <KSharedConfig>

#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QPushButton>
#include <QRadioButton>
#include <QSpinBox>
#include <QVBoxLayout>

namespace SQLNav::Ui
{

namespace
{
const QList<qint64> kPageSizes{100, 500, 1000, 5000, 10000, -1};

KConfigGroup group(const QString &name)
{
    return KSharedConfig::openConfig()->group(name);
}

QLabel *note(const QString &text)
{
    auto *label = new QLabel(text);
    label->setWordWrap(true);
    label->setEnabled(false); // testo secondario
    return label;
}
} // namespace

SettingsDialog::SettingsDialog(QWidget *parent)
    : KPageDialog(parent)
{
    setWindowTitle(i18n("Configure SQLNav"));
    setFaceType(KPageDialog::List);
    setStandardButtons(QDialogButtonBox::Ok | QDialogButtonBox::Apply | QDialogButtonBox::Cancel | QDialogButtonBox::RestoreDefaults);

    // --- Aspetto ---------------------------------------------------------------
    auto *appearance = new QWidget;
    auto *appearanceLayout = new QVBoxLayout(appearance);
    appearanceLayout->addWidget(new QLabel(i18n("Color mode:")));
    m_colorMode = new QButtonGroup(this);
    const struct {
        ColorMode mode;
        QString text;
    } modes[] = {
        {ColorMode::System, i18n("Follow the system color scheme")},
        {ColorMode::Light, i18n("Light")},
        {ColorMode::Dark, i18n("Dark")},
    };
    for (const auto &m : modes) {
        auto *radio = new QRadioButton(m.text);
        m_colorMode->addButton(radio, int(m.mode));
        appearanceLayout->addWidget(radio);
    }
    appearanceLayout->addWidget(note(i18n("With “Follow the system” SQLNav uses the colors chosen in System Settings and follows their changes. "
                                          "Light and Dark use the Breeze color schemes.")));
    appearanceLayout->addStretch(1);
    auto *appearancePage = addPage(appearance, i18n("Appearance"));
    appearancePage->setIcon(QIcon::fromTheme(QStringLiteral("preferences-desktop-color")));

    // --- Dati --------------------------------------------------------------------
    auto *data = new QWidget;
    auto *dataForm = new QFormLayout(data);
    m_pageSize = new QComboBox;
    for (qint64 size : kPageSizes) {
        m_pageSize->addItem(size < 0 ? i18n("All records") : i18np("%1 record", "%1 records", size), size);
    }
    dataForm->addRow(i18n("Records per page:"), m_pageSize);
    m_previewSql = new QCheckBox(i18n("Show the SQL preview before applying changes"));
    dataForm->addRow(m_previewSql);
    m_autoApply = new QCheckBox(i18n("Save on record change"));
    dataForm->addRow(m_autoApply);
    dataForm->addRow(note(i18n("These settings apply to the data tabs opened from now on.")));
    auto *dataPage = addPage(data, i18n("Data Grid"));
    dataPage->setIcon(QIcon::fromTheme(QStringLiteral("view-form-table")));

    // --- Editor SQL ----------------------------------------------------------------
    auto *query = new QWidget;
    auto *queryForm = new QFormLayout(query);
    m_maxRows = new QSpinBox;
    m_maxRows->setRange(100, 10000000);
    m_maxRows->setSingleStep(10000);
    m_maxRows->setGroupSeparatorShown(true);
    queryForm->addRow(i18n("Maximum records per result:"), m_maxRows);
    m_continueOnError = new QCheckBox(i18n("Continue on error"));
    queryForm->addRow(m_continueOnError);
    queryForm->addRow(note(i18n("Records beyond the limit are read but not kept, so the statement is not interrupted.")));
    auto *queryPage = addPage(query, i18n("SQL Editor"));
    queryPage->setIcon(QIcon::fromTheme(QStringLiteral("text-x-sql"), QIcon::fromTheme(QStringLiteral("document-edit"))));

    // --- Dump SQL -------------------------------------------------------------------
    auto *dump = new QWidget;
    auto *dumpForm = new QFormLayout(dump);
    m_rowsPerInsert = new QSpinBox;
    m_rowsPerInsert->setRange(1, 100000);
    m_rowsPerInsert->setGroupSeparatorShown(true);
    dumpForm->addRow(i18n("Records per INSERT statement:"), m_rowsPerInsert);
    m_dropObjects = new QCheckBox(i18n("Add DROP … IF EXISTS before each object"));
    dumpForm->addRow(m_dropObjects);
    dumpForm->addRow(note(i18n("An INSERT is also closed when it reaches 1 MiB. With 1, every record gets its own INSERT: the file is larger and slower to import.")));
    auto *dumpPage = addPage(dump, i18n("SQL Dump"));
    dumpPage->setIcon(icon(QStringLiteral("sqlnav-dump-sql")));

    load();
    connect(buttonBox()->button(QDialogButtonBox::Apply), &QPushButton::clicked, this, &SettingsDialog::apply);
    connect(this, &QDialog::accepted, this, &SettingsDialog::apply);
    connect(buttonBox()->button(QDialogButtonBox::RestoreDefaults), &QPushButton::clicked, this, [this] {
        m_colorMode->button(int(ColorMode::System))->setChecked(true);
        m_pageSize->setCurrentIndex(m_pageSize->findData(qint64(1000)));
        m_previewSql->setChecked(true);
        m_autoApply->setChecked(false);
        m_maxRows->setValue(100000);
        m_continueOnError->setChecked(false);
        m_rowsPerInsert->setValue(500);
        m_dropObjects->setChecked(true);
    });
    Platform::setupPageDialog(this);
    resize(640, 420);
}

void SettingsDialog::load()
{
    m_colorMode->button(int(colorMode()))->setChecked(true);
    const KConfigGroup records = group(QStringLiteral("Records"));
    const int index = m_pageSize->findData(records.readEntry("PageSize", qint64(1000)));
    m_pageSize->setCurrentIndex(index >= 0 ? index : m_pageSize->findData(qint64(1000)));
    m_previewSql->setChecked(records.readEntry("PreviewSql", true));
    m_autoApply->setChecked(records.readEntry("AutoApply", false));
    const KConfigGroup query = group(QStringLiteral("Query"));
    m_maxRows->setValue(int(qBound(qint64(100), query.readEntry("MaxRows", qint64(100000)), qint64(10000000))));
    m_continueOnError->setChecked(query.readEntry("ContinueOnError", false));
    const KConfigGroup dumpGroup = group(QStringLiteral("Dump"));
    m_rowsPerInsert->setValue(qBound(1, dumpGroup.readEntry("RowsPerInsert", 500), 100000));
    m_dropObjects->setChecked(dumpGroup.readEntry("DropObjects", true));
}

void SettingsDialog::apply()
{
    KConfigGroup records = group(QStringLiteral("Records"));
    records.writeEntry("PageSize", m_pageSize->currentData().toLongLong());
    records.writeEntry("PreviewSql", m_previewSql->isChecked());
    records.writeEntry("AutoApply", m_autoApply->isChecked());
    KConfigGroup query = group(QStringLiteral("Query"));
    query.writeEntry("MaxRows", qint64(m_maxRows->value()));
    query.writeEntry("ContinueOnError", m_continueOnError->isChecked());
    KConfigGroup dumpGroup = group(QStringLiteral("Dump"));
    dumpGroup.writeEntry("RowsPerInsert", m_rowsPerInsert->value());
    dumpGroup.writeEntry("DropObjects", m_dropObjects->isChecked());
    KSharedConfig::openConfig()->sync();

    const auto mode = ColorMode(m_colorMode->checkedId());
    if (mode != colorMode()) {
        setColorMode(mode);
        applyColorMode(mode);
    }
}

} // namespace SQLNav::Ui
