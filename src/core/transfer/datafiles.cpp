// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "core/transfer/datafiles.h"

#include "core/transfer/dataexport.h"

#include <KLocalizedString>
#include <KZip>

#include <QDate>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QRegularExpression>
#include <QXmlStreamReader>

#include <cmath>
#include <filesystem>

namespace SQLNav::Core::DataFiles
{

namespace
{
constexpr int kBlockRows = 1000;
constexpr int kMaxDepth = 512;

// --- JSON -------------------------------------------------------------------

class JsonParser
{
public:
    explicit JsonParser(QStringView text)
        : s(text)
    {
    }

    QStringView s;
    qsizetype i = 0;
    QString what;

    void ws()
    {
        while (i < s.size()) {
            const char16_t c = s[i].unicode();
            if (c != u' ' && c != u'\t' && c != u'\n' && c != u'\r') {
                break;
            }
            ++i;
        }
    }
    bool atEnd()
    {
        ws();
        return i >= s.size();
    }
    char16_t peek() const
    {
        return i < s.size() ? s[i].unicode() : u'\0';
    }
    bool fail(const QString &message)
    {
        if (what.isEmpty()) {
            what = message;
        }
        return false;
    }
    bool expect(char16_t c)
    {
        ws();
        if (peek() != c) {
            return fail(i18n("expected “%1”", QString(QChar(c))));
        }
        ++i;
        return true;
    }

    bool string(QString *out)
    {
        ++i; // "
        out->clear();
        while (i < s.size()) {
            const QChar c = s[i++];
            if (c == u'"') {
                return true;
            }
            if (c == u'\\') {
                if (i >= s.size()) {
                    break;
                }
                const char16_t e = s[i++].unicode();
                switch (e) {
                case u'"':
                case u'\\':
                case u'/':
                    *out += QChar(e);
                    break;
                case u'b':
                    *out += u'\b';
                    break;
                case u'f':
                    *out += u'\f';
                    break;
                case u'n':
                    *out += u'\n';
                    break;
                case u'r':
                    *out += u'\r';
                    break;
                case u't':
                    *out += u'\t';
                    break;
                case u'u': {
                    bool ok = false;
                    const uint code = i + 4 <= s.size() ? s.mid(i, 4).toUInt(&ok, 16) : 0;
                    if (!ok) {
                        return fail(i18n("invalid \\u escape"));
                    }
                    i += 4;
                    *out += QChar(char16_t(code)); // le coppie surrogate si ricompongono da sole
                    break;
                }
                default:
                    return fail(i18n("invalid escape sequence"));
                }
            } else if (c.unicode() < 0x20) {
                return fail(i18n("control character in a string"));
            } else {
                *out += c;
            }
        }
        return fail(i18n("unterminated string"));
    }

    bool number(QStringView *slice)
    {
        const qsizetype start = i;
        while (i < s.size()) {
            const char16_t c = s[i].unicode();
            if (!((c >= u'0' && c <= u'9') || c == u'-' || c == u'+' || c == u'.' || c == u'e' || c == u'E')) {
                break;
            }
            ++i;
        }
        *slice = s.mid(start, i - start);
        bool ok = false;
        (void)slice->toDouble(&ok);
        if (slice->isEmpty() || !ok) {
            i = start;
            return fail(i18n("unexpected character"));
        }
        return true;
    }

    bool literal(QStringView word)
    {
        if (s.mid(i, word.size()) != word) {
            return fail(i18n("unexpected character"));
        }
        i += word.size();
        return true;
    }

    /// Qualunque valore, aggiunto in JSON compatto (chiavi nell'ordine).
    bool compact(QString *out, int depth)
    {
        if (depth > kMaxDepth) {
            return fail(i18n("too deeply nested"));
        }
        ws();
        const char16_t c = peek();
        if (c == u'{' || c == u'[') {
            const char16_t close = c == u'{' ? u'}' : u']';
            ++i;
            *out += QChar(c);
            ws();
            if (peek() == close) {
                ++i;
                *out += QChar(close);
                return true;
            }
            for (bool first = true;; first = false) {
                if (!first) {
                    *out += u',';
                }
                if (c == u'{') {
                    ws();
                    if (peek() != u'"') {
                        return fail(i18n("expected a key"));
                    }
                    QString key;
                    if (!string(&key) || !expect(u':')) {
                        return false;
                    }
                    *out += DataExporter::jsonString(key) + u':';
                }
                if (!compact(out, depth + 1)) {
                    return false;
                }
                ws();
                if (peek() == u',') {
                    ++i;
                    continue;
                }
                if (peek() == close) {
                    ++i;
                    *out += QChar(close);
                    return true;
                }
                return fail(i18n("expected “,” or “%1”", QString(QChar(close))));
            }
        }
        if (c == u'"') {
            QString text;
            if (!string(&text)) {
                return false;
            }
            *out += DataExporter::jsonString(text);
            return true;
        }
        if (c == u't' || c == u'f' || c == u'n') {
            const QStringView word = c == u't' ? u"true" : c == u'f' ? u"false" : u"null";
            if (!literal(word)) {
                return false;
            }
            *out += word;
            return true;
        }
        QStringView slice;
        if (!number(&slice)) {
            return false;
        }
        *out += slice;
        return true;
    }

