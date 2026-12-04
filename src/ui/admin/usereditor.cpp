// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "ui/admin/usereditor.h"

#include "ui/connection/connectionmanager.h"
#include "ui/highlight.h"
#include "ui/icons.h"

#include <KLocalizedString>
#include <KMessageBox>
#include <KMessageWidget>
#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFontDatabase>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QSpinBox>
#include <QTabWidget>
#include <QTableWidget>
#include <QToolBar>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>

using namespace SQLNav::Core;

namespace SQLNav::Ui
{

namespace
{

constexpr int PrivilegeRole = Qt::UserRole + 1;
constexpr int GrantRole = Qt::UserRole + 2; // colonna 0: livello, database, schema, nome
constexpr int FixedColumns = 4; // Tipo, Database, Schema, Nome

QSpinBox *limitSpin(const char *objectName)
{
    auto *spin = new QSpinBox;
    spin->setObjectName(QLatin1String(objectName));
    spin->setRange(0, 2000000000);
    spin->setGroupSeparatorShown(false);
    return spin;
}

} // namespace

UserEditor::UserEditor(ConnectionManager *manager, const QUuid &connection, const QString &database, const QString &name, const QString &host, QWidget *parent)
    : EditorTab(parent)
    , m_manager(manager)
    , m_connection(connection)
    , m_database(database)
    , m_engine(manager->engine(connection))
    , m_isNew(name.isNull())
{
    m_server = UserServer::fromVersion(m_engine, m_manager->info(connection).serverVersion);
    m_before.name = name;
    m_before.host = host;
    m_object.name = name;

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    auto *toolbar = new QToolBar(this);
    toolbar->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    toolbar->setIconSize(QSize(16, 16));
    m_saveAction = toolbar->addAction(QIcon::fromTheme(QStringLiteral("document-save")), i18n("Save"), this, &UserEditor::save);
    m_saveAction->setObjectName(QStringLiteral("save"));
    m_saveAction->setShortcut(QKeySequence::Save);
    m_saveAction->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    addAction(m_saveAction);
    m_reloadAction = toolbar->addAction(QIcon::fromTheme(QStringLiteral("view-refresh")), i18n("Reload"), this, [this] {
        if (hasChanges()
            && KMessageBox::warningContinueCancel(this, i18n("Discard the unsaved changes and read the user again?"), i18nc("@title:window", "Reload"), KStandardGuiItem::discard())
                != KMessageBox::Continue) {
            return;
        }
        reload();
    });
    m_reloadAction->setObjectName(QStringLiteral("reload"));
    layout->addWidget(toolbar);

    m_message = new KMessageWidget(this);
    m_message->setObjectName(QStringLiteral("message"));
    m_message->setWordWrap(true);
    m_message->setCloseButtonVisible(true);
    m_message->hide();
    layout->addWidget(m_message);

    m_tabs = new QTabWidget(this);
    m_tabs->setDocumentMode(true);
    m_tabs->addTab(createGeneralPage(), i18n("General"));
    m_tabs->addTab(createAdvancedPage(), i18n("Advanced"));
    m_tabs->addTab(createServerPage(), m_engine == Engine::PostgreSQL ? i18n("Role Attributes") : i18n("Server Privileges"));
    m_tabs->addTab(createObjectPage(), i18n("Object Privileges"));
    m_tabs->addTab(createPreviewPage(), i18n("SQL Preview"));
    connect(m_tabs, &QTabWidget::currentChanged, this, [this](int page) {
        if (page == PreviewPage) {
            updatePreview();
        }
    });
    layout->addWidget(m_tabs, 1);

    updateStates();
    reload();
}

// --- Pagine ------------------------------------------------------------------

QWidget *UserEditor::createGeneralPage()
{
    auto *page = new QWidget;
    auto *form = new QFormLayout(page);
    form->setFormAlignment(Qt::AlignHCenter | Qt::AlignTop);
    m_name = new QLineEdit;
    m_name->setObjectName(QStringLiteral("user_name"));
    m_password = new QLineEdit;
    m_password->setObjectName(QStringLiteral("user_password"));
    m_password->setEchoMode(QLineEdit::Password);
    m_confirm = new QLineEdit;
    m_confirm->setObjectName(QStringLiteral("user_confirm_password"));
    m_confirm->setEchoMode(QLineEdit::Password);
    if (!m_isNew) {
        m_password->setPlaceholderText(i18n("Unchanged"));
        m_confirm->setPlaceholderText(i18n("Unchanged"));
    }
    for (QLineEdit *e : {m_name, m_password, m_confirm}) {
        e->setMinimumWidth(fontMetrics().horizontalAdvance(QLatin1Char('M')) * 22);
        connect(e, &QLineEdit::textEdited, this, &UserEditor::changed);
    }
    if (m_engine == Engine::PostgreSQL) {
        form->addRow(i18n("Role name:"), m_name);
    } else {
        m_host = new QLineEdit;
        m_host->setObjectName(QStringLiteral("user_host"));
        m_host->setToolTip(i18n("Host the user connects from: % for any host, localhost, an address or a pattern such as 192.168.1.%"));
        connect(m_host, &QLineEdit::textEdited, this, &UserEditor::changed);
        form->addRow(i18n("User name:"), m_name);
        form->addRow(i18n("Host:"), m_host);
    }
    form->addRow(i18n("Password:"), m_password);
    form->addRow(i18n("Confirm password:"), m_confirm);
    if (m_engine != Engine::PostgreSQL) {
        m_plugin = new QLabel;
        m_plugin->setObjectName(QStringLiteral("user_plugin"));
        form->addRow(i18n("Authentication plugin:"), m_plugin);
    }
    return page;
}

QWidget *UserEditor::createAdvancedPage()
{
    auto *page = new QWidget;
    auto *layout = new QVBoxLayout(page);
    if (m_engine == Engine::PostgreSQL) {
        auto *form = new QFormLayout;
        form->setFormAlignment(Qt::AlignHCenter | Qt::AlignTop);
        m_connectionLimit = new QSpinBox;
        m_connectionLimit->setObjectName(QStringLiteral("user_connection_limit"));
        m_connectionLimit->setRange(-1, 1000000);
        m_connectionLimit->setSpecialValueText(i18n("No limit"));
        m_connectionLimit->setValue(-1);
        m_validUntil = new QLineEdit;
        m_validUntil->setObjectName(QStringLiteral("user_valid_until"));
        m_validUntil->setPlaceholderText(i18n("No expiry"));
        m_validUntil->setToolTip(i18n("Date and time after which the password is no longer valid, for example 2027-12-31 23:59:59. Empty: no expiry."));
        connect(m_connectionLimit, &QSpinBox::valueChanged, this, &UserEditor::changed);
        connect(m_validUntil, &QLineEdit::textEdited, this, &UserEditor::changed);
        form->addRow(i18n("Connection limit:"), m_connectionLimit);
        form->addRow(i18n("Password valid until:"), m_validUntil);
        layout->addLayout(form);
        layout->addStretch();
        return page;
    }
    auto *form = new QFormLayout;
    form->setFormAlignment(Qt::AlignHCenter | Qt::AlignTop);
    m_maxQueries = limitSpin("user_max_queries");
    m_maxUpdates = limitSpin("user_max_updates");
    m_maxConnections = limitSpin("user_max_connections");
    m_maxUserConnections = limitSpin("user_max_user_connections");
    for (QSpinBox *s : {m_maxQueries, m_maxUpdates, m_maxConnections, m_maxUserConnections}) {
        connect(s, &QSpinBox::valueChanged, this, &UserEditor::changed);
    }
    form->addRow(i18n("Maximum queries per hour:"), m_maxQueries);
    form->addRow(i18n("Maximum updates per hour:"), m_maxUpdates);
    form->addRow(i18n("Maximum connections per hour:"), m_maxConnections);
    form->addRow(i18n("Maximum user connections:"), m_maxUserConnections);
    form->addRow(QString(), new QLabel(i18n("0 (default) = no limit")));
    m_expiry = new QComboBox;
    m_expiry->setObjectName(QStringLiteral("user_password_expiry"));
    m_expiry->addItem(i18n("Server default"), -1);
    m_expiry->addItem(i18n("Never"), 0);
    m_expiry->addItem(i18n("After"), 1);
    m_expiryDays = new QSpinBox;
    m_expiryDays->setObjectName(QStringLiteral("user_password_expiry_days"));
    m_expiryDays->setRange(1, 65535);
    m_expiryDays->setValue(90);
    m_expiryDays->setSuffix(i18nc("@item:valuesuffix", " days"));
    auto *expiryRow = new QHBoxLayout;
    expiryRow->addWidget(m_expiry);
    expiryRow->addWidget(m_expiryDays);
    expiryRow->addStretch();
    form->addRow(i18n("Password expires:"), expiryRow);
    m_locked = new QCheckBox(i18n("Account locked"));
    m_locked->setObjectName(QStringLiteral("user_locked"));
    form->addRow(QString(), m_locked);
    connect(m_expiry, &QComboBox::currentIndexChanged, this, &UserEditor::changed);
    connect(m_expiryDays, &QSpinBox::valueChanged, this, &UserEditor::changed);
    connect(m_locked, &QCheckBox::toggled, this, &UserEditor::changed);
    layout->addLayout(form);

    auto *ssl = new QGroupBox(i18n("SSL"));
    auto *sslForm = new QFormLayout(ssl);
    sslForm->setFormAlignment(Qt::AlignHCenter | Qt::AlignTop);
    m_sslType = new QComboBox;
    m_sslType->setObjectName(QStringLiteral("user_ssl_type"));
    m_sslType->addItem(i18nc("@item SSL type", "None"), QString());
    m_sslType->addItem(i18nc("@item SSL type", "SSL (any certificate)"), QStringLiteral("ANY"));
    m_sslType->addItem(i18nc("@item SSL type", "X509 (valid client certificate)"), QStringLiteral("X509"));
    m_sslType->addItem(i18nc("@item SSL type", "Specified"), QStringLiteral("SPECIFIED"));
    m_cipher = new QLineEdit;
    m_cipher->setObjectName(QStringLiteral("user_ssl_cipher"));
    m_issuer = new QLineEdit;
    m_issuer->setObjectName(QStringLiteral("user_ssl_issuer"));
    m_subject = new QLineEdit;
    m_subject->setObjectName(QStringLiteral("user_ssl_subject"));
    connect(m_sslType, &QComboBox::currentIndexChanged, this, &UserEditor::changed);
    for (QLineEdit *e : {m_cipher, m_issuer, m_subject}) {
        e->setMinimumWidth(fontMetrics().horizontalAdvance(QLatin1Char('M')) * 22);
        connect(e, &QLineEdit::textEdited, this, &UserEditor::changed);
    }
    sslForm->addRow(i18n("SSL type:"), m_sslType);
    sslForm->addRow(i18n("Cipher:"), m_cipher);
    sslForm->addRow(i18n("Issuer:"), m_issuer);
    sslForm->addRow(i18n("Subject:"), m_subject);
    layout->addWidget(ssl);
    layout->addStretch();
    return page;
}

QWidget *UserEditor::createServerPage()
{
    m_serverPrivileges = new QTreeWidget;
    m_serverPrivileges->setObjectName(QStringLiteral("user_server_privileges"));
    m_serverPrivileges->setHeaderLabels({i18n("Privilege"), i18n("Grant")});
    m_serverPrivileges->setRootIsDecorated(false);
    m_serverPrivileges->setUniformRowHeights(true);
    m_serverPrivileges->setAlternatingRowColors(true);
    m_serverPrivileges->header()->setStretchLastSection(true);
    connect(m_serverPrivileges, &QTreeWidget::itemChanged, this, [this] {
        if (!m_filling) {
            changed();
        }
    });
    return m_serverPrivileges;
}

QWidget *UserEditor::createObjectPage()
{
    auto *page = new QWidget;
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    auto *toolbar = new QToolBar;
    toolbar->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    toolbar->setIconSize(QSize(16, 16));
    m_addGrantAction = toolbar->addAction(QIcon::fromTheme(QStringLiteral("list-add")), i18n("Add Privilege…"), this, &UserEditor::addGrantDialog);
    m_removeGrantAction = toolbar->addAction(QIcon::fromTheme(QStringLiteral("list-remove")), i18n("Remove Privileges"), this, [this] {
        if (m_grants->currentRow() >= 0) {
            removeGrant(m_grants->currentRow());
        }
    });
    layout->addWidget(toolbar);
    m_grants = new QTableWidget;
    m_grants->setObjectName(QStringLiteral("user_object_privileges"));
    m_grants->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_grants->setSelectionMode(QAbstractItemView::SingleSelection);
    m_grants->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_grants->verticalHeader()->hide();
    m_grants->setAlternatingRowColors(true);
    connect(m_grants, &QTableWidget::itemChanged, this, [this] {
        if (!m_filling) {
            changed();
        }
    });
    connect(m_grants, &QTableWidget::currentCellChanged, this, &UserEditor::updateStates);
    layout->addWidget(m_grants, 1);
    return page;
}

QWidget *UserEditor::createPreviewPage()
{
    m_preview = new QPlainTextEdit;
    m_preview->setObjectName(QStringLiteral("user_preview"));
    m_preview->setReadOnly(true);
    m_preview->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    m_preview->setLineWrapMode(QPlainTextEdit::NoWrap);
    highlightSql(m_preview, m_engine);
    return m_preview;
}

// --- Stato ---------------------------------------------------------------------

QUuid UserEditor::connectionId() const
{
    return m_connection;
}

const ObjectRef &UserEditor::object() const
{
    return m_object;
}

QString UserEditor::connectionName() const
{
    const ConnectionProfile *p = m_manager->store()->find(m_connection);
    return p ? p->name : QString();
}

QString UserEditor::title() const
{
    const QString name = m_isNew ? i18nc("new user", "Untitled") : m_before.displayName();
    QString t = i18nc("tab title: user (connection)", "%1 (%2)", name, connectionName());
    if (hasChanges()) {
        t.prepend(QStringLiteral("* "));
    }
    return t;
}

QString UserEditor::statusText() const
{
    if (m_busy) {
        return i18n("Working…");
    }
    if (!m_loaded) {
        return i18n("Loading…");
    }
    if (m_isNew) {
        return m_engine == Engine::PostgreSQL ? i18n("New role on %1", connectionName()) : i18n("New user on %1", connectionName());
    }
    return m_engine == Engine::PostgreSQL ? i18n("Role %1 on %2", m_before.displayName(), connectionName())
                                          : i18n("User %1 on %2", m_before.displayName(), connectionName());
}

bool UserEditor::isNew() const
{
    return m_isNew;
}

QString UserEditor::userName() const
{
    return m_isNew ? QString() : m_before.name;
}

QString UserEditor::userHost() const
{
    return m_isNew ? QString() : m_before.host;
}

QString UserEditor::database() const
{
    return m_database;
}

bool UserEditor::isLoaded() const
{
    return m_loaded;
}

bool UserEditor::isBusy() const
{
    return m_busy;
}

QString UserEditor::lastError() const
{
    return m_lastError;
}

UserAccount UserEditor::defaults() const
{
    UserAccount a;
    if (m_engine == Engine::PostgreSQL) {
        a.serverPrivileges = {QStringLiteral("INHERIT")};
    } else {
        a.host = QStringLiteral("%");
    }
    return a;
}

const QString *UserEditor::password(QString *storage) const
{
    if (m_password->text().isEmpty()) {
        return nullptr;
    }
    *storage = m_password->text();
    return storage;
}

bool UserEditor::hasChanges() const
{
    if (!m_loaded) {
        return false;
    }
    QString pw;
    const UserAccount base = m_isNew ? defaults() : m_before;
    return !UserAdmin::saveScript(m_server, &base, account(), password(&pw)).isEmpty() || !m_confirm->text().isEmpty();
}

bool UserEditor::confirmDiscard()
{
    if (!hasChanges()) {
        return true;
    }
    const QString name = m_isNew ? i18nc("new user", "Untitled") : m_before.displayName();
    const auto answer = KMessageBox::warningTwoActionsCancel(this,
                                                             i18n("The user %1 has unsaved changes. Save them now?", name),
                                                             i18nc("@title:window", "Unsaved Changes"),
                                                             KStandardGuiItem::save(),
                                                             KStandardGuiItem::discard());
    if (answer == KMessageBox::Cancel) {
        return false;
    }
    if (answer == KMessageBox::SecondaryAction) {
        return true;
    }
    save();
    return false;
}

void UserEditor::changed()
{
    if (m_filling) {
        return;
    }
    updateStates();
    if (m_tabs->currentIndex() == PreviewPage) {
        updatePreview();
    }
    Q_EMIT titleChanged();
    Q_EMIT statusChanged();
}

void UserEditor::updateStates()
{
    const bool editable = m_loaded && !m_busy;
    m_tabs->setEnabled(m_loaded);
    for (int p = GeneralPage; p < PreviewPage; ++p) {
        m_tabs->widget(p)->setEnabled(editable);
    }
    m_saveAction->setEnabled(editable && hasChanges());
    m_reloadAction->setEnabled(!m_busy && !m_isNew);
    if (m_expiry) {
        const bool expiry = m_server.hasPasswordExpiry();
        m_expiry->setEnabled(expiry);
        m_expiryDays->setEnabled(expiry && m_expiry->currentData().toInt() > 0);
        m_locked->setEnabled(expiry);
        const QString unsupported = expiry ? QString() : i18n("Not supported by this server version.");
        m_expiry->setToolTip(unsupported);
        m_locked->setToolTip(unsupported);
        const bool specified = m_sslType->currentData().toString() == QLatin1String("SPECIFIED");
        for (QLineEdit *e : {m_cipher, m_issuer, m_subject}) {
            e->setEnabled(specified);
        }
    }
    m_removeGrantAction->setEnabled(editable && m_grants->currentRow() >= 0);
    m_addGrantAction->setEnabled(editable);
}

void UserEditor::showMessage(int type, const QString &text)
{
    if (text.isEmpty()) {
        m_message->animatedHide();
        return;
    }
    m_message->setMessageType(KMessageWidget::MessageType(type));
    m_message->setText(text);
    m_message->animatedShow();
}

void UserEditor::setPage(Page page)
{
    m_tabs->setCurrentIndex(int(page));
}

UserEditor::Page UserEditor::page() const
{
    return Page(m_tabs->currentIndex());
}

QWidget *UserEditor::field(const QString &objectName) const
{
    return findChild<QWidget *>(objectName);
}

UserServer UserEditor::server() const
{
    return m_server;
}

const PrivilegeCatalog &UserEditor::privilegeCatalog() const
{
    return m_catalog;
}

// --- Account <-> scheda ----------------------------------------------------------

UserAccount UserEditor::account() const
{
    UserAccount a = m_isNew ? defaults() : m_before;
    a.name = m_name->text().trimmed();
    if (m_host) {
        a.host = m_host->text().trimmed();
        a.maxQueries = m_maxQueries->value();
        a.maxUpdates = m_maxUpdates->value();
        a.maxConnections = m_maxConnections->value();
        a.maxUserConnections = m_maxUserConnections->value();
        const int expiry = m_expiry->currentData().toInt();
        a.passwordLifetime = expiry > 0 ? m_expiryDays->value() : expiry;
        a.locked = m_locked->isChecked();
        a.sslType = m_sslType->currentData().toString();
        const bool specified = a.sslType == QLatin1String("SPECIFIED");
        a.sslCipher = specified ? m_cipher->text().trimmed() : QString();
        a.x509Issuer = specified ? m_issuer->text().trimmed() : QString();
        a.x509Subject = specified ? m_subject->text().trimmed() : QString();
    } else {
        a.connectionLimit = m_connectionLimit->value();
        a.validUntil = m_validUntil->text().trimmed();
    }
    a.serverPrivileges.clear();
    for (int i = 0; i < m_serverPrivileges->topLevelItemCount(); ++i) {
        QTreeWidgetItem *item = m_serverPrivileges->topLevelItem(i);
        if (item->checkState(1) == Qt::Checked) {
            a.serverPrivileges.append(item->data(0, PrivilegeRole).toString());
        }
    }
    std::sort(a.serverPrivileges.begin(), a.serverPrivileges.end());
    a.grants.clear();
    for (int r = 0; r < m_grants->rowCount(); ++r) {
        const QStringList key = m_grants->item(r, 0)->data(GrantRole).toStringList();
        ObjectGrant g;
        g.level = GrantLevel(key.value(0).toInt());
        g.database = key.value(1);
        g.schema = key.value(2);
        g.name = key.value(3);
        for (int c = 0; c < m_grantColumns.size(); ++c) {
            QTableWidgetItem *item = m_grants->item(r, FixedColumns + c);
            if (item && (item->flags() & Qt::ItemIsUserCheckable) && item->checkState() == Qt::Checked) {
                g.privileges.append(m_grantColumns.at(c));
            }
        }
        std::sort(g.privileges.begin(), g.privileges.end());
        a.grants.append(g);
    }
    return a;
}

void UserEditor::showAccount(const UserAccount &a)
{
    m_filling = true;
    m_name->setText(a.name);
    m_password->clear();
    m_confirm->clear();
    if (m_host) {
        m_host->setText(a.host);
        m_plugin->setText(a.plugin.isEmpty() ? QStringLiteral("—") : a.plugin);
        m_maxQueries->setValue(int(std::min<qint64>(a.maxQueries, m_maxQueries->maximum())));
        m_maxUpdates->setValue(int(std::min<qint64>(a.maxUpdates, m_maxUpdates->maximum())));
        m_maxConnections->setValue(int(std::min<qint64>(a.maxConnections, m_maxConnections->maximum())));
        m_maxUserConnections->setValue(int(std::min<qint64>(a.maxUserConnections, m_maxUserConnections->maximum())));
        m_expiry->setCurrentIndex(a.passwordLifetime < 0 ? 0 : a.passwordLifetime == 0 ? 1 : 2);
        if (a.passwordLifetime > 0) {
            m_expiryDays->setValue(a.passwordLifetime);
        }
        m_locked->setChecked(a.locked);
        m_sslType->setCurrentIndex(std::max(0, m_sslType->findData(a.sslType.toUpper())));
        m_cipher->setText(a.sslCipher);
        m_issuer->setText(a.x509Issuer);
        m_subject->setText(a.x509Subject);
    } else {
        m_connectionLimit->setValue(a.connectionLimit);
        m_validUntil->setText(a.validUntil);
    }
    fillServerPrivileges();
    for (int i = 0; i < m_serverPrivileges->topLevelItemCount(); ++i) {
        QTreeWidgetItem *item = m_serverPrivileges->topLevelItem(i);
        item->setCheckState(1, a.serverPrivileges.contains(item->data(0, PrivilegeRole).toString()) ? Qt::Checked : Qt::Unchecked);
    }
    setupGrantColumns();
    m_grants->setRowCount(0);
    m_filling = false;
    for (const ObjectGrant &g : a.grants) {
        addGrant(g);
    }
    m_grants->resizeColumnsToContents();
}

void UserEditor::fillServerPrivileges()
{
    m_serverPrivileges->clear();
    for (const QString &p : std::as_const(m_catalog.server)) {
        auto *item = new QTreeWidgetItem(m_serverPrivileges, {UserAdmin::privilegeLabel(p)});
        item->setData(0, PrivilegeRole, p);
        item->setToolTip(0, p);
        item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable);
        item->setCheckState(1, Qt::Unchecked);
    }
    m_serverPrivileges->resizeColumnToContents(0);
}

