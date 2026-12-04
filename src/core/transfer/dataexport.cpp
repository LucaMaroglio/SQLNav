// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "core/transfer/dataexport.h"

#include "core/transfer/datafiles.h"

#include <KLocalizedString>

#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStringEncoder>

namespace SQLNav::Core
{

namespace
{
/// Numero scritto come lo accetta JSON (niente NaN, Infinity, "0x", "+1").
bool isJsonNumber(const QString &text)
{
    static const QRegularExpression re(QStringLiteral("^-?(0|[1-9][0-9]*)(\\.[0-9]+)?([eE][+-]?[0-9]+)?$"));
    return re.match(text).hasMatch();
}

/// Scrittura a buffer: si scrive sul file ogni 256 KiB.
class Output
{
public:
    Output(QIODevice *file, const QString &encoding)
        : m_file(file)
    {
        if (encoding.compare(QLatin1String("UTF-8"), Qt::CaseInsensitive) != 0 && !encoding.isEmpty()) {
            m_encoder = QStringEncoder(encoding.toLatin1().constData());
        }
    }
    /// BOM della codifica (UTF-8 o UTF-16/32).
    void writeBom()
    {
        if (m_encoder.isValid()) {
            m_buffer += QByteArray(m_encoder.encode(QStringView(u"\uFEFF")));
        } else {
            m_buffer += "\xEF\xBB\xBF";
        }
    }
    void writeBytes(const QByteArray &bytes)
    {
        m_buffer += bytes;
    }
    void write(const QString &text)
    {
        m_buffer += m_encoder.isValid() ? QByteArray(m_encoder.encode(text)) : text.toUtf8();
        if (m_buffer.size() >= 256 * 1024) {
            flush();
        }
    }
    bool flush()
    {
        if (m_buffer.isEmpty()) {
            return m_ok;
        }
        m_ok = m_ok && m_file->write(m_buffer) == m_buffer.size();
        m_bytes += m_buffer.size();
        m_buffer.clear();
        return m_ok;
    }
    bool ok() const
    {
        return m_ok;
    }
    qint64 bytes() const
    {
        return m_bytes + m_buffer.size();
    }

private:
    QIODevice *m_file;
    QStringEncoder m_encoder; // non valido = UTF-8
    QByteArray m_buffer;
    qint64 m_bytes = 0;
    bool m_ok = true;
};
/// Tipo di data/ora (nome del tipo come lo riporta il driver).
bool isTemporalType(const QString &typeName)
{
    const QString t = typeName.toLower();
    return t.contains(QLatin1String("date")) || t.contains(QLatin1String("time"));
}

QString pad2(int n, bool zero)
{
    return zero ? QStringLiteral("%1").arg(n, 2, 10, QLatin1Char('0')) : QString::number(n);
}
} // namespace

QString ValueFormat::formatTemporal(const QString &iso) const
{
    static const QRegularExpression dateTime(QStringLiteral("^(\\d{4})-(\\d{2})-(\\d{2})(?:([ T])(\\d{2}):(\\d{2})(?::(\\d{2}))?(.*))?$"));
    static const QRegularExpression timeOnly(QStringLiteral("^(-?\\d{1,3}):(\\d{2})(?::(\\d{2}))?(.*)$"));
    if (const auto m = dateTime.match(iso); m.hasMatch()) {
        const QString y = m.captured(1);
        const QString mo = pad2(m.captured(2).toInt(), zeroPaddingDate);
        const QString d = pad2(m.captured(3).toInt(), zeroPaddingDate);
        QString out;
        switch (dateOrder) {
        case DateOrder::YMD:
            out = y + dateDelimiter + mo + dateDelimiter + d;
            break;
        case DateOrder::DMY:
            out = d + dateDelimiter + mo + dateDelimiter + y;
            break;
        case DateOrder::MDY:
            out = mo + dateDelimiter + d + dateDelimiter + y;
            break;
        }
        if (m.hasCaptured(5)) {
            out += QLatin1Char(' ') + m.captured(5) + timeDelimiter + m.captured(6);
            if (m.hasCaptured(7)) {
                out += timeDelimiter + m.captured(7);
            }
            out += m.captured(8);
        }
        return out;
    }
    if (const auto m = timeOnly.match(iso); m.hasMatch()) {
        QString out = m.captured(1) + timeDelimiter + m.captured(2);
        if (m.hasCaptured(3)) {
            out += timeDelimiter + m.captured(3);
        }
        return out + m.captured(4);
    }
    return iso;
}

QString ValueFormat::parseTemporal(const QString &text) const
{
    const QString t = text.trimmed();
    const QString dd = QRegularExpression::escape(dateDelimiter.isEmpty() ? QStringLiteral("-") : dateDelimiter);
    const QString td = QRegularExpression::escape(timeDelimiter.isEmpty() ? QStringLiteral(":") : timeDelimiter);
    const QRegularExpression dateTime(QStringLiteral("^(\\d{1,4})%1(\\d{1,4})%1(\\d{1,4})(?:[ T]+(\\d{1,2})%2(\\d{1,2})(?:%2(\\d{1,2}))?([.,]\\d+)?\\s*(.*))?$").arg(dd, td));
    if (const auto m = dateTime.match(t); m.hasMatch()) {
        QString y;
        QString mo;
        QString d;
        switch (dateOrder) {
        case DateOrder::YMD:
            y = m.captured(1), mo = m.captured(2), d = m.captured(3);
            break;
        case DateOrder::DMY:
            d = m.captured(1), mo = m.captured(2), y = m.captured(3);
            break;
        case DateOrder::MDY:
            mo = m.captured(1), d = m.captured(2), y = m.captured(3);
            break;
        }
        int year = y.toInt();
        if (!fourDigitYears && y.size() <= 2) {
            year += year < 70 ? 2000 : 1900;
        }
        QString out = QStringLiteral("%1-%2-%3").arg(year, 4, 10, QLatin1Char('0')).arg(mo.toInt(), 2, 10, QLatin1Char('0')).arg(d.toInt(), 2, 10, QLatin1Char('0'));
        if (m.hasCaptured(4)) {
            out += QStringLiteral(" %1:%2:%3")
                       .arg(m.captured(4).toInt(), 2, 10, QLatin1Char('0'))
                       .arg(m.captured(5).toInt(), 2, 10, QLatin1Char('0'))
                       .arg(m.captured(6).toInt(), 2, 10, QLatin1Char('0'));
            if (m.hasCaptured(7)) {
                out += QLatin1Char('.') + m.captured(7).mid(1);
            }
            if (!m.captured(8).isEmpty()) {
                out += m.captured(8);
            }
        }
        return out;
    }
    const QRegularExpression timeOnly(QStringLiteral("^(-?\\d{1,3})%1(\\d{1,2})(?:%1(\\d{1,2}))?([.,]\\d+)?$").arg(td));
    if (const auto m = timeOnly.match(t); m.hasMatch()) {
        QString out = QStringLiteral("%1:%2:%3").arg(m.captured(1)).arg(m.captured(2).toInt(), 2, 10, QLatin1Char('0')).arg(m.captured(3).toInt(), 2, 10, QLatin1Char('0'));
        if (m.hasCaptured(4)) {
            out += QLatin1Char('.') + m.captured(4).mid(1);
        }
        return out;
    }
    return text;
}

QString ValueFormat::parseNumber(const QString &text) const
{
    QString out = text.trimmed();
    if (!thousandSeparator.isEmpty() && thousandSeparator != decimalSymbol) {
        out.remove(thousandSeparator);
    }
    if (!decimalSymbol.isEmpty() && decimalSymbol != QLatin1String(".")) {
        out.replace(decimalSymbol, QStringLiteral("."));
    }
    return out;
}

QString DataExporter::extension(DataFormat format)
{
    switch (format) {
    case DataFormat::Text:
        return QStringLiteral("txt");
    case DataFormat::Csv:
        return QStringLiteral("csv");
    case DataFormat::Json:
        return QStringLiteral("json");
    case DataFormat::Xml:
        return QStringLiteral("xml");
    case DataFormat::Xlsx:
        return QStringLiteral("xlsx");
    case DataFormat::SqlInsert:
        return QStringLiteral("sql");
    }
    return {};
}

QString DataExporter::suggestedFileName(const ObjectRef &table, DataFormat format)
{
    QString name = table.name;
    // Caratteri non validi nei nomi di file.
    name.replace(QRegularExpression(QStringLiteral("[/\\\\:*?\"<>|]")), QStringLiteral("_"));
    return name + QLatin1Char('.') + extension(format);
}

QString DataExporter::csvField(const QString &value, const CsvOptions &options)
{
    const bool needsQuotes = options.quoteAll || value.contains(options.delimiter) || value.contains(options.quote) || value.contains(QLatin1Char('\n'))
        || value.contains(QLatin1Char('\r')) || (!value.isEmpty() && (value.front().isSpace() || value.back().isSpace()))
        // Altrimenti si leggerebbe come NULL.
        || value.isEmpty() || (!options.nullText.isEmpty() && value == options.nullText);
    if (!needsQuotes) {
        return value;
    }
    QString out = value;
    out.replace(options.quote, QString(2, options.quote));
    return options.quote + out + options.quote;
}

QString DataExporter::jsonString(const QString &value)
{
    QString out;
    out.reserve(value.size() + 2);
    out += QLatin1Char('"');
    for (const QChar ch : value) {
        switch (ch.unicode()) {
        case '"':
            out += QLatin1String("\\\"");
            break;
        case '\\':
            out += QLatin1String("\\\\");
            break;
        case '\n':
            out += QLatin1String("\\n");
            break;
        case '\r':
            out += QLatin1String("\\r");
            break;
        case '\t':
            out += QLatin1String("\\t");
            break;
        case '\b':
            out += QLatin1String("\\b");
            break;
        case '\f':
            out += QLatin1String("\\f");
            break;
        default:
            if (ch.unicode() < 0x20) {
                out += QStringLiteral("\\u%1").arg(int(ch.unicode()), 4, 16, QLatin1Char('0'));
            } else {
                out += ch;
            }
        }
    }
    out += QLatin1Char('"');
    return out;
}

bool DataExporter::run(Connection *c, const DataExportOptions &options, const QString &path, const std::atomic_bool *stop, DataExportStatus *status, QString *fatal)
{
    DataExportStatus local;
    DataExportStatus &st = status ? *status : local;
    st = DataExportStatus();
    QElapsedTimer clock;
    clock.start();
    QElapsedTimer sinceProgress;
    sinceProgress.start();
    auto fail = [fatal](const QString &message) {
        if (fatal) {
            *fatal = message;
        }
        return false;
    };
    if (!c || options.table.name.isEmpty()) {
        return fail(i18n("No connection."));
    }

    const SqlDialect q = c->dialect();
    const QString container = c->engine() == Engine::PostgreSQL ? options.table.schema : options.table.database;
    QStringList select;
    for (const QString &col : options.columns) {
        select.append(q.identifier(col));
    }
    QString sql = QStringLiteral("SELECT %1 FROM %2").arg(select.isEmpty() ? QStringLiteral("*") : select.join(QStringLiteral(", ")), q.qualified(container, options.table.name));
    if (!options.where.trimmed().isEmpty()) {
        sql += QStringLiteral(" WHERE ") + options.where.trimmed();
    }

    // Accodare: si scrive direttamente sul file; altrimenti un temporaneo
    // che sostituisce il file solo alla fine.
    const DataFormat format = options.format;
    const bool xlsx = format == DataFormat::Xlsx;
    const bool append = options.append && (isDelimited(format) || format == DataFormat::SqlInsert);
    QSaveFile saveFile(path);
    QFile appendFile(path);
    QIODevice *device = append ? static_cast<QIODevice *>(&appendFile) : &saveFile;
    // XLSX: un archivio zip scritto da XlsxWriter (anche lui in un temporaneo).
    DataFiles::XlsxWriter sheet(path, options.table.name);
    QString sheetError;
    if (xlsx) {
        if (!sheet.open(&sheetError)) {
            return fail(sheetError);
        }
    } else if (!device->open(append ? QIODevice::Append : QIODevice::WriteOnly)) {
        return fail(i18n("Cannot write %1: %2", path, device->errorString()));
    }
    const bool emptyFile = !append || appendFile.size() == 0;
    auto cancel = [&] {
        if (xlsx) {
            sheet.cancel();
        } else if (!append) {
            saveFile.cancelWriting();
        }
    };
    if (!options.csv.encoding.isEmpty() && !QStringEncoder(options.csv.encoding.toLatin1().constData()).isValid()) {
        cancel();
        return fail(i18n("Unknown encoding: %1", options.csv.encoding));
    }
    Output out(device, options.csv.encoding);
    const ValueFormat &fmt = options.values;
    const bool isoValues = fmt.dateOrder == DateOrder::YMD && fmt.dateDelimiter == QLatin1String("-") && fmt.zeroPaddingDate
        && fmt.timeDelimiter == QLatin1String(":");
    const CsvOptions &csv = options.csv;
    const QString sqlTable = q.identifier(options.sqlTable.isEmpty() ? options.table.name : options.sqlTable);
    const int perInsert = std::max(1, options.rowsPerInsert);

    bool started = false; // intestazione scritta
    bool firstRow = true;
    int inInsert = 0; // righe dell'INSERT aperto
    QList<ColumnMeta> meta;
    QString insertHead;
    QList<bool> boolColumns;
    QList<bool> temporalColumns;
    QStringList xmlNames;

    auto begin = [&](const QList<ColumnMeta> &columns) {
        meta = columns;
        boolColumns.clear();
        temporalColumns.clear();
        for (const ColumnMeta &m : meta) {
            boolColumns.append(m.typeName == QLatin1String("bool") || m.typeName == QLatin1String("boolean"));
            temporalColumns.append(isTemporalType(m.typeName));
        }
        switch (options.format) {
        case DataFormat::Text:
        case DataFormat::Csv:
            if (csv.bom && emptyFile) {
                out.writeBom();
            }
            if (csv.header && emptyFile) {
                QStringList names;
                for (const ColumnMeta &m : meta) {
                    names.append(csvField(m.name, csv));
                }
                out.write(names.join(csv.delimiter) + csv.lineEnd);
            }
            break;
        case DataFormat::Json:
            out.write(QStringLiteral("["));
            break;
        case DataFormat::Xml: {
            const QString enc = csv.encoding.isEmpty() ? QStringLiteral("UTF-8") : csv.encoding;
            if (csv.bom || enc.startsWith(QLatin1String("UTF-16"), Qt::CaseInsensitive) || enc.startsWith(QLatin1String("UTF-32"), Qt::CaseInsensitive)) {
                out.writeBom();
            }
            out.write(QStringLiteral("<?xml version=\"1.0\" encoding=\"%1\"?>\n<RECORDS>\n").arg(enc));
            xmlNames.clear();
            for (const ColumnMeta &m : meta) {
                xmlNames.append(DataFiles::encodeXmlName(m.name));
            }
            break;
        }
        case DataFormat::Xlsx:
            if (csv.header && !meta.isEmpty()) {
                sheet.beginRow();
                for (const ColumnMeta &m : meta) {
                    sheet.textCell(m.name.left(32767));
                }
                sheet.endRow();
            }
            break;
        case DataFormat::SqlInsert: {
            QStringList names;
            for (const ColumnMeta &m : meta) {
                names.append(q.identifier(m.name));
            }
            insertHead = QStringLiteral("INSERT INTO %1 (%2) VALUES").arg(sqlTable, names.join(QStringLiteral(", ")));
            break;
        }
        }
        started = true;
    };

    auto writeRow = [&](const QVariantList &row) {
        switch (options.format) {
        case DataFormat::Text:
        case DataFormat::Csv: {
            QStringList fields;
            for (qsizetype i = 0; i < row.size(); ++i) {
                const QVariant &v = row.at(i);
                if (!v.isValid() || v.isNull()) {
                    fields.append(csv.nullText);
                } else if (v.typeId() == QMetaType::QByteArray) {
                    const QByteArray bytes = v.toByteArray();
                    fields.append(csvField(QString::fromLatin1(options.binary == BinaryEncoding::Hex ? bytes.toHex() : bytes.toBase64()), csv));
                } else {
                    QString text = v.toString();
                    const bool numeric = i < meta.size() && (meta.at(i).numeric || v.typeId() == QMetaType::LongLong || v.typeId() == QMetaType::Double)
                        && isJsonNumber(text);
                    if (numeric && options.blankIfZero && text.toDouble() == 0) {
                        fields.append(QString()); // campo vuoto, senza virgolette
                        continue;
                    }
                    if (numeric && fmt.decimalSymbol != QLatin1String(".")) {
                        text.replace(QLatin1Char('.'), fmt.decimalSymbol);
                    } else if (!isoValues && i < temporalColumns.size() && temporalColumns.at(i)) {
                        text = fmt.formatTemporal(text);
                    }
                    fields.append(csvField(text, csv));
                }
            }
            out.write(fields.join(csv.delimiter) + csv.lineEnd);
            break;
        }
        case DataFormat::Json: {
            const QString indent = options.jsonPretty ? QStringLiteral("\n    ") : QString();
            QString obj = firstRow ? QString() : QStringLiteral(",");
            obj += options.jsonPretty ? QStringLiteral("\n  {") : QStringLiteral("\n{");
            for (qsizetype i = 0; i < row.size() && i < meta.size(); ++i) {
                const QVariant &v = row.at(i);
                QString value;
                if (!v.isValid() || v.isNull()) {
                    value = QStringLiteral("null");
                } else if (v.typeId() == QMetaType::QByteArray) {
                    value = jsonString(QString::fromLatin1(v.toByteArray().toBase64()));
                } else if (boolColumns.at(i)) {
                    const QString t = v.toString();
                    value = (t == QLatin1String("t") || t == QLatin1String("true") || t == QLatin1String("1")) ? QStringLiteral("true") : QStringLiteral("false");
                } else if ((meta.at(i).numeric || v.typeId() == QMetaType::LongLong || v.typeId() == QMetaType::Double) && isJsonNumber(v.toString())) {
                    value = v.toString();
                } else {
                    value = jsonString(v.toString());
                }
                obj += (i ? QStringLiteral(",") : QString()) + indent + jsonString(meta.at(i).name) + QStringLiteral(": ") + value;
            }
            obj += options.jsonPretty ? QStringLiteral("\n  }") : QStringLiteral("}");
            out.write(obj);
            break;
        }
        case DataFormat::Xml: {
            QString rec = QStringLiteral("  <RECORD>\n");
            for (qsizetype i = 0; i < row.size() && i < meta.size(); ++i) {
                const QVariant &v = row.at(i);
                if (!v.isValid() || v.isNull()) {
                    continue; // NULL: elemento assente
                }
                QString text;
                if (v.typeId() == QMetaType::QByteArray) {
                    text = QString::fromLatin1(v.toByteArray().toBase64());
                } else if (boolColumns.at(i)) {
                    const QString t = v.toString();
                    text = (t == QLatin1String("t") || t == QLatin1String("true") || t == QLatin1String("1")) ? QStringLiteral("true") : QStringLiteral("false");
                } else {
                    text = v.toString();
                }
                text = DataFiles::xmlSafe(text);
                text.replace(QLatin1Char('&'), QLatin1String("&amp;")).replace(QLatin1Char('<'), QLatin1String("&lt;")).replace(QLatin1Char('>'), QLatin1String("&gt;"));
                text.replace(QLatin1Char('\r'), QLatin1String("&#13;"));
                rec += QStringLiteral("    <%1>%2</%1>\n").arg(xmlNames.at(i), text);
            }
            out.write(rec + QStringLiteral("  </RECORD>\n"));
            break;
        }
        case DataFormat::Xlsx: {
            // Excel: al massimo 1.048.576 righe.
            if (sheet.rows() >= 1048576) {
                sheetError = i18n("Excel sheets have at most 1,048,576 rows: the table has more records.");
                return;
            }
            sheet.beginRow();
            for (qsizetype i = 0; i < row.size() && i < meta.size(); ++i) {
                const QVariant &v = row.at(i);
                if (!v.isValid() || v.isNull()) {
                    sheet.emptyCell();
                } else if (v.typeId() == QMetaType::QByteArray) {
                    sheet.textCell(QString::fromLatin1(v.toByteArray().toBase64()).left(32767));
                } else if (boolColumns.at(i) || v.typeId() == QMetaType::Bool) {
                    const QString t = v.toString();
                    sheet.boolCell(t == QLatin1String("t") || t == QLatin1String("true") || t == QLatin1String("1"));
                } else if ((meta.at(i).numeric || v.typeId() == QMetaType::LongLong || v.typeId() == QMetaType::Double) && isJsonNumber(v.toString())) {
                    sheet.numberCell(v.toString());
                } else if (const auto serial = temporalColumns.at(i) ? DataFiles::isoToSerial(v.toString()) : std::nullopt) {
                    sheet.serialCell(serial->first, serial->second);
                } else if (!sheet.textCell(v.toString())) {
                    sheetError = i18n("Record %1, field %2: Excel cells hold at most 32,767 characters.", st.rows + 1, meta.at(i).name);
                    return;
                }
            }
            sheet.endRow();
            break;
        }
        case DataFormat::SqlInsert: {
            QStringList values;
            for (qsizetype i = 0; i < row.size(); ++i) {
                const QVariant &v = row.at(i);
                if (v.isValid() && !v.isNull() && v.typeId() != QMetaType::QByteArray && i < meta.size() && meta.at(i).numeric && isJsonNumber(v.toString())) {
                    values.append(v.toString());
                } else {
                    values.append(q.literal(v));
                }
            }
            if (inInsert == 0) {
                out.write(insertHead + QStringLiteral("\n("));
            } else {
                out.write(QStringLiteral(",\n("));
            }
            out.write(values.join(QStringLiteral(", ")) + QLatin1Char(')'));
            if (++inInsert >= perInsert) {
                out.write(QStringLiteral(";\n"));
                inInsert = 0;
            }
            break;
        }
        }
        firstRow = false;
        ++st.rows;
    };

    DbError e;
    bool interrupted = false;
    const bool ok = c->query(
        sql,
        1000,
        [&](const QList<ColumnMeta> &columns, QList<QVariantList> &&rows) {
            if (!started) {
                begin(columns);
            }
            for (const QVariantList &row : rows) {
                writeRow(row);
            }
            if (stop && stop->load()) {
                interrupted = true;
                return false;
            }
            if (!out.ok() || !sheetError.isEmpty() || !sheet.ok()) {
                return false;
            }
            if (onProgress && sinceProgress.elapsed() >= 100) {
                st.bytes = xlsx ? sheet.bytes() : out.bytes();
                st.elapsedMs = clock.elapsed();
                onProgress(st);
                sinceProgress.restart();
            }
            return true;
        },
        &e);
    if (interrupted) {
        cancel();
        return fail(i18n("Interrupted."));
    }
    if (!sheetError.isEmpty()) {
        cancel();
        return fail(sheetError);
    }
    if (!ok) {
        cancel();
        return fail(e.message.isEmpty() ? (xlsx ? i18n("Cannot write %1.", path) : device->errorString()) : e.message);
    }
    if (!started) {
        begin({}); // risultato senza colonne: file vuoto (o "[]")
    }
    switch (options.format) {
    case DataFormat::Json:
        out.write(firstRow ? QStringLiteral("]\n") : QStringLiteral("\n]\n"));
        break;
    case DataFormat::SqlInsert:
        if (inInsert > 0) {
            out.write(QStringLiteral(";\n"));
        }
        break;
    case DataFormat::Xml:
        out.write(QStringLiteral("</RECORDS>\n"));
        break;
    case DataFormat::Text:
    case DataFormat::Csv:
    case DataFormat::Xlsx:
        break;
    }
    if (xlsx) {
        if (!sheet.commit(&sheetError)) {
            return fail(sheetError);
        }
        st.bytes = QFileInfo(path).size();
    } else {
        if (!out.flush() || (!append && !saveFile.commit())) {
            cancel();
            return fail(i18n("Cannot write %1: %2", path, device->errorString()));
        }
        st.bytes = out.bytes();
    }
    st.elapsedMs = clock.elapsed();
    if (onProgress) {
        onProgress(st);
    }
    return true;
}

} // namespace SQLNav::Core
