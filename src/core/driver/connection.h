// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "core/connection/connectionprofile.h"
#include "core/driver/engine.h"
#include "core/driver/sqldialect.h"

#include <QList>
#include <QString>
#include <QStringList>
#include <QVariant>

#include <functional>
#include <memory>

namespace SQLNav::Core
{

/// Parametri effettivi di connessione (dopo l'eventuale tunnel SSH).
struct ConnectParams {
    Engine engine = Engine::MySQL;
    QString host;
    int port = 0;
    QString user;
    QString password;
    QString database;
    QString socketPath;
    QString sqliteFile;
    bool sqliteCreate = false; // SQLite: crea il file se non esiste
    SslSettings ssl;
    int connectTimeoutSeconds = 10;
    int keepAliveSeconds = 0;
    bool compression = false;
    QString charset = QStringLiteral("utf8mb4");
};

/// Errore restituito dal server o dalla libreria client.
struct DbError {
    int code = 0;
    QString sqlState;
    QString message;

    bool isEmpty() const
    {
        return message.isEmpty();
    }
};

/// Risultato completo in memoria, per le query brevi di servizio.
/// Per i dati delle tabelle si usa Connection::query() (lettura a blocchi).
struct QueryResult {
    QStringList columns;
    QList<QVariantList> rows; // NULL = QVariant() non valido
    qint64 affectedRows = -1;
};

/// Colonna di un risultato letto a blocchi.
struct ColumnMeta {
    QString name;
    QString typeName; // nome del tipo come lo riporta il server (può essere vuoto)
    bool binary = false; // valori restituiti come QByteArray
    bool numeric = false; // allineamento a destra nella griglia
};

/// Riceve un blocco di righe. Viene chiamata almeno una volta se l'istruzione
/// produce un risultato (anche vuoto). Restituire false interrompe la lettura.
using RowBlockHandler = std::function<bool(const QList<ColumnMeta> &columns, QList<QVariantList> &&rows)>;

/// Connessione a un database. Un oggetto si usa da un solo thread alla volta;
/// cancel() è l'unico metodo chiamabile da un altro thread.
class Connection
{
public:
    virtual ~Connection() = default;

    virtual Engine engine() const = 0;
    virtual bool open(const ConnectParams &params, DbError *error) = 0;
    virtual void close() = 0;
    virtual bool isOpen() const = 0;

    /// Versione del server (per SQLite: della libreria).
    virtual QString serverVersion() const = 0;
    /// Descrizione della connessione cifrata (es. "TLSv1.3"), vuota se in chiaro.
    virtual QString tlsInfo() const = 0;

    /// Esegue una o più istruzioni; restituisce il risultato dell'ultima.
    virtual bool execute(const QString &sql, QueryResult *result, DbError *error) = 0;

    /// Esegue una singola istruzione e ne consegna le righe a blocchi di
    /// blockSize righe, senza tenere in memoria l'intero risultato. Se il
    /// chiamante interrompe la lettura, restituisce comunque true.
    /// affectedRows (facoltativo): righe interessate dalle istruzioni senza
    /// risultato (INSERT, UPDATE…), -1 se non applicabile.
    virtual bool query(const QString &sql, int blockSize, const RowBlockHandler &onBlock, DbError *error, qint64 *affectedRows = nullptr) = 0;

    /// Regole SQL del motore (con le impostazioni correnti della sessione).
    virtual SqlDialect dialect() const
    {
        return SqlDialect(engine());
    }

    /// Database/schema visibili al livello superiore del navigatore.
    virtual QStringList databases(DbError *error) = 0;

    /// Annulla l'istruzione in corso. Thread-safe.
    virtual void cancel() = 0;

    /// true se c'è una transazione aperta con lavoro che andrebbe perso
    /// chiudendo. Lo stato è già noto alla libreria: nessuna query al server.
    virtual bool inTransaction() const = 0;

    /// Scambio minimo con il server, perché non chiuda la connessione per
    /// inattività. false se non risponde entro il timeout di connessione.
    /// Solo MySQL/MariaDB: PostgreSQL usa il keep-alive TCP, SQLite è un file.
    virtual bool ping()
    {
        return isOpen();
    }

    /// Identificatore quotato per il dialetto (`nome`, "nome").
    virtual QString quoteIdentifier(const QString &name) const = 0;
    /// Letterale stringa quotato per il dialetto, con l'escape corretto per la connessione.
    virtual QString quoteLiteral(const QString &value) const = 0;
};

std::unique_ptr<Connection> createConnection(Engine engine);

} // namespace SQLNav::Core
