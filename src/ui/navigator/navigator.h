// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "core/catalog/catalog.h"
#include "ui/catalog/catalogui.h"

#include <QSet>
#include <QUuid>
#include <QWidget>

#include <optional>

class QLineEdit;
class QModelIndex;
class QSortFilterProxyModel;
class QStandardItem;
class QStandardItemModel;
class QTreeView;

namespace SQLNav::Ui
{

class ConnectionManager;

/// Pannello di navigazione: gruppi → connessioni → database → (schemi) →
/// categorie → oggetti. Schemi e oggetti si caricano al primo espandersi.
class Navigator : public QWidget
{
    Q_OBJECT

public:
    enum class Kind {
        None,
        Group,
        Connection,
        Database,
        Schema,
        Category,
        Object,
        Placeholder, // "Caricamento…" o messaggio di errore
    };

    explicit Navigator(ConnectionManager *manager, QWidget *parent = nullptr);

    Kind currentKind() const;
    /// Connessione dell'elemento selezionato (anche per i livelli inferiori).
    QUuid currentConnection() const;
    QString currentDatabase() const;
    QString currentSchema() const;
    /// Categoria dell'elemento selezionato (per categorie e oggetti).
    std::optional<ObjectCategory> currentCategory() const;
    /// Oggetto selezionato.
    std::optional<Core::ObjectRef> currentObject() const;
    /// Oggetti selezionati (Ctrl/Maiusc+clic) nello stesso database/schema
    /// dell'oggetto corrente, che è il primo. Vuoto se il corrente non è un oggetto.
    QList<Core::ObjectRef> selectedObjects() const;

    void selectConnection(const QUuid &id);
    /// Seleziona un database, se la connessione è aperta.
    void selectDatabase(const QUuid &id, const QString &database);
    /// Seleziona un oggetto, se il suo ramo è già caricato.
    void selectObject(const QUuid &id, const Core::ObjectRef &object);
    QTreeView *view() const;

Q_SIGNALS:
    void selectionChanged();
    /// Doppio clic o Invio su una connessione.
    void connectionActivated(const QUuid &id);
    /// Doppio clic o Invio su un oggetto.
    void objectActivated(const QUuid &id, const Core::ObjectRef &object);
    void contextMenuRequested(const QPoint &globalPos);
    /// Tabelle trascinate su un database o schema (anche di un'altra connessione).
    void tablesDropped(const QUuid &source, const QList<Core::ObjectRef> &tables, const QUuid &target, const QString &database, const QString &schema);

private:
    void rebuild();
    void updateConnection(const QUuid &id);
    void updateSchemas(const QUuid &id, const QString &database);
    void updateObjects(const QUuid &id, const QString &database, const QString &schema);
    void onExpanded(const QModelIndex &proxyIndex);

    QStandardItem *findConnectionItem(const QUuid &id) const;
    QStandardItem *findChild(QStandardItem *parent, Kind kind, const QString &name) const;
    /// Nodo che contiene gli oggetti di database/schema (o nullptr).
    QStandardItem *findContainer(const QUuid &id, const QString &database, const QString &schema) const;
    void decorate(QStandardItem *item, const QUuid &id) const;
    void setPlaceholder(QStandardItem *parent, const QString &text, bool error) const;
    QModelIndex currentSourceIndex() const;

    /// Percorso testuale di un nodo, per ripristinare i nodi espansi.
    QString pathOf(const QModelIndex &sourceIndex) const;
    void saveExpanded();
    void restoreExpanded(QStandardItem *from);

    ConnectionManager *m_manager;
    QStandardItemModel *m_model;
    QSortFilterProxyModel *m_proxy;
    QTreeView *m_view;
    QLineEdit *m_search;
    QSet<QString> m_expanded; // percorsi (pathOf) dei nodi espansi
};

} // namespace SQLNav::Ui
