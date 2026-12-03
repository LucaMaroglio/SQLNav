// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QScrollArea>

class QFormLayout;
class QLabel;
class QLineEdit;
class QToolButton;

namespace SQLNav::Ui
{

class TableDataModel;

/// Vista Form: un'etichetta e un campo per colonna, per una riga alla volta.
/// I BLOB mostrano un'anteprima (immagine o dimensione); "…" apre l'editor del valore.
class FormView : public QScrollArea
{
    Q_OBJECT

public:
    explicit FormView(TableDataModel *model, QWidget *parent = nullptr);

    int currentRow() const;
    void setCurrentRow(int row);
    /// Ricostruisce i campi (dopo un cambio di colonne).
    void rebuild();
    /// Scrive nel modello il contenuto dei campi modificati.
    void commitAll();

Q_SIGNALS:
    /// L'utente ha chiesto l'editor del valore per una colonna della riga corrente.
    void editValueRequested(int row, int column);

private:
    void refresh();
    void commitField(int column);

    struct Field {
        QLineEdit *edit = nullptr;
        QLabel *preview = nullptr; // BLOB
        QToolButton *more = nullptr;
    };

    TableDataModel *m_model;
    QWidget *m_container;
    QFormLayout *m_form;
    QList<Field> m_fields;
    int m_row = -1;
    bool m_refreshing = false;
};

} // namespace SQLNav::Ui
