// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "core/catalog/catalog.h"
#include "ui/catalog/catalogui.h"

#include <QUuid>
#include <QWidget>

#include <optional>

class QDragEnterEvent;
class QDragMoveEvent;
class QDropEvent;
class QLabel;
class QLineEdit;
class QMimeData;
class QSortFilterProxyModel;
class QStackedWidget;
class QStandardItemModel;
class QTreeView;

namespace SQLNav::Ui
{

class ConnectionManager;
class UserList;

/// Contenuto della scheda "Oggetti": gli oggetti di una categoria per il
/// database (o schema) selezionato, in vista dettagliata.
class ObjectList : public QWidget
{
    Q_OBJECT

public:
    explicit ObjectList(ConnectionManager *manager, QWidget *parent = nullptr);

    /// Database/schema mostrato. id nullo o database vuoto: nessun contenuto.
    /// needSchema: il motore usa gli schemi ma non ne è stato scelto uno.
    void setContainer(const QUuid &id, const QString &database, const QString &schema, bool needSchema = false);
    void setCategory(ObjectCategory category);
    ObjectCategory category() const;

    void selectObject(const Core::ObjectRef &object);
    std::optional<Core::ObjectRef> currentObject() const;
    /// Oggetti selezionati (Ctrl/Maiusc+clic), nell'ordine della lista, con
    /// il corrente per primo se selezionato.
    QList<Core::ObjectRef> selectedObjects() const;
    QTreeView *view() const;
    /// Elenco degli utenti (categoria Utenti).
    UserList *userList() const;

    /// Testo per la barra di stato (es. "6 tabelle").
    QString summary() const;

Q_SIGNALS:
    void currentObjectChanged();
    void objectActivated(const QUuid &id, const Core::ObjectRef &object);
    void summaryChanged();
    /// Cambia la selezione (anche multipla).
    void selectionChanged();
    void contextMenuRequested(const QPoint &globalPos);
    /// Tabelle rilasciate sulla lista: vanno copiate nel database/schema mostrato.
    void tablesDropped(const QUuid &source, const QList<Core::ObjectRef> &tables, const QUuid &target, const QString &database, const QString &schema);

protected:
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dragMoveEvent(QDragMoveEvent *event) override;
    void dropEvent(QDropEvent *event) override;

private:
    void reload();
    void showMessage(const QString &text);
    /// Tabelle trascinate che si possono copiare qui (non dallo stesso
    /// database/schema).
    bool acceptsTables(const QMimeData *data, QUuid *source = nullptr, QList<Core::ObjectRef> *tables = nullptr) const;

    ConnectionManager *m_manager;
    QUuid m_id;
    QString m_database;
    QString m_schema;
    bool m_needSchema = false;
    ObjectCategory m_category = ObjectCategory::Tables;
    QList<Core::ObjectInfo> m_shown;

    QLabel *m_path;
    QLineEdit *m_search;
    QStackedWidget *m_stack;
    QLabel *m_message;
    QTreeView *m_view;
    QStandardItemModel *m_model;
    QSortFilterProxyModel *m_proxy;
    UserList *m_users;
};

} // namespace SQLNav::Ui
