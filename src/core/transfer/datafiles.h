// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

// Formati di file per export e import dei dati: JSON con l'ordine delle
// chiavi, XML, XLSX. Uso interno di DataExporter e DataReader.

#include "core/transfer/dataimport.h"

#include <QHash>
#include <QIODevice>
#include <QString>
#include <QStringList>
#include <QVariant>

#include <memory>
#include <optional>

class KZip;

namespace SQLNav::Core::DataFiles
{

/// Elenco dei campi di file in cui un record può non avere tutti i campi
/// (JSON, XML senza gli elementi NULL): un campo nuovo va subito dopo quello
/// che lo precede nel record, così l'ordine resta quello del file.
class FieldOrder
{
public:
    void add(const QStringList &recordKeys);
    const QStringList &fields() const
    {
        return m_fields;
    }
    int indexOf(const QString &key) const
    {
        return m_index.value(key, -1);
    }

private:
    QStringList m_fields;
    QHash<QString, int> m_index;
};

// --- JSON -------------------------------------------------------------------

/// Oggetto JSON con le chiavi nell'ordine del testo (QJsonObject le ordina).
struct JsonRecord {
    QStringList keys;
    QVariantList values; // null → QVariant(), bool, qlonglong, numero come testo, stringa; oggetti e array → testo JSON compatto
};

/// Array di oggetti, un oggetto solo, oppure JSON Lines (un oggetto per riga).
bool parseJson(QStringView text, QList<JsonRecord> *records, QString *error);

// --- XML --------------------------------------------------------------------

/// Nome di campo → nome di elemento XML valido: i caratteri non ammessi
/// (e "_x" all'inizio di una sequenza _xHHHH_) diventano _xHHHH_.
QString encodeXmlName(const QString &name);
QString decodeXmlName(const QString &name);
/// Testo senza i caratteri che XML 1.0 non ammette (sostituiti con U+FFFD).
QString xmlSafe(const QString &text);

bool readXml(QIODevice *device, const ReadOptions &options, const DataReader::BlockHandler &onBlock, QString *error);

// --- XLSX -------------------------------------------------------------------

bool readXlsx(const QString &path, const ReadOptions &options, const DataReader::BlockHandler &onBlock, QString *error);
QStringList xlsxSheets(const QString &path, QString *error);

/// Data/ora ISO ("2026-12-04", "2026-12-04 10:30:00.5", "10:30:00") →
/// numero di serie di Excel e stile (1 data, 2 data e ora, 3 ora).
std::optional<std::pair<double, int>> isoToSerial(const QString &iso);
/// Numero di serie → ISO; style come sopra.
QString serialToIso(double serial, int style);

/// Scrittura di un file XLSX con un foglio, in un file temporaneo accanto a
/// quello finale; commit() lo sostituisce, altrimenti si elimina.
class XlsxWriter
{
public:
    explicit XlsxWriter(const QString &path, const QString &sheetName);
    ~XlsxWriter();

    bool open(QString *error);
    void beginRow();
    void emptyCell();
    void numberCell(const QString &number);
    void boolCell(bool value);
    /// false se il testo supera il limite di Excel (32.767 caratteri).
    bool textCell(const QString &text);
    void serialCell(double serial, int style);
    void endRow();
    qint64 rows() const
    {
        return m_row;
    }
    qint64 bytes() const
    {
        return m_bytes;
    }
    bool ok() const
    {
        return m_ok;
    }
    bool commit(QString *error);
    void cancel();

private:
    void write(const QString &xml);
    void flush();
    QString cellRef() const;

    const QString m_path;
    const QString m_tmpPath;
    const QString m_sheetName;
    std::unique_ptr<KZip> m_zip;
    QByteArray m_buffer;
    qint64 m_row = 0;
    int m_column = 0;
    qint64 m_bytes = 0;
    qint64 m_entrySize = 0;
    bool m_ok = true;
    bool m_open = false;
};

} // namespace SQLNav::Core::DataFiles
