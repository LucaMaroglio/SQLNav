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
class QAction;
class QToolBar;
class QToolButton;
class QTreeView;

namespace SQLNav::Ui
{

class ConnectionManager;
class ErDiagramView;
class UserList;

/// Contenuto della scheda "Oggetti": gli oggetti di una categoria per il
/// database (o schema) selezionato, in elenco dettagliato o (tabelle) come
/// diagramma ER in sola lettura.
class ObjectList : public QWidget
{
    Q_OBJECT

public:
    enum class ViewMode {
        List,
        Diagram, // solo per la categoria Tabelle
    };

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
    ErDiagramView *diagram() const;

    /// Modalità scelta (ricordata nella configurazione); il diagramma si vede
    /// solo con la categoria Tabelle.
    void setViewMode(ViewMode mode);
    ViewMode viewMode() const;
    bool isShowingDiagram() const;

    /// Azioni della toolbar sopra la lista (della finestra principale, che
    /// le abilita secondo la selezione). create: nuova tabella, vista,
    /// funzione, procedura; il pulsante Nuovo propone quella della categoria.
    struct ToolbarActions {
        QAction *open = nullptr;
        QAction *design = nullptr;
        QList<QAction *> create;
        QAction *remove = nullptr;
        QAction *importData = nullptr;
        QAction *exportData = nullptr;
        QAction *refresh = nullptr;
    };
    void setToolbarActions(const ToolbarActions &actions);
    /// Toolbar degli oggetti (nascosta con la categoria Utenti, che ha la sua).
    QToolBar *toolBar() const;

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
    void updateModeButtons();
    void updateToolbar();
    std::optional<Core::ObjectRef> tableRef(const QString &name) const;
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
    QToolBar *m_toolbar;
    QToolButton *m_newButton = nullptr;
    ToolbarActions m_actions;
    QLineEdit *m_search;
    QStackedWidget *m_stack;
    QLabel *m_message;
    QTreeView *m_view;
    QStandardItemModel *m_model;
    QSortFilterProxyModel *m_proxy;
    UserList *m_users;
    ErDiagramView *m_diagram;
    QToolButton *m_listButton;
    QToolButton *m_diagramButton;
    ViewMode m_viewMode = ViewMode::List;
};

} // namespace SQLNav::Ui
