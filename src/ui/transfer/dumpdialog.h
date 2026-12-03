// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "core/transfer/sqldump.h"

#include <QDialog>
#include <QPointer>
#include <QUuid>

#include <atomic>
#include <memory>

class QDialogButtonBox;
class QLabel;
class QPlainTextEdit;
class QProgressBar;
class QPushButton;

namespace SQLNav::Ui
{

class ConnectionManager;

/// Avanzamento di un dump SQL: server, database, file, oggetti, record,
/// errori, tempo, barra e registro. Il dump parte con start() e usa una
/// connessione dedicata, così il navigatore resta utilizzabile.
class DumpDialog : public QDialog
{
    Q_OBJECT

public:
    DumpDialog(ConnectionManager *manager, const QUuid &connection, const Core::SqlDumpOptions &options, const QString &path, QWidget *parent = nullptr);
    ~DumpDialog() override;

    void start();
    bool isRunning() const
    {
        return m_running;
    }
    bool succeeded() const
    {
        return m_succeeded;
    }
    Core::SqlDumpStatus status() const
    {
        return m_status;
    }
    QString logText() const;

    /// Chiede il file e avvia il dump in una finestra non modale.
    /// tables vuoto = tutto il database (o gli schemi indicati).
    static void dump(QWidget *parent,
                     ConnectionManager *manager,
                     const QUuid &connection,
                     const QString &database,
                     const QStringList &schemas,
                     const QStringList &tables,
                     bool structureOnly);

Q_SIGNALS:
    void finished(bool ok);

protected:
    void closeEvent(QCloseEvent *event) override;

private:
    void updateStatus(const Core::SqlDumpStatus &status);
    void appendLog(const QString &line);
    void done(bool ok, const QString &fatal);

    QPointer<ConnectionManager> m_manager;
    QUuid m_connection;
    Core::SqlDumpOptions m_options;
    QString m_path;
    const QString m_key;
    std::shared_ptr<std::atomic_bool> m_stop;
    bool m_running = false;
    bool m_succeeded = false;
    bool m_closeWhenDone = false;
    Core::SqlDumpStatus m_status;

    QLabel *m_objects = nullptr;
    QLabel *m_records = nullptr;
    QLabel *m_errors = nullptr;
    QLabel *m_time = nullptr;
    QLabel *m_current = nullptr;
    QProgressBar *m_progress = nullptr;
    QPlainTextEdit *m_log = nullptr;
    QDialogButtonBox *m_buttons = nullptr;
    QPushButton *m_stopButton = nullptr;
};

/// "hh:mm:ss" (o "mm:ss" sotto l'ora) per i tempi delle operazioni lunghe.
QString formatDuration(qint64 ms);

} // namespace SQLNav::Ui
