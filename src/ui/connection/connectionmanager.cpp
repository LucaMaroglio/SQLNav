// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "ui/connection/connectionmanager.h"

#include <KLocalizedString>
#include <KMessageBox>
#include <KPasswordDialog>

#include <QFutureWatcher>
#include <QTimer>
#include <QtConcurrent>

#include <algorithm>
#include <chrono>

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

void ConnectionManager::startKeepAlive(const QUuid &id, const std::shared_ptr<Session> &session)
{
    const int seconds = session->profile().keepAliveSeconds;
    if (!isMySqlFamily(session->profile().engine) || seconds <= 0) {
        return;
    }
    auto *timer = new QTimer(this);
    connect(timer, &QTimer::timeout, this, [session] {
        (void)QtConcurrent::run([session] {
            session->keepAlive();
        });
    });
    timer->start(std::chrono::seconds(seconds));
    m_keepAlive.insert(id, timer);
}

void ConnectionManager::setState(const QUuid &id, State state)
{
    if (state != State::Open) {
        delete m_keepAlive.take(id);
    }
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
    const quint64 token = ++m_openToken[id];
    m_info[id].lastError.clear();
    setState(id, State::Opening);

    QPointer<QWidget> guardedParent(parent);
    loadSecrets(profile, [this, profile, guardedParent, token](Secrets secrets) {
        if (m_openToken.value(profile.id) != token) {
            return; // annullato mentre si leggeva il portachiavi
        }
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
        if (m_openToken.value(profile.id) != token) {
            return; // annullato durante la richiesta della password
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
    const quint64 token = m_openToken.value(id);

    openSessionAsync(session, secrets, parent.data(), this, [this, id, copy, token, session](const TestOutcome &outcome) {
        if (m_openToken.value(id) != token) {
            // Tentativo annullato dall'utente: si scarta il risultato. La
            // sessione eventualmente aperta si chiude fuori dal thread della GUI.
            if (outcome.ok) {
                (void)QtConcurrent::run([session] {
                    session->close();
                });
            }
            return;
        }
        Info &info = m_info[id];
        if (outcome.ok) {
            info.serverVersion = outcome.serverVersion;
            info.tls = outcome.tls;
            info.databases = applyCustomList(copy, outcome.databases);
            info.lastError.clear();
            startKeepAlive(id, session);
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
                     QString::number(p.ssh.port),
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
    if (m_info.value(id).state == State::Opening) {
        ++m_openToken[id];
        m_sessions.remove(id); // il lavoro in corso tiene la sua copia
        m_info[id].lastError = i18n("Connection cancelled.");
        setState(id, State::Closed);
        return;
    }
    if (m_info.value(id).state != State::Open) {
        return;
    }
    if (auto session = m_sessions.take(id)) {
        session->cancel(); // interrompe un'eventuale query in corso, che tiene il lock
        session->close();
    }
    clearCatalog(id);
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

void ConnectionManager::refresh(const QUuid &id, std::function<void()> then)
{
    auto session = m_sessions.value(id);
    const ConnectionProfile *profile = m_store->find(id);
    if (!session || !profile || !isOpen(id)) {
        if (then) {
            then();
        }
        return;
    }
    const ConnectionProfile copy = *profile;
    clearCatalog(id);
    auto *watcher = new QFutureWatcher<QStringList>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, id, copy, then]() {
        const QStringList dbs = watcher->result();
        watcher->deleteLater();
        if (isOpen(id)) {
            m_info[id].databases = applyCustomList(copy, dbs);
            Q_EMIT stateChanged(id);
        }
        if (then) {
            then();
        }
    });
    watcher->setFuture(QtConcurrent::run([session]() {
        auto lock = session->lock();
        DbError err;
        Connection *c = session->connection();
        return c ? c->databases(&err) : QStringList();
    }));
}

bool ConnectionManager::isConnectedDatabase(const QUuid &id, const QString &database) const
{
    if (engine(id) != Engine::PostgreSQL) {
        return false;
    }
    const auto session = m_sessions.value(id);
    const QString initial = session ? session->profile().initialDatabase : QString();
    return database == (initial.isEmpty() ? QStringLiteral("postgres") : initial);
}

void ConnectionManager::changeDatabases(const QUuid &id,
                                        QObject *context,
                                        std::function<void(Session &, Connection &, DbError *)> work,
                                        std::function<void(ConnectionProfile &)> updateProfile,
                                        std::function<void(const DbError &)> done)
{
    auto session = m_sessions.value(id);
    if (!session || !isOpen(id)) {
        DbError error;
        error.message = i18n("The connection is closed.");
        done(error);
        return;
    }
    auto *watcher = new QFutureWatcher<DbError>(this);
    QPointer<QObject> guard(context);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, guard, id, updateProfile, done]() {
        const DbError error = watcher->result();
        watcher->deleteLater();
        if (!error.isEmpty()) {
            if (guard) {
                done(error); // l'elenco dei database non è cambiato
            }
            return;
        }
        if (const ConnectionProfile *p = m_store->find(id)) {
            ConnectionProfile changed = *p;
            updateProfile(changed);
            QString message;
            if (changed != *p && !m_store->upsert(changed, &message)) {
                qWarning("SQLNav: connections: %s", qPrintable(message));
            }
        }
        refresh(id, [guard, done] {
            if (guard) {
                done(DbError());
            }
        });
    });
    watcher->setFuture(QtConcurrent::run([session, work]() {
        DbError error;
        auto lock = session->lock();
        if (Connection *c = session->isOpen() ? session->connection() : nullptr) {
            // MySQL/MariaDB attendono la fine delle transazioni che usano il
            // database, di norma per ore: meglio un errore dopo pochi secondi.
            QueryResult timeout;
            DbError ignored;
            const bool limited = isMySqlFamily(c->engine()) && c->execute(QStringLiteral("SELECT @@SESSION.lock_wait_timeout"), &timeout, &ignored)
                && !timeout.rows.isEmpty() && c->execute(QStringLiteral("SET SESSION lock_wait_timeout = 5"), nullptr, &ignored);
            work(*session, *c, &error);
            if (limited) {
                c->execute(QStringLiteral("SET SESSION lock_wait_timeout = ") + timeout.rows.first().value(0).toString(), nullptr, &ignored);
            }
        } else {
            error.message = i18n("The connection is closed.");
        }
        return error;
    }));
}

void ConnectionManager::createDatabase(const QUuid &id,
                                       const DatabaseProperties &database,
                                       QObject *context,
                                       std::function<void(const DbError &, const QString &)> done)
{
    auto name = std::make_shared<QString>(database.name);
    changeDatabases(
        id,
        context,
        [database, name](Session &, Connection &c, DbError *error) {
            if (!c.execute(DatabaseAdmin::createSql(c.dialect(), database), nullptr, error)) {
                return;
            }
            // MySQL/MariaDB con lower_case_table_names=1 salva il nome in minuscolo.
            DbError ignored;
            const QStringList all = c.databases(&ignored);
            if (!all.contains(database.name)) {
                if (const qsizetype i = all.indexOf(database.name, 0, Qt::CaseInsensitive); i >= 0) {
                    *name = all.at(i);
                }
            }
        },
        [name](ConnectionProfile &p) {
            // Con l'elenco personalizzato il database nuovo non si vedrebbe.
            if (p.customDatabaseList && !p.databases.isEmpty() && !p.databases.contains(*name)) {
                p.databases.append(*name);
            }
        },
        [name, done](const DbError &error) {
            done(error, *name);
        });
}

void ConnectionManager::alterDatabase(const QUuid &id,
                                      const DatabaseProperties &before,
                                      const DatabaseProperties &after,
                                      QObject *context,
                                      std::function<void(const DbError &)> done)
{
    changeDatabases(
        id,
        context,
        [before, after](Session &session, Connection &c, DbError *error) {
            if (before.name != after.name) {
                session.releaseDatabase(before.name);
            }
            const QStringList statements = DatabaseAdmin::alterSql(c.dialect(), before, after);
            for (const QString &sql : statements) {
                if (!c.execute(sql, nullptr, error)) {
                    return;
                }
            }
        },
        [before, after](ConnectionProfile &p) {
            std::replace(p.databases.begin(), p.databases.end(), before.name, after.name);
        },
        done);
}

void ConnectionManager::dropDatabase(const QUuid &id, const QString &database, QObject *context, std::function<void(const DbError &)> done)
{
    changeDatabases(
        id,
        context,
        [database](Session &session, Connection &c, DbError *error) {
            session.releaseDatabase(database);
            if (c.execute(DatabaseAdmin::dropSql(c.dialect(), database), nullptr, error)) {
                session.forgetDatabase(database);
            }
        },
        [database](ConnectionProfile &p) {
            p.databases.removeAll(database);
            // Un database iniziale che non esiste più impedirebbe di ricollegarsi.
            if (isMySqlFamily(p.engine) && p.initialDatabase == database) {
                p.initialDatabase.clear();
            }
        },
        done);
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

void ConnectionManager::collectConnections(bool withSecrets, std::function<void(const QList<ConnectionEntry> &, int)> callback)
{
    auto entries = std::make_shared<QList<ConnectionEntry>>();
    for (const auto &p : m_store->profiles()) {
        entries->append({p, {}});
    }
    if (!withSecrets || entries->isEmpty()) {
        callback(*entries, 0);
        return;
    }
    auto pending = std::make_shared<qsizetype>(entries->size());
    auto missing = std::make_shared<int>(0);
    for (qsizetype i = 0; i < entries->size(); ++i) {
        loadSecrets(entries->at(i).profile, [entries, pending, missing, callback, i](const Secrets &secrets) {
            ConnectionEntry &entry = (*entries)[i];
            entry.secrets = secrets;
            const ConnectionProfile &p = entry.profile;
            const bool noPassword = isNetworkEngine(p.engine) && p.savePassword && secrets.password.isEmpty();
            // Una chiave SSH può non avere passphrase: manca solo la password.
            const bool noSsh = p.ssh.enabled && p.ssh.auth == SshAuth::Password && p.ssh.savePassword && secrets.sshSecret.isEmpty();
            if (noPassword || noSsh) {
                ++*missing;
            }
            if (--*pending == 0) {
                callback(*entries, *missing);
            }
        });
    }
}

bool ConnectionManager::importConnections(QList<ConnectionEntry> entries, std::function<void(int)> callback, QString *error)
{
    if (!m_store->append(&entries, error)) {
        return false;
    }
    QList<std::pair<QString, QString>> secrets;
    for (const auto &entry : std::as_const(entries)) {
        if (!entry.secrets.password.isEmpty()) {
            secrets.append({secretKeyPassword(entry.profile.id), entry.secrets.password});
        }
        if (!entry.secrets.sshSecret.isEmpty()) {
            secrets.append({secretKeySsh(entry.profile.id), entry.secrets.sshSecret});
        }
    }
    if (secrets.isEmpty()) {
        callback(0);
        return true;
    }
    auto pending = std::make_shared<qsizetype>(secrets.size());
    auto failed = std::make_shared<int>(0);
    for (const auto &[key, value] : std::as_const(secrets)) {
        m_secrets->write(key, value, [pending, failed, callback](bool ok, const QString &message) {
            if (!ok) {
                ++*failed;
                qWarning("SQLNav: keychain: %s", qPrintable(message));
            }
            if (--*pending == 0) {
                callback(*failed);
            }
        });
    }
    return true;
}

// --- Catalogo ----------------------------------------------------------------

QString ConnectionManager::catalogKey(const QUuid &id, const QString &database, const QString &schema, bool schemaList)
{
    return id.toString(QUuid::WithoutBraces) + QLatin1Char('\x1f') + database + QLatin1Char('\x1f') + (schemaList ? QStringLiteral("\x1e") : schema);
}

void ConnectionManager::clearCatalog(const QUuid &id)
{
    ++m_generation[id];
    const QString prefix = id.toString(QUuid::WithoutBraces) + QLatin1Char('\x1f');
    for (auto it = m_catalog.begin(); it != m_catalog.end();) {
        it = it.key().startsWith(prefix) ? m_catalog.erase(it) : std::next(it);
    }
}

bool ConnectionManager::hasSchemas(const QUuid &id) const
{
    const ConnectionProfile *p = m_store->find(id);
    return p && Catalog::create(p->engine)->hasSchemas();
}

QList<ObjectKind> ConnectionManager::objectKinds(const QUuid &id) const
{
    const ConnectionProfile *p = m_store->find(id);
    return p ? Catalog::create(p->engine)->kinds() : QList<ObjectKind>();
}

ConnectionManager::LoadState ConnectionManager::objectsState(const QUuid &id, const QString &database, const QString &schema) const
{
    return m_catalog.value(catalogKey(id, database, schema, false)).state;
}

ConnectionManager::LoadState ConnectionManager::schemasState(const QUuid &id, const QString &database) const
{
    return m_catalog.value(catalogKey(id, database, QString(), true)).state;
}

QList<ObjectInfo> ConnectionManager::objects(const QUuid &id, const QString &database, const QString &schema) const
{
    return m_catalog.value(catalogKey(id, database, schema, false)).objects;
}

QStringList ConnectionManager::schemas(const QUuid &id, const QString &database) const
{
    return m_catalog.value(catalogKey(id, database, QString(), true)).schemas;
}

QString ConnectionManager::catalogError(const QUuid &id, const QString &database, const QString &schema) const
{
    const bool schemaList = hasSchemas(id) && schema.isEmpty();
    return m_catalog.value(catalogKey(id, database, schema, schemaList)).error;
}

void ConnectionManager::loadObjects(const QUuid &id, const QString &database, const QString &schema, bool force)
{
    auto session = m_sessions.value(id);
    if (!session || !isOpen(id)) {
        return;
    }
    const QString key = catalogKey(id, database, schema, false);
    CatalogEntry &entry = m_catalog[key];
    if (entry.state == LoadState::Loading || (!force && entry.state == LoadState::Loaded)) {
        return;
    }
    entry.state = LoadState::Loading;
    entry.error.clear();
    Q_EMIT objectsChanged(id, database, schema);

    struct Result {
        QList<ObjectInfo> objects;
        DbError error;
    };
    const quint64 generation = m_generation.value(id);
    const Engine engine = session->profile().engine;
    auto *watcher = new QFutureWatcher<Result>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, id, database, schema, key, generation]() {
        const Result r = watcher->result();
        watcher->deleteLater();
        if (m_generation.value(id) != generation) {
            return; // connessione chiusa o aggiornata nel frattempo
        }
        CatalogEntry &e = m_catalog[key];
        e.state = r.error.isEmpty() ? LoadState::Loaded : LoadState::Failed;
        e.error = r.error.message;
        e.objects = r.objects;
        Q_EMIT objectsChanged(id, database, schema);
    });
    watcher->setFuture(QtConcurrent::run([session, engine, database, schema]() {
        Result r;
        auto lock = session->lock();
        Connection *c = session->connectionFor(database, &r.error);
        if (c) {
            r.objects = Catalog::create(engine)->objects(c, database, schema, &r.error);
        } else if (r.error.isEmpty()) {
            r.error.message = i18n("The connection is closed.");
        }
        return r;
    }));
}

void ConnectionManager::loadSchemas(const QUuid &id, const QString &database, bool force)
{
    auto session = m_sessions.value(id);
    if (!session || !isOpen(id)) {
        return;
    }
    const QString key = catalogKey(id, database, QString(), true);
    CatalogEntry &entry = m_catalog[key];
    if (entry.state == LoadState::Loading || (!force && entry.state == LoadState::Loaded)) {
        return;
    }
    entry.state = LoadState::Loading;
    entry.error.clear();
    Q_EMIT schemasChanged(id, database);

    struct Result {
        QStringList schemas;
        DbError error;
    };
    const quint64 generation = m_generation.value(id);
    const Engine engine = session->profile().engine;
    auto *watcher = new QFutureWatcher<Result>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, id, database, key, generation]() {
        const Result r = watcher->result();
        watcher->deleteLater();
        if (m_generation.value(id) != generation) {
            return;
        }
        CatalogEntry &e = m_catalog[key];
        e.state = r.error.isEmpty() ? LoadState::Loaded : LoadState::Failed;
        e.error = r.error.message;
        e.schemas = r.schemas;
        Q_EMIT schemasChanged(id, database);
    });
    watcher->setFuture(QtConcurrent::run([session, engine, database]() {
        Result r;
        auto lock = session->lock();
        Connection *c = session->connectionFor(database, &r.error);
        if (c) {
            r.schemas = Catalog::create(engine)->schemas(c, &r.error);
        } else if (r.error.isEmpty()) {
            r.error.message = i18n("The connection is closed.");
        }
        return r;
    }));
}

