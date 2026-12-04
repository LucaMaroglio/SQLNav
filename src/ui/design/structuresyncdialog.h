// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "core/design/structuresync.h"

#include <QDialog>
#include <QElapsedTimer>
#include <QHash>
#include <QSet>
#include <QUuid>

class QCheckBox;
class QComboBox;
class QLabel;
class QPlainTextEdit;
class QPushButton;
class QStackedWidget;
class QTabBar;
class QToolButton;
class QTreeWidget;
class QTreeWidgetItem;

namespace SQLNav::Ui
{

class ConnectionManager;

/// Sincronizzazione della struttura (Strumenti ▸ Sincronizzazione struttura):
///   1. origine e destinazione (connessione, database, schema), opzioni;
///   2. confronto: oggetti raggruppati per operazione o per tipo, con le
///      caselle di spunta, confronto affiancato del DDL e script dell'oggetto;
///   3. script di distribuzione (modificabile) ed esecuzione con registro.
/// Finestra non modale; usa connessioni dedicate, chiuse alla fine.
class StructureSyncDialog : public QDialog
{
    Q_OBJECT

public:
    enum Page {
        SetupPage,
        ComparePage,
        DeployPage,
    };
    enum class Grouping {
        Operation,
        ObjectType,
    };

    explicit StructureSyncDialog(ConnectionManager *manager, QWidget *parent = nullptr);
    ~StructureSyncDialog() override;

    void setSource(const QUuid &id, const QString &database, const QString &schema = QString());
    void setTarget(const QUuid &id, const QString &database, const QString &schema = QString());
    void swapSides();

    Core::SyncOptions options() const;
    void setOptions(const Core::SyncOptions &options);

    // Uso dai test.
    Page page() const;
    bool canCompare() const;
    void compare();
    bool isBusy() const
    {
        return m_busy;
    }
    QString lastError() const
    {
        return m_lastError;
    }
    const QList<Core::SyncItem> &items() const
    {
        return m_items;
    }
    void setGrouping(Grouping grouping);
    QTreeWidget *tree() const
    {
        return m_tree;
    }
    /// Seleziona (spunta) l'oggetto `index` di items().
    void setItemChecked(int index, bool checked);
    /// Mostra il confronto dell'oggetto `index`.
    void showItem(int index);
    QString sourceDdlText() const;
    QString targetDdlText() const;
    QString groupText(Core::SyncOperation operation) const;
    void deploy();
    QString scriptText() const;
    void setScriptText(const QString &text);
    void setContinueOnError(bool on);
    void execute();
    int executedStatements() const
    {
        return m_done;
    }
    int failedStatements() const
    {
        return m_errors;
    }
    QString logText() const;

Q_SIGNALS:
    void compared();
    void executed(bool ok);
    void openInQueryEditor(const QUuid &connection, const QString &database, const QString &sql);

protected:
    void closeEvent(QCloseEvent *event) override;

private:
    struct Side {
        QComboBox *connection = nullptr;
        QComboBox *database = nullptr;
        QComboBox *schema = nullptr;
        QLabel *schemaLabel = nullptr;
        QLabel *info = nullptr;
        QString pendingDatabase;
        QString pendingSchema;
    };

    QWidget *createSetupPage();
    QWidget *createOptionsPage();
    QWidget *createComparePage();
    QWidget *createDeployPage();
    QWidget *createSide(Side *side, const QString &title);
    void fillConnections(Side *side);
    void connectionChanged(Side *side);
    void fillDatabases(Side *side);
    void fillSchemas(Side *side);
    void updateSideInfo(Side *side);
    void updateHeader();
    void updateButtons();
    QUuid sideId(const Side &side) const;
    QString sideDatabase(const Side &side) const;
    QString sideSchema(const Side &side) const;
    QString targetKey() const;
    void setPage(Page page);
    void fillTree();
    void updateGroupCounts();
    void itemChanged(QTreeWidgetItem *item);
    void currentItemChanged();
    void showDdl(const QString &source, const QString &target);
    void appendLog(const QString &text);
    void updateProgress();
    void finishExecution(bool ok, const QString &fatal);
    void saveOptions() const;

    ConnectionManager *m_manager;
    const QString m_key;
    QStackedWidget *m_pages = nullptr;
    QLabel *m_header = nullptr;
    Side m_source;
    Side m_target;
    QLabel *m_engineWarning = nullptr;
    QHash<QString, QCheckBox *> m_optionBoxes;
    // Confronto
    QComboBox *m_grouping = nullptr;
    QTreeWidget *m_tree = nullptr;
    QTabBar *m_detailTabs = nullptr;
    QStackedWidget *m_detailPages = nullptr;
    QPlainTextEdit *m_sourceDdl = nullptr;
    QPlainTextEdit *m_targetDdl = nullptr;
    QPlainTextEdit *m_itemScript = nullptr;
    // Distribuzione
    QTabBar *m_deployTabs = nullptr;
    QStackedWidget *m_deployPages = nullptr;
    QPlainTextEdit *m_script = nullptr;
    QPlainTextEdit *m_log = nullptr;
    QLabel *m_progress = nullptr;
    QLabel *m_success = nullptr;
    QLabel *m_errorCount = nullptr;
    QLabel *m_time = nullptr;
    QCheckBox *m_continueOnError = nullptr;
    QToolButton *m_scriptMenuButton = nullptr;
    // Pulsanti
    QPushButton *m_back = nullptr;
    QPushButton *m_recompare = nullptr;
    QPushButton *m_next = nullptr; // Confronta / Distribuisci / Esegui
    QPushButton *m_close = nullptr;

    QList<Core::SyncItem> m_items;
    QSet<QString> m_schemasRefreshed;
    QUuid m_comparedSource;
    QUuid m_comparedTarget;
    QString m_comparedTargetDatabase;
    QString m_comparedTargetSchema;
    Core::Engine m_targetEngine = Core::Engine::SQLite;
    bool m_busy = false;
    bool m_filling = false;
    bool m_executed = false;
    QString m_lastError;
    int m_total = 0;
    int m_done = 0;
    int m_errors = 0;
    QElapsedTimer m_timer;
};

} // namespace SQLNav::Ui
