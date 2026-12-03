// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "core/connection/connectionprofile.h"
#include "core/connection/sshtunnel.h"
#include "core/driver/connection.h"

#include <memory>
#include <mutex>

namespace SQLNav::Core
{

/// Segreti necessari per aprire una connessione (letti dal portachiavi o chiesti all'utente).
struct Secrets {
    QString password;
    QString sshSecret; // password SSH o passphrase della chiave
};

/// Sessione aperta su un profilo: tunnel SSH opzionale + connessione al DB.
/// open() è bloccante: va chiamato da un thread di lavoro.
class Session
{
public:
    struct OpenResult {
        bool ok = false;
        QString error;
        HostKeyStatus hostKey = HostKeyStatus::Ok;
        QString hostKeyFingerprint;
    };

    explicit Session(ConnectionProfile profile);
    ~Session();

    const ConnectionProfile &profile() const;

    /// sqliteCreate: per SQLite crea il file se manca (solo su richiesta esplicita).
    OpenResult open(const Secrets &secrets, bool acceptUnknownHostKey = false, bool sqliteCreate = false);
    void close();
    bool isOpen() const;

    /// Accesso alla connessione, serializzato: un solo thread alla volta.
    /// Il lock va tenuto per tutta la durata dell'uso.
    std::unique_lock<std::mutex> lock();
    Connection *connection();

    /// Annulla l'istruzione in corso (thread-safe, non prende il lock).
    void cancel();

    /// Parametri effettivi a partire dal profilo (host/porta sostituiti dal tunnel se attivo).
    static ConnectParams makeParams(const ConnectionProfile &profile, const Secrets &secrets, int tunnelPort = 0);

private:
    ConnectionProfile m_profile;
    std::mutex m_mutex;
    std::unique_ptr<SshTunnel> m_tunnel;
    std::unique_ptr<Connection> m_connection;
};

} // namespace SQLNav::Core