void ConnectionManager::refreshDatabase(const QUuid &id, const QString &database)
{
    const QString prefix = id.toString(QUuid::WithoutBraces) + QLatin1Char('\x1f') + database + QLatin1Char('\x1f');
    QStringList objectSchemas;
    bool schemaList = false;
    for (auto it = m_catalog.cbegin(); it != m_catalog.cend(); ++it) {
        if (!it.key().startsWith(prefix) || it->state == LoadState::Loading) {
            continue;
        }
        const QString rest = it.key().mid(prefix.size());
        if (rest == QStringLiteral("\x1e")) {
            schemaList = true;
        } else {
            objectSchemas.append(rest);
        }
    }
    if (schemaList) {
        loadSchemas(id, database, true);
    }
    for (const QString &schema : std::as_const(objectSchemas)) {
        loadObjects(id, database, schema, true);
    }
}

void ConnectionManager::fetchDdl(const QUuid &id, const ObjectRef &object, QObject *context, std::function<void(const QString &, const QString &)> done)
{
    auto session = m_sessions.value(id);
    if (!session || !isOpen(id)) {
        done(QString(), i18n("The connection is closed."));
        return;
    }
    using Result = std::pair<QString, QString>;
    const Engine engine = session->profile().engine;
    auto *watcher = new QFutureWatcher<Result>(this);
    QPointer<QObject> guard(context);
    connect(watcher, &QFutureWatcherBase::finished, this, [watcher, guard, done]() {
        const Result r = watcher->result();
        watcher->deleteLater();
        if (guard) {
            done(r.first, r.second);
        }
    });
    watcher->setFuture(QtConcurrent::run([session, engine, object]() {
        DbError error;
        auto lock = session->lock();
        Connection *c = session->connectionFor(object.database, &error);
        QString ddl;
        if (c) {
            ddl = Catalog::create(engine)->ddl(c, object, &error);
        } else if (error.isEmpty()) {
            error.message = i18n("The connection is closed.");
        }
        return Result{ddl, error.message};
    }));
}

