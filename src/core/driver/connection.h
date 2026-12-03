// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "core/connection/connectionprofile.h"
#include "core/driver/engine.h"

#include <QList>
#include <QString>
#include <QStringList>
#include <QVariant>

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

/// Risultato completo in memoria (fase 1: query brevi di servizio).
/// La lettura a blocchi per la griglia arriverà con la fase 3.
struct QueryResult {
    QStringList columns;
    QList<QVariantList> rows; // NULL = QVariant() non valido
    qint64 affectedRows = -1;
};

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

    /// Database/schema visibili al livello superiore del navigatore.
    virtual QStringList databases(DbError *error) = 0;

    /// Annulla l'istruzione in corso. Thread-safe.
    virtual void cancel() = 0;

    /// Identificatore quotato per il dialetto (`nome`, "nome").
    virtual QString quoteIdentifier(const QString &name) const = 0;
    /// Letterale stringa quotato per il dialetto, con l'escape corretto per la connessione.
    virtual QString quoteLiteral(const QString &value) const = 0;
};

std::unique_ptr<Connection> createConnection(Engine engine);

} // namespace SQLNav::Core
