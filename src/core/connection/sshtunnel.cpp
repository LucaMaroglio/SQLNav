// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "core/connection/sshtunnel.h"

#include <KLocalizedString>

#include <libssh/libssh.h>

#include <QDir>

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <vector>

namespace SQLNav::Core
{

namespace
{
struct Forward {
    int fd = -1;
    ssh_channel channel = nullptr;
};

QString sessionError(ssh_session s)
{
    return QString::fromUtf8(ssh_get_error(s));
}

bool sendAll(int fd, const char *data, int len)
{
    while (len > 0) {
        const ssize_t n = ::send(fd, data, size_t(len), MSG_NOSIGNAL);
        if (n <= 0) {
            return false;
        }
        data += n;
        len -= int(n);
    }
    return true;
}

bool channelWriteAll(ssh_channel ch, const char *data, int len)
{
    while (len > 0) {
        const int n = ssh_channel_write(ch, data, uint32_t(len));
        if (n <= 0) {
            return false;
        }
        data += n;
        len -= n;
    }
    return true;
}

void closeForward(Forward &f)
{
    if (f.channel) {
        if (ssh_channel_is_open(f.channel)) {
            ssh_channel_send_eof(f.channel);
            ssh_channel_close(f.channel);
        }
        ssh_channel_free(f.channel);
        f.channel = nullptr;
    }
    if (f.fd >= 0) {
        ::close(f.fd);
        f.fd = -1;
    }
}
} // namespace

struct SshTunnel::Impl {
    ssh_session session = nullptr;
    int listenFd = -1;
    int port = 0;
    QByteArray remoteHost;
    int remotePort = 0;
    std::thread thread;
    std::atomic<bool> stopRequested{false};
    std::atomic<bool> running{false};