void UserEditor::setServerPrivilege(const QString &privilege, bool granted)
{
    for (int i = 0; i < m_serverPrivileges->topLevelItemCount(); ++i) {
        QTreeWidgetItem *item = m_serverPrivileges->topLevelItem(i);
        if (item->data(0, PrivilegeRole).toString() == privilege) {
            item->setCheckState(1, granted ? Qt::Checked : Qt::Unchecked);
        }
    }
}

bool UserEditor::serverPrivilege(const QString &privilege) const
{
    return account().serverPrivileges.contains(privilege);
}

void UserEditor::setupGrantColumns()
{
    QStringList all = m_catalog.database + m_catalog.schema + m_catalog.table + m_catalog.routine;
    std::sort(all.begin(), all.end());
    all.erase(std::unique(all.begin(), all.end()), all.end());
    m_grantColumns = all;
    QStringList headers = {i18n("Type"), i18n("Database"), i18n("Schema"), i18n("Name")};
    for (const QString &p : std::as_const(all)) {
        headers.append(UserAdmin::privilegeLabel(p));
    }
    m_grants->setColumnCount(headers.size());
    m_grants->setHorizontalHeaderLabels(headers);
    m_grants->setColumnHidden(2, m_engine != Engine::PostgreSQL);
}

int UserEditor::addGrant(const ObjectGrant &grant)
{
    // Lo stesso oggetto due volte: si aggiorna la riga esistente.
    int row = -1;
    for (int r = 0; r < m_grants->rowCount(); ++r) {
        const QStringList key = m_grants->item(r, 0)->data(GrantRole).toStringList();
        if (GrantLevel(key.value(0).toInt()) == grant.level && key.value(1) == grant.database && key.value(2) == grant.schema && key.value(3) == grant.name) {
            row = r;
        }
    }
    const bool wasFilling = m_filling;
    m_filling = true;
    if (row < 0) {
        row = m_grants->rowCount();
        m_grants->insertRow(row);
        auto *type = new QTableWidgetItem(grantLevelName(grant.level));
        type->setData(GrantRole, QStringList{QString::number(int(grant.level)), grant.database, grant.schema, grant.name});
        m_grants->setItem(row, 0, type);
        m_grants->setItem(row, 1, new QTableWidgetItem(grant.database));
        m_grants->setItem(row, 2, new QTableWidgetItem(grant.schema));
        m_grants->setItem(row, 3, new QTableWidgetItem(grant.name.isEmpty() ? QStringLiteral("*") : grant.name));
        const QStringList allowed = m_catalog.forLevel(grant.level);
        for (int c = 0; c < m_grantColumns.size(); ++c) {
            auto *item = new QTableWidgetItem;
            if (allowed.contains(m_grantColumns.at(c))) {
                item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable | Qt::ItemIsSelectable);
                item->setCheckState(Qt::Unchecked);
            } else {
                item->setFlags(Qt::ItemIsSelectable); // non applicabile al livello
            }
            m_grants->setItem(row, FixedColumns + c, item);
        }
    }
    for (const QString &p : grant.privileges) {
        const int c = m_grantColumns.indexOf(p);
        if (c >= 0 && (m_grants->item(row, FixedColumns + c)->flags() & Qt::ItemIsUserCheckable)) {
            m_grants->item(row, FixedColumns + c)->setCheckState(Qt::Checked);
        }
    }
    m_filling = wasFilling;
    if (!m_filling) {
        for (int c = 0; c < FixedColumns; ++c) {
            m_grants->resizeColumnToContents(c);
        }
        changed();
    }
    return row;
}

