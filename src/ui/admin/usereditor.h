// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "core/admin/useradmin.h"
#include "ui/design/editortab.h"

class KMessageWidget;
class QAction;
class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QSpinBox;
class QTabWidget;
class QTableWidget;
class QTreeWidget;

namespace SQLNav::Ui
{

class ConnectionManager;

/// Scheda di un utente (MySQL/MariaDB) o ruolo (PostgreSQL): generale,
/// avanzate, privilegi del server, privilegi sugli oggetti, anteprima SQL.
/// Il salvataggio applica solo le differenze (CREATE/ALTER/RENAME/GRANT/REVOKE).
class UserEditor : public EditorTab
{
    Q_OBJECT

public:
    enum Page {
        GeneralPage,
        AdvancedPage,
        ServerPage,
        ObjectPage,
        PreviewPage,
    };

    /// name nullo: utente nuovo. database: connessione da usare (PostgreSQL:
    /// i privilegi su schemi e tabelle sono quelli di questo database).
    UserEditor(ConnectionManager *manager, const QUuid &connection, const QString &database, const QString &name, const QString &host, QWidget *parent = nullptr);

    QUuid connectionId() const override;
    const Core::ObjectRef &object() const override;
    QString title() const override;
    QString statusText() const override;
    bool hasChanges() const override;
    bool confirmDiscard() override;

    bool isNew() const;
    /// Identità salvata (vuota per un utente nuovo non ancora salvato).
    QString userName() const;
    QString userHost() const;
    QString database() const;
    bool isLoaded() const;
    bool isBusy() const;
    QString lastError() const;

    void reload();
    void save();
    void setPage(Page page);
    Page page() const;
    QWidget *field(const QString &objectName) const;
    /// Account come descritto dalla scheda.
    Core::UserAccount account() const;
    Core::UserServer server() const;
    const Core::PrivilegeCatalog &privilegeCatalog() const;
    void setServerPrivilege(const QString &privilege, bool granted);
    bool serverPrivilege(const QString &privilege) const;
    /// Riga dei privilegi sull'oggetto (aggiunta se manca); restituisce la riga.
    int addGrant(const Core::ObjectGrant &grant);
    void setGrantPrivilege(int row, const QString &privilege, bool granted);
    void removeGrant(int row);
    int grantRows() const;
    QString previewText() const;

Q_SIGNALS:
    /// Utente salvato (anche in parte): l'elenco va riletto.
    void userSaved(const QUuid &connection);

private:
    QWidget *createGeneralPage();
    QWidget *createAdvancedPage();
    QWidget *createServerPage();
    QWidget *createObjectPage();
    QWidget *createPreviewPage();
    void showAccount(const Core::UserAccount &account);
    void fillServerPrivileges();
    void setupGrantColumns();
    void addGrantDialog();
    void changed();
    void updateStates();
    void updatePreview();
    void showMessage(int type, const QString &text);
    const QString *password(QString *storage) const;
    Core::UserAccount defaults() const;
    QString connectionName() const;

    ConnectionManager *m_manager;
    QUuid m_connection;
    QString m_database;
    Core::Engine m_engine;
    Core::ObjectRef m_object;
    Core::UserServer m_server;
    Core::PrivilegeCatalog m_catalog;
    Core::UserAccount m_before;
    bool m_isNew;
    bool m_loaded = false;
    bool m_busy = false;
    bool m_filling = false;
    QString m_lastError;
    QStringList m_grantColumns; // privilegi delle colonne della tabella degli oggetti

    QAction *m_saveAction;
    QAction *m_reloadAction;
    KMessageWidget *m_message;
    QTabWidget *m_tabs;
    QLineEdit *m_name;
    QLineEdit *m_host = nullptr;
    QLineEdit *m_password;
    QLineEdit *m_confirm;
    QLabel *m_plugin = nullptr;
    QSpinBox *m_maxQueries = nullptr;
    QSpinBox *m_maxUpdates = nullptr;
    QSpinBox *m_maxConnections = nullptr;
    QSpinBox *m_maxUserConnections = nullptr;
    QComboBox *m_expiry = nullptr;
    QSpinBox *m_expiryDays = nullptr;
    QCheckBox *m_locked = nullptr;
    QComboBox *m_sslType = nullptr;
    QLineEdit *m_cipher = nullptr;
    QLineEdit *m_issuer = nullptr;
    QLineEdit *m_subject = nullptr;
    QSpinBox *m_connectionLimit = nullptr;
    QLineEdit *m_validUntil = nullptr;
    QTreeWidget *m_serverPrivileges;
    QTableWidget *m_grants;
    QAction *m_addGrantAction;
    QAction *m_removeGrantAction;
    QPlainTextEdit *m_preview;
};

} // namespace SQLNav::Ui
