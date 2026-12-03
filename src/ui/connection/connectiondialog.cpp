// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "ui/connection/connectiondialog.h"

#include "ui/appearance.h"

#include "core/driver/connection.h"
#include "ui/connection/connectionmanager.h"
#include "ui/connection/connectionui.h"

#include <KLocalizedString>
#include <KMessageBox>
#include <KPasswordLineEdit>

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPointer>
#include <QPushButton>
#include <QSpinBox>
#include <QTabWidget>
#include <QToolButton>
#include <QVBoxLayout>

namespace SQLNav::Ui
{

using namespace SQLNav::Core;

namespace
{
enum NetworkTab {
    AdvancedTab = 0,
    DatabasesTab,
    SslTab,
    SshTab
};

QFormLayout *makeForm(QWidget *page)
{
    auto *form = new QFormLayout(page);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    return form;
}

void setFormRowVisible(QWidget *field, bool visible)
{
    if (auto *form = qobject_cast<QFormLayout *>(field->parentWidget() ? field->parentWidget()->layout() : nullptr)) {
        form->setRowVisible(field, visible);
    } else {
        field->setVisible(visible);
    }
}
} // namespace

ConnectionDialog::ConnectionDialog(const ConnectionProfile &profile, bool isNew, ConnectionManager *manager, QWidget *parent)
    : QDialog(parent)
    , m_manager(manager)
    , m_original(profile)
    , m_isNew(isNew)
{
    setWindowTitle(isNew ? i18n("New Connection — %1", engineDisplayName(profile.engine))
                         : i18n("Edit Connection — %1", engineDisplayName(profile.engine)));
    setWindowIcon(engineIcon(profile.engine));

    m_tabs = new QTabWidget(this);
    m_tabs->addTab(createGeneralTab(), i18n("General"));
    m_networkTabs[AdvancedTab] = m_tabs->addTab(createAdvancedTab(), i18n("Advanced"));
    m_networkTabs[DatabasesTab] = m_tabs->addTab(createDatabasesTab(), i18n("Databases"));
    m_networkTabs[SslTab] = m_tabs->addTab(createSslTab(), i18n("SSL/TLS"));
    m_networkTabs[SshTab] = m_tabs->addTab(createSshTab(), i18n("SSH Tunnel"));

    m_status = new QLabel(this);
    m_status->setWordWrap(true);
    m_status->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_status->setMinimumHeight(fontMetrics().height() * 2);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, this);
    m_testButton = buttons->addButton(i18n("Test Connection"), QDialogButtonBox::ActionRole);
    m_testButton->setIcon(QIcon::fromTheme(QStringLiteral("network-connect")));
    connect(m_testButton, &QPushButton::clicked, this, &ConnectionDialog::testConnection);
    connect(buttons, &QDialogButtonBox::accepted, this, &ConnectionDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &ConnectionDialog::reject);

    auto *layout = new QVBoxLayout(this);
    layout->addWidget(m_tabs);
    layout->addWidget(m_status);
    layout->addWidget(buttons);

    load(profile);
    updateVisibility();
    resize(560, 520);

    // Password già salvate (solo in modifica).
    if (!isNew) {
        QPointer<ConnectionDialog> self(this);
        m_manager->loadSecrets(profile, [self](const Secrets &s) {
            if (!self) {
                return;
            }
            if (self->m_password->password().isEmpty()) {
                self->m_password->setPassword(s.password);
            }
            if (self->m_sshSecret->password().isEmpty()) {
                self->m_sshSecret->setPassword(s.sshSecret);
            }
        });
    }
}

ConnectionDialog::~ConnectionDialog() = default;

QWidget *ConnectionDialog::fileField(QLineEdit *edit, const QString &caption, bool save)
{
    auto *box = new QWidget;
    auto *h = new QHBoxLayout(box);
    h->setContentsMargins(0, 0, 0, 0);
    auto *browse = new QToolButton(box);
    browse->setIcon(QIcon::fromTheme(QStringLiteral("document-open")));
    browse->setToolTip(i18n("Browse…"));
    h->addWidget(edit, 1);
    h->addWidget(browse);
    connect(browse, &QToolButton::clicked, this, [this, edit, caption, save] {
        const QString start = edit->text().isEmpty() ? QDir::homePath() : QFileInfo(edit->text()).absolutePath();
        const QString file = save ? QFileDialog::getSaveFileName(this, caption, start, QString(), nullptr, QFileDialog::DontConfirmOverwrite)
                                  : QFileDialog::getOpenFileName(this, caption, start);
        if (!file.isEmpty()) {
            edit->setText(file);
        }
    });
    return box;
}

