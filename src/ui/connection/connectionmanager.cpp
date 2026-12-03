// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "ui/connection/connectionmanager.h"

#include <KLocalizedString>
#include <KMessageBox>
#include <KPasswordDialog>

#include <QFutureWatcher>
#include <QtConcurrent>

namespace SQLNav::Ui
{

using namespace SQLNav::Core;

namespace
{
QStringList applyCustomList(const ConnectionProfile &p, const QStringList &all)
{
    if (!p.customDatabaseList || p.databases.isEmpty()) {
        return all;
    }
    QStringList shown;
    for (const QString &db : p.databases) {
        if (all.contains(db)) {
            shown.append(db);
        }
    }
    return shown;
}

/// Chiede una password (anche vuota); restituisce false se l'utente annulla.
bool askPassword(QWidget *parent, const QString &prompt, QString *out)
{
    KPasswordDialog dlg(parent);
    dlg.setPrompt(prompt);
    dlg.setRevealPasswordMode(KPassword::RevealMode::OnlyNew);
    if (dlg.exec() != QDialog::Accepted) {
        return false;
    }
    *out = dlg.password();
    return true;
}
} // namespace

ConnectionManager::ConnectionManager(QObject *parent, SecretStore *secrets)
    : QObject(parent)
    , m_store(new ConnectionStore(this))
    , m_secrets(secrets ? secrets : new KeychainSecretStore(this))
{
    m_secrets->setParent(this);
    QString error;
    if (!m_store->load(&error)) {
        qWarning("SQLNav: cannot load %s: %s", qPrintable(m_store->path()), qPrintable(error));
    }
}

ConnectionManager::~ConnectionManager()
{
    closeAll();
}

ConnectionStore *ConnectionManager::store()
{
    return m_store;
}

SecretStore *ConnectionManager::secrets()
{
    return m_secrets;
}

ConnectionManager::Info ConnectionManager::info(const QUuid &id) const
{
    return m_info.value(id);
}

bool ConnectionManager::isOpen(const QUuid &id) const
{
    return m_info.value(id).state == State::Open;
}

void ConnectionManager::setState(const QUuid &id, State state)
{
    m_info[id].state = state;
    Q_EMIT stateChanged(id);
}

void ConnectionManager::loadSecrets(const ConnectionProfile &profile, std::function<void(const Secrets &)> callback)
{
    auto secrets = std::make_shared<Secrets>();
    const bool needDb = isNetworkEngine(profile.engine) && profile.savePassword;
    const bool needSsh = profile.ssh.enabled && profile.ssh.auth != SshAuth::Agent && profile.ssh.savePassword;
    const QUuid id = profile.id;

    auto readSsh = [this, id, needSsh, secrets, callback] {
        if (!needSsh) {
            callback(*secrets);
            return;
        }
        m_secrets->read(secretKeySsh(id), [secrets, callback](bool found, const QString &value, const QString &) {
            if (found) {
                secrets->sshSecret = value;
            }
            callback(*secrets);
        });
    };
    if (!needDb) {
        readSsh();
        return;
    }
    m_secrets->read(secretKeyPassword(id), [secrets, readSsh](bool found, const QString &value, const QString &) {
        if (found) {
            secrets->password = value;
        }
        readSsh();
    });
}

void ConnectionManager::open(const QUuid &id, QWidget *parent)
{
    const ConnectionProfile *found = m_store->find(id);
    if (!found || m_info.value(id).state != State::Closed) {
        return;
    }
    const ConnectionProfile profile = *found;
    setState(id, State::Opening);

    QPointer<QWidget> guardedParent(parent);
    loadSecrets(profile, [this, profile, guardedParent](Secrets secrets) {
        QWidget *p = guardedParent.data();
        if (isNetworkEngine(profile.engine) && !profile.savePassword) {
            if (!askPassword(p, i18n("Password for <b>%1</b> on %2:", profile.user.toHtmlEscaped(), profile.name.toHtmlEscaped()), &secrets.password)) {
                setState(profile.id, State::Closed);
                return;
            }
        }
        if (profile.ssh.enabled && !profile.ssh.savePassword) {
            if (profile.ssh.auth == SshAuth::Password
                && !askPassword(p, i18n("SSH password for <b>%1@%2</b>:", profile.ssh.user.toHtmlEscaped(), profile.ssh.host.toHtmlEscaped()), &secrets.sshSecret)) {
                setState(profile.id, State::Closed);
                return;
            }
            if (profile.ssh.auth == SshAuth::PublicKey
                && !askPassword(p, i18n("Passphrase of the SSH key <b>%1</b> (leave empty if none):", profile.ssh.keyFile.toHtmlEscaped()), &secrets.sshSecret)) {
                setState(profile.id, State::Closed);
                return;
            }
        }
        startOpen(profile.id, secrets, guardedParent);
    });
}

void ConnectionManager::startOpen(const QUuid &id, const Secrets &secrets, QPointer<QWidget> parent)
{
    const ConnectionProfile *profile = m_store->find(id);
    if (!profile) {
        setState(id, State::Closed);
        return;
    }
    auto session = std::make_shared<Session>(*profile);
    m_sessions.insert(id, session);
    const ConnectionProfile copy = *profile;

    openSessionAsync(session, secrets, parent.data(), this, [this, id, copy](const TestOutcome &outcome) {
        Info &info = m_info[id];
        if (outcome.ok) {
            info.serverVersion = outcome.serverVersion;
            info.tls = outcome.tls;
            info.databases = applyCustomList(copy, outcome.databases);
            info.lastError.clear();
            setState(id, State::Open);
        } else {
            m_sessions.remove(id);
            info.lastError = outcome.error;
            setState(id, State::Closed);
            if (!outcome.cancelled) {
                Q_EMIT openFailed(id, outcome.error);
            }
        }
    });
}

void ConnectionManager::openSessionAsync(std::shared_ptr<Session> session,
                                         const Secrets &secrets,
                                         QWidget *parent,
                                         QObject *context,
                                         std::function<void(const TestOutcome &)> done,
                                         bool keepOpen,
                                         bool sqliteCreate,
                                         bool acceptUnknownHostKey)
{
    struct WorkResult {
        Session::OpenResult open;
        TestOutcome outcome;
    };

    auto *watcher = new QFutureWatcher<WorkResult>(context);
    QPointer<QWidget> guardedParent(parent);
    QObject::connect(watcher, &QFutureWatcherBase::finished, context, [=]() {
        const WorkResult r = watcher->result();
        watcher->deleteLater();

        if (r.open.hostKey == HostKeyStatus::Unknown) {
            const ConnectionProfile &p = session->profile();
            const auto answer = KMessageBox::warningTwoActions(
                guardedParent.data(),
                i18n("<p>The authenticity of the SSH server <b>%1:%2</b> cannot be established.</p>"
                     "<p>Key fingerprint:<br/><tt>%3</tt></p>"
                     "<p>Verify the fingerprint with the server administrator. "
                     "If you trust it, the key will be saved in ~/.ssh/known_hosts.</p>",
                     p.ssh.host.toHtmlEscaped(),
                     p.ssh.port,
                     r.open.hostKeyFingerprint),
                i18n("Unknown SSH Host Key"),
                KGuiItem(i18n("Trust and Connect"), QStringLiteral("security-medium")),
                KStandardGuiItem::cancel());
            if (answer == KMessageBox::PrimaryAction) {
                openSessionAsync(session, secrets, guardedParent.data(), context, done, keepOpen, sqliteCreate, true);
            } else {
                TestOutcome cancelled;
                cancelled.cancelled = true;
                cancelled.error = r.open.error;
                done(cancelled);
            }
            return;
        }
        done(r.outcome);
    });

    watcher->setFuture(QtConcurrent::run([session, secrets, keepOpen, sqliteCreate, acceptUnknownHostKey]() {
        WorkResult w;
        w.open = session->open(secrets, acceptUnknownHostKey, sqliteCreate);
        w.outcome.ok = w.open.ok;
        w.outcome.error = w.open.error;
        if (w.open.ok) {
            auto lock = session->lock();
            Connection *c = session->connection();
            w.outcome.serverVersion = c->serverVersion();
            w.outcome.tls = c->tlsInfo();
            DbError err;
            w.outcome.databases = c->databases(&err);
            lock.unlock();
            if (!keepOpen) {
                session->close();
            }
        }
        return w;
    }));
}

void ConnectionManager::close(const QUuid &id)
{
    if (m_info.value(id).state != State::Open) {
        return;
    }
    if (auto session = m_sessions.take(id)) {
        session->close();
    }
    Info &info = m_info[id];
    info.databases.clear();
    info.serverVersion.clear();
    info.tls.clear();
    setState(id, State::Closed);
}

void ConnectionManager::closeAll()
{
    const auto ids = m_sessions.keys();
    for (const QUuid &id : ids) {
        close(id);
    }
}

void ConnectionManager::refresh(const QUuid &id)
{
    auto session = m_sessions.value(id);
    const ConnectionProfile *profile = m_store->find(id);
    if (!session || !profile || !isOpen(id)) {
        return;
    }
    const ConnectionProfile copy = *profile;
    auto *watcher = new QFutureWatcher<QStringList>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, id, copy]() {
        const QStringList dbs = watcher->result();
        watcher->deleteLater();
        if (isOpen(id)) {
            m_info[id].databases = applyCustomList(copy, dbs);
            Q_EMIT stateChanged(id);
        }
    });
    watcher->setFuture(QtConcurrent::run([session]() {
        auto lock = session->lock();
        DbError err;
        Connection *c = session->connection();
        return c ? c->databases(&err) : QStringList();
    }));
}

bool ConnectionManager::removeProfile(const QUuid &id, QString *error)
{
    close(id);
    m_info.remove(id);
    auto ignore = [](bool, const QString &) { };
    m_secrets->remove(secretKeyPassword(id), ignore);
    m_secrets->remove(secretKeySsh(id), ignore);
    return m_store->remove(id, error);
}

bool ConnectionManager::saveProfile(const ConnectionProfile &profile, const Secrets &secrets, QString *error)
{
    if (!m_store->upsert(profile, error)) {
        return false;
    }
    auto report = [](bool ok, const QString &message) {
        if (!ok) {
            qWarning("SQLNav: keychain: %s", qPrintable(message));
        }
    };
    if (isNetworkEngine(profile.engine) && profile.savePassword) {
        m_secrets->write(secretKeyPassword(profile.id), secrets.password, report);
    } else {
        m_secrets->remove(secretKeyPassword(profile.id), report);
    }
    if (profile.ssh.enabled && profile.ssh.auth != SshAuth::Agent && profile.ssh.savePassword) {
        m_secrets->write(secretKeySsh(profile.id), secrets.sshSecret, report);
    } else {
        m_secrets->remove(secretKeySsh(profile.id), report);
    }
    return true;
}

} // namespace SQLNav::Ui
