// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "core/admin/databaseadmin.h"
#include "core/catalog/catalog.h"
#include "core/connection/connectionstore.h"
#include "core/connection/secretstore.h"
#include "core/connection/session.h"

#include <QHash>
#include <QObject>
#include <QPointer>
#include <QUuid>

#include <functional>
#include <memory>

class QTimer;
class QWidget;

namespace SQLNav::Ui
{

/// Stato delle connessioni aperte e accesso a profili e segreti.
/// Le operazioni bloccanti (apertura, elenco database) girano in un thread di
/// lavoro; i risultati tornano nel thread della GUI tramite segnali.
class ConnectionManager : public QObject
{
    Q_OBJECT

public:
    enum class State {
        Closed,
        Opening,
        Open,
    };

    struct Info {
        State state = State::Closed;
        QString serverVersion;
        QString tls;
        QStringList databases;
        QString lastError;
    };

    /// secrets: archivio dei segreti; se nullo si usa il portachiavi di sistema.
    /// Il gestore ne diventa proprietario.
    explicit ConnectionManager(QObject *parent = nullptr, Core::SecretStore *secrets = nullptr);
    ~ConnectionManager() override;

    Core::ConnectionStore *store();
    Core::SecretStore *secrets();

    Info info(const QUuid &id) const;
    bool isOpen(const QUuid &id) const;

    /// Apre la connessione; chiede password e conferme a `parent` se servono.
    void open(const QUuid &id, QWidget *parent);
    /// Chiude la connessione; se è in apertura, annulla il tentativo (il
    /// lavoro in corso termina in background e il risultato viene scartato).
    void close(const QUuid &id);
    void closeAll();
    /// Rilegge l'elenco dei database di una connessione aperta. then è chiamata
    /// quando l'elenco è aggiornato (subito, se la connessione non è aperta).
    void refresh(const QUuid &id, std::function<void()> then = {});

    // --- Database del server -------------------------------------------------
    //
    // Le istruzioni si eseguono in un thread di lavoro sulla connessione
    // principale. Se riescono si aggiornano il profilo (elenco personalizzato,
    // database iniziale) e l'elenco dei database; done arriva per ultima, nel
    // thread principale e solo se context esiste ancora.

    /// true se è il database della connessione principale (PostgreSQL): il
    /// server non permette di rinominarlo o eliminarlo.
    bool isConnectedDatabase(const QUuid &id, const QString &database) const;
    /// name: nome nel server, che può averlo convertito in minuscolo.
    void createDatabase(const QUuid &id,
                        const Core::DatabaseProperties &database,
                        QObject *context,
                        std::function<void(const Core::DbError &error, const QString &name)> done);
    void alterDatabase(const QUuid &id,
                       const Core::DatabaseProperties &before,
                       const Core::DatabaseProperties &after,
                       QObject *context,
                       std::function<void(const Core::DbError &error)> done);
    void dropDatabase(const QUuid &id, const QString &database, QObject *context, std::function<void(const Core::DbError &error)> done);

    /// Elimina il profilo e le sue password.
    bool removeProfile(const QUuid &id, QString *error);
    /// Salva profilo e password (vuota = eliminata dal portachiavi).
    bool saveProfile(const Core::ConnectionProfile &profile, const Core::Secrets &secrets, QString *error);

    /// Legge dal portachiavi le password salvate di un profilo.
    void loadSecrets(const Core::ConnectionProfile &profile, std::function<void(const Core::Secrets &)> callback);

    /// Tutti i profili, da esportare. withSecrets: anche le password salvate;
    /// missing = connessioni la cui password salvata è vuota o non leggibile.
    void collectConnections(bool withSecrets, std::function<void(const QList<Core::ConnectionEntry> &entries, int missing)> callback);
    /// Aggiunge le connessioni lette da un file e salva le password presenti.
    /// Se restituisce true chiama callback alla fine: failed = password che il
    /// portachiavi non ha salvato.
    bool importConnections(QList<Core::ConnectionEntry> entries, std::function<void(int failed)> callback, QString *error);

    /// Esegue open() della sessione in un thread di lavoro, gestendo la conferma
    /// della chiave SSH sconosciuta. Usato anche da "Prova connessione".
    struct TestOutcome {
        bool ok = false;
        bool cancelled = false; // l'utente ha rifiutato la chiave SSH
        QString error;
        QString serverVersion;
        QString tls;
        QStringList databases;
    };
    static void openSessionAsync(std::shared_ptr<Core::Session> session,
                                 const Core::Secrets &secrets,
                                 QWidget *parent,
                                 QObject *context,
                                 std::function<void(const TestOutcome &)> done,
                                 bool keepOpen = true,
                                 bool sqliteCreate = false,
                                 bool acceptUnknownHostKey = false);

    // --- Catalogo (cache per connessione aperta) ---------------------------
    /// true se il motore organizza gli oggetti in schemi (PostgreSQL).
    bool hasSchemas(const QUuid &id) const;
    /// Tipi di oggetto gestiti dal motore della connessione.
    QList<Core::ObjectKind> objectKinds(const QUuid &id) const;

