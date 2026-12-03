// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QUuid>
#include <QWidget>

class QLineEdit;
class QModelIndex;
class QSortFilterProxyModel;
class QStandardItem;
class QStandardItemModel;
class QTreeView;

namespace SQLNav::Ui
{

class ConnectionManager;

/// Pannello di navigazione: gruppi → connessioni → database.
class Navigator : public QWidget
{
    Q_OBJECT

public:
    enum class Kind {
        None,
        Group,
        Connection,
        Database,
    };

    explicit Navigator(ConnectionManager *manager, QWidget *parent = nullptr);

    Kind currentKind() const;
    /// Connessione dell'elemento selezionato (anche per un database).
    QUuid currentConnection() const;
    QString currentDatabase() const;

    void selectConnection(const QUuid &id);
    QTreeView *view() const;

Q_SIGNALS:
    void selectionChanged();
    /// Doppio clic o Invio su una connessione.
    void connectionActivated(const QUuid &id);
    void contextMenuRequested(const QPoint &globalPos);

private:
    void rebuild();
    void updateConnection(const QUuid &id);
    QStandardItem *findConnectionItem(const QUuid &id) const;
    void decorate(QStandardItem *item, const QUuid &id) const;
    QModelIndex currentSourceIndex() const;

    ConnectionManager *m_manager;
    QStandardItemModel *m_model;
    QSortFilterProxyModel *m_proxy;
    QTreeView *m_view;
    QLineEdit *m_search;
};

} // namespace SQLNav::Ui