QWidget *ConnectionDialog::createGeneralTab()
{
    // Un solo QFormLayout per tutte le righe, così le etichette restano allineate;
    // le righe del motore non usato vengono nascoste in updateVisibility().
    auto *page = new QWidget;
    auto *form = makeForm(page);
    m_name = new QLineEdit(page);
    m_group = new QComboBox(page);
    m_group->setEditable(true);
    m_group->addItem(QString());
    QStringList groups;
    for (const auto &p : m_manager->store()->profiles()) {
        if (!p.group.isEmpty() && !groups.contains(p.group)) {
            groups.append(p.group);
        }
    }
    groups.sort(Qt::CaseInsensitive);
    m_group->addItems(groups);
    m_environment = new QComboBox(page);
    for (Environment e : {Environment::None, Environment::Development, Environment::Test, Environment::Production}) {
        QPixmap swatch(12, 12);
        swatch.fill(environmentColor(e).isValid() ? environmentColor(e) : Qt::transparent);
        m_environment->addItem(QIcon(swatch), environmentName(e), int(e));
    }
    m_environment->setToolTip(i18n("Marks the connection in the navigator, to tell test servers from production ones at a glance."));
    form->addRow(i18n("Connection name:"), m_name);
    form->addRow(i18n("Group:"), m_group);
    form->addRow(i18n("Environment:"), m_environment);

    // Motori client/server
    m_host = new QLineEdit(page);
    m_host->setToolTip(i18n("For MySQL and MariaDB, \"localhost\" uses the Unix socket; use 127.0.0.1 for TCP."));
    m_port = new QSpinBox(page);
    m_port->setRange(1, 65535);
    m_user = new QLineEdit(page);
    m_password = new KPasswordLineEdit(page);
    m_savePassword = new QCheckBox(i18n("Save password in the system keychain"), page);
    m_initialDb = new QLineEdit(page);
    m_initialDbLabel = new QLabel(page);
    form->addRow(i18n("Host:"), m_host);
    form->addRow(i18n("Port:"), m_port);
    form->addRow(i18n("User name:"), m_user);
    form->addRow(i18n("Password:"), m_password);
    form->addRow(QString(), m_savePassword);
    form->addRow(m_initialDbLabel, m_initialDb);
    m_networkRows = {m_host, m_port, m_user, m_password, m_savePassword, m_initialDb};

    // SQLite
    m_sqliteFile = new QLineEdit(page);
    m_sqliteCreate = new QCheckBox(i18n("Create a new database file if it does not exist"), page);
    QWidget *fileRow = fileField(m_sqliteFile, i18n("SQLite Database File"), true);
    fileRow->setParent(page);
    form->addRow(i18n("Database file:"), fileRow);
    form->addRow(QString(), m_sqliteCreate);
    m_sqliteRows = {fileRow, m_sqliteCreate};
    return page;
}

QWidget *ConnectionDialog::createAdvancedTab()
{
    auto *page = new QWidget;
    auto *form = makeForm(page);
    m_autoConnect = new QCheckBox(i18n("Open this connection when SQLNav starts"), page);
    m_timeout = new QSpinBox(page);
    m_timeout->setRange(1, 600);
    m_timeout->setSuffix(i18nc("seconds", " s"));
    m_keepAlive = new QSpinBox(page);
    m_keepAlive->setRange(0, 3600);
    m_keepAlive->setSuffix(i18nc("seconds", " s"));
    m_keepAlive->setSpecialValueText(i18n("Off"));
    m_compression = new QCheckBox(i18n("Use protocol compression"), page);
    m_socket = new QLineEdit(page);
    m_socket->setPlaceholderText(i18n("Default socket"));
    m_charset = new QLineEdit(page);
    form->addRow(QString(), m_autoConnect);
    form->addRow(i18n("Connection timeout:"), m_timeout);
    form->addRow(i18n("Keep-alive interval:"), m_keepAlive);
    form->addRow(QString(), m_compression);
    form->addRow(i18n("Socket file:"), m_socket);
    form->addRow(i18n("Character set:"), m_charset);
    m_mysqlOnly = {m_compression, m_socket, m_charset};
    return page;
}

