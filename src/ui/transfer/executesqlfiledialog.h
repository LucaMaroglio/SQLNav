// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "core/transfer/sqlimport.h"

#include <QDialog>
#include <QPointer>
#include <QUuid>

#include <atomic>
#include <memory>

class QCheckBox;
class QComboBox;
class QDialogButtonBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QProgressBar;
class QPushButton;
class QTabWidget;
class QTreeWidget;

namespace SQLNav::Ui
{

class ConnectionManager;

/// Esegui file SQL: schede Generale (file, codifica, opzioni, avanzamento) e
/// Registro (messaggi ed elenco degli errori con riga e istruzione). Usa una
/// connessione dedicata sul database scelto.
class ExecuteSqlFileDialog : public QDialog
{
    Q_OBJECT

public:
    ExecuteSqlFileDialog(ConnectionManager *manager, const QUuid &connection, const QString &database, QWidget *parent = nullptr);
    ~ExecuteSqlFileDialog() override;

    void setFile(const QString &path);
    void setContinueOnError(bool on);
    void setSingleTransaction(bool on);
    void start();
    bool isRunning() const
    {
        return m_running;
    }
    bool succeeded() const
    {
        return m_succeeded;
    }
    Core::SqlImportStatus status() const
    {
        return m_status;
    }
    int errorCount() const;
    QString logText() const;

Q_SIGNALS:
    /// Fine dell'esecuzione: il database può essere cambiato (catalogo da rileggere).
    void executed(const QUuid &connection, const QString &database);

protected:
    void closeEvent(QCloseEvent *event) override;

private:
    void browse();
    void updateStatus(const Core::SqlImportStatus &status);
    void addError(const Core::SqlImportError &error);
    void appendLog(const QString &line);
    void done(bool ok, const QString &fatal);
    void updateButtons();

    QPointer<ConnectionManager> m_manager;
    QUuid m_connection;
    QString m_database;
    const QString m_key;
    std::shared_ptr<std::atomic_bool> m_stop;
    bool m_running = false;
    bool m_succeeded = false;
    bool m_closeWhenDone = false;
    Core::SqlImportStatus m_status;

    QTabWidget *m_tabs = nullptr;
    QLineEdit *m_file = nullptr;
    QComboBox *m_encoding = nullptr;
    QCheckBox *m_continueOnError = nullptr;
    QCheckBox *m_singleTransaction = nullptr;
    QProgressBar *m_progress = nullptr;
    QLabel *m_statements = nullptr;
    QLabel *m_errors = nullptr;
    QLabel *m_time = nullptr;
    QPlainTextEdit *m_log = nullptr;
    QTreeWidget *m_errorList = nullptr;
    QDialogButtonBox *m_buttons = nullptr;
    QPushButton *m_startButton = nullptr;
    QPushButton *m_stopButton = nullptr;
};

} // namespace SQLNav::Ui