Engine ConnectionManager::engine(const QUuid &id) const
{
    if (auto session = m_sessions.value(id)) {
        return session->profile().engine;
    }
    const ConnectionProfile *p = m_store->find(id);
    return p ? p->engine : Engine::SQLite;
}

void ConnectionManager::run(const QUuid &id,
                            const QString &database,
                            QObject *context,
                            std::function<void(Connection *, DbError *)> work,
                            std::function<void(const DbError &)> done)
{
    auto session = m_sessions.value(id);
    if (!session || !isOpen(id)) {
        DbError error;
        error.message = i18n("The connection is closed.");
        done(error);
        return;
    }
    auto *watcher = new QFutureWatcher<DbError>(this);
    QPointer<QObject> guard(context);
    connect(watcher, &QFutureWatcherBase::finished, this, [watcher, guard, done]() {
        const DbError error = watcher->result();
        watcher->deleteLater();
        if (guard) {
            done(error);
        }
    });
    watcher->setFuture(QtConcurrent::run([session, database, work]() {
        DbError error;
        auto lock = session->lock();
        Connection *c = session->isOpen() ? session->connectionFor(database, &error) : nullptr;
        if (!c && error.isEmpty()) {
            error.message = i18n("The connection is closed.");
        }
        work(c, &error);
        return error;
    }));
}

