// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "core/driver/connection.h"

#include <QString>

#include <atomic>
#include <functional>

namespace SQLNav::Core
{

struct SqlImportOptions {
    bool continueOnError = false;
    /// Tutto in una transazione ("nessun autocommit"): in caso di errore
    /// (senza continueOnError) o di interruzione si annulla tutto.
    bool singleTransaction = false;
    /// Codifica del file (nome accettato da QStringDecoder, es. "UTF-8", "ISO-8859-1").
    QString encoding = QStringLiteral("UTF-8");
    /// Byte letti per volta (i test lo riducono per provare le istruzioni a
    /// cavallo di due blocchi).
    qint64 chunkSize = 1024 * 1024;
};

struct SqlImportStatus {
    qint64 fileSize = 0;
    qint64 filePosition = 0; // nel file su disco (compresso, se .gz)
    qint64 statements = 0; // eseguite, anche con errore
    qint64 errors = 0;
    qint64 affectedRows = 0;
    qint64 elapsedMs = 0;
};

struct SqlImportError {
    qint64 statement = 0; // numero progressivo, da 1
    int line = 0; // riga del file, da 1
    QString sql; // inizio dell'istruzione
    DbError error;
};

/// Esegue un file .sql (o .sql.gz) istruzione per istruzione, leggendolo a
/// blocchi: anche i file molto grandi non si caricano interi in memoria.
/// Le istruzioni si dividono con splitSql() (DELIMITER, corpi $$, BEGIN…END).
/// Bloccante: da un thread di lavoro.
class SqlImporter
{
public:
    /// Avanzamento, al massimo ogni 100 ms circa (e alla fine).
    std::function<void(const SqlImportStatus &)> onProgress;
    std::function<void(const SqlImportError &)> onError;

    /// true se il file è stato eseguito fino in fondo (con continueOnError,
    /// anche se alcune istruzioni sono fallite). fatal: motivo dell'arresto
    /// (file illeggibile, primo errore, interruzione).
    bool run(Connection *connection,
             const QString &path,
             const SqlImportOptions &options,
             const std::atomic_bool *stop,
             SqlImportStatus *status,
             QString *fatal);
};

} // namespace SQLNav::Core