void UserEditor::setGrantPrivilege(int row, const QString &privilege, bool granted)
{
    const int c = m_grantColumns.indexOf(privilege);
    if (row < 0 || row >= m_grants->rowCount() || c < 0) {
        return;
    }
    QTableWidgetItem *item = m_grants->item(row, FixedColumns + c);
    if (item->flags() & Qt::ItemIsUserCheckable) {
        item->setCheckState(granted ? Qt::Checked : Qt::Unchecked);
    }
}

void UserEditor::removeGrant(int row)
{
    if (row >= 0 && row < m_grants->rowCount()) {
        m_grants->removeRow(row);
        changed();
    }
}

int UserEditor::grantRows() const
{
    return m_grants->rowCount();
}

void UserEditor::addGrantDialog()
{
    const bool pg = m_engine == Engine::PostgreSQL;
    QDialog dialog(this);
    dialog.setWindowTitle(i18nc("@title:window", "Add Privilege"));
    auto *form = new QFormLayout(&dialog);
    auto *level = new QComboBox;
    const QList<GrantLevel> levels = pg ? QList<GrantLevel>{GrantLevel::Database, GrantLevel::Schema, GrantLevel::Table}
                                        : QList<GrantLevel>{GrantLevel::Database, GrantLevel::Table, GrantLevel::Function, GrantLevel::Procedure};
    for (GrantLevel l : levels) {
        level->addItem(grantLevelName(l), int(l));
    }
    auto *database = new QComboBox;
    database->setEditable(true);
    database->addItems(m_manager->info(m_connection).databases);
    database->setCurrentText(m_database);
    auto *schema = new QComboBox;
    schema->setEditable(true);
    auto *name = new QComboBox;
    name->setEditable(true);
    name->setMinimumContentsLength(24);
    form->addRow(i18n("Type:"), level);
    form->addRow(i18n("Database:"), database);
    if (pg) {
        form->addRow(i18n("Schema:"), schema);
    }
    form->addRow(i18n("Name:"), name);
    auto *hint = new QLabel(pg ? i18n("Schemas and tables: only in the database of this tab (%1).", m_database)
                               : i18n("MySQL and MariaDB accept the wildcards _ and % in database names."));
    hint->setWordWrap(true);
    form->addRow(hint);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    form->addRow(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

    // Nomi proposti dal catalogo, se già letto (altrimenti si scrivono).
    const auto fillNames = [this, pg, level, database, schema, name] {
        const GrantLevel l = GrantLevel(level->currentData().toInt());
        const QString db = database->currentText();
        if (pg && l != GrantLevel::Database) {
            database->setCurrentText(m_database);
        }
        database->setEnabled(!(pg && l != GrantLevel::Database));
        schema->setEnabled(pg && l != GrantLevel::Database);
        name->setEnabled(l != GrantLevel::Database && l != GrantLevel::Schema);
        if (pg && schema->count() == 0) {
            m_manager->loadSchemas(m_connection, m_database);
            schema->addItems(m_manager->schemas(m_connection, m_database));
        }
        const QString container = pg ? schema->currentText() : QString();
        const QString objectsDb = pg ? m_database : db;
        QStringList names;
        if (name->isEnabled() && !objectsDb.isEmpty() && (!pg || !container.isEmpty())) {
            m_manager->loadObjects(m_connection, objectsDb, container);
            for (const ObjectInfo &o : m_manager->objects(m_connection, objectsDb, container)) {
                const bool match = l == GrantLevel::Table ? (o.ref.kind == ObjectKind::Table || o.ref.kind == ObjectKind::View || o.ref.kind == ObjectKind::MaterializedView)
                                                          : (l == GrantLevel::Function ? o.ref.kind == ObjectKind::Function : o.ref.kind == ObjectKind::Procedure);
                if (match) {
                    names.append(o.ref.name);
                }
            }
        }
        const QString current = name->currentText();
        name->clear();
        name->addItems(names);
        name->setCurrentText(current);
    };
    connect(level, &QComboBox::currentIndexChanged, &dialog, fillNames);
    connect(database, &QComboBox::currentTextChanged, &dialog, fillNames);
    connect(schema, &QComboBox::currentTextChanged, &dialog, fillNames);
    fillNames();
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    ObjectGrant g;
    g.level = GrantLevel(level->currentData().toInt());
    g.database = database->currentText().trimmed();
    if (pg && g.level != GrantLevel::Database) {
        g.schema = schema->currentText().trimmed();
    }
    if (g.level != GrantLevel::Database && g.level != GrantLevel::Schema) {
        g.name = name->currentText().trimmed();
    }
    if (g.database.isEmpty() || (pg && g.level != GrantLevel::Database && g.schema.isEmpty())
        || (g.level != GrantLevel::Database && g.level != GrantLevel::Schema && g.name.isEmpty())) {
        KMessageBox::error(this, i18n("Choose the object: database, schema and name as required by the type."));
        return;
    }
    const int row = addGrant(g);
    m_grants->setCurrentCell(row, FixedColumns);
}

// --- Anteprima, lettura, salvataggio ---------------------------------------------

void UserEditor::updatePreview()
{
    m_preview->setPlainText(previewText());
}

QString UserEditor::previewText() const
{
    if (!m_loaded) {
        return QString();
    }
    QString pw;
    const UserAccount base = m_isNew ? defaults() : m_before;
    const QStringList statements = UserAdmin::saveScript(m_server, m_isNew ? nullptr : &base, account(), password(&pw), true);
    if (statements.isEmpty() || (!m_isNew && !hasChanges())) {
        return i18n("-- No changes");
    }
    return statements.join(QStringLiteral(";\n\n")) + QLatin1Char(';');
}

void UserEditor::reload()
{
    m_busy = true;
    m_lastError.clear();
    updateStates();
    Q_EMIT statusChanged();
    struct Result {
        UserServer server;
        PrivilegeCatalog catalog;
        UserAccount account;
    };
    auto result = std::make_shared<Result>();
    const bool isNew = m_isNew;
    const QString name = m_before.name;
    const QString host = m_before.host;
    m_manager->run(
        m_connection,
        m_database,
        this,
        [result, isNew, name, host](Connection *c, DbError *error) {
            if (!c) {
                return;
            }
            result->server = UserServer::of(c);
            if (!UserAdmin::privileges(c, &result->catalog, error)) {
                return;
            }
            if (!isNew) {
                UserAdmin::load(c, name, host, &result->account, error);
            }
        },
        [this, result](const DbError &error) {
            m_busy = false;
            if (!error.isEmpty()) {
                m_lastError = error.message;
                showMessage(KMessageWidget::Error, i18n("Cannot read the user: %1", error.message));
            } else {
                showMessage(KMessageWidget::Information, QString());
                m_server = result->server;
                m_catalog = result->catalog;
                if (!m_isNew) {
                    m_before = result->account;
                }
                m_loaded = true;
                showAccount(m_isNew ? defaults() : m_before);
            }
            updateStates();
            if (m_tabs->currentIndex() == PreviewPage) {
                updatePreview();
            }
            Q_EMIT titleChanged();
            Q_EMIT statusChanged();
        });
}

void UserEditor::save()
{
    if (!m_loaded || m_busy) {
        return;
    }
    const UserAccount after = account();
    if (after.name.isEmpty()) {
        m_tabs->setCurrentIndex(GeneralPage);
        KMessageBox::error(this, m_engine == Engine::PostgreSQL ? i18n("Enter the name of the role.") : i18n("Enter the user name."));
        return;
    }
    if (m_host && after.host.isEmpty()) {
        m_tabs->setCurrentIndex(GeneralPage);
        KMessageBox::error(this, i18n("Enter the host the user connects from (% for any host)."));
        return;
    }
    if (m_password->text() != m_confirm->text()) {
        m_tabs->setCurrentIndex(GeneralPage);
        KMessageBox::error(this, i18n("The password and its confirmation are different."));
        return;
    }
    QString pw;
    const UserAccount base = m_before;
    const QStringList statements = UserAdmin::saveScript(m_server, m_isNew ? nullptr : &base, after, password(&pw));
    if (statements.isEmpty()) {
        return;
    }
    m_busy = true;
    m_lastError.clear();
    updateStates();
    Q_EMIT statusChanged();
    struct Result {
        int done = 0; // istruzioni eseguite
        QString failed;
        QString error;
        bool reloaded = false;
        UserAccount account;
    };
    auto result = std::make_shared<Result>();
    const bool isNew = m_isNew;
    m_manager->run(
        m_connection,
        m_database,
        this,
        [statements, result, after, base, isNew](Connection *c, DbError *error) {
            if (!c) {
                return;
            }
            for (const QString &sql : statements) {
                DbError e;
                if (!c->execute(sql, nullptr, &e)) {
                    result->failed = sql;
                    result->error = e.message;
                    break;
                }
                ++result->done;
            }
            // Stato reale dopo il salvataggio (anche parziale): nuova identità
            // se CREATE/RENAME è riuscito, altrimenti quella di prima.
            DbError e;
            if (UserAdmin::load(c, after.name, after.host, &result->account, &e)) {
                result->reloaded = true;
            } else if (!isNew && UserAdmin::load(c, base.name, base.host, &result->account, &e)) {
                result->reloaded = true;
            }
            Q_UNUSED(error)
        },
        [this, result](const DbError &error) {
            m_busy = false;
            if (result->reloaded) {
                // La scheda conserva ciò che è scritto: il prossimo salvataggio
                // applica solo quello che manca.
                m_before = result->account;
                m_isNew = false;
                m_object.name = m_before.name;
                m_password->setPlaceholderText(i18n("Unchanged"));
                m_confirm->setPlaceholderText(i18n("Unchanged"));
            }
            if (!error.isEmpty()) {
                m_lastError = error.message;
                showMessage(KMessageWidget::Error, error.message);
            } else if (!result->error.isEmpty()) {
                m_lastError = result->error;
                showMessage(KMessageWidget::Error,
                            i18n("The statement failed:\n%1\n%2\nThe statements before it were applied.", result->failed, result->error));
            } else {
                showMessage(KMessageWidget::Positive, i18n("Saved."));
                m_password->clear();
                m_confirm->clear();
                if (result->reloaded) {
                    showAccount(m_before);
                }
            }
            if (result->done > 0) {
                Q_EMIT userSaved(m_connection);
            }
            updateStates();
            if (m_tabs->currentIndex() == PreviewPage) {
                updatePreview();
            }
            Q_EMIT titleChanged();
            Q_EMIT statusChanged();
        });
}

} // namespace SQLNav::Ui