    bool value(QVariant *v)
    {
        ws();
        const char16_t c = peek();
        if (c == u'{' || c == u'[') {
            QString text;
            if (!compact(&text, 0)) {
                return false;
            }
            *v = text;
            return true;
        }
        if (c == u'"') {
            QString text;
            if (!string(&text)) {
                return false;
            }
            *v = text;
            return true;
        }
        if (c == u't' || c == u'f') {
            if (!literal(c == u't' ? QStringView(u"true") : QStringView(u"false"))) {
                return false;
            }
            *v = c == u't';
            return true;
        }
        if (c == u'n') {
            if (!literal(u"null")) {
                return false;
            }
            *v = QVariant();
            return true;
        }
        QStringView slice;
        if (!number(&slice)) {
            return false;
        }
        // Interi in qlonglong; il resto come testo, senza perdere cifre.
        bool ok = false;
        const qlonglong n = slice.toLongLong(&ok);
        if (ok) {
            *v = n;
        } else {
            *v = slice.toString();
        }
        return true;
    }

    bool object(JsonRecord *r)
    {
        ++i; // {
        ws();
        if (peek() == u'}') {
            ++i;
            return true;
        }
        for (;;) {
            ws();
            if (peek() != u'"') {
                return fail(i18n("expected a key"));
            }
            QString key;
            QVariant v;
            if (!string(&key) || !expect(u':') || !value(&v)) {
                return false;
            }
            const qsizetype at = r->keys.indexOf(key);
            if (at >= 0) {
                r->values[at] = v; // chiave ripetuta: vale l'ultima
            } else {
                r->keys.append(key);
                r->values.append(v);
            }
            ws();
            if (peek() == u',') {
                ++i;
                continue;
            }
            if (peek() == u'}') {
                ++i;
                return true;
            }
            return fail(i18n("expected “,” or “}”"));
        }
    }

    QString errorText() const
    {
        qsizetype line = 1;
        qsizetype column = 1;
        for (qsizetype k = 0; k < i && k < s.size(); ++k) {
            if (s[k] == u'\n') {
                ++line;
                column = 1;
            } else {
                ++column;
            }
        }
        return i18n("Invalid JSON at line %1, column %2: %3.", line, column, what);
    }
};

// --- XML --------------------------------------------------------------------

bool isNameStart(QChar c)
{
    return c.isLetter() || c == u'_';
}

bool isNameChar(QChar c)
{
    return c.isLetterOrNumber() || c == u'_' || c == u'-' || c == u'.';
}

QString hex4(char16_t c)
{
    return QStringLiteral("_x%1_").arg(int(c), 4, 16, QLatin1Char('0')).toUpper().replace(QLatin1String("_X"), QLatin1String("_x"));
}

const QRegularExpression &escapedName()
{
    static const QRegularExpression re(QStringLiteral("_x([0-9A-Fa-f]{4})_"));
    return re;
}

/// Testo di un elemento ed eventuali attributi del record XML.
bool isNil(const QXmlStreamAttributes &attributes)
{
    for (const QXmlStreamAttribute &a : attributes) {
        if (a.name() == QLatin1String("nil") && (a.value() == QLatin1String("true") || a.value() == QLatin1String("1"))) {
            return true;
        }
    }
    return false;
}

QString xmlError(const QXmlStreamReader &xml)
{
    return i18n("Invalid XML at line %1, column %2: %3.", xml.lineNumber(), xml.columnNumber(), xml.errorString());
}

// --- XLSX -------------------------------------------------------------------

/// "AB12" → colonna 28 (da 1); 0 se non c'è.
int columnOf(QStringView ref)
{
    int col = 0;
    for (const QChar c : ref) {
        if (c >= u'A' && c <= u'Z') {
            col = col * 26 + (c.unicode() - u'A' + 1);
        } else if (c >= u'a' && c <= u'z') {
            col = col * 26 + (c.unicode() - u'a' + 1);
        } else {
            break;
        }
    }
    return col;
}

QString columnName(int col)
{
    QString name;
    while (col > 0) {
        const int r = (col - 1) % 26;
        name.prepend(QChar(u'A' + r));
        col = (col - 1) / 26;
    }
    return name;
}

/// Formato numerico di una cella: 0 numero, 1 data, 2 data e ora, 3 ora.
int classifyFormat(int id, const QString &code)
{
    if (id >= 14 && id <= 17) {
        return 1;
    }
    if ((id >= 18 && id <= 21) || (id >= 45 && id <= 47) || id == 32 || id == 33) {
        return 3;
    }
    if (id == 22) {
        return 2;
    }
    if ((id >= 27 && id <= 31) || (id >= 34 && id <= 36) || (id >= 50 && id <= 58)) {
        return 1;
    }
    if (code.isEmpty()) {
        return 0;
    }
    // Si tolgono testo fra virgolette, caratteri con \ e sezioni [..] (colori,
    // valute), tenendo le durate [h] [mm] [ss].
    QString c;
    bool quoted = false;
    for (qsizetype k = 0; k < code.size(); ++k) {
        const QChar ch = code.at(k);
        if (quoted) {
            quoted = ch != u'"';
            continue;
        }
        if (ch == u'"') {
            quoted = true;
        } else if (ch == u'\\' || ch == u'_' || ch == u'*') {
            ++k;
        } else if (ch == u'[') {
            const qsizetype end = code.indexOf(u']', k);
            const QString inner = code.mid(k + 1, end - k - 1).toLower();
            if (!inner.isEmpty() && (inner.front() == u'h' || inner.front() == u'm' || inner.front() == u's')) {
                c += inner;
            }
            k = end < 0 ? code.size() : end;
        } else {
            c += ch.toLower();
        }
    }
    c.remove(QLatin1String("general"));
    const bool date = c.contains(u'y') || c.contains(u'd');
    const bool time = c.contains(u'h') || c.contains(u's');
    if (date && time) {
        return 2;
    }
    if (date || (c.contains(u'm') && !time && !c.contains(u'0') && !c.contains(u'#'))) {
        return 1;
    }
    return time ? 3 : 0;
}

/// Numero di Excel come testo: invariato se ha al massimo 15 cifre
/// significative, altrimenti arrotondato a 15 (come lo mostra Excel).
QString excelNumber(const QString &raw)
{
    if (!raw.contains(u'e') && !raw.contains(u'E')) {
        int digits = 0;
        for (const QChar c : raw) {
            digits += c.isDigit() ? 1 : 0;
        }
        QString trimmed = raw;
        trimmed.remove(u'-');
        while (trimmed.startsWith(u'0') || trimmed.startsWith(u'.')) {
            if (trimmed.front().isDigit()) {
                --digits;
            }
            trimmed.remove(0, 1);
        }
        if (digits <= 15) {
            return raw;
        }
    }
    bool ok = false;
    const double d = raw.toDouble(&ok);
    return ok ? QString::number(d, 'g', 15) : raw;
}

class Xlsx
{
public:
    explicit Xlsx(const QString &path)
        : m_zip(path)
    {
    }

