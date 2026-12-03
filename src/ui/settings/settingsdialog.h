// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <KPageDialog>

class QButtonGroup;
class QCheckBox;
class QComboBox;
class QSpinBox;

namespace SQLNav::Ui
{

/// Impostazioni del programma: aspetto (modalità chiara/scura), griglia dati,
/// editor SQL. I valori si salvano e si applicano con OK o Applica.
class SettingsDialog : public KPageDialog
{
    Q_OBJECT

public:
    explicit SettingsDialog(QWidget *parent = nullptr);

    /// Salva i valori e applica la modalità dei colori.
    void apply();

private:
    void load();

    QButtonGroup *m_colorMode = nullptr;
    QComboBox *m_pageSize = nullptr;
    QCheckBox *m_previewSql = nullptr;
    QCheckBox *m_autoApply = nullptr;
    QSpinBox *m_maxRows = nullptr;
    QCheckBox *m_continueOnError = nullptr;
    QSpinBox *m_rowsPerInsert = nullptr;
    QCheckBox *m_dropObjects = nullptr;
};

} // namespace SQLNav::Ui
