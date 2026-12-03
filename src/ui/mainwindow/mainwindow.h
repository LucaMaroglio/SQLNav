// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "core/catalog/catalog.h"
#include "core/driver/engine.h"
#include "ui/catalog/catalogui.h"

#include <QUuid>

#include <KXmlGuiWindow>

#include <optional>

class QLabel;
class QSplitter;
class QTabWidget;
class QWidget;
class KToggleAction;

namespace SQLNav::Ui
{

class ConnectionManager;
class DataView;
class InfoPane;
class Navigator;
class ObjectList;
class QueryView;
class EditorTab;
class TableDesigner;

/// Finestra principale: navigatore | area a schede | pannello informazioni.
/// Menu e toolbar sono definiti in data/sqlnavui.rc (KXmlGui).
class MainWindow : public KXmlGuiWindow
{
    Q_OBJECT

public:
    /// manager: gestore delle connessioni; se nullo ne crea uno con il portachiavi di sistema.
    explicit MainWindow(ConnectionManager *manager = nullptr, QWidget *parent = nullptr);
    ConnectionManager *connectionManager() const;
    ~MainWindow() override;

protected:
    bool queryClose() override;
    void changeEvent(QEvent *event) override;

private:
    void setupCentralWidget();
    void setupActions();
    void notImplemented();
    void configure();

    void newConnection(Core::Engine engine);
    void editConnection();
    void duplicateConnection();
    void deleteConnection();
    void openConnection();
    void closeConnection();
    void refreshConnection();
    void importConnections();
    void exportConnections();
    void autoConnect();

    void updateActions();
    void updateInfoPane();
    void updateStatusBar();
    void showNavigatorMenu(const QPoint &globalPos);

    /// Allinea la scheda Oggetti alla selezione del navigatore.
    void syncObjectList();
    void setCategory(ObjectCategory category);
    void showObjectInfo(const QUuid &id, const Core::ObjectRef &object);
    QString connectionInfoHtml(const QUuid &id) const;
    void objectActivated(const QUuid &id, const Core::ObjectRef &object);
    /// Apre (o porta in primo piano) la scheda dati di una tabella o vista.
    void openData(const QUuid &id, const Core::ObjectRef &object);
    /// Nuova scheda query sulla connessione/database selezionati nel navigatore.
    void newQuery();
    void executeSqlFile();
    /// Dump del database, schema o tabella selezionati nel navigatore.
    void dumpSql(bool structureOnly);
    QueryView *openQuery(const QUuid &id, const QString &database);
    /// Apre (o porta in primo piano) il designer di una tabella; nome vuoto =
    /// tabella nuova nel database/schema indicati.
    void openDesigner(const QUuid &id, const Core::ObjectRef &table);
    /// Apre (o porta in primo piano) l'editor di una vista o routine; nome
    /// vuoto = oggetto nuovo del tipo indicato.
    void openObjectEditor(const QUuid &id, const Core::ObjectRef &object);
    void addEditorTab(EditorTab *view);
    /// Designer/editor dell'oggetto selezionato nel navigatore.
    void designObject();
    /// Oggetto nuovo nel database (o schema) selezionato nel navigatore.
    void newObject(Core::ObjectKind kind);
    void closeTab(int index);
    DataView *currentDataView() const;
    QList<DataView *> dataViews() const;
    QueryView *currentQueryView() const;
    QList<QueryView *> queryViews() const;
    EditorTab *currentEditorTab() const;
    QList<EditorTab *> editorTabs() const;
    void copy();

    ConnectionManager *m_manager = nullptr;
    QSplitter *m_splitter = nullptr;
    Navigator *m_navigator = nullptr;
    QTabWidget *m_tabs = nullptr;
    ObjectList *m_objectList = nullptr;
    InfoPane *m_infoPane = nullptr;
    QLabel *m_statusLabel = nullptr;
    QLabel *m_objectsLabel = nullptr;

    // Il pannello informazioni segue l'ultima selezione fatta: navigatore o lista.
    bool m_infoFromList = false;
    // Oggetto mostrato nel pannello e numero della richiesta DDL in corso.
    QUuid m_shownId;
    std::optional<Core::ObjectRef> m_shownObject;
    quint64 m_ddlRequest = 0;

    KToggleAction *m_showNavigator = nullptr;
    KToggleAction *m_showInfo = nullptr;
};

} // namespace SQLNav::Ui
