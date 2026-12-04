// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "core/catalog/catalog.h"
#include "core/driver/connection.h"

#include <QString>
#include <QStringList>

#include <atomic>
#include <functional>

namespace SQLNav::Core
{

enum class DataFormat {
    Text, // testo delimitato (.txt), di solito con il tabulatore
    Csv,
    Json, // array di oggetti (import: anche JSON Lines, un oggetto per riga)
    Xml, // <RECORDS><RECORD><campo>valore</campo>…</RECORD></RECORDS>
    Xlsx, // foglio di calcolo Office Open XML (Excel 2007 e successivi)
    SqlInsert, // solo export
};

/// true per i formati a testo delimitato (Text e Csv).
inline bool isDelimited(DataFormat format)
{
    return format == DataFormat::Text || format == DataFormat::Csv;
}

enum class DateOrder {
    YMD,
    DMY,
    MDY,
};

/// Scrittura di date e numeri nel file (testo delimitato). I valori di
/// default lasciano il formato ISO del server: 2026-12-04 10:30:00, 12.5.
struct ValueFormat {
    DateOrder dateOrder = DateOrder::YMD;
    QString dateDelimiter = QStringLiteral("-");
    /// Export: giorno e mese con lo zero iniziale (04/09 invece di 4/9).
    bool zeroPaddingDate = true;
    /// Import: anni a quattro cifre (altrimenti 2 cifre: 00–69 → 2000–2069,
    /// 70–99 → 1970–1999).
    bool fourDigitYears = true;
    QString timeDelimiter = QStringLiteral(":");
    QString decimalSymbol = QStringLiteral(".");
    /// Import: separatore delle migliaia da togliere dai numeri.
    QString thousandSeparator;

    /// Data/ora ISO ("2026-12-04", "2026-12-04 10:30:00.5+01", "10:30:00")
    /// nel formato scelto; il resto invariato.
    QString formatTemporal(const QString &iso) const;
    /// Contrario di formatTemporal: dal formato scelto a ISO. Se il testo
    /// non corrisponde resta invariato (lo valuterà il server).
    QString parseTemporal(const QString &text) const;
    /// Numero col simbolo decimale scelto → "1234.5" (toglie le migliaia).
    QString parseNumber(const QString &text) const;
};

enum class BinaryEncoding {
    Base64,
    Hex,
};

/// Testo delimitato, per export e import.
struct CsvOptions {
    QChar delimiter = QLatin1Char(',');
    QChar quote = QLatin1Char('"');
    /// Export: prima riga con i nomi dei campi (import: DataRows).
    bool header = true;
    /// Export: fine riga ("\n" o "\r\n"). L'import riconosce entrambe.
    QString lineEnd = QStringLiteral("\n");
    /// Testo che rappresenta NULL, scritto e letto senza virgolette. Vuoto
    /// (default): NULL è un campo vuoto, la stringa vuota è "".
    QString nullText;
    /// Export: virgolette su tutti i campi (non solo dove servono).
    bool quoteAll = false;
    /// Export: BOM all'inizio (alcuni fogli di calcolo lo vogliono).
    bool bom = false;
    /// Codifica del file ("UTF-8", "ISO-8859-1", "UTF-16LE"…). Import: un
    /// BOM nel file ha la precedenza. Export: anche per JSON e SQL.
    QString encoding = QStringLiteral("UTF-8");
};

struct DataExportOptions {
    DataFormat format = DataFormat::Csv;
    /// Tabella o vista da esportare.
    ObjectRef table;
    /// Colonne, nell'ordine voluto; vuoto = tutte.
    QStringList columns;
    /// Filtro facoltativo (condizione SQL, senza WHERE).
    QString where;
    CsvOptions csv;
    /// Testo delimitato: date e numeri.
    ValueFormat values;
    BinaryEncoding binary = BinaryEncoding::Base64;
    /// Testo delimitato: i numeri uguali a zero diventano campi vuoti.
    bool blankIfZero = false;
    /// Testo delimitato e SQL (non JSON, XML, XLSX): si accoda a un file esistente (l'intestazione
    /// si scrive solo se il file è vuoto). Il file non è più protetto da un
    /// export fallito.
    bool append = false;
    /// JSON: un oggetto per riga, indentato.
    bool jsonPretty = true;
    /// SQL: nome della tabella negli INSERT (vuoto = quello della tabella,
    /// senza database/schema) e righe per INSERT.
    QString sqlTable;
    int rowsPerInsert = 500;
};

struct DataExportStatus {
    qint64 rows = 0;
    qint64 bytes = 0;
    qint64 elapsedMs = 0;
};

/// Export dei dati di una tabella (o vista) in un file di testo delimitato,
/// CSV, JSON, XML, XLSX o SQL.
///
/// Valori: come li restituisce il server, con date e numeri riscritti
/// secondo ValueFormat nel testo delimitato; binari in Base64 o esadecimale
/// (testo delimitato), Base64 (JSON) o letterale binario (SQL). JSON: i
/// numeri delle colonne numeriche restano numeri, i booleani PostgreSQL
/// diventano true/false, il resto stringhe; NULL è null. XML: un elemento per
/// campo, con il nome del campo (i caratteri non validi nei nomi XML come
/// _xHHHH_); NULL = elemento assente, binari in Base64. XLSX: un foglio, numeri
/// come numeri, date e ore come date di Excel, booleani come VERO/FALSO, il
/// resto testo; NULL = cella vuota; al massimo 1.048.575 record (più la riga
/// dei titoli) e 32.767 caratteri per cella.
///
/// Il file si scrive in un file temporaneo sostituito alla fine: se l'export
/// fallisce o si interrompe, un file esistente resta com'era.
/// Bloccante: da un thread di lavoro.
class DataExporter
{
public:
    /// Avanzamento, al massimo ogni 100 ms circa.
    std::function<void(const DataExportStatus &)> onProgress;

    bool run(Connection *connection, const DataExportOptions &options, const QString &path, const std::atomic_bool *stop, DataExportStatus *status, QString *fatal);

    /// "<tabella>.txt" / ".csv" / ".json" / ".xml" / ".xlsx" / ".sql".
    static QString suggestedFileName(const ObjectRef &table, DataFormat format);
    static QString extension(DataFormat format);

    /// Campo CSV con le virgolette dove servono (delimitatore, virgolette,
    /// fine riga, spazi ai bordi) o sempre con quoteAll.
    static QString csvField(const QString &value, const CsvOptions &options);
    /// Stringa JSON con l'escape ("…").
    static QString jsonString(const QString &value);
};

} // namespace SQLNav::Core
