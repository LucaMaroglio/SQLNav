// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "core/transfer/dataimport.h"

#include "core/design/objectsource.h"
#include "core/design/tabledesign.h"
#include "core/transfer/datafiles.h"

#include <KLocalizedString>

#include <QElapsedTimer>
#include <QFile>
#include <QHash>
#include <QFileInfo>
#include <QLocale>
#include <QStringDecoder>

#include <optional>

namespace SQLNav::Core
{

namespace
{
constexpr int kBlockRows = 1000;

/// Analisi incrementale del testo delimitato.
class CsvParser
{
public:
    explicit CsvParser(const CsvOptions &options)
        : m_options(options)
    {
    }

    /// Record completi trovati finora (si svuota con take()).
    QList<QVariantList> records;

    void feed(QStringView text)
    {
        const QChar quote = m_options.quote;
        const QChar delimiter = m_options.delimiter;
        for (const QChar ch : text) {
            if (m_afterCr) {
                m_afterCr = false;
                if (ch == QLatin1Char('\n')) {
                    continue;
                }
            }
            if (m_inQuotes) {
                if (m_quotePending) {
                    m_quotePending = false;
                    if (ch == quote) {
                        m_field += quote;
                        continue;
                    }
                    m_inQuotes = false; // virgolette chiuse: ch si tratta sotto
                } else if (ch == quote) {
                    m_quotePending = true;
                    continue;
                } else {
                    m_field += ch;
                    continue;
                }
            }
            if (!quote.isNull() && ch == quote && m_field.isEmpty() && !m_quoted) {
                m_inQuotes = true;
                m_quoted = true;
            } else if (ch == delimiter) {
                endField();
            } else if (ch == QLatin1Char('\n') || ch == QLatin1Char('\r')) {
                endField();
                endRecord();
                m_afterCr = ch == QLatin1Char('\r');
            } else {
                m_field += ch;
            }
        }
    }

    void finish()
    {
        if (m_inQuotes && m_quotePending) {
            m_inQuotes = false;
        }
        if (!m_field.isEmpty() || m_quoted || !m_record.isEmpty()) {
            endField();
            endRecord();
        }
    }

private:
    void endField()
    {
        if (!m_quoted && m_field == m_options.nullText) {
            m_record.append(QVariant());
        } else {
            m_record.append(m_field);
        }
        m_field.clear();
        m_quoted = false;
    }
    void endRecord()
    {
        // Riga vuota: si salta.
        if (!(m_record.size() == 1 && !m_record.first().isValid() && m_options.nullText.isEmpty())) {
            records.append(m_record);
        }
        m_record.clear();
    }