    enum class LoadState {
        NotLoaded,
        Loading,
        Loaded,
        Failed,
    };
    /// Stato del caricamento; schema vuoto per MySQL/MariaDB/SQLite.
    LoadState objectsState(const QUuid &id, const QString &database, const QString &schema) const;
    LoadState schemasState(const QUuid &id, const QString &database) const;
    QList<Core::ObjectInfo> objects(const QUuid &id, const QString &database, const QString &schema) const;
    QStringList schemas(const QUuid &id, const QString &database) const;
    /// Messaggio dell'ultimo caricamento fallito.
    QString catalogError(const QUuid &id, const QString &database, const QString &schema = QString()) const;

    /// Avvia il caricamento se non è già in cache (force: rilegge comunque).
    void loadObjects(const QUuid &id, const QString &database, const QString &schema, bool force = false);
    void loadSchemas(const QUuid &id, const QString &database, bool force = false);
    /// Rilegge schemi e oggetti già caricati di un database.
    void refreshDatabase(const QUuid &id, const QString &database);

    /// Legge il DDL di un oggetto in un thread di lavoro. done riceve DDL o errore;
    /// non viene chiamata se context è distrutto prima.
    void fetchDdl(const QUuid &id, const Core::ObjectRef &object, QObject *context, std::function<void(const QString &ddl, const QString &error)> done);

    // --- Esecuzione generica ------------------------------------------------

    /// Motore della connessione (dal profilo).
    Core::Engine engine(const QUuid &id) const;

    /// Esegue work in un thread di lavoro, con il lock della sessione e la
    /// connessione del database (Session::connectionFor). work riceve nullptr
    /// se la connessione non è disponibile (errore già compilato). done è
    /// chiamata nel thread principale con l'errore (vuoto se tutto bene), solo
    /// se context esiste ancora. Per consegnare risultati parziali, work può
    /// usare QMetaObject::invokeMethod(context, ..., Qt::QueuedConnection).
    void run(const QUuid &id,
             const QString &database,
             QObject *context,
             std::function<void(Core::Connection *connection, Core::DbError *error)> work,
             std::function<void(const Core::DbError &error)> done);
    /// Annulla l'istruzione in corso sulla connessione (thread-safe lato core).
    void cancelRunning(const QUuid &id);

    /// Come run(), ma sulla connessione dedicata `key` (una per scheda query,
    /// vedi Session::dedicated). I lavori sulla stessa chiave si serializzano.
    void runDedicated(const QUuid &id,
                      const QString &key,
                      const QString &database,
                      QObject *context,
                      std::function<void(Core::Connection *connection, Core::DbError *error)> work,
                      std::function<void(const Core::DbError &error)> done);
    /// Come runDedicated(), con due connessioni dedicate `key` (anche di due
    /// profili diversi, o dello stesso): per le copie fra database.
    void runDedicatedPair(const QUuid &sourceId,
                          const QString &sourceDatabase,
                          const QUuid &targetId,
                          const QString &targetDatabase,
                          const QString &key,
                          QObject *context,
                          std::function<void(Core::Connection *source, Core::Connection *target, Core::DbError *error)> work,
                          std::function<void(const Core::DbError &error)> done);
    void cancelDedicated(const QUuid &id, const QString &key);
    /// Chiude la connessione dedicata in un thread di lavoro.
    void releaseDedicated(const QUuid &id, const QString &key);

Q_SIGNALS:
    void stateChanged(const QUuid &id);
    void openFailed(const QUuid &id, const QString &message);
    /// Cambiato lo stato (in caricamento, caricati, errore) degli oggetti di un database/schema.
    void objectsChanged(const QUuid &id, const QString &database, const QString &schema);
    void schemasChanged(const QUuid &id, const QString &database);

private:
    struct CatalogEntry {
        LoadState state = LoadState::NotLoaded;
        QString error;
        QStringList schemas;
        QList<Core::ObjectInfo> objects;
    };
    static QString catalogKey(const QUuid &id, const QString &database, const QString &schema, bool schemaList);
    void clearCatalog(const QUuid &id);

    void setState(const QUuid &id, State state);
    /// MySQL/MariaDB: avvia il ping periodico della sessione aperta, se previsto dal profilo.
    void startKeepAlive(const QUuid &id, const std::shared_ptr<Core::Session> &session);
    /// Esegue work sulla connessione principale con il lock della sessione, poi
    /// updateProfile e refresh() se è andata bene, infine done.
    void changeDatabases(const QUuid &id,
                         QObject *context,
                         std::function<void(Core::Session &session, Core::Connection &connection, Core::DbError *error)> work,
                         std::function<void(Core::ConnectionProfile &profile)> updateProfile,
                         std::function<void(const Core::DbError &error)> done);
    void startOpen(const QUuid &id, const Core::Secrets &secrets, QPointer<QWidget> parent);

    Core::ConnectionStore *m_store;
    Core::SecretStore *m_secrets;
    QHash<QUuid, std::shared_ptr<Core::Session>> m_sessions;
    QHash<QUuid, Info> m_info;
    QHash<QUuid, QTimer *> m_keepAlive;
    QHash<QString, CatalogEntry> m_catalog;
    // Incrementata a ogni chiusura/aggiornamento: i risultati dei lavori
    // avviati prima vengono scartati.
    QHash<QUuid, quint64> m_generation;
    // Incrementato a ogni apertura o annullamento: un tentativo il cui numero
    // non corrisponde più è stato annullato.
    QHash<QUuid, quint64> m_openToken;
};

} // namespace SQLNav::Ui
