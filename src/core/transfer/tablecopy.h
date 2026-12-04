// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "core/catalog/catalog.h"
#include "core/design/tabledesign.h"
#include "core/driver/connection.h"

#include <QString>
#include <QStringList>

#include <atomic>
#include <functional>

namespace SQLNav::Core
{

struct TableCopyOptions {
    /// Tabelle da copiare (tutte dalla connessione sorgente).
    QList<ObjectRef> tables;
    /// Destinazione: database (MySQL; SQLite "main"; PostgreSQL quello della
    /// connessione) e schema (PostgreSQL).
    QString targetDatabase;
    QString targetSchema;
    /// false = solo struttura.
    bool data = true;
    /// Tabelle già presenti nella destinazione da eliminare e ricreare; le
    /// altre già presenti si saltano.
    QStringList replace;
    /// Sorgente e destinazione sono lo stesso database/schema: le copie
    /// prendono un nome nuovo (tabella_copy) e i trigger non si copiano.
    bool sameContainer = false;
    /// Righe per INSERT (si chiude anche a maxInsertBytes).
    int rowsPerInsert = 500;
    qint64 maxInsertBytes = 1024 * 1024;
};

struct TableCopyStatus {
    int tablesTotal = 0;
    int tablesDone = 0;
    QString currentTable;
    qint64 rows = 0; // righe copiate in tutto
    int errors = 0; // tabelle non copiate o copiate in parte
    int warnings = 0; // elementi non copiati (chiavi esterne, trigger…)
    int skipped = 0; // tabelle già presenti, lasciate com'erano
    qint64 elapsedMs = 0;
};

/// Copia tabelle (struttura, ed eventualmente dati) fra due connessioni,
/// anche di motori diversi.
///
/// Ordine: si leggono le strutture; si creano le tabelle senza chiavi
/// esterne e trigger (SQLite: con le chiavi esterne, controlli disattivati);
/// si copiano i dati, una transazione per tabella; poi si aggiungono chiavi
/// esterne, check (fra motori diversi) e trigger, uno alla volta: se uno
/// fallisce (tabella riferita assente, sintassi di un altro motore) si
/// annota nel registro e si prosegue.
///
/// Fra motori diversi i tipi si convertono (convertType), i default non
/// traducibili, le colonne calcolate, gli indici su espressioni e i trigger
/// si tralasciano (con una riga nel registro).
///
/// Usa connessioni dedicate; bloccante: da un thread di lavoro.
class TableCopier
{
public:
    std::function<void(const TableCopyStatus &)> onProgress;
    std::function<void(const QString &)> onLog;

    /// false solo per errori che fermano tutto (destinazione non
    /// utilizzabile, interruzione); gli errori di singole tabelle si contano
    /// in status->errors.
    bool run(Connection *source, Connection *target, const TableCopyOptions &options, const std::atomic_bool *stop, TableCopyStatus *status, QString *fatal);

    /// Nomi delle tabelle presenti nella destinazione.
    static QStringList existingTables(Connection *target, const QString &database, const QString &schema, DbError *error);

    /// Tipo di colonna di `from` scritto per `to`.
    static QString convertType(const QString &type, Engine from, Engine to, bool indexed = false);

    /// Progetto della copia: tabella nuova in database/schema di destinazione,
    /// tipi e default convertiti. notes: cosa non si è potuto convertire.
    static TableDesign convertDesign(const TableDesign &source, Engine target, const QString &database, const QString &schema, QStringList *notes);
};

} // namespace SQLNav::Core