    bool open(QString *error)
    {
        if (!m_zip.open(QIODevice::ReadOnly)) {
            *error = i18n("Cannot read %1: it is not a valid XLSX file.", m_zip.fileName());
            return false;
        }
        // Cartella di lavoro: da _rels/.rels, di solito xl/workbook.xml.
        QString workbook = QStringLiteral("xl/workbook.xml");
        for (const auto &[type, target] : relations(QStringLiteral("_rels/.rels"), QString())) {
            if (type.endsWith(QLatin1String("/officeDocument"))) {
                workbook = target;
            }
        }
        const QString base = QFileInfo(workbook).path();
        const QString rels = base + QStringLiteral("/_rels/") + QFileInfo(workbook).fileName() + QStringLiteral(".rels");
        QHash<QString, QString> byId;
        for (const auto &[type, target, id] : relationsWithId(rels, base)) {
            byId.insert(id, target);
            if (type.endsWith(QLatin1String("/sharedStrings"))) {
                m_sharedStringsPath = target;
            } else if (type.endsWith(QLatin1String("/styles"))) {
                m_stylesPath = target;
            }
        }
        const QByteArray data = fileData(workbook);
        if (data.isNull()) {
            *error = i18n("Cannot read %1: it is not a valid XLSX file.", m_zip.fileName());
            return false;
        }
        QXmlStreamReader xml(data);
        while (!xml.atEnd()) {
            if (xml.readNext() == QXmlStreamReader::StartElement && xml.name() == QLatin1String("sheet")) {
                QString rid;
                for (const QXmlStreamAttribute &a : xml.attributes()) {
                    if (a.name() == QLatin1String("id") && !a.namespaceUri().isEmpty()) {
                        rid = a.value().toString();
                    }
                }
                m_sheets.append({xml.attributes().value(QLatin1String("name")).toString(), byId.value(rid)});
            }
        }
        if (xml.hasError()) {
            *error = xmlError(xml);
            return false;
        }
        return true;
    }

    QStringList sheetNames() const
    {
        QStringList names;
        for (const auto &[name, target] : m_sheets) {
            names.append(name);
        }
        return names;
    }

    QString sheetPath(const QString &name, QString *error) const
    {
        for (const auto &[n, target] : m_sheets) {
            if (name.isEmpty() || n == name) {
                return target;
            }
        }
        *error = m_sheets.isEmpty() ? i18n("The workbook contains no sheets.") : i18n("The workbook has no sheet named %1.", name);
        return {};
    }

    bool loadStrings(QString *error)
    {
        const QByteArray data = fileData(m_sharedStringsPath.isEmpty() ? QStringLiteral("xl/sharedStrings.xml") : m_sharedStringsPath);
        if (data.isNull()) {
            return true; // nessun testo condiviso
        }
        QXmlStreamReader xml(data);
        QString current;
        int phonetic = 0;
        while (!xml.atEnd()) {
            const auto t = xml.readNext();
            if (t == QXmlStreamReader::StartElement) {
                if (xml.name() == QLatin1String("si")) {
                    current.clear();
                } else if (xml.name() == QLatin1String("rPh")) {
                    ++phonetic;
                } else if (xml.name() == QLatin1String("t") && phonetic == 0) {
                    current += xml.readElementText();
                }
            } else if (t == QXmlStreamReader::EndElement) {
                if (xml.name() == QLatin1String("si")) {
                    m_strings.append(current);
                } else if (xml.name() == QLatin1String("rPh")) {
                    --phonetic;
                }
            }
        }
        if (xml.hasError()) {
            *error = xmlError(xml);
            return false;
        }
        return true;
    }

    void loadStyles()
    {
        const QByteArray data = fileData(m_stylesPath.isEmpty() ? QStringLiteral("xl/styles.xml") : m_stylesPath);
        if (data.isNull()) {
            return;
        }
        QXmlStreamReader xml(data);
        QHash<int, QString> codes;
        bool inCellXfs = false;
        while (!xml.atEnd()) {
            const auto t = xml.readNext();
            if (t == QXmlStreamReader::StartElement) {
                const auto a = xml.attributes();
                if (xml.name() == QLatin1String("numFmt")) {
                    codes.insert(a.value(QLatin1String("numFmtId")).toInt(), a.value(QLatin1String("formatCode")).toString());
                } else if (xml.name() == QLatin1String("cellXfs")) {
                    inCellXfs = true;
                } else if (xml.name() == QLatin1String("xf") && inCellXfs) {
                    const int id = a.value(QLatin1String("numFmtId")).toInt();
                    m_styles.append(classifyFormat(id, codes.value(id)));
                }
            } else if (t == QXmlStreamReader::EndElement && xml.name() == QLatin1String("cellXfs")) {
                inCellXfs = false;
            }
        }
    }

