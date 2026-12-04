// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "core/admin/servermonitor.h"

#include <QHash>
#include <QSet>
#include <QUuid>
#include <QWidget>

class QAction;
class QComboBox;
class QLabel;
class QLineEdit;
class QModelIndex;
class QStackedWidget;
class QStandardItemModel;
class QTabBar;
class QTimer;
class QTreeView;
class QTreeWidget;
class QTreeWidgetItem;

namespace SQLNav::Ui
{

class ConnectionManager;
class MonitorProxy;

/// Scheda "Monitor del server" per una famiglia di motori (MySQL/MariaDB o
/// PostgreSQL): a sinistra le connessioni da controllare, a destra processi,
/// variabili e stato di quelle spuntate. Ogni server si legge su una
/// connessione dedicata, così la scheda non blocca le altre.
class ServerMonitorView : public QWidget
{
    Q_OBJECT

public:
    enum Page {
        ProcessPage,
        VariablePage,
        StatusPage,
    };
    enum ProcessColumn {
        ServerColumn,
        IdColumn,
        UserColumn,
        HostColumn,
        DatabaseColumn,
        CommandColumn,
        TimeColumn,
        StateColumn,
        InfoColumn,
    };

    /// family: Engine::MySQL (anche MariaDB) o Engine::PostgreSQL.
    /// checked: connessione da spuntare subito (se della famiglia).
    ServerMonitorView(ConnectionManager *manager, Core::Engine family, const QUuid &checked = QUuid(), QWidget *parent = nullptr);
    ~ServerMonitorView() override;

    Core::Engine family() const;
    QString title() const;
    QString statusText() const;

    // Per i test.
    QList<QUuid> servers() const;
    void setServerChecked(const QUuid &id, bool checked);
    QList<QUuid> checkedServers() const;
    void setPage(Page page);
    Page page() const;
    /// Righe mostrate nella pagina (ordinate e filtrate).
    QTreeView *view(Page page) const;
    void setFilter(const QString &text);
    /// Riga del processo nella vista (-1 se assente).
    int processRow(const QUuid &server, qlonglong id) const;
    void selectProcess(const QUuid &server, qlonglong id);
    /// Termina il processo selezionato; confirm: chiede conferma.
    void endSelectedProcess(bool confirm = true);
    void setPinned(const QUuid &server, qlonglong id, bool pinned);
    void clearPinned();
    bool isPinned(const QUuid &server, qlonglong id) const;
    /// Secondi dell'aggiornamento automatico (0 = spento).
    void setAutoRefresh(int seconds);
    int autoRefresh() const;
    bool isBusy() const;
    QString serverError(const QUuid &id) const;
    QAction *refreshAction() const;
    QAction *endProcessAction() const;

public Q_SLOTS:
    void refresh();

Q_SIGNALS:
    void statusChanged();
    /// Letti i dati di un server (anche con errore).
    void serverRefreshed(const QUuid &id);

private:
    struct ServerData {
        bool loaded = false;
        bool loading = false;
        bool waitingOpen = false;
        QString error;
        qlonglong own = -1;
        QList<Core::ServerProcess> processes;
        QList<Core::ServerVariable> variables;
        QList<Core::ServerVariable> status;
        bool variablesLoaded = false;
        bool statusLoaded = false;
    };

    void fillServers();
    void serverToggled(QTreeWidgetItem *item);
    void connectionStateChanged(const QUuid &id);
    void refreshServer(const QUuid &id, bool all);
    void rebuild();
    void rebuildProcesses();
    void rebuildVariables(Page page);
    void updateActions();
    void updateServerItem(const QUuid &id);
    void showProcessMenu(const QPoint &pos);
    bool selectedProcess(QUuid *server, qlonglong *id) const;
    QString serverName(const QUuid &id) const;

    ConnectionManager *m_manager;
    Core::Engine m_family;
    QHash<QUuid, ServerData> m_data;
    QSet<QUuid> m_dedicated; // connessioni dedicate da chiudere
    QSet<std::pair<QUuid, qlonglong>> m_pinned;
    int m_autoRefresh = 0;

    QTreeWidget *m_servers;
    QLineEdit *m_serverSearch;
    QTabBar *m_pages;
    QLineEdit *m_filter;
    QStackedWidget *m_stack;
    QStandardItemModel *m_models[3];
    MonitorProxy *m_proxies[3];
    QTreeView *m_views[3];
    QLabel *m_status;
    QComboBox *m_autoRefreshCombo;
    QTimer *m_timer;
    QAction *m_refreshAction;
    QAction *m_endAction;
};

} // namespace SQLNav::Ui
