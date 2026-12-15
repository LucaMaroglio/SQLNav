// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "core/catalog/catalog.h"
#include "core/connection/connectionprofile.h"
#include "core/driver/engine.h"
#include "ui/catalog/catalogui.h"

#include <QUuid>

#include <functional>

#include <KXmlGuiWindow>

#include <optional>

class QLabel;
class QSplitter;
class QTabWidget;
class QWidget;
class KToggleAction;

namespace SQLNav::Core
{
class Updater;
}

namespace SQLNav::Ui
{

class ConnectionManager;
class ConsolePanel;
class DataView;
class InfoPane;
class Navigator;
class ObjectList;
class QueryView;
class ServerMonitorView;
class EditorTab;
class TableDesigner;
class UpdateDialog;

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

    /// Apre un file .sql in una nuova query o un database SQLite come connessione.
    void openFile(const QString &path);

    /// Attiva gli aggiornamenti: voce di menu, finestra e, dopo l'avvio, un
    /// controllo automatico. updater deve durare più della finestra.
    void setUpdater(Core::Updater *updater);

protected:
    bool queryClose() override;
    void changeEvent(QEvent *event) override;

private:
    void setupCentralWidget();
    void setupActions();
    void notImplemented();
    void showConsole(bool show);
    void configure();

    void newConnection(Core::Engine engine);
    /// Finestra di una nuova connessione già compilata; vero se è stata salvata.
    bool createConnection(const Core::ConnectionProfile &profile);
    void editConnection();
    void duplicateConnection();
    void deleteConnection();
    void newDatabase();
    void editDatabase();
    /// Elimina il database selezionato nel navigatore (con conferma).
    void deleteDatabase();
    /// Chiude senza chiedere le schede dei dati e degli editor di un database.
    void closeDatabaseTabs(const QUuid &id, const QString &database);
    void openConnection();
    void closeConnection();
    /// Chiede conferma per le query della connessione con una transazione aperta.
    bool confirmTransactionLoss(const QUuid &connection);
    void refreshConnection();
    void importConnections();
    void exportConnections();
    void autoConnect();

    void updateActions();
    void updateInfoPane();
    void updateStatusBar();
    /// Menu contestuale del navigatore o della scheda Oggetti (fromList).
    void showContextMenu(const QPoint &globalPos, bool fromList);
    /// Tabelle trascinate su un database: menu "struttura e dati / solo struttura".
    void tablesDropped(const QUuid &source, const QList<Core::ObjectRef> &tables, const QUuid &target, const QString &database, const QString &schema);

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
    /// Export dei dati delle tabelle/viste selezionate (o del database/schema).
    void exportWizard();
    /// Import di file nel database/schema (o nella tabella selezionata).
    void importWizard();
    /// Esegue open quando l'elenco degli oggetti del database/schema è letto.
    void withObjects(const QUuid &id, const QString &database, const QString &schema, std::function<void()> open);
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
    /// Apre i dati delle tabelle e viste selezionate.
    void openObjects();
    /// Oggetto nuovo nel database (o schema) selezionato nel navigatore.
    void newObject(Core::ObjectKind kind);
    /// Apre (o porta in primo piano) il monitor del server della famiglia
    /// (Engine::MySQL anche per MariaDB, Engine::PostgreSQL).
    void openServerMonitor(Core::Engine family);
    void openStructureSync();
    /// Apre (o porta in primo piano) l'editor di un utente; name nullo =
    /// utente nuovo. privileges: si apre sui privilegi degli oggetti.
    void openUserEditor(const QUuid &id, const QString &database, const QString &name, const QString &host, bool privileges);
    void closeTab(int index);
    DataView *currentDataView() const;
    QList<DataView *> dataViews() const;
    QueryView *currentQueryView() const;
    QList<QueryView *> queryViews() const;
    EditorTab *currentEditorTab() const;
    QList<EditorTab *> editorTabs() const;
    void copy();

    /// Connessione, database/schema e oggetti su cui agiscono il menu
    /// contestuale e le azioni del menu Oggetti: quelli della scheda Oggetti se
    /// è stata usata per ultima, altrimenti quelli del navigatore.
    struct ObjectContext {
        QUuid id;
        QString database;
        QString schema;
        QList<Core::ObjectRef> objects;
        bool fromList = false;
    };
    ObjectContext objectContext() const;
    /// Elimina gli oggetti selezionati (con conferma).
    void deleteObjects();
    /// Elimina tutti i record delle tabelle selezionate (con conferma).
    void emptyTables();
    /// Copia delle tabelle selezionate nello stesso database (nome_copy).
    void duplicateTables(bool data);

    ConnectionManager *m_manager = nullptr;
    QSplitter *m_splitter = nullptr;
    QSplitter *m_centerSplitter = nullptr; // schede sopra, Console sotto
    ConsolePanel *m_console = nullptr;
    Navigator *m_navigator = nullptr;
    QTabWidget *m_tabs = nullptr;
    ObjectList *m_objectList = nullptr;
    InfoPane *m_infoPane = nullptr;
    UpdateDialog *m_updateDialog = nullptr;
    QLabel *m_statusLabel = nullptr;
    QLabel *m_objectsLabel = nullptr;

    // Il pannello informazioni segue l'ultima selezione fatta: navigatore o lista.
    bool m_infoFromList = false;
    // Menu contestuale e menu Oggetti agiscono sull'ultimo pannello con il fuoco.
    bool m_contextFromList = false;
    // Oggetto mostrato nel pannello e numero della richiesta DDL in corso.
    QUuid m_shownId;
    std::optional<Core::ObjectRef> m_shownObject;
    quint64 m_ddlRequest = 0;

    KToggleAction *m_showNavigator = nullptr;
    KToggleAction *m_showInfo = nullptr;
    KToggleAction *m_showConsole = nullptr;
};

} // namespace SQLNav::Ui