    /// Righe del foglio: numero di riga e celle (indice 0 = colonna A).
    using RowHandler = std::function<bool(qint64 row, QVariantList &&cells, qint64 bytesRead, qint64 bytesTotal)>;

    bool readSheet(const QString &path, const RowHandler &onRow, QString *error)
    {
        const KArchiveEntry *entry = m_zip.directory()->entry(path);
        if (!entry || !entry->isFile()) {
            *error = i18n("Cannot read the sheet %1.", path);
            return false;
        }
        const auto *file = static_cast<const KArchiveFile *>(entry);
        std::unique_ptr<QIODevice> device(file->createDevice());
        if (!device) {
            *error = i18n("Cannot read the sheet %1.", path);
            return false;
        }
        const qint64 total = file->size();
        QXmlStreamReader xml(device.get());
        qint64 rowNumber = 0;
        int column = 0;
        QVariantList cells;
        bool inRow = false;
        while (!xml.atEnd()) {
            const auto t = xml.readNext();
            if (t == QXmlStreamReader::StartElement) {
                if (xml.name() == QLatin1String("row")) {
                    const qint64 r = xml.attributes().value(QLatin1String("r")).toLongLong();
                    rowNumber = r > 0 ? r : rowNumber + 1;
                    column = 0;
                    cells.clear();
                    inRow = true;
                } else if (xml.name() == QLatin1String("c") && inRow) {
                    const auto a = xml.attributes();
                    const int col = columnOf(a.value(QLatin1String("r")));
                    column = col > 0 ? col : column + 1;
                    const QString type = a.value(QLatin1String("t")).toString();
                    const int style = m_styles.value(a.value(QLatin1String("s")).toInt(), 0);
                    QString v;
                    QString inlineText;
                    bool haveValue = false;
                    // Contenuto della cella: <v>, <is><t>…</t></is>, <f> ignorata.
                    while (!xml.atEnd()) {
                        const auto ct = xml.readNext();
                        if (ct == QXmlStreamReader::StartElement) {
                            if (xml.name() == QLatin1String("v")) {
                                v = xml.readElementText();
                                haveValue = true;
                            } else if (xml.name() == QLatin1String("t")) {
                                inlineText += xml.readElementText();
                                haveValue = true;
                            } else if (xml.name() == QLatin1String("rPh")) {
                                xml.skipCurrentElement();
                            } else if (xml.name() == QLatin1String("f")) {
                                xml.skipCurrentElement();
                            }
                        } else if (ct == QXmlStreamReader::EndElement && xml.name() == QLatin1String("c")) {
                            break;
                        }
                    }
                    if (!haveValue) {
                        continue;
                    }
                    QVariant value;
                    if (type == QLatin1String("s")) {
                        value = m_strings.value(v.toInt());
                    } else if (type == QLatin1String("inlineStr")) {
                        value = inlineText;
                    } else if (type == QLatin1String("str")) {
                        value = v;
                    } else if (type == QLatin1String("b")) {
                        value = v.trimmed() == QLatin1String("1");
                    } else if (type == QLatin1String("e")) {
                        value = QVariant();
                    } else if (type == QLatin1String("d")) {
                        value = v.replace(u'T', u' ');
                    } else if (!v.isEmpty()) {
                        bool ok = false;
                        const double serial = v.toDouble(&ok);
                        value = ok && style > 0 ? serialToIso(serial, style) : excelNumber(v);
                    }
                    if (cells.size() < column) {
                        cells.resize(column);
                    }
                    cells[column - 1] = value;
                }
            } else if (t == QXmlStreamReader::EndElement && xml.name() == QLatin1String("row")) {
                inRow = false;
                if (!onRow(rowNumber, std::move(cells), device->pos(), total)) {
                    return true;
                }
                cells = QVariantList();
            }
        }
        if (xml.hasError()) {
            *error = xmlError(xml);
            return false;
        }
        return true;
    }

private:
    QByteArray fileData(const QString &path) const
    {
        const KArchiveEntry *entry = m_zip.directory()->entry(path);
        if (!entry || !entry->isFile()) {
            return {};
        }
        QByteArray data = static_cast<const KArchiveFile *>(entry)->data();
        return data.isNull() ? QByteArray("") : data;
    }

    QList<std::tuple<QString, QString, QString>> relationsWithId(const QString &path, const QString &base) const
    {
        QList<std::tuple<QString, QString, QString>> out;
        const QByteArray data = fileData(path);
        QXmlStreamReader xml(data);
        while (!xml.atEnd()) {
            if (xml.readNext() == QXmlStreamReader::StartElement && xml.name() == QLatin1String("Relationship")) {
                const auto a = xml.attributes();
                QString target = a.value(QLatin1String("Target")).toString();
                if (target.startsWith(u'/')) {
                    target.remove(0, 1);
                } else if (!base.isEmpty() && base != QLatin1String(".")) {
                    target = base + u'/' + target;
                }
                target = QDir::cleanPath(target);
                out.append({a.value(QLatin1String("Type")).toString(), target, a.value(QLatin1String("Id")).toString()});
            }
        }
        return out;
    }

    QList<std::pair<QString, QString>> relations(const QString &path, const QString &base) const
    {
        QList<std::pair<QString, QString>> out;
        for (const auto &[type, target, id] : relationsWithId(path, base)) {
            out.append({type, target});
        }
        return out;
    }