QWidget *ConnectionDialog::createDatabasesTab()
{
    auto *page = new QWidget;
    auto *v = new QVBoxLayout(page);
    m_customList = new QCheckBox(i18n("Show only the selected databases"), page);
    m_dbList = new QListWidget(page);
    m_fetchDbs = new QPushButton(QIcon::fromTheme(QStringLiteral("view-refresh")), i18n("Load List from Server"), page);
    connect(m_fetchDbs, &QPushButton::clicked, this, &ConnectionDialog::fetchDatabases);
    connect(m_customList, &QCheckBox::toggled, m_dbList, &QWidget::setEnabled);
    connect(m_customList, &QCheckBox::toggled, m_fetchDbs, &QWidget::setEnabled);
    v->addWidget(m_customList);
    v->addWidget(m_dbList, 1);
    auto *h = new QHBoxLayout;
    h->addStretch(1);
    h->addWidget(m_fetchDbs);
    v->addLayout(h);
    return page;
}

QWidget *ConnectionDialog::createSslTab()
{
    auto *page = new QWidget;
    auto *form = makeForm(page);
    m_sslMode = new QComboBox(page);
    m_sslMode->addItem(i18n("Disabled"), int(SslMode::Disabled));
    m_sslMode->addItem(i18n("Preferred (if available, no verification)"), int(SslMode::Preferred));
    m_sslMode->addItem(i18n("Required (no verification)"), int(SslMode::Required));
    m_sslMode->addItem(i18n("Verify CA"), int(SslMode::VerifyCa));
    m_sslMode->addItem(i18n("Verify CA and host name"), int(SslMode::VerifyFull));
    m_sslCa = new QLineEdit(page);
    m_sslCert = new QLineEdit(page);
    m_sslKey = new QLineEdit(page);
    m_sslCipher = new QLineEdit(page);
    form->addRow(i18n("Mode:"), m_sslMode);
    form->addRow(i18n("CA certificate:"), fileField(m_sslCa, i18n("CA Certificate")));
    form->addRow(i18n("Client certificate:"), fileField(m_sslCert, i18n("Client Certificate")));
    form->addRow(i18n("Client key:"), fileField(m_sslKey, i18n("Client Key")));
    form->addRow(i18n("Cipher list:"), m_sslCipher);
    auto *note = new QLabel(i18n("With MySQL and MariaDB, both verification modes also check the host name."), page);
    note->setWordWrap(true);
    note->setEnabled(false);
    form->addRow(note);
    m_mysqlOnly.append({m_sslCipher, note});
    return page;
}

QWidget *ConnectionDialog::createSshTab()
{
    auto *page = new QWidget;
    auto *v = new QVBoxLayout(page);
    m_sshEnabled = new QCheckBox(i18n("Connect through an SSH tunnel"), page);
    v->addWidget(m_sshEnabled);

    m_sshBox = new QWidget(page);
    auto *form = makeForm(m_sshBox);
    form->setContentsMargins(0, 0, 0, 0);
    m_sshHost = new QLineEdit(m_sshBox);
    m_sshPort = new QSpinBox(m_sshBox);
    m_sshPort->setRange(1, 65535);
    m_sshUser = new QLineEdit(m_sshBox);
    m_sshAuth = new QComboBox(m_sshBox);
    m_sshAuth->addItem(i18n("Password"), int(SshAuth::Password));
    m_sshAuth->addItem(i18n("Public key"), int(SshAuth::PublicKey));
    m_sshAuth->addItem(i18n("SSH agent"), int(SshAuth::Agent));
    m_sshKeyFile = new QLineEdit(m_sshBox);
    m_sshKeyRow = fileField(m_sshKeyFile, i18n("Private Key"));
    m_sshSecret = new KPasswordLineEdit(m_sshBox);
    m_sshSecretLabel = new QLabel(m_sshBox);
    m_sshSave = new QCheckBox(i18n("Save in the system keychain"), m_sshBox);
    m_sshCompression = new QCheckBox(i18n("Use compression"), m_sshBox);
    form->addRow(i18n("SSH host:"), m_sshHost);
    form->addRow(i18n("Port:"), m_sshPort);
    form->addRow(i18n("User name:"), m_sshUser);
    form->addRow(i18n("Authentication:"), m_sshAuth);
    form->addRow(i18n("Private key:"), m_sshKeyRow);
    form->addRow(m_sshSecretLabel, m_sshSecret);
    form->addRow(QString(), m_sshSave);
    form->addRow(QString(), m_sshCompression);
    auto *note = new QLabel(i18n("The database host and port in the General tab are resolved by the SSH server: "
                                 "\"localhost\" there means the SSH server itself."),
                            m_sshBox);
    note->setWordWrap(true);
    note->setEnabled(false);
    form->addRow(note);
    v->addWidget(m_sshBox);
    v->addStretch(1);

    connect(m_sshEnabled, &QCheckBox::toggled, this, &ConnectionDialog::updateVisibility);
    connect(m_sshAuth, &QComboBox::currentIndexChanged, this, &ConnectionDialog::updateVisibility);
    return page;
}

