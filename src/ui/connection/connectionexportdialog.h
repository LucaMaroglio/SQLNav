// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "core/connection/connectionfile.h"

#include <QDialog>

class QCheckBox;
class QComboBox;
class QLabel;

namespace SQLNav::Ui
{

/// Filtro per le finestre di scelta dei file, es. "Navicat connections (*.ncx)".
QString connectionFileFilter(Core::ConnectionFileFormat format);

/// Opzioni dell'esportazione delle connessioni: formato del file e password.
/// Il file si sceglie dopo, con la finestra di sistema.
class ConnectionExportDialog : public QDialog
{
    Q_OBJECT

public:
    explicit ConnectionExportDialog(QWidget *parent = nullptr);

    Core::ConnectionFileFormat format() const;
    bool includePasswords() const;

private:
    void updateNotes();

    QComboBox *m_format = nullptr;
    QCheckBox *m_passwords = nullptr;
    QLabel *m_formatNote = nullptr;
    QLabel *m_passwordNote = nullptr;
};

} // namespace SQLNav::Ui
