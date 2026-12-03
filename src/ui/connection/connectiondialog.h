// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "core/connection/connectionprofile.h"
#include "core/connection/session.h"

#include <QDialog>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QSpinBox;
class QTabWidget;
class KPasswordLineEdit;

namespace SQLNav::Ui
{

class ConnectionManager;

/// Creazione e modifica di un profilo di connessione.
class ConnectionDialog : public QDialog
{
    Q_OBJECT

public:
    /// isNew: titolo "Nuova connessione" e nome proposto in automatico.
    ConnectionDialog(const Core::ConnectionProfile &profile, bool isNew, ConnectionManager *manager, QWidget *parent = nullptr);
    ~ConnectionDialog() override;

    Core::ConnectionProfile profile() const;
    Core::Secrets secrets() const;

    void accept() override;

private:
    QWidget *createGeneralTab();
    QWidget *createAdvancedTab();
    QWidget *createDatabasesTab();
    QWidget *createSslTab();
    QWidget *createSshTab();
    QWidget *fileField(QLineEdit *edit, const QString &caption, bool save = false);

    void load(const Core::ConnectionProfile &p);
    void updateVisibility();
    bool validate(QString *error) const;
    void testConnection();
    void fetchDatabases();
    void setStatus(const QString &html, bool busy = false);

    ConnectionManager *m_manager;
    Core::ConnectionProfile m_original;
    bool m_isNew;

    QTabWidget *m_tabs = nullptr;
    QLabel *m_status = nullptr;
    QPushButton *m_testButton = nullptr;

    // Generale
    QLineEdit *m_name = nullptr;
    QComboBox *m_group = nullptr;
    QComboBox *m_environment = nullptr;
    QList<QWidget *> m_networkRows;
    QList<QWidget *> m_sqliteRows;
    QLineEdit *m_host = nullptr;
    QSpinBox *m_port = nullptr;
    QLineEdit *m_user = nullptr;
    KPasswordLineEdit *m_password = nullptr;
    QCheckBox *m_savePassword = nullptr;
    QLineEdit *m_initialDb = nullptr;
    QLabel *m_initialDbLabel = nullptr;
    QLineEdit *m_sqliteFile = nullptr;
    QCheckBox *m_sqliteCreate = nullptr;

    // Avanzate
    QCheckBox *m_autoConnect = nullptr;
    QSpinBox *m_timeout = nullptr;
    QSpinBox *m_keepAlive = nullptr;
    QCheckBox *m_compression = nullptr;
    QLineEdit *m_socket = nullptr;
    QLineEdit *m_charset = nullptr;
    QList<QWidget *> m_mysqlOnly;

    // Database
    QCheckBox *m_customList = nullptr;
    QListWidget *m_dbList = nullptr;
    QPushButton *m_fetchDbs = nullptr;

    // SSL
    QComboBox *m_sslMode = nullptr;
    QLineEdit *m_sslCa = nullptr;
    QLineEdit *m_sslCert = nullptr;
    QLineEdit *m_sslKey = nullptr;
    QLineEdit *m_sslCipher = nullptr;

    // SSH
    QCheckBox *m_sshEnabled = nullptr;
    QWidget *m_sshBox = nullptr;
    QLineEdit *m_sshHost = nullptr;
    QSpinBox *m_sshPort = nullptr;
    QLineEdit *m_sshUser = nullptr;
    QComboBox *m_sshAuth = nullptr;
    KPasswordLineEdit *m_sshSecret = nullptr;
    QLabel *m_sshSecretLabel = nullptr;
    QLineEdit *m_sshKeyFile = nullptr;
    QWidget *m_sshKeyRow = nullptr;
    QCheckBox *m_sshSave = nullptr;
    QCheckBox *m_sshCompression = nullptr;

    int m_networkTabs[4] = {-1, -1, -1, -1};
    bool m_testing = false;
};

} // namespace SQLNav::Ui