void ConnectionDialog::load(const ConnectionProfile &p)
{
    m_name->setText(p.name);
    m_group->setCurrentText(p.group);
    m_environment->setCurrentIndex(m_environment->findData(int(p.environment)));
    m_host->setText(p.host);
    m_port->setValue(p.effectivePort() > 0 ? p.effectivePort() : 1);
    m_user->setText(p.user);
    m_savePassword->setChecked(p.savePassword);
    m_initialDb->setText(p.initialDatabase);
    m_sqliteFile->setText(p.sqliteFile);
    m_sqliteCreate->setChecked(m_isNew);

    m_autoConnect->setChecked(p.autoConnect);
    m_timeout->setValue(p.connectTimeoutSeconds);
    m_keepAlive->setValue(p.keepAliveSeconds);
    m_compression->setChecked(p.compression);
    m_socket->setText(p.socketPath);
    m_charset->setText(p.charset);

    m_customList->setChecked(p.customDatabaseList);
    m_dbList->setEnabled(p.customDatabaseList);
    m_fetchDbs->setEnabled(p.customDatabaseList);
    for (const QString &db : p.databases) {
        auto *item = new QListWidgetItem(db, m_dbList);
        item->setCheckState(Qt::Checked);
    }

    m_sslMode->setCurrentIndex(m_sslMode->findData(int(p.ssl.mode)));
    m_sslCa->setText(p.ssl.caFile);
    m_sslCert->setText(p.ssl.certFile);
    m_sslKey->setText(p.ssl.keyFile);
    m_sslCipher->setText(p.ssl.cipher);

    m_sshEnabled->setChecked(p.ssh.enabled);
    m_sshHost->setText(p.ssh.host);
    m_sshPort->setValue(p.ssh.port);
    m_sshUser->setText(p.ssh.user);
    m_sshAuth->setCurrentIndex(m_sshAuth->findData(int(p.ssh.auth)));
    m_sshKeyFile->setText(p.ssh.keyFile);
    m_sshSave->setChecked(p.ssh.savePassword);
    m_sshCompression->setChecked(p.ssh.compression);

    // Nome proposto per le nuove connessioni.
    if (m_isNew && p.name.isEmpty()) {
        connect(m_host, &QLineEdit::textChanged, this, [this](const QString &host) {
            if (!m_name->isModified()) {
                m_name->setText(host);
            }
        });
        connect(m_sqliteFile, &QLineEdit::textChanged, this, [this](const QString &file) {
            if (!m_name->isModified()) {
                m_name->setText(QFileInfo(file).completeBaseName());
            }
        });
        if (isNetworkEngine(p.engine)) {
            m_name->setText(p.host);
        }
    }
}

