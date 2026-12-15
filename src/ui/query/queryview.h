// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "core/driver/connection.h"
#include "core/sql/snippets.h"

#include <QPointer>
#include <QUuid>
#include <QWidget>

#include <atomic>
#include <memory>

class KMessageWidget;
class QAction;
class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QSplitter;
class QTabWidget;
class QTableView;
class QTreeWidget;

namespace KTextEditor
{
class Document;
class View;
}

namespace SQLNav::Ui
{

class ConnectionManager;
class SqlCompletionModel;
class TableDataModel;

/// Scheda "query": editor SQL (KTextEditor) con esecuzione asincrona su una
/// connessione dedicata, risultati multipli, messaggi, EXPLAIN, formattazione,
/// snippet e cronologia.
class QueryView : public QWidget
{
    Q_OBJECT

public:
    QueryView(ConnectionManager *manager, const QUuid &connection, const QString &database, QWidget *parent = nullptr);
    ~QueryView() override;

    QUuid connectionId() const;
    QString database() const;
    /// Cambia connessione e/o database (la connessione dedicata precedente si chiude).
    void setConnection(const QUuid &connection, const QString &database);

    /// Titolo della scheda: nome file o "Query N", con * se modificata, @database (connessione).
    QString title() const;
    QString statusText() const;
    bool isModified() const;
    bool isRunning() const;
    /// Transazione aperta a mano (BEGIN…) dopo l'ultima istruzione eseguita.
    bool hasOpenTransaction() const;
    /// Chiede se salvare le modifiche e se perdere la transazione aperta; true
    /// se la scheda si può chiudere.
    bool confirmClose();
    /// Solo la transazione aperta: prima di chiudere la connessione.
    bool confirmTransactionLoss();

    KTextEditor::Document *document() const;
    KTextEditor::View *editor() const;
    void setText(const QString &text);
    /// Apre il generatore visuale; con OK il testo sostituisce la selezione
    /// (o tutto il testo, se non c'è selezione). Annullabile con Ctrl+Z.
    void openQueryBuilder();
    /// Inserisce il testo del generatore (come dopo OK).
    void insertBuiltQuery(const QString &sql);
    bool openFile(const QString &path);

    void runAll();
    void runSelected();
    void runCurrent();
    void explain();
    void stop();
    void formatSql();
    void minifySql();
    /// Copia le celle selezionate del risultato corrente come TSV.
    void copyResultSelection();

    // Accesso per i test.
    int resultCount() const;
    TableDataModel *resultModel(int index) const;
    QString messagesText() const;
    SqlCompletionModel *completionModel() const;

Q_SIGNALS:
    void titleChanged();
    void statusChanged();
    /// Fine dell'esecuzione (anche se interrotta o fallita).
    void executionFinished();

private:
    struct Result {
        int statement = -1;
        QWidget *page = nullptr;
        QTableView *table = nullptr;
        TableDataModel *model = nullptr;
        QLabel *info = nullptr;
        QString sql;
        bool truncated = false;
    };

    void setupActions();
    void setupUi();
    QWidget *createSnippetPanel();
    QWidget *createHistoryPanel();
    void updateState();
    bool confirmSave();
    void refreshConnections();
    void refreshDatabases();
    void refreshCompletionObjects();
    void fetchColumns(const QStringList &tables);
    void showError(const QString &message);

    void execute(const QStringList &statements, bool explainMode);
    void clearResults();
    void addResult(int statement, const QString &sql, const QList<Core::ColumnMeta> &columns);
    void statementFinished(int statement, const QString &sql, bool ok, const Core::DbError &error, qint64 elapsedMs, qint64 affected, qint64 rows, bool truncated);
    void appendMessage(const QString &text);
    void showResultMenu(Result *result, const QPoint &pos);
    Result *currentResult();

    void reloadSnippets();
    void insertSnippet(const Core::Snippet &snippet);
    void newSnippet();
    void deleteSnippet(const QString &name);
    void reloadHistory();

    QPointer<ConnectionManager> m_manager;
    QUuid m_connection;
    QString m_database;
    Core::Engine m_engine;
    const QString m_key; // connessione dedicata
    int m_number; // "Query N"

    KTextEditor::Document *m_doc = nullptr;
    KTextEditor::View *m_view = nullptr;
    SqlCompletionModel *m_completion = nullptr;
    QStringList m_columnsRequested;

    bool m_running = false;
    bool m_inTransaction = false;
    quint64 m_generation = 0;
    std::shared_ptr<std::atomic_bool> m_stopFlag;
    QString m_status;
    int m_okCount = 0;
    int m_errorCount = 0;
    qint64 m_totalMs = 0;

    QComboBox *m_connectionCombo = nullptr;
    QComboBox *m_databaseCombo = nullptr;
    KMessageWidget *m_message = nullptr;
    QSplitter *m_mainSplitter = nullptr;
    QSplitter *m_editorSplitter = nullptr;
    QTabWidget *m_results = nullptr;
    QPlainTextEdit *m_messages = nullptr;
    QList<Result> m_resultTabs;
    QTabWidget *m_side = nullptr;

    QList<Core::Snippet> m_snippets;
    QLineEdit *m_snippetFilter = nullptr;
    QComboBox *m_snippetLabel = nullptr;
    QListWidget *m_snippetList = nullptr;
    QLineEdit *m_historyFilter = nullptr;
    QTreeWidget *m_historyTree = nullptr;

    QAction *m_runAction = nullptr;
    QAction *m_runSelectedAction = nullptr;
    QAction *m_runCurrentAction = nullptr;
    QAction *m_stopAction = nullptr;
    QAction *m_explainAction = nullptr;
    QAction *m_formatAction = nullptr;
    QAction *m_minifyAction = nullptr;
    QAction *m_builderAction = nullptr;
    QAction *m_openAction = nullptr;
    QAction *m_continueOnErrorAction = nullptr;
    QAction *m_sidePanelAction = nullptr;
    QAction *m_copyResultAction = nullptr;
};

} // namespace SQLNav::Ui
