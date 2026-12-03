// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "core/data/tablequery.h"

#include <QFrame>

class QComboBox;
class QVBoxLayout;

namespace SQLNav::Ui
{

/// Etichetta dell'operatore da mostrare ("=", "contiene"…).
QString filterOperatorLabel(Core::FilterOperator op);

/// Filtro visuale: una riga per condizione (attiva, colonna, operatore, valori).
class FilterPanel : public QFrame
{
    Q_OBJECT

public:
    explicit FilterPanel(QWidget *parent = nullptr);

    void setColumns(const QStringList &columns);
    Core::Filter filter() const;
    void setFilter(const Core::Filter &filter);
    /// Aggiunge una condizione (es. "Filtra per questo valore") senza applicarla.
    void addCondition(const Core::FilterCondition &condition);

Q_SIGNALS:
    /// L'utente ha chiesto di applicare il filtro (pulsante o Invio).
    void applyRequested();

private:
    void addRow(const Core::FilterCondition &condition);
    void removeRow(QWidget *row);

    QStringList m_columns;
    QComboBox *m_match;
    QVBoxLayout *m_rowsLayout;
    QList<QWidget *> m_rows;
};

/// Ordinamento: elenco di colonne con verso crescente o decrescente.
class SortPanel : public QFrame
{
    Q_OBJECT

public:
    explicit SortPanel(QWidget *parent = nullptr);

    void setColumns(const QStringList &columns);
    QList<Core::SortKey> sort() const;
    void setSort(const QList<Core::SortKey> &sort);

Q_SIGNALS:
    void applyRequested();

private:
    void addRow(const Core::SortKey &key);

    QStringList m_columns;
    QVBoxLayout *m_rowsLayout;
    QList<QWidget *> m_rows;
};

} // namespace SQLNav::Ui