void ConnectionDialog::updateVisibility()
{
    const Engine engine = m_original.engine;
    const bool network = isNetworkEngine(engine);
    const bool mysql = isMySqlFamily(engine);
    for (QWidget *w : std::as_const(m_networkRows)) {
        setFormRowVisible(w, network);
    }
    for (QWidget *w : std::as_const(m_sqliteRows)) {
        setFormRowVisible(w, !network);
    }
    for (int index : m_networkTabs) {
        m_tabs->setTabVisible(index, network);
    }
    for (QWidget *w : std::as_const(m_mysqlOnly)) {
        setFormRowVisible(w, mysql);
    }
    m_initialDbLabel->setText(engine == Engine::PostgreSQL ? i18n("Database:") : i18n("Default database:"));
    m_initialDb->setPlaceholderText(engine == Engine::PostgreSQL ? QStringLiteral("postgres") : i18n("None"));

    m_sshBox->setEnabled(m_sshEnabled->isChecked());
    const auto auth = SshAuth(m_sshAuth->currentData().toInt());
    setFormRowVisible(m_sshKeyRow, auth == SshAuth::PublicKey);
    setFormRowVisible(m_sshSecret, auth != SshAuth::Agent);
    setFormRowVisible(m_sshSave, auth != SshAuth::Agent);
    m_sshSecretLabel->setText(auth == SshAuth::PublicKey ? i18n("Passphrase:") : i18n("Password:"));
}

ConnectionProfile ConnectionDialog::profile() const
{
    ConnectionProfile p = m_original;
    p.name = m_name->text().trimmed();
    p.group = m_group->currentText().trimmed();
    p.environment = Environment(m_environment->currentData().toInt());
    if (isNetworkEngine(p.engine)) {
        p.host = m_host->text().trimmed();
        p.port = m_port->value() == defaultPort(p.engine) ? 0 : m_port->value();
        p.user = m_user->text().trimmed();
        p.savePassword = m_savePassword->isChecked();
        p.initialDatabase = m_initialDb->text().trimmed();
    } else {
        p.sqliteFile = m_sqliteFile->text().trimmed();
    }
    p.autoConnect = m_autoConnect->isChecked();
    p.connectTimeoutSeconds = m_timeout->value();
    p.keepAliveSeconds = m_keepAlive->value();
    p.compression = m_compression->isChecked();
    p.socketPath = m_socket->text().trimmed();
    p.charset = m_charset->text().trimmed();

    p.customDatabaseList = m_customList->isChecked();
    p.databases.clear();
    for (int i = 0; i < m_dbList->count(); ++i) {
        if (m_dbList->item(i)->checkState() == Qt::Checked) {
            p.databases.append(m_dbList->item(i)->text());
        }
    }

    p.ssl.mode = SslMode(m_sslMode->currentData().toInt());
    p.ssl.caFile = m_sslCa->text().trimmed();
    p.ssl.certFile = m_sslCert->text().trimmed();
    p.ssl.keyFile = m_sslKey->text().trimmed();
    p.ssl.cipher = m_sslCipher->text().trimmed();

    p.ssh.enabled = m_sshEnabled->isChecked();
    p.ssh.host = m_sshHost->text().trimmed();
    p.ssh.port = m_sshPort->value();
    p.ssh.user = m_sshUser->text().trimmed();
    p.ssh.auth = SshAuth(m_sshAuth->currentData().toInt());
    p.ssh.keyFile = m_sshKeyFile->text().trimmed();
    p.ssh.savePassword = m_sshSave->isChecked();
    p.ssh.compression = m_sshCompression->isChecked();
    return p;
}

Secrets ConnectionDialog::secrets() const
{
    return Secrets{m_password->password(), m_sshSecret->password()};
}

bool ConnectionDialog::validate(QString *error) const
{
    const ConnectionProfile p = profile();
    if (p.name.isEmpty()) {
        *error = i18n("Enter a name for the connection.");
        return false;
    }
    if (isNetworkEngine(p.engine) && p.host.isEmpty() && p.socketPath.isEmpty()) {
        *error = i18n("Enter the host name of the server.");
        return false;
    }
    if (!isNetworkEngine(p.engine)) {
        if (p.sqliteFile.isEmpty()) {
            *error = i18n("Choose the database file.");
            return false;
        }
        if (!QFileInfo::exists(p.sqliteFile) && !m_sqliteCreate->isChecked()) {
            *error = i18n("The file %1 does not exist.", p.sqliteFile);
            return false;
        }
    }
    if (p.ssh.enabled && isNetworkEngine(p.engine)) {
        if (p.ssh.host.isEmpty() || p.ssh.user.isEmpty()) {
            *error = i18n("Enter host and user name of the SSH server.");
            return false;
        }
        if (p.ssh.auth == SshAuth::PublicKey && p.ssh.keyFile.isEmpty()) {
            *error = i18n("Choose the private key file for SSH.");
            return false;
        }
    }
    return true;
}

