// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QAbstractTableModel>
#include <QStyledItemDelegate>

#include <functional>

namespace SQLNav::Ui
{

/// Ruolo con le voci proposte per una cella (QStringList): il delegato apre
/// una combo modificabile.
constexpr int DesignOptionsRole = Qt::UserRole + 1;

/// Parte non template dei modelli del designer (segnali).
class DesignListModelBase : public QAbstractTableModel
{
    Q_OBJECT
public:
    using QAbstractTableModel::QAbstractTableModel;

    virtual void insertItem(int row) = 0;
    virtual void removeItem(int row) = 0;
    virtual void moveItem(int from, int to) = 0;

Q_SIGNALS:
    /// L'utente ha cambiato l'elenco (valore, riga aggiunta, tolta o spostata).
    void edited();
};

/// Griglia su un QList<T> del progetto: ogni colonna legge e scrive un campo
/// dell'elemento con due funzioni. Il modello non possiede l'elenco.
template<typename T>
class DesignListModel : public DesignListModelBase
{
public:
    enum class Kind {
        Text,
        Check,
    };
    struct Column {
        QString title;
        Kind kind = Kind::Text;
        std::function<QVariant(const T &)> get;
        std::function<void(T &, const QVariant &)> set;
        /// Voci proposte (solo testo): combo modificabile.
        std::function<QStringList(const T &)> options;
        /// Cella modificabile per questo elemento (default: sì).
        std::function<bool(const T &)> enabled;
        QString toolTip;
    };

    explicit DesignListModel(QObject *parent = nullptr)
        : DesignListModelBase(parent)
    {
    }

    void setColumns(const QList<Column> &columns)
    {
        beginResetModel();
        m_columns = columns;
        endResetModel();
    }
    void setList(QList<T> *list)
    {
        beginResetModel();
        m_list = list;
        endResetModel();
    }
    /// Elemento nuovo per insertItem (nome proposto…).
    std::function<T()> factory;
    /// Chiamata prima di togliere un elemento (per aggiornare i riferimenti).
    std::function<void(const T &)> aboutToRemove;

    /// Avvisa la vista che i dati sono cambiati fuori dal modello.
    void refresh()
    {
        if (rowCount() > 0) {
            Q_EMIT dataChanged(index(0, 0), index(rowCount() - 1, columnCount() - 1));
        }
    }

    int rowCount(const QModelIndex &parent = QModelIndex()) const override
    {
        return parent.isValid() || !m_list ? 0 : int(m_list->size());
    }
    int columnCount(const QModelIndex &parent = QModelIndex()) const override
    {
        return parent.isValid() ? 0 : int(m_columns.size());
    }
    QVariant headerData(int section, Qt::Orientation orientation, int role) const override
    {
        if (orientation == Qt::Horizontal && section >= 0 && section < m_columns.size()) {
            if (role == Qt::DisplayRole) {
                return m_columns.at(section).title;
            }
            if (role == Qt::ToolTipRole && !m_columns.at(section).toolTip.isEmpty()) {
                return m_columns.at(section).toolTip;
            }
        }
        if (orientation == Qt::Vertical && role == Qt::DisplayRole) {
            return section + 1;
        }
        return {};
    }
    QVariant data(const QModelIndex &index, int role) const override
    {
        if (!checkIndex(index, CheckIndexOption::IndexIsValid) || !m_list) {
            return {};
        }
        const Column &col = m_columns.at(index.column());
        const T &item = m_list->at(index.row());
        if (col.kind == Kind::Check) {
            if (role == Qt::CheckStateRole) {
                return col.get(item).toBool() ? Qt::Checked : Qt::Unchecked;
            }
            return {};
        }
        switch (role) {
        case Qt::DisplayRole:
        case Qt::EditRole:
            return col.get(item);
        case Qt::ToolTipRole: {
            const QString text = col.get(item).toString();
            return text.size() > 40 ? QVariant(text) : QVariant();
        }
        case DesignOptionsRole:
            return col.options ? QVariant(col.options(item)) : QVariant();
        default:
            return {};
        }
    }
    bool setData(const QModelIndex &index, const QVariant &value, int role) override
    {
        if (!checkIndex(index, CheckIndexOption::IndexIsValid) || !m_list) {
            return false;
        }
        const Column &col = m_columns.at(index.column());
        T &item = (*m_list)[index.row()];
        QVariant v;
        if (col.kind == Kind::Check && role == Qt::CheckStateRole) {
            v = value.toInt() == Qt::Checked;
        } else if (col.kind == Kind::Text && role == Qt::EditRole) {
            v = value.toString();
        } else {
            return false;
        }
        if (col.get(item) == v) {
            return false;
        }
        col.set(item, v);
        // Una colonna può cambiarne altre (chiave primaria, nome…).
        Q_EMIT dataChanged(this->index(index.row(), 0), this->index(index.row(), columnCount() - 1));
        Q_EMIT edited();
        return true;
    }
    Qt::ItemFlags flags(const QModelIndex &index) const override
    {
        if (!checkIndex(index, CheckIndexOption::IndexIsValid) || !m_list) {
            return Qt::NoItemFlags;
        }
        const Column &col = m_columns.at(index.column());
        Qt::ItemFlags f = Qt::ItemIsSelectable | Qt::ItemNeverHasChildren;
        if (col.enabled && !col.enabled(m_list->at(index.row()))) {
            return f;
        }
        f |= Qt::ItemIsEnabled;
        f |= col.kind == Kind::Check ? Qt::ItemIsUserCheckable : Qt::ItemIsEditable;
        return f;
    }

    void insertItem(int row) override
    {
        if (!m_list) {
            return;
        }
        row = qBound(0, row, int(m_list->size()));
        beginInsertRows(QModelIndex(), row, row);
        m_list->insert(row, factory ? factory() : T());
        endInsertRows();
        Q_EMIT edited();
    }
    void removeItem(int row) override
    {
        if (!m_list || row < 0 || row >= m_list->size()) {
            return;
        }
        if (aboutToRemove) {
            aboutToRemove(m_list->at(row));
        }
        beginRemoveRows(QModelIndex(), row, row);
        m_list->removeAt(row);
        endRemoveRows();
        Q_EMIT edited();
    }
    void moveItem(int from, int to) override
    {
        if (!m_list || from < 0 || from >= m_list->size() || to < 0 || to >= m_list->size() || from == to) {
            return;
        }
        beginMoveRows(QModelIndex(), from, from, QModelIndex(), to > from ? to + 1 : to);
        m_list->move(from, to);
        endMoveRows();
        Q_EMIT edited();
    }

private:
    QList<T> *m_list = nullptr;
    QList<Column> m_columns;
};

/// Delegato delle griglie del designer: combo modificabile dove il modello
/// propone delle voci (DesignOptionsRole), campo di testo altrove.
class DesignDelegate : public QStyledItemDelegate
{
    Q_OBJECT
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    QWidget *createEditor(QWidget *parent, const QStyleOptionViewItem &option, const QModelIndex &index) const override;
    void setEditorData(QWidget *editor, const QModelIndex &index) const override;
    void setModelData(QWidget *editor, QAbstractItemModel *model, const QModelIndex &index) const override;
};

/// Elenco separato da virgole, senza spezzare parentesi e stringhe:
/// "a, lower(b, c)" → {"a", "lower(b, c)"}.
QStringList splitDesignList(const QString &text);

} // namespace SQLNav::Ui
