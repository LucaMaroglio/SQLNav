// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "core/transfer/tablecopy.h"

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

/// Avanzamento della copia di tabelle fra database (trascinamento nel
/// navigatore): sorgente, destinazione, tabelle, record, errori, registro.
/// Usa due connessioni dedicate, così il navigatore resta utilizzabile.
class TableCopyDialog : public QDialog
{
    Q_OBJECT

public:
    TableCopyDialog(ConnectionManager *manager, const QUuid &source, const QUuid &target, const Core::TableCopyOptions &options, QWidget *parent = nullptr);
    ~TableCopyDialog() override;

    void start();
    bool isRunning() const
    {
        return m_running;
    }
    bool succeeded() const
    {
        return m_succeeded;
    }
    Core::TableCopyStatus status() const
    {
        return m_status;
    }
    QString logText() const;

    /// Copia avviata dal trascinamento: controlla le tabelle già presenti
    /// nella destinazione (chiede se sostituirle o saltarle), poi apre la
    /// finestra di avanzamento non modale. Al termine si rilegge il catalogo
    /// della destinazione.
    static void copy(QWidget *parent,
                     ConnectionManager *manager,
                     const QUuid &source,
                     const QList<Core::ObjectRef> &tables,
                     const QUuid &target,
                     const QString &targetDatabase,
                     const QString &targetSchema,
                     bool data);

Q_SIGNALS:
    void finished(bool ok);

protected:
    void closeEvent(QCloseEvent *event) override;

private:
    void updateStatus(const Core::TableCopyStatus &status);
    void appendLog(const QString &line);
    void done(bool ok, const QString &fatal);
    QString targetKey() const;

    QPointer<ConnectionManager> m_manager;
    QUuid m_source;
    QUuid m_target;
    Core::TableCopyOptions m_options;
    const QString m_key;
    std::shared_ptr<std::atomic_bool> m_stop;
    bool m_running = false;
    bool m_succeeded = false;
    bool m_closeWhenDone = false;
    Core::TableCopyStatus m_status;

    QLabel *m_tables = nullptr;
    QLabel *m_records = nullptr;
    QLabel *m_errors = nullptr;
    QLabel *m_warnings = nullptr;
    QLabel *m_time = nullptr;
    QLabel *m_current = nullptr;
    QProgressBar *m_progress = nullptr;
    QPlainTextEdit *m_log = nullptr;
    QDialogButtonBox *m_buttons = nullptr;
    QPushButton *m_stopButton = nullptr;
};

} // namespace SQLNav::Ui
