// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "core/connection/connectionprofile.h"

#include <QString>

#include <atomic>
#include <memory>
#include <thread>

namespace SQLNav::Core
{

enum class HostKeyStatus {
    Ok,
    Unknown, // host non presente in known_hosts: serve la conferma dell'utente
    Changed, // chiave diversa da quella registrata: possibile attacco, si rifiuta
};

/// Tunnel SSH con port forwarding locale (127.0.0.1:<porta casuale> → remoteHost:remotePort).
/// La sessione libssh viene usata da un solo thread di inoltro dopo start().
class SshTunnel
{
public:
    struct Result {
        bool ok = false;
        int localPort = 0;
        QString error;
        HostKeyStatus hostKey = HostKeyStatus::Ok;
        QString fingerprint; // SHA256 della chiave del server, per la conferma
    };

    SshTunnel();
    ~SshTunnel();
    SshTunnel(const SshTunnel &) = delete;
    SshTunnel &operator=(const SshTunnel &) = delete;

    /// secret = password (SshAuth::Password) o passphrase della chiave (SshAuth::PublicKey).
    /// knownHostsFile vuoto = ~/.ssh/known_hosts.
    /// acceptUnknownHostKey = l'utente ha confermato la chiave mostrata in un tentativo precedente.
    Result start(const SshSettings &ssh,
                 const QString &secret,
                 const QString &remoteHost,
                 int remotePort,
                 bool acceptUnknownHostKey,
                 const QString &knownHostsFile = QString());

    void stop();
    bool isRunning() const;
    int localPort() const;

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

} // namespace SQLNav::Core