    void loop();
    void cleanup();
};

void SshTunnel::Impl::loop()
{
    std::vector<Forward> forwards;
    char buffer[64 * 1024];

    while (!stopRequested) {
        std::vector<pollfd> fds;
        fds.push_back({listenFd, POLLIN, 0});
        fds.push_back({ssh_get_fd(session), POLLIN, 0});
        for (const auto &f : forwards) {
            fds.push_back({f.fd, POLLIN, 0});
        }
        ::poll(fds.data(), nfds_t(fds.size()), 50);
        const size_t polled = forwards.size(); // le connessioni accettate ora non sono in fds

        // Nuova connessione locale → nuovo canale direct-tcpip.
        if (fds[0].revents & POLLIN) {
            sockaddr_in peer{};
            socklen_t len = sizeof peer;
            const int client = ::accept(listenFd, reinterpret_cast<sockaddr *>(&peer), &len);
            if (client >= 0) {
                ssh_channel ch = ssh_channel_new(session);
                if (ch && ssh_channel_open_forward(ch, remoteHost.constData(), remotePort, "127.0.0.1", ntohs(peer.sin_port)) == SSH_OK) {
                    forwards.push_back({client, ch});
                } else {
                    if (ch) {
                        ssh_channel_free(ch);
                    }
                    ::close(client);
                }
            }
        }

        for (size_t i = 0; i < forwards.size(); ++i) {
            Forward &f = forwards[i];
            bool alive = true;

            // client locale → server remoto
            if (i < polled && (fds[2 + i].revents & (POLLIN | POLLHUP | POLLERR))) {
                const ssize_t n = ::recv(f.fd, buffer, sizeof buffer, 0);
                if (n <= 0 || !channelWriteAll(f.channel, buffer, int(n))) {
                    alive = false;
                }
            }
            // server remoto → client locale
            while (alive) {
                const int n = ssh_channel_read_nonblocking(f.channel, buffer, sizeof buffer, 0);
                if (n > 0) {
                    if (!sendAll(f.fd, buffer, n)) {
                        alive = false;
                    }
                } else {
                    if (n == SSH_ERROR || ssh_channel_is_eof(f.channel) || ssh_channel_is_closed(f.channel)) {
                        alive = false;
                    }
                    break;
                }
            }
            if (!alive) {
                closeForward(f);
            }
        }
        std::erase_if(forwards, [](const Forward &f) {
            return f.fd < 0;
        });

        if (!ssh_is_connected(session)) {
            break;
        }
    }

    for (auto &f : forwards) {
        closeForward(f);
    }
    running = false;
}

void SshTunnel::Impl::cleanup()
{
    if (listenFd >= 0) {
        ::close(listenFd);
        listenFd = -1;
    }
    if (session) {
        ssh_disconnect(session);
        ssh_free(session);
        session = nullptr;
    }
    port = 0;
}

SshTunnel::SshTunnel()
    : d(std::make_unique<Impl>())
{
}

SshTunnel::~SshTunnel()
{
    stop();
}

SshTunnel::Result SshTunnel::start(const SshSettings &ssh,
                                   const QString &secret,
                                   const QString &remoteHost,
                                   int remotePort,
                                   bool acceptUnknownHostKey,
                                   const QString &knownHostsFile)
{
    stop();
    Result r;
    auto fail = [&](const QString &message) {
        r.ok = false;
        r.error = message;
        d->cleanup();
        return r;
    };

    d->session = ssh_new();
    if (!d->session) {
        return fail(i18n("Cannot create the SSH session."));
    }
    const QByteArray host = ssh.host.toUtf8();
    const QByteArray user = ssh.user.toUtf8();
    const unsigned int port = unsigned(ssh.port > 0 ? ssh.port : 22);
    const long timeout = 15;
    ssh_options_set(d->session, SSH_OPTIONS_HOST, host.constData());
    ssh_options_set(d->session, SSH_OPTIONS_PORT, &port);
    if (!user.isEmpty()) {
        ssh_options_set(d->session, SSH_OPTIONS_USER, user.constData());
    }
    ssh_options_set(d->session, SSH_OPTIONS_TIMEOUT, &timeout);
    if (ssh.compression) {
        ssh_options_set(d->session, SSH_OPTIONS_COMPRESSION, "yes");
    }
    const QByteArray knownHosts = (knownHostsFile.isEmpty() ? QDir::homePath() + QStringLiteral("/.ssh/known_hosts") : knownHostsFile).toUtf8();
    ssh_options_set(d->session, SSH_OPTIONS_KNOWNHOSTS, knownHosts.constData());

    if (ssh_connect(d->session) != SSH_OK) {
        return fail(i18n("SSH connection to %1:%2 failed: %3", ssh.host, QString::number(port), sessionError(d->session)));
    }

    // --- Verifica della chiave dell'host ----------------------------------
    ssh_key serverKey = nullptr;
    if (ssh_get_server_publickey(d->session, &serverKey) == SSH_OK) {
        unsigned char *hash = nullptr;
        size_t hashLen = 0;
        if (ssh_get_publickey_hash(serverKey, SSH_PUBLICKEY_HASH_SHA256, &hash, &hashLen) == 0) {
            char *fp = ssh_get_fingerprint_hash(SSH_PUBLICKEY_HASH_SHA256, hash, hashLen);
            r.fingerprint = QString::fromLatin1(fp);
            ssh_string_free_char(fp);
            ssh_clean_pubkey_hash(&hash);
        }
        ssh_key_free(serverKey);
    }
    switch (ssh_session_is_known_server(d->session)) {
    case SSH_KNOWN_HOSTS_OK:
        break;
    case SSH_KNOWN_HOSTS_NOT_FOUND:
    case SSH_KNOWN_HOSTS_UNKNOWN:
        if (!acceptUnknownHostKey) {
            r.hostKey = HostKeyStatus::Unknown;
            const QString fp = r.fingerprint;
            fail(i18n("The SSH host key of %1 is not known.", ssh.host));
            r.fingerprint = fp;
            return r;
        }
        if (ssh_session_update_known_hosts(d->session) != SSH_OK) {
            return fail(i18n("Cannot save the host key in %1: %2", QString::fromUtf8(knownHosts), sessionError(d->session)));
        }
        break;
    case SSH_KNOWN_HOSTS_CHANGED:
    case SSH_KNOWN_HOSTS_OTHER: {
        r.hostKey = HostKeyStatus::Changed;
        const QString fp = r.fingerprint;
        fail(i18n("WARNING: the SSH host key of %1 has changed. The connection was refused: "
                  "verify the key with the server administrator before updating known_hosts.",
                  ssh.host));
        r.fingerprint = fp;
        return r;
    }
    case SSH_KNOWN_HOSTS_ERROR:
        return fail(i18n("Cannot check the SSH host key: %1", sessionError(d->session)));
    }

    // --- Autenticazione -----------------------------------------------------
    int auth = SSH_AUTH_ERROR;
    switch (ssh.auth) {
    case SshAuth::Password: {
        const QByteArray pw = secret.toUtf8();
        auth = ssh_userauth_password(d->session, nullptr, pw.constData());
        break;
    }
    case SshAuth::PublicKey: {
        ssh_key key = nullptr;
        QString keyPath = ssh.keyFile;
        if (keyPath == QLatin1String("~") || keyPath.startsWith(QLatin1String("~/"))) {
            keyPath.replace(0, 1, QDir::homePath());
        }
        const QByteArray keyFile = keyPath.toUtf8();
        const QByteArray passphrase = secret.toUtf8();
        if (ssh_pki_import_privkey_file(keyFile.constData(), secret.isEmpty() ? nullptr : passphrase.constData(), nullptr, nullptr, &key) != SSH_OK) {
            return fail(i18n("Cannot read the private key %1 (wrong passphrase?).", ssh.keyFile));
        }
        auth = ssh_userauth_publickey(d->session, nullptr, key);
        ssh_key_free(key);
        break;
    }
    case SshAuth::Agent:
        auth = ssh_userauth_agent(d->session, nullptr);
        break;
    }
    if (auth != SSH_AUTH_SUCCESS) {
        return fail(i18n("SSH authentication failed for user %1: %2", ssh.user, sessionError(d->session)));
    }

    // --- Socket locale --------------------------------------------------------
#ifdef SOCK_CLOEXEC
    d->listenFd = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
#else // macOS non ha SOCK_CLOEXEC
    d->listenFd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (d->listenFd >= 0) {
        ::fcntl(d->listenFd, F_SETFD, FD_CLOEXEC);
    }
#endif
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0; // porta scelta dal sistema
    socklen_t len = sizeof addr;
    if (d->listenFd < 0 || ::bind(d->listenFd, reinterpret_cast<sockaddr *>(&addr), sizeof addr) != 0 || ::listen(d->listenFd, 8) != 0
        || ::getsockname(d->listenFd, reinterpret_cast<sockaddr *>(&addr), &len) != 0) {
        return fail(i18n("Cannot open the local port for the SSH tunnel."));
    }
    d->port = ntohs(addr.sin_port);
    d->remoteHost = remoteHost.toUtf8();
    d->remotePort = remotePort;
    d->stopRequested = false;
    d->running = true;
    d->thread = std::thread([impl = d.get()] {
        impl->loop();
    });

    r.ok = true;
    r.localPort = d->port;
    return r;
}

void SshTunnel::stop()
{
    d->stopRequested = true;
    if (d->thread.joinable()) {
        d->thread.join();
    }
    d->running = false;
    d->cleanup();
}

bool SshTunnel::isRunning() const
{
    return d->running;
}

int SshTunnel::localPort() const
{
    return d->port;
}

} // namespace SQLNav::Core
