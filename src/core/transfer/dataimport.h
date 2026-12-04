// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "core/catalog/catalog.h"
#include "core/driver/connection.h"
#include "core/transfer/dataexport.h"

#include <QString>
#include <QStringList>
#include <QVariant>

#include <atomic>
#include <functional>

namespace SQLNav::Core
{

/// Cosa fare dei record del file (come la procedura di import dell'originale).
enum class ImportMode {
    Append, // aggiunge i record alla tabella
    Update, // aggiorna i record con la stessa chiave; gli altri si ignorano
    AppendUpdate, // aggiorna se la chiave esiste, altrimenti aggiunge
    Delete, // elimina i record della tabella con la stessa chiave
    Copy, // elimina tutti i record della tabella, poi aggiunge quelli del file
};

/// Righe del file (testo delimitato), contate da 1 e per record: un campo
/// fra virgolette su più righe conta una volta. Le righe vuote non contano.
struct DataRows {
    /// Riga con i nomi dei campi; 0 = nessuna (i campi si chiamano "1", "2"…).
    int fieldNameRow = 1;
    /// Prima e ultima riga di dati; lastDataRow 0 = fino alla fine del file.
    int firstDataRow = 2;
    int lastDataRow = 0;
};

/// Come leggere un file di dati.
struct ReadOptions {
    DataFormat format = DataFormat::Csv;
    CsvOptions csv;
    /// Testo delimitato e XLSX (righe del foglio).
    DataRows rows;
    /// XML: nome dell'elemento di ogni record; vuoto = i figli dell'elemento radice.
    QString xmlRowTag;
    /// XML: anche gli attributi dell'elemento del record sono campi.
    bool xmlAttributes = false;
    /// XLSX: nome del foglio; vuoto = il primo.
    QString sheet;
};

/// Campo del file → colonna della tabella.
struct FieldMapping {
    QString source;
    QString target;
};

struct DataImportOptions {
    DataFormat format = DataFormat::Csv; // Text, Csv, Json, Xml o Xlsx
    CsvOptions csv;
    DataRows rows;
    QString xmlRowTag; // vedi ReadOptions
    bool xmlAttributes = false;
    QString sheet;
    /// Testo delimitato: come sono scritte date e numeri nel file. Si
    /// convertono i valori delle colonne di data/ora e numeriche.
    ValueFormat values;
    /// Tabella di destinazione.
    ObjectRef table;
    /// La tabella non esiste: si crea con le colonne della mappatura (testo;
    /// le colonne chiave formano la chiave primaria). Se l'import fallisce si
    /// elimina.
    bool createTable = false;
    /// Vuoto = per nome: i campi del file con lo stesso nome di una colonna
    /// (senza distinzione maiuscole/minuscole); gli altri si ignorano.
    QList<FieldMapping> mapping;
    ImportMode mode = ImportMode::Append;
    /// Colonne chiave per Update, AppendUpdate e Delete; vuoto = chiave primaria.
    QStringList keyColumns;
    /// true: i record rifiutati si contano e si prosegue; false: al primo
    /// errore si annulla tutto.
    bool continueOnError = false;
    int rowsPerInsert = 500;

    ReadOptions readOptions() const;
};

struct DataImportStatus {
    qint64 read = 0; // record letti dal file
    qint64 inserted = 0;
    qint64 updated = 0;
    qint64 deleted = 0;
    qint64 ignored = 0; // Update/Delete: chiave non trovata
    qint64 errors = 0; // record rifiutati dal server
    qint64 bytesRead = 0;
    qint64 bytesTotal = 0;
    qint64 elapsedMs = 0;
};

/// Lettura di un file di dati a blocchi. I campi restano nell'ordine del file.
///
/// Testo delimitato (RFC 4180): virgolette raddoppiate, fine riga \n, \r\n
/// o \r, campi su più righe fra virgolette. Un campo senza virgolette uguale
/// a nullText è NULL; "" è la stringa vuota. Righe: DataRows.
/// JSON: un array di oggetti, oppure JSON Lines (un oggetto per riga). I
/// campi sono le chiavi, nell'ordine in cui compaiono; gli oggetti annidati e
/// gli array diventano testo JSON (con le chiavi nell'ordine del file).
/// XML: i campi sono gli elementi figli di ogni record (e, se richiesto, gli
/// attributi), nell'ordine in cui compaiono; elemento assente = NULL, vuoto =
/// stringa vuota; il testo degli elementi annidati si concatena.
/// XLSX: le righe del foglio (DataRows conta le righe del foglio); senza riga
/// dei nomi i campi si chiamano come le colonne (A, B, …); le date di Excel
/// diventano date ISO, i booleani true/false, gli errori NULL.
class DataReader
{
public:
    /// onBlock riceve i nomi dei campi (completi già al primo blocco) e un
    /// blocco di record; restituire false interrompe la lettura.
    using BlockHandler = std::function<bool(const QStringList &fields, QList<QVariantList> &&rows, qint64 bytesRead)>;

    static bool read(const QString &path, const ReadOptions &options, const BlockHandler &onBlock, QString *error);
    static bool read(const QString &path, DataFormat format, const CsvOptions &csv, const DataRows &rows, const BlockHandler &onBlock, QString *error);

    /// Primi maxRows record, per l'anteprima e la mappatura.
    static bool preview(const QString &path, const ReadOptions &options, int maxRows, QStringList *fields, QList<QVariantList> *rows, QString *error);
    static bool preview(const QString &path,
                        DataFormat format,
                        const CsvOptions &csv,
                        const DataRows &dataRows,
                        int maxRows,
                        QStringList *fields,
                        QList<QVariantList> *rows,
                        QString *error);

    /// XLSX: nomi dei fogli, nell'ordine della cartella di lavoro.
    static QStringList sheets(const QString &path, QString *error);
};

/// Import dei record di un file in una tabella esistente.
///
/// Tutto in una transazione (la creazione della tabella nuova, che su MySQL
/// non si annulla, viene prima): se si interrompe o, senza continueOnError, se un
/// record viene rifiutato, la tabella resta com'era. Gli INSERT sono a più
/// righe; se uno fallisce si ripete un record alla volta (con SAVEPOINT) per
/// isolare quelli rifiutati. Le stringhe del file si passano come letterali:
/// la conversione di numeri e date la fa il server.
/// Bloccante: da un thread di lavoro.
class DataImporter
{
public:
    std::function<void(const DataImportStatus &)> onProgress;
    /// Righe del registro (record rifiutati, al massimo 100).
    std::function<void(const QString &)> onLog;

    bool run(Connection *connection, const DataImportOptions &options, const QString &path, const std::atomic_bool *stop, DataImportStatus *status, QString *fatal);

    /// Mappatura per nome fra i campi del file e le colonne della tabella.
    static QList<FieldMapping> mapByName(const QStringList &fields, const QStringList &columns);
};

} // namespace SQLNav::Core
