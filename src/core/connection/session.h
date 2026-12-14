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

    /// Chiude le connessioni aggiuntive e dedicate aperte su un database, prima
    /// di rinominarlo o eliminarlo: PostgreSQL rifiuta se ci sono altre
    /// sessioni, MySQL/MariaDB attende la fine delle transazioni. Le istruzioni
    /// in corso sono annullate; le schede si ricollegano al prossimo uso.
    /// Bloccante. Richiede il lock.
    void releaseDatabase(const QString &database);
    /// Il database non esiste più: se era quello iniziale (MySQL/MariaDB), le
    /// connessioni successive si aprono senza database. Richiede il lock.
    void forgetDatabase(const QString &database);

    /// Annulla l'istruzione in corso (thread-safe, non prende il lock).
    /// Non tocca le connessioni dedicate.
    void cancel();

    // --- Connessioni dedicate (schede query) -------------------------------
    //
    // Ogni scheda query ha una connessione propria, aperta al primo uso con
    // gli stessi parametri e lo stesso tunnel: USE, search_path, variabili e
    // transazioni restano isolati e la scheda non blocca il navigatore.

    /// Accesso esclusivo a una connessione dedicata; il lock dura quanto l'oggetto.
    struct DedicatedHandle {
        std::shared_ptr<void> keepAlive; // distrutto dopo il lock
        std::unique_lock<std::mutex> lock;
        Connection *connection = nullptr;
    };
    /// Apre (se serve) la connessione `key` e la porta sul database indicato
    /// (MySQL: USE; PostgreSQL: riapertura sul database; SQLite: ignorato).
    /// Bloccante: da un thread di lavoro. connection è nullptr in caso di errore.
    DedicatedHandle dedicated(const QString &key, const QString &database, DbError *error);
    /// Annulla l'istruzione in corso sulla connessione `key`. Thread-safe.
    void cancelDedicated(const QString &key);
    /// Chiude la connessione `key` (attende la fine dell'istruzione in corso,
    /// dopo averla annullata). Bloccante.
    void releaseDedicated(const QString &key);
    /// Database corrente della connessione dedicata (vuoto se non aperta).
    QString dedicatedDatabase(const QString &key);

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

    struct Dedicated {
        std::mutex mutex;
        std::unique_ptr<Connection> connection; // protetta da mutex
        Connection *running = nullptr; // per cancel(), protetta da m_cancelMutex
        QString database; // protetta da m_cancelMutex
        bool closed = false; // sessione chiusa: non riaprire
    };
    // Protetti da m_cancelMutex.
    std::map<QString, std::shared_ptr<Dedicated>> m_dedicated;
    ConnectParams m_dedicatedParams;
    bool m_dedicatedAllowed = false;
    void closeDedicated(const std::shared_ptr<Dedicated> &d);
};

} // namespace SQLNav::Core
