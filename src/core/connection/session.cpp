// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "core/connection/session.h"

namespace SQLNav::Core
{

Session::Session(ConnectionProfile profile)
    : m_profile(std::move(profile))
{
}

Session::~Session()
{
    close();
}

const ConnectionProfile &Session::profile() const
{
    return m_profile;
}

void Session::setKnownHostsFile(const QString &path)
{
    m_knownHostsFile = path;
}

ConnectParams Session::makeParams(const ConnectionProfile &p, const Secrets &secrets, int tunnelPort)
{
    ConnectParams c;
    c.engine = p.engine;
    c.host = p.host;
    c.port = p.effectivePort();
    c.user = p.user;
    c.password = secrets.password;
    c.database = p.initialDatabase;
    c.socketPath = p.socketPath;
    c.sqliteFile = p.sqliteFile;
    c.ssl = p.ssl;
    c.connectTimeoutSeconds = p.connectTimeoutSeconds;
    c.keepAliveSeconds = p.keepAliveSeconds;
    c.compression = p.compression;
    c.charset = p.charset;
    if (tunnelPort > 0) {
        // Attraverso il tunnel si parla sempre TCP con l'estremità locale.
        c.host = QStringLiteral("127.0.0.1");
        c.port = tunnelPort;
        c.socketPath.clear();
    }
    return c;
}

Session::OpenResult Session::open(const Secrets &secrets, bool acceptUnknownHostKey, bool sqliteCreate)
{
    std::lock_guard guard(m_mutex);
    OpenResult result;

    closeAll();

    int tunnelPort = 0;
    if (m_profile.ssh.enabled && isNetworkEngine(m_profile.engine)) {
        m_tunnel = std::make_unique<SshTunnel>();
        // Il server DB è visto dall'host SSH: "localhost" lì è la macchina remota.
        const auto t = m_tunnel->start(m_profile.ssh, secrets.sshSecret, m_profile.host, m_profile.effectivePort(), acceptUnknownHostKey, m_knownHostsFile);
        if (!t.ok) {
            result.error = t.error;
            result.hostKey = t.hostKey;
            result.hostKeyFingerprint = t.fingerprint;
            m_tunnel.reset();
            return result;
        }
        tunnelPort = t.localPort;
    }

    ConnectParams params = makeParams(m_profile, secrets, tunnelPort);
    params.sqliteCreate = sqliteCreate;
    auto conn = createConnection(m_profile.engine);
    DbError error;
    if (!conn->open(params, &error)) {
        result.error = error.message;
        m_tunnel.reset();
        return result;
    }
    m_connection = std::move(conn);
    m_params = params;
    m_params.sqliteCreate = false;
    {
        std::lock_guard cancelGuard(m_cancelMutex);
        m_dedicatedParams = m_params;
        m_dedicatedAllowed = true;
    }
    result.ok = true;
    return result;
}

void Session::close()
{
    std::lock_guard guard(m_mutex);
    closeAll();
}

void Session::closeAll()
{
    std::map<QString, std::shared_ptr<Dedicated>> dedicated;
    {
        std::lock_guard guard(m_cancelMutex);
        dedicated.swap(m_dedicated);
        m_dedicatedAllowed = false;
        m_dedicatedParams = ConnectParams();
    }
    for (auto &[key, d] : dedicated) {
        closeDedicated(d);
    }
    {
        std::lock_guard guard(m_cancelMutex);
        for (auto &[name, conn] : m_extra) {
            conn->close();
        }
        m_extra.clear();
    }
    if (m_connection) {
        m_connection->close();
        m_connection.reset();
    }
    m_tunnel.reset();
    m_params = ConnectParams();
}

Connection *Session::connectionFor(const QString &database, DbError *error)
{
    if (!m_connection) {
        if (error) {
            error->message = QStringLiteral("not connected");
        }
        return nullptr;
    }
    const QString mainDb = m_params.database.isEmpty() ? QStringLiteral("postgres") : m_params.database;
    if (m_profile.engine != Engine::PostgreSQL || database.isEmpty() || database == mainDb) {
        return m_connection.get();
    }
    {
        std::lock_guard guard(m_cancelMutex);
        auto it = m_extra.find(database);
        if (it != m_extra.end()) {
            if (it->second->isOpen()) {
                return it->second.get();
            }
            m_extra.erase(it);
        }
    }
    ConnectParams params = m_params;
    params.database = database;
    auto conn = createConnection(m_profile.engine);
    if (!conn->open(params, error)) {
        return nullptr;
    }
    std::lock_guard guard(m_cancelMutex);
    Connection *raw = conn.get();
    m_extra[database] = std::move(conn);
    return raw;
}

void Session::releaseDatabase(const QString &database)
{
    QList<std::shared_ptr<Dedicated>> dedicated;
    {
        std::lock_guard guard(m_cancelMutex);
        if (auto it = m_extra.find(database); it != m_extra.end()) {
            it->second->close();
            m_extra.erase(it);
        }
        for (auto it = m_dedicated.begin(); it != m_dedicated.end();) {
            if (it->second->database == database) {
                dedicated.append(it->second);
                it = m_dedicated.erase(it);
            } else {
                ++it;
            }
        }
    }
    for (const auto &d : std::as_const(dedicated)) {
        closeDedicated(d);
    }
}

void Session::forgetDatabase(const QString &database)
{
    if (!isMySqlFamily(m_profile.engine) || m_params.database != database) {
        return;
    }
    m_params.database.clear();
    std::lock_guard guard(m_cancelMutex);
    m_dedicatedParams.database.clear();
}

bool Session::isOpen() const
{
    return m_connection && m_connection->isOpen();
}

std::unique_lock<std::mutex> Session::lock()
{
    return std::unique_lock(m_mutex);
}

Connection *Session::connection()
{
    return m_connection.get();
}

void Session::cancel()
{
    if (Connection *c = m_connection.get()) {
        c->cancel();
    }
    std::lock_guard guard(m_cancelMutex);
    for (auto &[name, conn] : m_extra) {
        conn->cancel();
    }
}

void Session::keepAlive()
{
    if (!isMySqlFamily(m_profile.engine)) {
        return;
    }
    if (std::unique_lock lock(m_mutex, std::try_to_lock); lock && m_connection) {
        m_connection->ping();
    }
    QList<std::shared_ptr<Dedicated>> dedicated;
    {
        std::lock_guard guard(m_cancelMutex);
        for (const auto &[key, d] : m_dedicated) {
            dedicated.append(d);
        }
    }
    for (const auto &d : std::as_const(dedicated)) {
        if (std::unique_lock lock(d->mutex, std::try_to_lock); lock && d->connection) {
            d->connection->ping();
        }
    }
}

void Session::closeDedicated(const std::shared_ptr<Dedicated> &d)
{
    {
        std::lock_guard guard(m_cancelMutex);
        if (d->running) {
            d->running->cancel();
        }
    }
    std::lock_guard lock(d->mutex);
    {
        std::lock_guard guard(m_cancelMutex);
        d->running = nullptr;
        d->database.clear();
    }
    d->closed = true;
    if (d->connection) {
        d->connection->close();
        d->connection.reset();
    }
}

Session::DedicatedHandle Session::dedicated(const QString &key, const QString &database, DbError *error)
{
    DedicatedHandle handle;
    std::shared_ptr<Dedicated> d;
    ConnectParams params;
    {
        std::lock_guard guard(m_cancelMutex);
        if (!m_dedicatedAllowed) {
            if (error) {
                error->message = QStringLiteral("not connected");
            }
            return handle;
        }
        auto &slot = m_dedicated[key];
        if (!slot) {
            slot = std::make_shared<Dedicated>();
        }
        d = slot;
        params = m_dedicatedParams;
    }
    handle.lock = std::unique_lock(d->mutex);
    handle.keepAlive = d;
    if (d->closed) {
        if (error) {
            error->message = QStringLiteral("not connected");
        }
        return handle;
    }
    QString current;
    {
        // Durante (ri)apertura e cambio database cancel() non ha bersaglio.
        std::lock_guard guard(m_cancelMutex);
        current = d->database;
        d->running = nullptr;
    }
    const bool isOpen = d->connection && d->connection->isOpen();
    const Engine engine = m_profile.engine;
    // PostgreSQL non cambia database su una connessione aperta: si riapre.
    if (isOpen && engine == Engine::PostgreSQL && !database.isEmpty() && database != current) {
        d->connection->close();
        d->connection.reset();
    }
    if (!d->connection || !d->connection->isOpen()) {
        if (engine != Engine::SQLite && !database.isEmpty()) {
            params.database = database;
        }
        auto conn = createConnection(engine);
        if (!conn->open(params, error)) {
            d->connection.reset();
            return handle;
        }
        d->connection = std::move(conn);
        current = engine == Engine::SQLite ? QString() : params.database;
    } else if (isMySqlFamily(engine) && !database.isEmpty() && database != current) {
        QueryResult ignored;
        if (!d->connection->execute(QStringLiteral("USE ") + d->connection->quoteIdentifier(database), &ignored, error)) {
            return handle;
        }
        current = database;
    }
    {
        std::lock_guard guard(m_cancelMutex);
        d->running = d->connection.get();
        d->database = current;
    }
    handle.connection = d->connection.get();
    return handle;
}

void Session::cancelDedicated(const QString &key)
{
    std::lock_guard guard(m_cancelMutex);
    auto it = m_dedicated.find(key);
    if (it != m_dedicated.end() && it->second->running) {
        it->second->running->cancel();
    }
}

void Session::releaseDedicated(const QString &key)
{
    std::shared_ptr<Dedicated> d;
    {
        std::lock_guard guard(m_cancelMutex);
        auto it = m_dedicated.find(key);
        if (it == m_dedicated.end()) {
            return;
        }
        d = it->second;
        m_dedicated.erase(it);
    }
    closeDedicated(d);
}

QString Session::dedicatedDatabase(const QString &key)
{
    std::lock_guard guard(m_cancelMutex);
    auto it = m_dedicated.find(key);
    return it != m_dedicated.end() ? it->second->database : QString();
}

} // namespace SQLNav::Core