    KZip m_zip;
    QList<std::pair<QString, QString>> m_sheets; // nome, percorso
    QString m_sharedStringsPath;
    QString m_stylesPath;
    QStringList m_strings;
    QList<int> m_styles;
};

QString xmlEscape(const QString &text)
{
    QString out;
    out.reserve(text.size());
    for (const QChar c : text) {
        switch (c.unicode()) {
        case '&':
            out += QLatin1String("&amp;");
            break;
        case '<':
            out += QLatin1String("&lt;");
            break;
        case '>':
            out += QLatin1String("&gt;");
            break;
        case '"':
            out += QLatin1String("&quot;");
            break;
        default:
            out += c;
        }
    }
    return out;
}
} // namespace

// --- JSON -------------------------------------------------------------------

bool parseJson(QStringView text, QList<JsonRecord> *records, QString *error)
{
    JsonParser p(text);
    records->clear();
    p.ws();
    if (p.peek() == u'[') {
        ++p.i;
        p.ws();
        if (p.peek() == u']') {
            ++p.i;
        } else {
            for (;;) {
                p.ws();
                if (p.peek() != u'{') {
                    if (p.peek() == u'\0') {
                        p.fail(i18n("unterminated array"));
                        *error = p.errorText();
                    } else {
                        *error = i18n("The JSON array must contain objects.");
                    }
                    return false;
                }
                JsonRecord r;
                if (!p.object(&r)) {
                    *error = p.errorText();
                    return false;
                }
                records->append(std::move(r));
                p.ws();
                if (p.peek() == u',') {
                    ++p.i;
                    continue;
                }
                if (p.peek() == u']') {
                    ++p.i;
                    break;
                }
                p.fail(i18n("expected “,” or “]”"));
                *error = p.errorText();
                return false;
            }
        }
        if (!p.atEnd()) {
            p.fail(i18n("unexpected text after the array"));
            *error = p.errorText();
            return false;
        }
        return true;
    }
    // Un oggetto, o JSON Lines (oggetti uno dopo l'altro).
    while (!p.atEnd()) {
        if (p.peek() != u'{') {
            p.fail(records->isEmpty() ? i18n("expected an array or an object") : i18n("expected an object"));
            *error = p.errorText();
            return false;
        }
        JsonRecord r;
        if (!p.object(&r)) {
            *error = p.errorText();
            return false;
        }
        records->append(std::move(r));
    }
    return true;
}

// --- XML --------------------------------------------------------------------

QString encodeXmlName(const QString &name)
{
    if (name.isEmpty()) {
        return QStringLiteral("_");
    }
    QString out;
    for (qsizetype k = 0; k < name.size(); ++k) {
        const QChar c = name.at(k);
        const bool ok = k == 0 ? isNameStart(c) : isNameChar(c);
        // "_x0041_" nel nome originale: si protegge il trattino basso.
        const bool looksEscaped = c == u'_' && escapedName().match(name, k, QRegularExpression::NormalMatch, QRegularExpression::AnchorAtOffsetMatchOption).hasMatch();
        if (!ok || looksEscaped) {
            out += hex4(c.unicode());
        } else {
            out += c;
        }
    }
    return out;
}

QString decodeXmlName(const QString &name)
{
    QString out;
    qsizetype last = 0;
    auto it = escapedName().globalMatch(name);
    while (it.hasNext()) {
        const auto m = it.next();
        out += QStringView(name).mid(last, m.capturedStart() - last);
        out += QChar(char16_t(m.captured(1).toUInt(nullptr, 16)));
        last = m.capturedEnd();
    }
    out += QStringView(name).mid(last);
    return out;
}

QString xmlSafe(const QString &text)
{
    QString out = text;
    for (qsizetype k = 0; k < out.size(); ++k) {
        const char16_t c = out.at(k).unicode();
        bool bad = (c < 0x20 && c != 0x9 && c != 0xA && c != 0xD) || c == 0xFFFE || c == 0xFFFF;
        if (QChar::isHighSurrogate(c)) {
            if (k + 1 < out.size() && QChar::isLowSurrogate(out.at(k + 1).unicode())) {
                ++k;
                continue;
            }
            bad = true;
        } else if (QChar::isLowSurrogate(c)) {
            bad = true;
        }
        if (bad) {
            out[k] = QChar(0xFFFD);
        }
    }
    return out;
}

void FieldOrder::add(const QStringList &recordKeys)
{
    int after = -1;
    for (const QString &key : recordKeys) {
        const auto it = m_index.constFind(key);
        if (it != m_index.cend()) {
            after = *it;
            continue;
        }
        // Dopo il campo precedente del record; senza, prima del campo noto
        // che lo segue, altrimenti in coda.
        int pos = int(m_fields.size());
        if (after >= 0) {
            pos = after + 1;
        } else {
            for (const QString &next : recordKeys) {
                const int k = m_index.value(next, -1);
                if (k >= 0) {
                    pos = k;
                    break;
                }
            }
        }
        for (int &i : m_index) {
            if (i >= pos) {
                ++i;
            }
        }
        m_fields.insert(pos, key);
        m_index.insert(key, pos);
        after = pos;
    }
}

bool readXml(QIODevice *device, const ReadOptions &options, const DataReader::BlockHandler &onBlock, QString *error)
{
    const qint64 total = device->size();
    FieldOrder order;
    QStringList fields;

    // Due passate: prima i campi (servono completi al primo blocco), poi i record.
    auto scan = [&](bool emit) -> bool {
        device->seek(0);
        QXmlStreamReader xml(device);
        int depth = 0;
        int rowDepth = -1;
        QVariantList record;
        QStringList keys; // prima passata: campi del record, in ordine
        QList<QVariantList> block;
        auto set = [&](const QString &name, const QVariant &v) {
            if (!emit) {
                keys.append(name);
                return;
            }
            const int k = order.indexOf(name);
            if (k >= 0 && k < record.size()) {
                record[k] = v;
            }
        };
        while (!xml.atEnd()) {
            const auto t = xml.readNext();
            if (t == QXmlStreamReader::StartElement) {
                ++depth;
                if (rowDepth < 0) {
                    const bool row = options.xmlRowTag.isEmpty() ? depth == 2 : xml.name() == options.xmlRowTag || xml.qualifiedName() == options.xmlRowTag;
                    if (row) {
                        rowDepth = depth;
                        record = QVariantList(emit ? fields.size() : 0);
                        keys.clear();
                        if (options.xmlAttributes) {
                            for (const QXmlStreamAttribute &a : xml.attributes()) {
                                set(decodeXmlName(a.name().toString()), a.value().toString());
                            }
                        }
                    }
                } else if (depth == rowDepth + 1) {
                    const QString name = decodeXmlName(xml.name().toString());
                    const bool nil = isNil(xml.attributes());
                    const QString text = xml.readElementText(QXmlStreamReader::IncludeChildElements);
                    --depth; // readElementText legge anche la fine dell'elemento
                    set(name, nil ? QVariant() : QVariant(text));
                }
            } else if (t == QXmlStreamReader::EndElement) {
                if (depth == rowDepth) {
                    rowDepth = -1;
                    if (!emit) {
                        order.add(keys);
                    } else {
                        block.append(std::move(record));
                        if (block.size() >= kBlockRows) {
                            if (!onBlock(fields, std::move(block), device->pos())) {
                                return true;
                            }
                            block.clear();
                        }
                    }
                }
                --depth;
            }
        }
        if (xml.hasError()) {
            *error = xmlError(xml);
            return false;
        }
        if (emit) {
            onBlock(fields, std::move(block), total);
        }
        return true;
    };
    if (!scan(false)) {
        return false;
    }
    fields = order.fields();
    return scan(true);
}

// --- XLSX -------------------------------------------------------------------

std::optional<std::pair<double, int>> isoToSerial(const QString &iso)
{
    static const QRegularExpression dateTime(QStringLiteral("^(\\d{4})-(\\d{2})-(\\d{2})(?:[ T](\\d{2}):(\\d{2})(?::(\\d{2})(\\.\\d+)?)?)?$"));
    static const QRegularExpression timeOnly(QStringLiteral("^(\\d{2}):(\\d{2})(?::(\\d{2})(\\.\\d+)?)?$"));
    static const QDate epoch(1899, 12, 30);
    auto fraction = [](const QString &h, const QString &m, const QString &s, const QString &f) {
        return (h.toInt() * 3600.0 + m.toInt() * 60.0 + s.toInt() + (f.isEmpty() ? 0.0 : f.toDouble())) / 86400.0;
    };
    if (const auto m = dateTime.match(iso); m.hasMatch()) {
        const QDate d(m.captured(1).toInt(), m.captured(2).toInt(), m.captured(3).toInt());
        // Excel non ha date prima del 1900 e sbaglia quelle prima di marzo 1900.
        if (!d.isValid() || d < QDate(1900, 3, 1) || d > QDate(9999, 12, 31)) {
            return std::nullopt;
        }
        double serial = epoch.daysTo(d);
        if (!m.hasCaptured(4)) {
            return std::make_pair(serial, 1);
        }
        if (m.captured(4).toInt() > 23 || m.captured(5).toInt() > 59 || m.captured(6).toInt() > 59) {
            return std::nullopt;
        }
        serial += fraction(m.captured(4), m.captured(5), m.captured(6), m.captured(7));
        return std::make_pair(serial, 2);
    }
    if (const auto m = timeOnly.match(iso); m.hasMatch()) {
        if (m.captured(1).toInt() > 23 || m.captured(2).toInt() > 59 || m.captured(3).toInt() > 59) {
            return std::nullopt;
        }
        return std::make_pair(fraction(m.captured(1), m.captured(2), m.captured(3), m.captured(4)), 3);
    }
    return std::nullopt;
}

QString serialToIso(double serial, int style)
{
    static const QDate epoch(1899, 12, 30);
    qint64 days = qint64(std::floor(serial));
    qint64 ms = std::llround((serial - double(days)) * 86400000.0);
    if (ms >= 86400000) {
        ++days;
        ms -= 86400000;
    }
    const QTime time = QTime(0, 0).addMSecs(int(ms));
    QString t = time.toString(time.msec() ? QStringLiteral("HH:mm:ss.zzz") : QStringLiteral("HH:mm:ss"));
    while (time.msec() && t.endsWith(u'0')) {
        t.chop(1);
    }
    if (style == 3 && days == 0) {
        return t;
    }
    const QString date = epoch.addDays(days).toString(QStringLiteral("yyyy-MM-dd"));
    if (style == 1 && ms == 0) {
        return date;
    }
    return date + u' ' + t;
}

QStringList xlsxSheets(const QString &path, QString *error)
{
    Xlsx x(path);
    QString e;
    if (!x.open(&e)) {
        if (error) {
            *error = e;
        }
        return {};
    }
    return x.sheetNames();
}

bool readXlsx(const QString &path, const ReadOptions &options, const DataReader::BlockHandler &onBlock, QString *error)
{
    Xlsx x(path);
    QString e;
    if (!x.open(&e)) {
        *error = e;
        return false;
    }
    const QString sheet = x.sheetPath(options.sheet, &e);
    if (sheet.isEmpty() || !x.loadStrings(&e)) {
        *error = e;
        return false;
    }
    x.loadStyles();
    const DataRows &range = options.rows;
    auto inData = [&](qint64 r) {
        return r != range.fieldNameRow && r >= std::max(1, range.firstDataRow) && (range.lastDataRow <= 0 || r <= range.lastDataRow);
    };
    auto isEmpty = [](const QVariantList &cells) {
        return std::all_of(cells.cbegin(), cells.cend(), [](const QVariant &v) {
            return !v.isValid() || v.isNull() || (v.typeId() == QMetaType::QString && v.toString().isEmpty());
        });
    };
    QStringList fields;
    bool haveFields = false;
    if (range.fieldNameRow <= 0) {
        // Senza riga dei nomi: tante colonne quante ne usano i dati.
        int columns = 0;
        if (!x.readSheet(
                sheet,
                [&](qint64 r, QVariantList &&cells, qint64, qint64) {
                    if (range.lastDataRow > 0 && r > range.lastDataRow) {
                        return false;
                    }
                    if (inData(r) && !isEmpty(cells)) {
                        columns = std::max(columns, int(cells.size()));
                    }
                    return true;
                },
                &e)) {
            *error = e;
            return false;
        }
        for (int c = 1; c <= columns; ++c) {
            fields.append(columnName(c));
        }
        haveFields = true;
    }
    QList<QVariantList> block;
    bool stopped = false;
    qint64 lastPos = 0;
    const bool ok = x.readSheet(
        sheet,
        [&](qint64 r, QVariantList &&cells, qint64 pos, qint64 total) {
            lastPos = total > 0 ? QFileInfo(path).size() * pos / total : 0;
            if (r == range.fieldNameRow) {
                int last = int(cells.size());
                while (last > 0 && cells.at(last - 1).toString().isEmpty()) {
                    --last;
                }
                fields.clear();
                for (int c = 0; c < last; ++c) {
                    const QString name = cells.at(c).toString().trimmed();
                    fields.append(name.isEmpty() ? columnName(c + 1) : name);
                }
                haveFields = true;
                return true;
            }
            if (range.lastDataRow > 0 && r > range.lastDataRow) {
                return false;
            }
            if (!inData(r) || isEmpty(cells)) {
                return true;
            }
            if (!haveFields) {
                for (int c = 1; c <= cells.size(); ++c) {
                    fields.append(columnName(c));
                }
                haveFields = true;
            }
            cells.resize(fields.size());
            block.append(std::move(cells));
            if (block.size() >= kBlockRows) {
                if (!onBlock(fields, std::move(block), lastPos)) {
                    stopped = true;
                    return false;
                }
                block.clear();
            }
            return true;
        },
        &e);
    if (!ok) {
        *error = e;
        return false;
    }
    if (!stopped) {
        onBlock(fields, std::move(block), QFileInfo(path).size());
    }
    return true;
}

XlsxWriter::XlsxWriter(const QString &path, const QString &sheetName)
    : m_path(path)
    , m_tmpPath(path + QStringLiteral(".sqlnav-part"))
    , m_sheetName(sheetName)
{
}

XlsxWriter::~XlsxWriter()
{
    if (m_open) {
        cancel();
    }
}

bool XlsxWriter::open(QString *error)
{
    QFile::remove(m_tmpPath);
    m_zip = std::make_unique<KZip>(m_tmpPath);
    if (!m_zip->open(QIODevice::WriteOnly)) {
        *error = i18n("Cannot write %1.", m_path);
        m_zip.reset();
        return false;
    }
    m_open = true;
    // Nome del foglio: al massimo 31 caratteri, senza []:*?/\.
    QString sheet = m_sheetName;
    sheet.replace(QRegularExpression(QStringLiteral("[\\[\\]:*?/\\\\]")), QStringLiteral("_"));
    sheet = sheet.left(31).trimmed();
    if (sheet.isEmpty()) {
        sheet = QStringLiteral("Sheet1");
    }
    const QByteArray head = "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n";
    const QByteArray main = "http://schemas.openxmlformats.org/spreadsheetml/2006/main";
    const QByteArray rel = "http://schemas.openxmlformats.org/officeDocument/2006/relationships";
    const QByteArray pkgRel = "http://schemas.openxmlformats.org/package/2006/relationships";
    auto put = [this](const QString &name, const QByteArray &data) {
        return m_zip->writeFile(name, data);
    };
    bool ok = put(QStringLiteral("[Content_Types].xml"),
                               head
                                   + "<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">"
                                     "<Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/>"
                                     "<Default Extension=\"xml\" ContentType=\"application/xml\"/>"
                                     "<Override PartName=\"/xl/workbook.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.sheet.main+xml\"/>"
                                     "<Override PartName=\"/xl/worksheets/sheet1.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.worksheet+xml\"/>"
                                     "<Override PartName=\"/xl/styles.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.styles+xml\"/>"
                                     "</Types>");
    ok = ok
        && put(QStringLiteral("_rels/.rels"),
                            head + "<Relationships xmlns=\"" + pkgRel + "\"><Relationship Id=\"rId1\" Type=\"" + rel
                                + "/officeDocument\" Target=\"xl/workbook.xml\"/></Relationships>");
    ok = ok
        && put(QStringLiteral("xl/workbook.xml"),
                            head + "<workbook xmlns=\"" + main + "\" xmlns:r=\"" + rel + "\"><sheets><sheet name=\"" + xmlEscape(xmlSafe(sheet)).toUtf8()
                                + "\" sheetId=\"1\" r:id=\"rId1\"/></sheets></workbook>");
    ok = ok
        && put(QStringLiteral("xl/_rels/workbook.xml.rels"),
                            head + "<Relationships xmlns=\"" + pkgRel + "\"><Relationship Id=\"rId1\" Type=\"" + rel
                                + "/worksheet\" Target=\"worksheets/sheet1.xml\"/><Relationship Id=\"rId2\" Type=\"" + rel
                                + "/styles\" Target=\"styles.xml\"/></Relationships>");
    ok = ok
        && put(QStringLiteral("xl/styles.xml"),
                            head + "<styleSheet xmlns=\"" + main
                                + "\"><numFmts count=\"3\"><numFmt numFmtId=\"164\" formatCode=\"yyyy-mm-dd\"/>"
                                  "<numFmt numFmtId=\"165\" formatCode=\"yyyy-mm-dd hh:mm:ss\"/><numFmt numFmtId=\"166\" formatCode=\"hh:mm:ss\"/></numFmts>"
                                  "<fonts count=\"1\"><font><sz val=\"11\"/><name val=\"Calibri\"/></font></fonts>"
                                  "<fills count=\"2\"><fill><patternFill patternType=\"none\"/></fill><fill><patternFill patternType=\"gray125\"/></fill></fills>"
                                  "<borders count=\"1\"><border><left/><right/><top/><bottom/><diagonal/></border></borders>"
                                  "<cellStyleXfs count=\"1\"><xf numFmtId=\"0\" fontId=\"0\" fillId=\"0\" borderId=\"0\"/></cellStyleXfs>"
                                  "<cellXfs count=\"4\"><xf numFmtId=\"0\" fontId=\"0\" fillId=\"0\" borderId=\"0\" xfId=\"0\"/>"
                                  "<xf numFmtId=\"164\" fontId=\"0\" fillId=\"0\" borderId=\"0\" xfId=\"0\" applyNumberFormat=\"1\"/>"
                                  "<xf numFmtId=\"165\" fontId=\"0\" fillId=\"0\" borderId=\"0\" xfId=\"0\" applyNumberFormat=\"1\"/>"
                                  "<xf numFmtId=\"166\" fontId=\"0\" fillId=\"0\" borderId=\"0\" xfId=\"0\" applyNumberFormat=\"1\"/></cellXfs>"
                                  "<cellStyles count=\"1\"><cellStyle name=\"Normal\" xfId=\"0\" builtinId=\"0\"/></cellStyles></styleSheet>");
    ok = ok && m_zip->prepareWriting(QStringLiteral("xl/worksheets/sheet1.xml"), QString(), QString(), 0);
    if (!ok) {
        *error = i18n("Cannot write %1.", m_path);
        cancel();
        return false;
    }
    write(QString::fromUtf8(head) + QStringLiteral("<worksheet xmlns=\"") + QString::fromUtf8(main) + QStringLiteral("\"><sheetData>"));
    return true;
}

void XlsxWriter::write(const QString &xml)
{
    m_buffer += xml.toUtf8();
    if (m_buffer.size() >= 256 * 1024) {
        flush();
    }
}

void XlsxWriter::flush()
{
    if (m_buffer.isEmpty() || !m_zip) {
        return;
    }
    m_ok = m_ok && m_zip->writeData(m_buffer.constData(), m_buffer.size());
    m_entrySize += m_buffer.size();
    m_bytes += m_buffer.size();
    m_buffer.clear();
}

QString XlsxWriter::cellRef() const
{
    return columnName(m_column) + QString::number(m_row);
}

void XlsxWriter::beginRow()
{
    ++m_row;
    m_column = 0;
    write(QStringLiteral("<row r=\"%1\">").arg(m_row));
}

void XlsxWriter::emptyCell()
{
    ++m_column;
}

void XlsxWriter::numberCell(const QString &number)
{
    ++m_column;
    write(QStringLiteral("<c r=\"%1\"><v>%2</v></c>").arg(cellRef(), number));
}

void XlsxWriter::boolCell(bool value)
{
    ++m_column;
    write(QStringLiteral("<c r=\"%1\" t=\"b\"><v>%2</v></c>").arg(cellRef(), value ? QStringLiteral("1") : QStringLiteral("0")));
}

bool XlsxWriter::textCell(const QString &text)
{
    ++m_column;
    if (text.size() > 32767) {
        return false;
    }
    write(QStringLiteral("<c r=\"%1\" t=\"inlineStr\"><is><t xml:space=\"preserve\">%2</t></is></c>").arg(cellRef(), xmlEscape(xmlSafe(text))));
    return true;
}

void XlsxWriter::serialCell(double serial, int style)
{
    ++m_column;
    write(QStringLiteral("<c r=\"%1\" s=\"%2\"><v>%3</v></c>").arg(cellRef()).arg(style).arg(QString::number(serial, 'g', 17)));
}

void XlsxWriter::endRow()
{
    write(QStringLiteral("</row>"));
}

bool XlsxWriter::commit(QString *error)
{
    write(QStringLiteral("</sheetData></worksheet>"));
    flush();
    bool ok = m_ok && m_zip->finishWriting(m_entrySize);
    ok = m_zip->close() && ok;
    m_zip.reset();
    m_open = false;
    if (ok) {
        std::error_code ec;
        std::filesystem::rename(QFile::encodeName(m_tmpPath).toStdString(), QFile::encodeName(m_path).toStdString(), ec);
        ok = !ec;
    }
    if (!ok) {
        QFile::remove(m_tmpPath);
        *error = i18n("Cannot write %1.", m_path);
    }
    return ok;
}

void XlsxWriter::cancel()
{
    if (m_zip) {
        m_zip->close();
        m_zip.reset();
    }
    m_open = false;
    QFile::remove(m_tmpPath);
}

} // namespace SQLNav::Core::DataFiles
