// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "core/admin/databaseadmin.h"

#include <QDialog>
#include <QPointer>
#include <QUuid>

#include <functional>

class QComboBox;
class QDialogButtonBox;
class QFormLayout;
class QLabel;
class QLineEdit;

namespace SQLNav::Ui
{

class ConnectionManager;

/// Database nuovo o proprietà di un database esistente. I valori fra cui
/// scegliere si leggono dal server; con OK la finestra esegue le istruzioni e
/// resta aperta se il server le rifiuta.
class DatabaseDialog : public QDialog
{
    Q_OBJECT

public:
    /// database vuoto = database nuovo.
    DatabaseDialog(ConnectionManager *manager, const QUuid &connection, const QString &database, QWidget *parent = nullptr);

    /// Chiamata prima di rinominare; se restituisce false non si esegue niente.
    void setBeforeRename(std::function<bool()> check);

    bool isNew() const
    {
        return m_isNew;
    }
    /// Valori letti dal server (la finestra è utilizzabile).
    bool isLoaded() const
    {
        return m_loaded;
    }
    /// Proprietà indicate nei campi; dopo OK, il nome com'è nel server.
    Core::DatabaseProperties properties() const;

    void accept() override;
    void reject() override;

private:
    QComboBox *addCombo(QFormLayout *form, const QString &label, const QString &objectName);
    void load();
    void fill(const Core::DatabaseOptions &options, const Core::DatabaseProperties &current);
    void updateCollations();
    void updateState();
    void setStatus(const QString &text, bool error = false);
    void finished(const QString &error);

    QPointer<ConnectionManager> m_manager;
    const QUuid m_connection;
    const QString m_database;
    const bool m_isNew;
    const bool m_postgres;
    bool m_loaded = false;
    bool m_running = false;
    Core::DatabaseOptions m_options;
    Core::DatabaseProperties m_original;
    std::function<bool()> m_beforeRename;

    QLineEdit *m_name = nullptr;
    QComboBox *m_owner = nullptr; // PostgreSQL
    QComboBox *m_charset = nullptr;
    QComboBox *m_collation = nullptr;
    QComboBox *m_ctype = nullptr; // PostgreSQL
    QLabel *m_status = nullptr;
    QDialogButtonBox *m_buttons = nullptr;
};

} // namespace SQLNav::Ui
