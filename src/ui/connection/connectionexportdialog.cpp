// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "ui/connection/connectionexportdialog.h"

#include <KLocalizedString>

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QIcon>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

using namespace SQLNav::Core;

namespace SQLNav::Ui
{

namespace
{
QLabel *note(const QString &objectName)
{
    auto *label = new QLabel;
    label->setObjectName(objectName);
    label->setWordWrap(true);
    label->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    return label;
}
} // namespace

QString connectionFileFilter(ConnectionFileFormat format)
{
    return format == ConnectionFileFormat::Navicat ? i18n("Navicat connections (*.ncx)") : i18n("SQLNav connections (*.json)");
}

ConnectionExportDialog::ConnectionExportDialog(QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(i18n("Export Connections"));
    setWindowIcon(QIcon::fromTheme(QStringLiteral("document-export")));

    m_format = new QComboBox;
    m_format->setObjectName(QStringLiteral("format"));
    for (ConnectionFileFormat f : {ConnectionFileFormat::SQLNav, ConnectionFileFormat::Navicat}) {
        m_format->addItem(connectionFileFilter(f), int(f));
    }
    m_passwords = new QCheckBox(i18n("Include the saved passwords"));
    m_passwords->setObjectName(QStringLiteral("passwords"));
    m_formatNote = note(QStringLiteral("format_note"));
    m_formatNote->setEnabled(false); // testo secondario
    m_passwordNote = note(QStringLiteral("password_note"));

    auto *form = new QFormLayout;
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form->addRow(i18n("Format:"), m_format);
    form->addRow(QString(), m_formatNote);
    form->addRow(QString(), m_passwords);
    form->addRow(QString(), m_passwordNote);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Ok)->setText(i18n("Export…"));
    buttons->button(QDialogButtonBox::Ok)->setIcon(QIcon::fromTheme(QStringLiteral("document-export")));
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    auto *layout = new QVBoxLayout(this);
    layout->addLayout(form);
    layout->addStretch(1);
    layout->addWidget(buttons);

    connect(m_format, &QComboBox::currentIndexChanged, this, &ConnectionExportDialog::updateNotes);
    connect(m_passwords, &QCheckBox::toggled, this, &ConnectionExportDialog::updateNotes);
    updateNotes();
    resize(520, 260);
}

ConnectionFileFormat ConnectionExportDialog::format() const
{
    return ConnectionFileFormat(m_format->currentData().toInt());
}

bool ConnectionExportDialog::includePasswords() const
{
    return m_passwords->isChecked();
}

void ConnectionExportDialog::updateNotes()
{
    m_formatNote->setText(format() == ConnectionFileFormat::Navicat
                              ? i18n("Groups, environments, timeouts and database lists are not part of this format and are not exported.")
                              : i18n("Keeps all the settings of the connections."));
    m_passwordNote->setText(includePasswords()
                                ? i18n("Passwords are encoded, not protected: anyone who has the file can recover them. Keep it in a safe place.")
                                : i18n("Passwords stay in the system keychain and are not written to the file."));
    m_passwordNote->setEnabled(includePasswords()); // in evidenza solo se serve attenzione
}

} // namespace SQLNav::Ui
