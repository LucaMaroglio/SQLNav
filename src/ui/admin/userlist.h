// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "core/admin/useradmin.h"

#include <QUuid>
#include <QWidget>

class QAction;
class QLabel;
class QSortFilterProxyModel;
class QStackedWidget;
class QStandardItemModel;
class QTreeView;

namespace SQLNav::Ui
{

class ConnectionManager;

/// Utenti (MySQL/MariaDB) o ruoli (PostgreSQL) di una connessione, per la
/// scheda Oggetti: barra con modifica, nuovo, elimina, privilegi, aggiorna.
class UserList : public QWidget
{
    Q_OBJECT

public:
    explicit UserList(ConnectionManager *manager, QWidget *parent = nullptr);

    /// Connessione mostrata; database: quello della connessione da usare
    /// (PostgreSQL ne richiede uno). Rilegge l'elenco se cambia la connessione.
    void setConnection(const QUuid &id, const QString &database);
    QUuid connectionId() const;
    void setFilter(const QString &text);
    /// Rilegge l'elenco dal server.
    void refresh();
    bool isLoading() const;
    /// "43 utenti"; vuoto finché non è letto.
    QString summary() const;
    QList<Core::UserAccount> selectedUsers() const;
    void selectUser(const QString &name, const QString &host);
    QTreeView *view() const;
    QAction *editAction() const;
    QAction *newAction() const;
    QAction *deleteAction() const;
    QAction *privilegesAction() const;
    /// Elimina gli utenti selezionati; confirm: chiede conferma con l'elenco.
    void deleteSelected(bool confirm = true);

Q_SIGNALS:
    void editRequested(const QUuid &id, const QString &database, const QString &name, const QString &host, bool privileges);
    void newRequested(const QUuid &id, const QString &database);
    void loaded();
    void summaryChanged();

private:
    void fill();
    void updateActions();
    void showMessage(const QString &text);

    ConnectionManager *m_manager;
    QUuid m_id;
    QString m_database;
    Core::Engine m_engine = Core::Engine::MySQL;
    QList<Core::UserAccount> m_users;
    bool m_loading = false;
    bool m_loaded = false;
    quint64 m_request = 0;

    QAction *m_editAction;
    QAction *m_newAction;
    QAction *m_deleteAction;
    QAction *m_privilegesAction;
    QAction *m_refreshAction;
    QStackedWidget *m_stack;
    QLabel *m_message;
    QTreeView *m_view;
    QStandardItemModel *m_model;
    QSortFilterProxyModel *m_proxy;
};

} // namespace SQLNav::Ui
