// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "core/connection/connectionprofile.h"
#include "core/connection/sshtunnel.h"
#include "core/driver/connection.h"

#include <map>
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

    /// File known_hosts per il tunnel SSH (vuoto = ~/.ssh/known_hosts). Per i test.
    void setKnownHostsFile(const QString &path);

    /// sqliteCreate: per SQLite crea il file se manca (solo su richiesta esplicita).
    OpenResult open(const Secrets &secrets, bool acceptUnknownHostKey = false, bool sqliteCreate = false);
    void close();
    bool isOpen() const;

    /// Accesso alla connessione, serializzato: un solo thread alla volta.
    /// Il lock va tenuto per tutta la durata dell'uso.
    std::unique_lock<std::mutex> lock();
    Connection *connection();

    /// Connessione da usare per un database. MySQL/MariaDB e SQLite usano
    /// sempre la connessione principale (i nomi si qualificano con il database);
    /// PostgreSQL apre al primo uso una connessione per ogni altro database,
    /// con gli stessi parametri e lo stesso tunnel. Richiede il lock.
    Connection *connectionFor(const QString &database, DbError *error);

    /// Annulla l'istruzione in corso (thread-safe, non prende il lock).
    void cancel();

    /// Parametri effettivi a partire dal profilo (host/porta sostituiti dal tunnel se attivo).
    static ConnectParams makeParams(const ConnectionProfile &profile, const Secrets &secrets, int tunnelPort = 0);

private:
    void closeAll();

    ConnectionProfile m_profile;
    QString m_knownHostsFile;
    std::mutex m_mutex;
    std::unique_ptr<SshTunnel> m_tunnel;
    std::unique_ptr<Connection> m_connection;
    ConnectParams m_params; // parametri effettivi, per le connessioni aggiuntive
    // Connessioni aggiuntive (PostgreSQL). m_cancelMutex protegge la mappa
    // perché cancel() non prende m_mutex.
    std::mutex m_cancelMutex;
    std::map<QString, std::unique_ptr<Connection>> m_extra;
};

} // namespace SQLNav::Core
