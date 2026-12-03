// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "core/driver/connection.h"

#include <QString>
#include <QStringList>

#include <atomic>
#include <functional>

namespace SQLNav::Core
{

struct SqlDumpOptions {
    /// Database da esportare (SQLite: "main" o il nome del database collegato).
    QString database;
    /// PostgreSQL: schemi da esportare; vuoto = tutti quelli non di sistema.
    QStringList schemas;
    /// Tabelle da esportare (nomi semplici; PostgreSQL: "schema.tabella" o
    /// solo "tabella" se c'è un solo schema). Vuoto = tutte, più viste,
    /// routine, trigger, sequenze e tipi. Con un elenco si esportano solo
    /// le tabelle, con i loro indici e trigger.
    QStringList tables;
    bool structure = true;
    bool data = true;
    /// DROP … IF EXISTS prima di ogni CREATE.
    bool dropObjects = true;
    /// INSERT con più righe: si chiude l'istruzione a rowsPerInsert righe o
    /// a maxInsertBytes byte, quello che arriva prima. 1 = un INSERT per riga.
    int rowsPerInsert = 500;
    qint64 maxInsertBytes = 1024 * 1024;
};

struct SqlDumpStatus {
    int objectsTotal = 0;
    int objectsDone = 0;
    QString currentObject;
    qint64 rows = 0; // righe esportate
    int errors = 0;
    qint64 bytes = 0; // byte scritti (non compressi)
    qint64 elapsedMs = 0;
};

/// Dump SQL di un database (o di alcune tabelle) in un file .sql o .sql.gz.
///
/// Ordine nel file: intestazione; impostazioni (chiavi esterne disattivate,
/// codifica); tipi e sequenze (PostgreSQL); tabelle in ordine di dipendenza
/// (chiavi esterne) e, a parità, alfabetico; dati in INSERT multi-riga, una
/// transazione per tabella; indici e chiavi esterne (PostgreSQL); valori delle
/// sequenze; routine; viste (in ordine di dipendenza); trigger; ripristino
/// delle impostazioni. Le routine e i trigger MySQL usano DELIMITER, così il
/// file funziona anche con il client mysql.
///
/// Usa una connessione dedicata: imposta il database corrente (MySQL: USE)
/// e il fuso orario della sessione. Bloccante: da un thread di lavoro.
class SqlDumper
{
public:
    /// Avanzamento, al massimo ogni 100 ms circa (e a ogni oggetto).
    std::function<void(const SqlDumpStatus &)> onProgress;
    /// Riga del registro ("Tabella clienti: struttura", errori…).
    std::function<void(const QString &)> onLog;

    /// true se il file è stato scritto. Gli errori su singoli oggetti (DDL
    /// non leggibile) si contano, finiscono nel registro e come commento nel
    /// file, ma non fermano il dump; un errore di lettura dei dati o di
    /// scrittura del file sì.
    bool run(Connection *connection, const SqlDumpOptions &options, const QString &path, const std::atomic_bool *stop, SqlDumpStatus *status, QString *fatal);

    /// Nome di file proposto: "<database>.sql" (o "<database>.<tabella>.sql"),
    /// senza doppie estensioni.
    static QString suggestedFileName(const QString &database, const QStringList &tables, bool gzip);
};

} // namespace SQLNav::Core