    const CsvOptions m_options;
    QString m_field;
    QVariantList m_record;
    bool m_quoted = false;
    bool m_inQuotes = false;
    bool m_quotePending = false;
    bool m_afterCr = false;
};

/// Decodifica secondo il BOM o la codifica indicata.
std::optional<QStringDecoder> makeDecoder(const QByteArray &head, const QString &encoding, qsizetype *bomSize, QString *error)
{
    *bomSize = 0;
    if (head.startsWith("\xEF\xBB\xBF")) {
        *bomSize = 3;
        return QStringDecoder(QStringDecoder::Utf8);
    }
    if (head.startsWith("\xFF\xFE")) {
        *bomSize = 2;
        return QStringDecoder(QStringDecoder::Utf16LE);
    }
    if (head.startsWith("\xFE\xFF")) {
        *bomSize = 2;
        return QStringDecoder(QStringDecoder::Utf16BE);
    }
    QStringDecoder decoder(encoding.isEmpty() ? "UTF-8" : encoding.toLatin1().constData());
    if (!decoder.isValid()) {
        if (error) {
            *error = i18n("Unknown encoding: %1", encoding);
        }
        return std::nullopt;
    }
    return decoder;
}

bool readCsv(QFile &file, const CsvOptions &csv, const DataRows &range, const DataReader::BlockHandler &onBlock, QString *error)
{
    qsizetype bom = 0;
    auto decoder = makeDecoder(file.peek(4), csv.encoding, &bom, error);
    if (!decoder) {
        return false;
    }
    file.read(bom);
    CsvParser parser(csv);
    QStringList fields;
    bool haveFields = false;
    qint64 recordNo = 0;
    bool past = false; // oltre l'ultima riga di dati
    qint64 bytes = bom;
    QList<QVariantList> pending;

    // Consegna i record pronti; final: anche un blocco incompleto.
    auto deliver = [&](bool final) {
        for (QVariantList &r : parser.records) {
            ++recordNo;
            if (past) {
                break;
            }
            if (recordNo == range.fieldNameRow) {
                for (const QVariant &v : std::as_const(r)) {
                    fields.append(v.toString());
                }
                haveFields = true;
                continue;
            }
            if (recordNo < std::max(1, range.firstDataRow)) {
                continue;
            }
            if (range.lastDataRow > 0 && recordNo > range.lastDataRow) {
                past = true;
                break;
            }
            if (!haveFields) {
                haveFields = true;
                for (qsizetype i = 0; i < r.size(); ++i) {
                    fields.append(QString::number(i + 1));
                }
            }
            r.resize(fields.size()); // campi mancanti: NULL; in più: ignorati
            pending.append(std::move(r));
        }
        parser.records.clear();
        while (pending.size() >= kBlockRows || (final && (!pending.isEmpty() || haveFields))) {
            QList<QVariantList> block = pending.mid(0, kBlockRows);
            pending.remove(0, block.size());
            if (!onBlock(fields, std::move(block), bytes)) {
                return false;
            }
            if (final && pending.isEmpty()) {
                break;
            }
        }
        return true;
    };

    while (!file.atEnd()) {
        const QByteArray chunk = file.read(1024 * 1024);
        if (chunk.isEmpty() && file.error() != QFile::NoError) {
            if (error) {
                *error = file.errorString();
            }
            return false;
        }
        bytes += chunk.size();
        const QString text = (*decoder)(chunk);
        if (decoder->hasError()) {
            if (error) {
                *error = i18n("The file is not valid %1 text.", csv.encoding);
            }
            return false;
        }
        parser.feed(text);
        if (!deliver(false)) {
            return true; // interrotto da chi legge
        }
        if (past) {
            break;
        }
    }
    parser.finish();
    deliver(true);
    return true;
}

bool readJson(QFile &file, const CsvOptions &csv, const DataReader::BlockHandler &onBlock, QString *error)
{
    const QByteArray raw = file.readAll();
    qsizetype bom = 0;
    auto decoder = makeDecoder(raw.left(4), csv.encoding, &bom, error);
    if (!decoder) {
        return false;
    }
    const QString text = (*decoder)(raw.mid(bom));
    if (decoder->hasError()) {
        if (error) {
            *error = i18n("The file is not valid %1 text.", csv.encoding);
        }
        return false;
    }
    QList<DataFiles::JsonRecord> objects;
    QString parseError;
    if (!DataFiles::parseJson(text, &objects, &parseError)) {
        if (error) {
            *error = parseError;
        }
        return false;
    }
    // Campi nell'ordine del file, anche se un oggetto ne omette qualcuno.
    DataFiles::FieldOrder order;
    for (const DataFiles::JsonRecord &o : std::as_const(objects)) {
        order.add(o.keys);
    }
    const QStringList fields = order.fields();
    QList<QVariantList> block;
    for (qsizetype i = 0; i < objects.size(); ++i) {
        QVariantList row(fields.size());
        const DataFiles::JsonRecord &o = objects.at(i);
        for (qsizetype k = 0; k < o.keys.size(); ++k) {
            row[order.indexOf(o.keys.at(k))] = o.values.at(k);
        }
        block.append(std::move(row));
        if (block.size() >= kBlockRows || i + 1 == objects.size()) {
            const qint64 bytes = i + 1 == objects.size() ? raw.size() : raw.size() * (i + 1) / objects.size();
            if (!onBlock(fields, std::move(block), bytes)) {
                return true;
            }
            block.clear();
        }
    }
    if (objects.isEmpty()) {
        onBlock(fields, {}, raw.size());
    }
    return true;
}
} // namespace

ReadOptions DataImportOptions::readOptions() const
{
    ReadOptions r;
    r.format = format;
    r.csv = csv;
    r.rows = rows;
    r.xmlRowTag = xmlRowTag;
    r.xmlAttributes = xmlAttributes;
    r.sheet = sheet;
    return r;
}

bool DataReader::read(const QString &path, const ReadOptions &options, const BlockHandler &onBlock, QString *error)
{
    QString localError;
    QString *err = error ? error : &localError;
    if (options.format == DataFormat::Xlsx) {
        if (!QFileInfo::exists(path)) {
            *err = i18n("Cannot read %1: %2", path, i18n("the file does not exist"));
            return false;
        }
        return DataFiles::readXlsx(path, options, onBlock, err);
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        *err = i18n("Cannot read %1: %2", path, file.errorString());
        return false;
    }
    switch (options.format) {
    case DataFormat::Json:
        return readJson(file, options.csv, onBlock, err);
    case DataFormat::Xml:
        return DataFiles::readXml(&file, options, onBlock, err);
    default:
        return readCsv(file, options.csv, options.rows, onBlock, err);
    }
}

bool DataReader::read(const QString &path, DataFormat format, const CsvOptions &csv, const DataRows &rows, const BlockHandler &onBlock, QString *error)
{
    ReadOptions o;
    o.format = format;
    o.csv = csv;
    o.rows = rows;
    return read(path, o, onBlock, error);
}

QStringList DataReader::sheets(const QString &path, QString *error)
{
    return DataFiles::xlsxSheets(path, error);
}

bool DataReader::preview(const QString &path,
                         DataFormat format,
                         const CsvOptions &csv,
                         const DataRows &dataRows,
                         int maxRows,
                         QStringList *fields,
                         QList<QVariantList> *rows,
                         QString *error)
{
    ReadOptions o;
    o.format = format;
    o.csv = csv;
    o.rows = dataRows;
    return preview(path, o, maxRows, fields, rows, error);
}

bool DataReader::preview(const QString &path, const ReadOptions &options, int maxRows, QStringList *fields, QList<QVariantList> *rows, QString *error)
{
    QStringList names;
    QList<QVariantList> found;
    const bool ok = read(
        path,
        options,
        [&](const QStringList &f, QList<QVariantList> &&block, qint64) {
            names = f;
            for (QVariantList &r : block) {
                if (found.size() >= maxRows) {
                    break;
                }
                found.append(std::move(r));
            }
            return found.size() < maxRows;
        },
        error);
    if (fields) {
        *fields = names;
    }
    if (rows) {
        *rows = found;
    }
    return ok;
}

QList<FieldMapping> DataImporter::mapByName(const QStringList &fields, const QStringList &columns)
{
    QList<FieldMapping> mapping;
    for (const QString &f : fields) {
        for (const QString &c : columns) {
            if (f.compare(c, Qt::CaseInsensitive) == 0) {
                mapping.append({f, c});
                break;
            }
        }
    }
    return mapping;
}

namespace
{
struct Counters {
    qint64 inserted = 0;
    qint64 updated = 0;
    qint64 deleted = 0;
    qint64 ignored = 0;
};
} // namespace

bool DataImporter::run(Connection *c, const DataImportOptions &options, const QString &path, const std::atomic_bool *stop, DataImportStatus *status, QString *fatal)
{
    DataImportStatus local;
    DataImportStatus &st = status ? *status : local;
    st = DataImportStatus();
    st.bytesTotal = QFile(path).size();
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
    const Engine engine = c->engine();
    const SqlDialect q = c->dialect();

    const QString container = engine == Engine::PostgreSQL ? options.table.schema : options.table.database;
    const QString table = q.qualified(container, options.table.name);
    DbError e;

    // Tabella nuova: colonne di testo con i nomi della mappatura.
    bool created = false;
    if (options.createTable) {
        QStringList fields;
        QString error;
        if (!DataReader::preview(path, options.readOptions(), 1, &fields, nullptr, &error)) {
            return fail(error);
        }
        QStringList names;
        if (options.mapping.isEmpty()) {
            names = fields;
        } else {
            for (const FieldMapping &m : options.mapping) {
                names.append(m.target);
            }
        }
        if (names.isEmpty()) {
            return fail(i18n("The file contains no records."));
        }
        QStringList defs;
        for (const QString &n : std::as_const(names)) {
            const bool key = options.keyColumns.contains(n);
            QString type = QStringLiteral("TEXT");
            if (key && (engine == Engine::MySQL || engine == Engine::MariaDB)) {
                type = QStringLiteral("VARCHAR(191)"); // una chiave TEXT vuole una lunghezza; 191 × 4 byte sta nei 767 di MySQL 5.6
            }
            defs.append(q.identifier(n) + QLatin1Char(' ') + type + (key ? QStringLiteral(" NOT NULL") : QString()));
        }
        if (!options.keyColumns.isEmpty()) {
            QStringList keyNames;
            for (const QString &k : options.keyColumns) {
                keyNames.append(q.identifier(k));
            }
            defs.append(QStringLiteral("PRIMARY KEY (%1)").arg(keyNames.join(QStringLiteral(", "))));
        }
        if (!c->execute(QStringLiteral("CREATE TABLE %1 (%2)").arg(table, defs.join(QStringLiteral(", "))), nullptr, &e)) {
            return fail(i18n("Cannot create the table: %1", e.message));
        }
        created = true;
    }
    auto dropCreated = [&] {
        if (created) {
            DbError ignored;
            c->execute(QStringLiteral("DROP TABLE %1").arg(table), nullptr, &ignored);
        }
    };

    // Colonne e chiave primaria della tabella.
    TableDesign design;
    const QString schema = engine == Engine::PostgreSQL ? options.table.schema : QString();
    if (!loadTableDesign(c, options.table.database, schema, options.table.name, &design, &e)) {
        dropCreated();
        return fail(i18n("Cannot read the table structure: %1", e.message));
    }
    QStringList columns;
    QHash<QString, QString> columnTypes; // nome in minuscolo → tipo
    for (const DesignColumn &f : design.columns) {
        columns.append(f.name);
        columnTypes.insert(f.name.toLower(), f.type.toLower());
    }
    const bool byKey = options.mode == ImportMode::Update || options.mode == ImportMode::AppendUpdate || options.mode == ImportMode::Delete;
    const QStringList keys = options.keyColumns.isEmpty() ? design.primaryKey : options.keyColumns;
    if (byKey && keys.isEmpty()) {
        dropCreated();
        return fail(i18n("The table has no primary key: choose the key fields for the update."));
    }
    // Conversione di date e numeri secondo il formato del file.
    const ValueFormat &fmt = options.values;
    const bool convertDates = isDelimited(options.format)
        && !(fmt.dateOrder == DateOrder::YMD && fmt.dateDelimiter == QLatin1String("-") && fmt.timeDelimiter == QLatin1String(":") && fmt.fourDigitYears);
    const bool convertNumbers = isDelimited(options.format) && (fmt.decimalSymbol != QLatin1String(".") || !fmt.thousandSeparator.isEmpty());
    enum class Kind { Other, Temporal, Number };
    QList<Kind> kinds; // per colonna mappata

    // Mappatura risolta al primo blocco (servono i campi del file).
    QList<int> sourceIndex; // per ogni colonna mappata: indice del campo
    QStringList targets; // colonne mappate, quotate
    QList<int> keyPos; // posizione in targets delle colonne chiave
    QList<int> valuePos; // le altre
    QString insertHead;
    bool resolved = false;

    auto exec = [c](const QString &sql, DbError *err, qint64 *affected = nullptr) {
        QueryResult r;
        if (!c->execute(sql, affected ? &r : nullptr, err)) {
            return false;
        }
        if (affected) {
            *affected = r.affectedRows;
        }
        return true;
    };
    auto value = [&](const QVariant &v, Kind kind) -> QString {
        if (!v.isValid() || v.isNull()) {
            return QStringLiteral("NULL");
        }
        if (v.typeId() == QMetaType::QString && kind == Kind::Temporal && convertDates) {
            return q.stringLiteral(fmt.parseTemporal(v.toString()));
        }
        if (v.typeId() == QMetaType::QString && kind == Kind::Number && convertNumbers) {
            return q.stringLiteral(fmt.parseNumber(v.toString()));
        }
        switch (v.typeId()) {
        case QMetaType::Bool:
            return engine == Engine::PostgreSQL ? (v.toBool() ? QStringLiteral("TRUE") : QStringLiteral("FALSE")) : (v.toBool() ? QStringLiteral("1") : QStringLiteral("0"));
        case QMetaType::LongLong:
        case QMetaType::Int:
            return QString::number(v.toLongLong());
        case QMetaType::Double:
            return QString::number(v.toDouble(), 'g', QLocale::FloatingPointShortest);
        default:
            return q.stringLiteral(v.toString());
        }
    };

    auto insertSql = [&](const QList<QStringList> &records) {
        QStringList rows;
        for (const QStringList &r : records) {
            rows.append(QLatin1Char('(') + r.join(QStringLiteral(", ")) + QLatin1Char(')'));
        }
        return insertHead + rows.join(QStringLiteral(", "));
    };
    auto applyRecord = [&](const QStringList &r, Counters *n, DbError *err) {
        if (!byKey) {
            if (!exec(insertSql({r}), err)) {
                return false;
            }
            ++n->inserted;
            return true;
        }
        QStringList set;
        for (int p : std::as_const(valuePos)) {
            set.append(targets.at(p) + QStringLiteral(" = ") + r.at(p));
        }
        QStringList where;
        for (int p : std::as_const(keyPos)) {
            where.append(r.at(p) == QLatin1String("NULL") ? QString(targets.at(p) + QStringLiteral(" IS NULL")) : QString(targets.at(p) + QStringLiteral(" = ") + r.at(p)));
        }
        qint64 affected = 0;
        if (options.mode == ImportMode::Delete) {
            if (!exec(QStringLiteral("DELETE FROM %1 WHERE %2").arg(table, where.join(QStringLiteral(" AND "))), err, &affected)) {
                return false;
            }
            if (affected > 0) {
                n->deleted += affected;
            } else {
                ++n->ignored;
            }
            return true;
        }
        if (set.isEmpty()) {
            // Solo la chiave: si controlla se il record esiste.
            QueryResult found;
            if (!c->execute(QStringLiteral("SELECT 1 FROM %1 WHERE %2").arg(table, where.join(QStringLiteral(" AND "))), &found, err)) {
                return false;
            }
            affected = found.rows.size();
        } else if (!exec(QStringLiteral("UPDATE %1 SET %2 WHERE %3").arg(table, set.join(QStringLiteral(", ")), where.join(QStringLiteral(" AND "))), err, &affected)) {
            return false;
        }
        if (affected > 0) {
            ++n->updated;
            return true;
        }
        if (options.mode == ImportMode::Update) {
            ++n->ignored;
            return true;
        }
        if (!exec(insertSql({r}), err)) {
            return false;
        }
        ++n->inserted;
        return true;
    };
    auto applyChunk = [&](const QList<QStringList> &records, Counters *n, DbError *err) {
        if (byKey) {
            for (const QStringList &r : records) {
                if (!applyRecord(r, n, err)) {
                    return false;
                }
            }
            return true;
        }
        const int per = std::max(1, options.rowsPerInsert);
        for (qsizetype i = 0; i < records.size(); i += per) {
            const QList<QStringList> part = records.mid(i, per);
            if (!exec(insertSql(part), err)) {
                return false;
            }
            n->inserted += part.size();
        }
        return true;
    };

    if (!exec(q.beginTransaction(), &e)) {
        dropCreated();
        return fail(e.message);
    }
    auto rollback = [&] {
        DbError ignored;
        exec(QStringLiteral("ROLLBACK"), &ignored);
        dropCreated();
    };
    if (options.mode == ImportMode::Copy && !exec(emptyTableSql(engine, options.table), &e)) {
        rollback();
        return fail(i18n("Cannot empty the table: %1", e.message));
    }

    QString stopReason;
    int logged = 0;
    qint64 recordNumber = 0; // numero del record nel file (da 1)
    QString readError;
    const bool readOk = DataReader::read(
        path,
        options.readOptions(),
        [&](const QStringList &fields, QList<QVariantList> &&rows, qint64 bytesRead) {
            if (!resolved) {
                resolved = true;
                const QList<FieldMapping> mapping = options.mapping.isEmpty() ? mapByName(fields, columns) : options.mapping;
                for (const FieldMapping &m : mapping) {
                    const qsizetype src = fields.indexOf(m.source);
                    const auto col = std::find_if(columns.cbegin(), columns.cend(), [&m](const QString &name) {
                        return name.compare(m.target, Qt::CaseInsensitive) == 0;
                    });
                    if (src < 0 || col == columns.cend()) {
                        stopReason = src < 0 ? i18n("The file has no field \"%1\".", m.source) : i18n("The table has no column \"%1\".", m.target);
                        return false;
                    }
                    if (keys.contains(*col, Qt::CaseInsensitive)) {
                        keyPos.append(int(targets.size()));
                    } else {
                        valuePos.append(int(targets.size()));
                    }
                    sourceIndex.append(int(src));
                    targets.append(q.identifier(*col));
                    const QString type = columnTypes.value(col->toLower());
                    static const QStringList numberTypes{QStringLiteral("int"), QStringLiteral("dec"), QStringLiteral("numeric"), QStringLiteral("float"),
                                                         QStringLiteral("double"), QStringLiteral("real"), QStringLiteral("money")};
                    if (type.contains(QLatin1String("date")) || type.contains(QLatin1String("time"))) {
                        kinds.append(Kind::Temporal);
                    } else if (std::any_of(numberTypes.cbegin(), numberTypes.cend(), [&type](const QString &t) {
                                   return type.contains(t);
                               })) {
                        kinds.append(Kind::Number);
                    } else {
                        kinds.append(Kind::Other);
                    }
                }
                if (targets.isEmpty()) {
                    stopReason = i18n("No field of the file matches a column of the table.");
                    return false;
                }
                if (byKey && keyPos.size() < keys.size()) {
                    stopReason = i18n("The key fields (%1) must be imported to update the records.", keys.join(QStringLiteral(", ")));
                    return false;
                }
                insertHead = QStringLiteral("INSERT INTO %1 (%2) VALUES ").arg(table, targets.join(QStringLiteral(", ")));
            }
            QList<QStringList> records;
            records.reserve(rows.size());
            for (const QVariantList &row : rows) {
                QStringList r;
                for (qsizetype i = 0; i < sourceIndex.size(); ++i) {
                    r.append(value(row.value(sourceIndex.at(i)), kinds.at(i)));
                }
                records.append(std::move(r));
            }
            st.read += records.size();

            // Blocco in un SAVEPOINT; se fallisce, un record alla volta.
            DbError err;
            Counters n;
            if (exec(QStringLiteral("SAVEPOINT sqlnav_block"), &err) && applyChunk(records, &n, &err)) {
                exec(QStringLiteral("RELEASE SAVEPOINT sqlnav_block"), &err);
                st.inserted += n.inserted;
                st.updated += n.updated;
                st.ignored += n.ignored;
                st.deleted += n.deleted;
            } else {
                exec(QStringLiteral("ROLLBACK TO SAVEPOINT sqlnav_block"), &err);
                for (qsizetype i = 0; i < records.size(); ++i) {
                    DbError rowError;
                    Counters one;
                    exec(QStringLiteral("SAVEPOINT sqlnav_row"), &rowError);
                    if (applyRecord(records.at(i), &one, &rowError)) {
                        exec(QStringLiteral("RELEASE SAVEPOINT sqlnav_row"), &rowError);
                        st.inserted += one.inserted;
                        st.updated += one.updated;
                        st.ignored += one.ignored;
                        st.deleted += one.deleted;
                        continue;
                    }
                    const QString message = rowError.message;
                    DbError ignored;
                    exec(QStringLiteral("ROLLBACK TO SAVEPOINT sqlnav_row"), &ignored);
                    ++st.errors;
                    const QString line = i18n("Record %1: %2", recordNumber + i + 1, message);
                    if (!options.continueOnError) {
                        stopReason = line;
                        return false;
                    }
                    if (onLog && logged < 100) {
                        onLog(line);
                        ++logged;
                    }
                }
            }
            recordNumber += records.size();
            st.bytesRead = bytesRead;
            if (stop && stop->load()) {
                stopReason = i18n("Interrupted.");
                return false;
            }
            if (onProgress && sinceProgress.elapsed() >= 100) {
                st.elapsedMs = clock.elapsed();
                onProgress(st);
                sinceProgress.restart();
            }
            return true;
        },
        &readError);
    if (!readOk || !stopReason.isEmpty()) {
        rollback();
        st.inserted = st.updated = st.ignored = st.deleted = 0;
        return fail(readOk ? stopReason : readError);
    }
    if (!resolved) {
        rollback();
        return fail(i18n("The file contains no records."));
    }
    if (!exec(QStringLiteral("COMMIT"), &e)) {
        rollback();
        return fail(e.message);
    }
    created = false; // la tabella nuova resta
    st.bytesRead = st.bytesTotal;
    st.elapsedMs = clock.elapsed();
    if (onProgress) {
        onProgress(st);
    }
    return true;
}

} // namespace SQLNav::Core