void ConnectionManager::runDedicated(const QUuid &id,
                                     const QString &key,
                                     const QString &database,
                                     QObject *context,
                                     std::function<void(Connection *, DbError *)> work,
                                     std::function<void(const DbError &)> done)
{
    auto session = m_sessions.value(id);
    if (!session || !isOpen(id)) {
        DbError error;
        error.message = i18n("The connection is closed.");
        done(error);
        return;
    }
    auto *watcher = new QFutureWatcher<DbError>(this);
    QPointer<QObject> guard(context);
    connect(watcher, &QFutureWatcherBase::finished, this, [watcher, guard, done]() {
        const DbError error = watcher->result();
        watcher->deleteLater();
        if (guard) {
            done(error);
        }
    });
    watcher->setFuture(QtConcurrent::run([session, key, database, work]() {
        DbError error;
        auto handle = session->dedicated(key, database, &error);
        if (!handle.connection && (error.isEmpty() || error.message == QLatin1String("not connected"))) {
            error.message = i18n("The connection is closed.");
        }
        work(handle.connection, &error);
        return error;
    }));
}

void ConnectionManager::runDedicatedPair(const QUuid &sourceId,
                                         const QString &sourceDatabase,
                                         const QUuid &targetId,
                                         const QString &targetDatabase,
                                         const QString &key,
                                         QObject *context,
                                         std::function<void(Connection *, Connection *, DbError *)> work,
                                         std::function<void(const DbError &)> done)
{
    auto source = m_sessions.value(sourceId);
    auto target = m_sessions.value(targetId);
    if (!source || !target || !isOpen(sourceId) || !isOpen(targetId)) {
        DbError error;
        error.message = i18n("The connection is closed.");
        done(error);
        return;
    }
    auto *watcher = new QFutureWatcher<DbError>(this);
    QPointer<QObject> guard(context);
    connect(watcher, &QFutureWatcherBase::finished, this, [watcher, guard, done]() {
        const DbError error = watcher->result();
        watcher->deleteLater();
        if (guard) {
            done(error);
        }
    });
    watcher->setFuture(QtConcurrent::run([source, target, key, sourceDatabase, targetDatabase, work]() {
        DbError error;
        auto from = source->dedicated(key, sourceDatabase, &error);
        if (!from.connection) {
            if (error.isEmpty() || error.message == QLatin1String("not connected")) {
                error.message = i18n("The connection is closed.");
            }
            work(nullptr, nullptr, &error);
            return error;
        }
        // Stessa sessione: una seconda connessione dedicata.
        auto to = target->dedicated(source == target ? key + QStringLiteral("-target") : key, targetDatabase, &error);
        if (!to.connection && (error.isEmpty() || error.message == QLatin1String("not connected"))) {
            error.message = i18n("The connection is closed.");
        }
        work(from.connection, to.connection, &error);
        return error;
    }));
}

void ConnectionManager::cancelDedicated(const QUuid &id, const QString &key)
{
    if (auto session = m_sessions.value(id)) {
        session->cancelDedicated(key);
    }
}

void ConnectionManager::releaseDedicated(const QUuid &id, const QString &key)
{
    if (auto session = m_sessions.value(id)) {
        session->cancelDedicated(key);
        (void)QtConcurrent::run([session, key]() {
            session->releaseDedicated(key);
        });
    }
}

void ConnectionManager::cancelRunning(const QUuid &id)
{
    if (auto session = m_sessions.value(id)) {
        session->cancel();
    }
}

} // namespace SQLNav::Ui
