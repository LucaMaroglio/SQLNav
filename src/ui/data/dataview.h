// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "core/catalog/catalog.h"
#include "core/data/tablequery.h"
#include "core/driver/sqldialect.h"

#include <QUuid>
#include <QWidget>

#include <atomic>
#include <memory>

class KMessageWidget;
class QAction;
class QLabel;
class QLineEdit;
class QSpinBox;
class QStackedWidget;
class QTableView;
class QToolButton;

namespace SQLNav::Ui
{

class ConnectionManager;
class FilterPanel;
class FormView;
class SortPanel;
class TableDataModel;

/// Scheda "dati" di una tabella o vista: griglia o form, filtro, ordinamento,
/// paginazione, modifiche raccolte e applicate in una transazione dopo
/// l'anteprima SQL.
class DataView : public QWidget
{
    Q_OBJECT

public:
    DataView(ConnectionManager *manager, const QUuid &connection, const Core::ObjectRef &object, QWidget *parent = nullptr);
    ~DataView() override;

    QUuid connectionId() const;
    const Core::ObjectRef &object() const;
    /// Titolo della scheda: oggetto@database (connessione).
    QString title() const;
    /// Testo per la barra di stato ("1000 record nella pagina 1").
    QString statusText() const;
    bool hasChanges() const;

    /// Chiede cosa fare delle modifiche in sospeso (applica/scarta/annulla).
    /// true se si può procedere (chiudere la scheda, cambiare pagina…).
    bool confirmDiscard();

    void reload();
    /// Copia le celle selezionate come TSV (Modifica ▸ Copia).
    void copySelection();

Q_SIGNALS:
    void statusChanged();
    void titleChanged();

private:
    void setupUi();
    void setupActions();
    void loadPage(qint64 page);
    void goToLastPage();
    void stop();
    void onFirstBlock(const QList<Core::ColumnMeta> &meta);
    void onLoadFinished(const Core::DbError &error);
    void updateState();
    void applyChanges();
    /// Modalità "salvataggio automatico": le modifiche di un record si applicano
    /// quando si passa a un altro record.
    bool isAutoApply() const;
    /// Applica subito le modifiche delle righe indicate, senza anteprima,
    /// attendendo l'esito (l'input dell'utente resta in coda nel frattempo).
    bool applyRowsNow(const QList<int> &rows);
    /// Salvataggio automatico delle righe modificate diverse da quella corrente.
    void autoApplyOtherRows();
    void revertChanges();
    void addRecord();
    void deleteRecords();
    void editValue(int row, int column);
    void setNull();
    void copyAs(int format);
    void filterByCurrentValue();
    void sortByColumn(int column, int direction); // direction: 1 asc, -1 desc, 0 nessuno
    void setPageSize(qint64 size);
    void showGridMenu(const QPoint &pos);
    void showForm(bool form);
    void moveRecord(int delta);
    void showError(const QString &message);
    void onConnectionStateChanged(const QUuid &id);

    QList<int> selectedRows() const;
    int currentRow() const;
    int currentColumn() const;
    Core::TableQuery currentQuery(qint64 page) const;
    Core::EditTarget editTarget() const;
    bool isTable() const;

    ConnectionManager *m_manager;
    QUuid m_connection;
    Core::ObjectRef m_object;
    Core::Engine m_engine;

    // Stato caricato al primo accesso.
    bool m_initialized = false;
    QList<Core::ColumnInfo> m_columnInfo;
    Core::SqlDialect m_dialect;
    bool m_withRowid = false;
    QStringList m_keyNames; // colonne chiave per le modifiche

    Core::Filter m_filter;
    QList<Core::SortKey> m_sort;
    qint64 m_page = 0;
    qint64 m_pageSize = 1000; // < 0 = tutte le righe
    qint64 m_total = -1; // righe totali, se note
    QString m_sql;
    bool m_loading = false;
    bool m_applying = false;
    bool m_connectionLost = false;
    quint64 m_generation = 0;
    std::shared_ptr<std::atomic_bool> m_stopFlag;
    QString m_lastError;
    // Posizione da ripristinare dopo la rilettura della pagina.
    int m_restoreRow = -1;
    int m_restoreColumn = -1;

    TableDataModel *m_model;
    QStackedWidget *m_stack;
    QTableView *m_table;
    FormView *m_form;
    FilterPanel *m_filterPanel;
    SortPanel *m_sortPanel;
    KMessageWidget *m_message;
    QLineEdit *m_sqlLine;
    QSpinBox *m_pageSpin;
    QLabel *m_pageInfo;
    QToolButton *m_pageSizeButton;

    QAction *m_applyAction;
    QAction *m_revertAction;
    QAction *m_addAction;
    QAction *m_deleteAction;
    QAction *m_refreshAction;
    QAction *m_stopAction;
    QAction *m_editValueAction;
    QAction *m_setNullAction;
    QAction *m_filterAction;
    QAction *m_sortAction;
    QAction *m_previewAction;
    QAction *m_autoApplyAction;
    QAction *m_firstAction;
    QAction *m_prevAction;
    QAction *m_nextAction;
    QAction *m_lastAction;
    QAction *m_gridAction;
    QAction *m_formAction;
    QAction *m_copyAction;
    QAction *m_prevRecordAction;
    QAction *m_nextRecordAction;
    QLabel *m_recordInfo;
    QWidget *m_recordNav;
};

} // namespace SQLNav::Ui