void ConnectionDialog::setStatus(const QString &html, bool busy)
{
    m_status->setText(html);
    m_testButton->setEnabled(!busy);
    m_fetchDbs->setEnabled(!busy && m_customList->isChecked());
    m_testing = busy;
}

void ConnectionDialog::testConnection()
{
    QString error;
    if (!validate(&error)) {
        setStatus(QStringLiteral("<span style='color:%1'>%2</span>").arg(semanticColorName(SemanticColor::Negative), error.toHtmlEscaped()));
        return;
    }
    const ConnectionProfile p = profile();
    if (!isNetworkEngine(p.engine) && !QFileInfo::exists(p.sqliteFile)) {
        setStatus(i18n("The file does not exist yet: it will be created when you save."));
        return;
    }
    setStatus(i18n("Connecting…"), true);
    auto session = std::make_shared<Session>(p);
    QPointer<ConnectionDialog> self(this);
    ConnectionManager::openSessionAsync(
        session,
        secrets(),
        this,
        this,
        [self, p](const ConnectionManager::TestOutcome &r) {
            if (!self) {
                return;
            }
            if (r.ok) {
                QStringList parts{i18n("<b>Connection successful.</b>"), engineDisplayName(p.engine) + QLatin1Char(' ') + r.serverVersion.toHtmlEscaped()};
                if (!r.tls.isEmpty()) {
                    parts.append(i18n("encrypted: %1", r.tls.toHtmlEscaped()));
                } else if (isNetworkEngine(p.engine)) {
                    parts.append(i18n("not encrypted"));
                }
                if (p.ssh.enabled && isNetworkEngine(p.engine)) {
                    parts.append(i18n("via SSH %1", p.ssh.host.toHtmlEscaped()));
                }
                self->setStatus(QStringLiteral("<span style='color:%1'>&#10004;</span> ").arg(semanticColorName(SemanticColor::Positive)) + parts.join(QStringLiteral(" · ")));
            } else if (r.cancelled) {
                self->setStatus(i18n("Connection cancelled."));
            } else {
                self->setStatus(QStringLiteral("<span style='color:%1'>&#10008; %2</span>").arg(semanticColorName(SemanticColor::Negative), r.error.toHtmlEscaped()));
            }
        },
        false);
}

void ConnectionDialog::fetchDatabases()
{
    QString error;
    if (!validate(&error)) {
        setStatus(QStringLiteral("<span style='color:%1'>%2</span>").arg(semanticColorName(SemanticColor::Negative), error.toHtmlEscaped()));
        return;
    }
    setStatus(i18n("Loading the database list…"), true);
    auto session = std::make_shared<Session>(profile());
    QPointer<ConnectionDialog> self(this);
    ConnectionManager::openSessionAsync(
        session,
        secrets(),
        this,
        this,
        [self](const ConnectionManager::TestOutcome &r) {
            if (!self) {
                return;
            }
            if (!r.ok) {
                self->setStatus(QStringLiteral("<span style='color:%1'>%2</span>").arg(semanticColorName(SemanticColor::Negative), r.error.toHtmlEscaped()));
                return;
            }
            QStringList checked;
            for (int i = 0; i < self->m_dbList->count(); ++i) {
                if (self->m_dbList->item(i)->checkState() == Qt::Checked) {
                    checked.append(self->m_dbList->item(i)->text());
                }
            }
            self->m_dbList->clear();
            for (const QString &db : r.databases) {
                auto *item = new QListWidgetItem(db, self->m_dbList);
                item->setCheckState(checked.contains(db) ? Qt::Checked : Qt::Unchecked);
            }
            self->setStatus(i18np("%1 database found.", "%1 databases found.", r.databases.size()));
        },
        false);
}

void ConnectionDialog::accept()
{
    QString error;
    if (!validate(&error)) {
        KMessageBox::error(this, error);
        return;
    }
    const ConnectionProfile p = profile();
    if (!isNetworkEngine(p.engine) && !QFileInfo::exists(p.sqliteFile)) {
        // Crea il file SQLite vuoto (richiesto esplicitamente con la casella).
        Session session(p);
        const auto r = session.open({}, false, true);
        if (!r.ok) {
            KMessageBox::error(this, i18n("Cannot create the database file:\n%1", r.error));
            return;
        }
        session.close();
    }
    QDialog::accept();
}

} // namespace SQLNav::Ui
