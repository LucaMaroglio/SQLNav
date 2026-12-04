// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

// Export e import di dati (CSV, JSON, SQL). Sui server si scrive solo nel
// database sqlnav_dx (MySQL/MariaDB) o nello schema sqlnav_dx di sqlnav_test
// (PostgreSQL), creati ed eliminati dal test.

#include "core/connection/session.h"
#include "core/driver/connection.h"
#include "core/transfer/dataexport.h"
#include "core/transfer/datafiles.h"
#include "core/transfer/dataimport.h"
#include "testenv.h"

#include <KZip>

#include <QFile>
#include <QTemporaryDir>
#include <QTest>

using namespace SQLNav::Core;

Q_DECLARE_METATYPE(SQLNav::Core::Engine)

namespace
{
const QString kScratch = QStringLiteral("sqlnav_dx");

std::unique_ptr<Connection> connectTo(Engine engine, const QString &database, bool root = false, const QString &sqliteFile = QString())
{
    ConnectionProfile p = TestEnv::profile(engine);
    p.initialDatabase = database;
    Secrets secrets;
    secrets.password = TestEnv::password();
    if (root) {
        p.user = QStringLiteral("root");
        secrets.password = TestEnv::env("SQLNAV_TEST_ROOT_PASSWORD", QStringLiteral("sqlnav_root_pw"));
    }
    if (engine == Engine::SQLite) {
        p.sqliteFile = sqliteFile;
    }
    ConnectParams params = Session::makeParams(p, secrets);
    params.sqliteCreate = true;
    auto c = createConnection(engine);
    DbError e;
    if (!c->open(params, &e)) {
        qWarning("connessione %s/%s: %s", qPrintable(engineId(engine)), qPrintable(database), qPrintable(e.message));
        return nullptr;
    }
    return c;
}

bool exec(Connection *c, const QString &sql)
{
    DbError e;
    if (!c->execute(sql, nullptr, &e)) {
        qWarning("%s: %s", qPrintable(sql.left(300)), qPrintable(e.message));
        return false;
    }
    return true;
}

QStringList rows(Connection *c, const QString &sql)
{
    QueryResult r;
    DbError e;
    if (!c->execute(sql, &r, &e)) {
        qWarning("%s: %s", qPrintable(sql), qPrintable(e.message));
        return {};
    }
    QStringList out;
    for (const QVariantList &row : std::as_const(r.rows)) {
        QStringList cells;
        for (const QVariant &v : row) {
            cells.append(v.isNull() ? QStringLiteral("<NULL>") : v.toString());
        }
        out.append(cells.join(QLatin1Char('|')));
    }
    return out;
}

bool writeFile(const QString &path, const QByteArray &bytes)
{
    QFile f(path);
    return f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size();
}

QByteArray readFile(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

/// Campi e record letti da un file.
QStringList parsed(const QString &path, DataFormat format, const CsvOptions &csv, const DataRows &range = DataRows(), QStringList *fields = nullptr)
{
    QStringList names;
    QList<QVariantList> records;
    QString error;
    if (!DataReader::preview(path, format, csv, range, 1000, &names, &records, &error)) {
        qWarning("%s", qPrintable(error));
        return {QStringLiteral("ERRORE: ") + error};
    }
    if (fields) {
        *fields = names;
    }
    QStringList out;
    for (const QVariantList &r : std::as_const(records)) {
        QStringList cells;
        for (const QVariant &v : r) {
            cells.append(v.isNull() ? QStringLiteral("<NULL>") : v.toString());
        }
        out.append(cells.join(QLatin1Char('|')));
    }
    return out;
}

void addEngines()
{
    QTest::addColumn<Engine>("engine");
    QTest::newRow("sqlite") << Engine::SQLite;
    QTest::newRow("mariadb") << Engine::MariaDB;
    QTest::newRow("mysql") << Engine::MySQL;
    QTest::newRow("postgresql") << Engine::PostgreSQL;
}

/// Spazio di prova con la tabella "origine" (4 record) e la tabella vuota
/// "destinazione" con la stessa struttura.
std::unique_ptr<Connection> openScratch(Engine engine, const QTemporaryDir &dir)
{
    std::unique_ptr<Connection> c;
    QString ddl;
    QString t = QStringLiteral("TRUE");
    QString f = QStringLiteral("FALSE");
    switch (engine) {
    case Engine::SQLite:
        c = connectTo(engine, QString(), false, dir.filePath(QStringLiteral("dx.sqlite")));
        ddl = QStringLiteral("(id INTEGER PRIMARY KEY, nome TEXT, nota TEXT, importo NUMERIC(10,2), giorno DATE, attivo BOOLEAN)");
        t = QStringLiteral("1");
        f = QStringLiteral("0");
        break;
    case Engine::PostgreSQL:
        c = connectTo(engine, QStringLiteral("sqlnav_test"));
        if (!c || !exec(c.get(), QStringLiteral("DROP SCHEMA IF EXISTS sqlnav_dx CASCADE; CREATE SCHEMA sqlnav_dx; SET search_path TO sqlnav_dx"))) {
            return nullptr;
        }
        ddl = QStringLiteral("(id integer PRIMARY KEY, nome varchar(50), nota text, importo numeric(10,2), giorno date, attivo boolean)");
        break;
    default:
        c = connectTo(engine, QString(), true);
        if (!c
            || !exec(c.get(),
                     QStringLiteral("DROP DATABASE IF EXISTS sqlnav_dx; CREATE DATABASE sqlnav_dx CHARACTER SET utf8mb4 COLLATE utf8mb4_unicode_ci; USE sqlnav_dx"))) {
            return nullptr;
        }
        ddl = QStringLiteral("(id INT PRIMARY KEY, nome VARCHAR(50), nota TEXT, importo DECIMAL(10,2), giorno DATE, attivo TINYINT(1)) ENGINE=InnoDB");
        t = QStringLiteral("1");
        f = QStringLiteral("0");
        break;
    }
    if (!c) {
        return nullptr;
    }
    const QString esc = engine == Engine::PostgreSQL || engine == Engine::SQLite ? QStringLiteral("'testo con \"virgolette\", virgola' || char(10) || 'e a capo'")
                                                                                    : QStringLiteral("'testo con \"virgolette\", virgola\\ne a capo'");
    QString nl = esc;
    if (engine == Engine::PostgreSQL) {
        nl = QStringLiteral("E'testo con \"virgolette\", virgola\\ne a capo'");
    }
    const QString tab = engine == Engine::PostgreSQL ? QStringLiteral("E'tab\\tqui'") : engine == Engine::SQLite ? QStringLiteral("'tab' || char(9) || 'qui'") : QStringLiteral("'tab\\tqui'");
    for (const QString &name : {QStringLiteral("origine"), QStringLiteral("destinazione")}) {
        if (!exec(c.get(), QStringLiteral("CREATE TABLE %1 %2").arg(name, ddl))) {
            return nullptr;
        }
    }
    const QString insert = QStringLiteral(
                               "INSERT INTO origine VALUES (1, 'Rossi', %1, 12.50, '2026-12-04', %3), (2, 'Bianchi; Verdi', '', 0, NULL, %4), "
                               "(3, ' spazi ', NULL, -3.25, '1999-01-31', NULL), (4, 'Ünïcødé €', %2, 1000000.99, '2026-02-28', %3)")
                               .arg(nl, tab, t, f);
    if (!exec(c.get(), insert)) {
        return nullptr;
    }
    return c;
}

void dropScratch(Connection *c)
{
    if (c->engine() == Engine::PostgreSQL) {
        exec(c, QStringLiteral("DROP SCHEMA IF EXISTS sqlnav_dx CASCADE"));
    } else if (c->engine() != Engine::SQLite) {
        exec(c, QStringLiteral("DROP DATABASE IF EXISTS sqlnav_dx"));
    }
}

ObjectRef tableRef(Engine engine, const QString &name)
{
    ObjectRef r;
    r.kind = ObjectKind::Table;
    r.name = name;
    switch (engine) {
    case Engine::SQLite:
        r.database = QStringLiteral("main");
        break;
    case Engine::PostgreSQL:
        r.database = QStringLiteral("sqlnav_test");
        r.schema = kScratch;
        break;
    default:
        r.database = kScratch;
        break;
    }
    return r;
}

const QString kSelect = QStringLiteral("SELECT id, nome, nota, importo, giorno, attivo FROM %1 ORDER BY id");
} // namespace

class DataTransferTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void csvField()
    {
        CsvOptions o;
        QCOMPARE(DataExporter::csvField(QStringLiteral("abc"), o), QStringLiteral("abc"));
        QCOMPARE(DataExporter::csvField(QStringLiteral("a,b"), o), QStringLiteral("\"a,b\""));
        QCOMPARE(DataExporter::csvField(QStringLiteral("di \"lui\""), o), QStringLiteral("\"di \"\"lui\"\"\""));
        QCOMPARE(DataExporter::csvField(QStringLiteral("a\nb"), o), QStringLiteral("\"a\nb\""));
        QCOMPARE(DataExporter::csvField(QString(), o), QStringLiteral("\"\"")); // stringa vuota ≠ NULL
        QCOMPARE(DataExporter::csvField(QStringLiteral(" x"), o), QStringLiteral("\" x\""));
        o.delimiter = QLatin1Char(';');
        QCOMPARE(DataExporter::csvField(QStringLiteral("a,b"), o), QStringLiteral("a,b"));
        o.nullText = QStringLiteral("NULL");
        QCOMPARE(DataExporter::csvField(QStringLiteral("NULL"), o), QStringLiteral("\"NULL\""));
        o.quoteAll = true;
        QCOMPARE(DataExporter::csvField(QStringLiteral("x"), o), QStringLiteral("\"x\""));
        QCOMPARE(DataExporter::jsonString(QStringLiteral("a\"b\\c\nd\te\x01")), QStringLiteral("\"a\\\"b\\\\c\\nd\\te\\u0001\""));
    }

    void valueFormat()
    {
        ValueFormat f;
        f.dateOrder = DateOrder::DMY;
        f.dateDelimiter = QStringLiteral("/");
        f.timeDelimiter = QStringLiteral(".");
        QCOMPARE(f.formatTemporal(QStringLiteral("2026-09-04")), QStringLiteral("04/09/2026"));
        QCOMPARE(f.formatTemporal(QStringLiteral("2026-09-04 10:30:05.5+01")), QStringLiteral("04/09/2026 10.30.05.5+01"));
        QCOMPARE(f.formatTemporal(QStringLiteral("10:30:05")), QStringLiteral("10.30.05"));
        QCOMPARE(f.formatTemporal(QStringLiteral("non è una data")), QStringLiteral("non è una data"));
        f.zeroPaddingDate = false;
        QCOMPARE(f.formatTemporal(QStringLiteral("2026-09-04")), QStringLiteral("4/9/2026"));
        f.dateOrder = DateOrder::MDY;
        QCOMPARE(f.formatTemporal(QStringLiteral("2026-09-04")), QStringLiteral("9/4/2026"));

        // Lettura.
        f.dateOrder = DateOrder::DMY;
        QCOMPARE(f.parseTemporal(QStringLiteral("4/9/2026")), QStringLiteral("2026-09-04"));
        QCOMPARE(f.parseTemporal(QStringLiteral("04/09/2026 7.05")), QStringLiteral("2026-09-04 07:05:00"));
        QCOMPARE(f.parseTemporal(QStringLiteral("04/09/2026 7.05.09,25")), QStringLiteral("2026-09-04 07:05:09.25"));
        QCOMPARE(f.parseTemporal(QStringLiteral("10.30")), QStringLiteral("10:30:00"));
        QCOMPARE(f.parseTemporal(QStringLiteral("2026-09-04")), QStringLiteral("2026-09-04")); // non corrisponde: invariato
        f.fourDigitYears = false;
        QCOMPARE(f.parseTemporal(QStringLiteral("4/9/26")), QStringLiteral("2026-09-04"));
        QCOMPARE(f.parseTemporal(QStringLiteral("4/9/85")), QStringLiteral("1985-09-04"));
        f.dateOrder = DateOrder::MDY;
        QCOMPARE(f.parseTemporal(QStringLiteral("9/4/26")), QStringLiteral("2026-09-04"));

        ValueFormat n;
        n.decimalSymbol = QStringLiteral(",");
        n.thousandSeparator = QStringLiteral(".");
        QCOMPARE(n.parseNumber(QStringLiteral(" 1.234.567,89 ")), QStringLiteral("1234567.89"));
        QCOMPARE(n.parseNumber(QStringLiteral("-3,5")), QStringLiteral("-3.5"));
        QCOMPARE(ValueFormat().parseNumber(QStringLiteral("12.5")), QStringLiteral("12.5"));
    }

    void readCsv()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("a.csv"));
        // BOM, \r\n, campo su due righe, virgolette raddoppiate, NULL e "".
        QVERIFY(writeFile(path, "\xEF\xBB\xBFid,nome,nota\r\n1,\"Rossi, Mario\",\"riga 1\r\nriga 2\"\r\n2,\"di \"\"lui\"\"\",\r\n3,\"\",x\r\n\r\n4\r\n"));
        QStringList fields;
        QCOMPARE(parsed(path, DataFormat::Csv, CsvOptions(), DataRows(), &fields),
                 (QStringList{QStringLiteral("1|Rossi, Mario|riga 1\r\nriga 2"),
                              QStringLiteral("2|di \"lui\"|<NULL>"),
                              QStringLiteral("3||x"),
                              QStringLiteral("4|<NULL>|<NULL>")}));
        QCOMPARE(fields, (QStringList{QStringLiteral("id"), QStringLiteral("nome"), QStringLiteral("nota")}));

        // Punto e virgola, senza riga dei nomi, righe iniziali saltate, \r da solo, NULL esplicito.
        QVERIFY(writeFile(path, "titolo\rcommento\r1;NULL;;fine\r2;'a;b';'it''s';\r3;x;y;z\r"));
        CsvOptions o;
        o.delimiter = QLatin1Char(';');
        o.quote = QLatin1Char('\'');
        o.nullText = QStringLiteral("NULL");
        DataRows range;
        range.fieldNameRow = 0;
        range.firstDataRow = 3;
        range.lastDataRow = 4;
        QCOMPARE(parsed(path, DataFormat::Csv, o, range, &fields), (QStringList{QStringLiteral("1|<NULL>||fine"), QStringLiteral("2|a;b|it's|")}));
        QCOMPARE(fields, (QStringList{QStringLiteral("1"), QStringLiteral("2"), QStringLiteral("3"), QStringLiteral("4")}));
        // Riga dei nomi dopo un titolo.
        range.fieldNameRow = 2;
        range.lastDataRow = 0;
        QCOMPARE(parsed(path, DataFormat::Csv, o, range, &fields).size(), 3);
        QCOMPARE(fields.first(), QStringLiteral("commento"));

        // Latin-1.
        QVERIFY(writeFile(path, "nome\ncaf\xE9\n"));
        o = CsvOptions();
        o.encoding = QStringLiteral("ISO-8859-1");
        QCOMPARE(parsed(path, DataFormat::Csv, o), QStringList{QStringLiteral("café")});
        o.encoding = QStringLiteral("UTF-8");
        QVERIFY(parsed(path, DataFormat::Csv, o).value(0).startsWith(QLatin1String("ERRORE")));

        // Più blocchi (oltre i 1000 record per blocco).
        QByteArray big = "n\n";
        for (int i = 0; i < 2500; ++i) {
            big += QByteArray::number(i) + '\n';
        }
        QVERIFY(writeFile(path, big));
        qint64 count = 0;
        QString error;
        QVERIFY(DataReader::read(
            path,
            DataFormat::Csv,
            CsvOptions(),
            DataRows(),
            [&count](const QStringList &, QList<QVariantList> &&block, qint64) {
                count += block.size();
                return true;
            },
            &error));
        QCOMPARE(count, 2500);
    }

    void readJson()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("a.json"));
        QVERIFY(writeFile(path, R"([{"id": 1, "nome": "Rossi", "tag": ["a", "b"]}, {"id": 2.5, "attivo": true, "nome": null}])"));
        QStringList fields;
        QCOMPARE(parsed(path, DataFormat::Json, CsvOptions(), DataRows(), &fields),
                 (QStringList{QStringLiteral("1|<NULL>|Rossi|[\"a\",\"b\"]"), QStringLiteral("2.5|true|<NULL>|<NULL>")}));
        // "attivo" segue "id" nel secondo oggetto.
        QCOMPARE(fields, (QStringList{QStringLiteral("id"), QStringLiteral("attivo"), QStringLiteral("nome"), QStringLiteral("tag")}));
        // Ordine delle chiavi del file, anche negli oggetti annidati; escape.
        QVERIFY(writeFile(path, "[{\"zeta\": 1, \"alfa\": {\"b\": 1, \"a\": [true, null, 1.50]}, \"m\\u00e9\": \"a\\\"b\\n\\ud83d\\ude00\"}, {\"beta\": 9007199254740993123}]"));
        QCOMPARE(parsed(path, DataFormat::Json, CsvOptions(), DataRows(), &fields),
                 (QStringList{QStringLiteral("1|{\"b\":1,\"a\":[true,null,1.50]}|a\"b\n😀|<NULL>"), QStringLiteral("<NULL>|<NULL>|<NULL>|9007199254740993123")}));
        QCOMPARE(fields, (QStringList{QStringLiteral("zeta"), QStringLiteral("alfa"), QStringLiteral("mé"), QStringLiteral("beta")}));
        // Campi omessi in qualche oggetto: restano nella posizione del file.
        QVERIFY(writeFile(path, "[{\"id\": 1, \"z\": 1}, {\"id\": 2, \"m\": 2, \"z\": 2}, {\"a\": 3, \"id\": 3}, {\"q\": 4}]"));
        QCOMPARE(parsed(path, DataFormat::Json, CsvOptions(), DataRows(), &fields).size(), 4);
        QCOMPARE(fields, (QStringList{QStringLiteral("a"), QStringLiteral("id"), QStringLiteral("m"), QStringLiteral("z"), QStringLiteral("q")}));
        // JSON Lines.
        QVERIFY(writeFile(path, "{\"a\": 1}\n\n{\"a\": 2, \"b\": \"x\"}\n"));
        QCOMPARE(parsed(path, DataFormat::Json, CsvOptions()), (QStringList{QStringLiteral("1|<NULL>"), QStringLiteral("2|x")}));
        QVERIFY(writeFile(path, "{\"a\": 1}\n{rotto\n"));
        QVERIFY(parsed(path, DataFormat::Json, CsvOptions()).value(0).contains(QLatin1String("line 2")));
        QVERIFY(writeFile(path, "[1, 2]"));
        QVERIFY(parsed(path, DataFormat::Json, CsvOptions()).value(0).startsWith(QLatin1String("ERRORE")));
    }

    void xmlNames()
    {
        using namespace DataFiles;
        QCOMPARE(encodeXmlName(QStringLiteral("nome")), QStringLiteral("nome"));
        QCOMPARE(encodeXmlName(QStringLiteral("1 a:b")), QStringLiteral("_x0031__x0020_a_x003A_b"));
        QCOMPARE(encodeXmlName(QStringLiteral("_x0041_")), QStringLiteral("_x005F_x0041_"));
        for (const QString &n : {QStringLiteral("1 a:b"), QStringLiteral("_x0041_"), QStringLiteral("città"), QString(), QStringLiteral("a-b.c")}) {
            QCOMPARE(decodeXmlName(encodeXmlName(n)), n.isEmpty() ? QStringLiteral("_") : n);
        }
        QCOMPARE(xmlSafe(QStringLiteral("a\x01" "b\tc")), QStringLiteral("a\uFFFDb\tc"));

        // Date di Excel.
        QCOMPARE(isoToSerial(QStringLiteral("2026-12-04"))->first, 46360.0);
        QCOMPARE(isoToSerial(QStringLiteral("2026-12-04"))->second, 1);
        QCOMPARE(isoToSerial(QStringLiteral("2026-12-04 12:00:00"))->first, 46360.5);
        QCOMPARE(isoToSerial(QStringLiteral("06:00"))->first, 0.25);
        QVERIFY(!isoToSerial(QStringLiteral("1899-01-01")));
        QVERIFY(!isoToSerial(QStringLiteral("2026-12-04 10:30:00+01")));
        QCOMPARE(serialToIso(46360, 1), QStringLiteral("2026-12-04"));
        QCOMPARE(serialToIso(46360.5, 2), QStringLiteral("2026-12-04 12:00:00"));
        QCOMPARE(serialToIso(0.25, 3), QStringLiteral("06:00:00"));
        QCOMPARE(serialToIso(isoToSerial(QStringLiteral("2026-02-28 23:59:59.25"))->first, 2), QStringLiteral("2026-02-28 23:59:59.25"));
    }

    void readXml()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("a.xml"));
        // Figli della radice; campi nell'ordine; NULL assente o xsi:nil; vuoto; annidati.
        QVERIFY(writeFile(path,
                          "<?xml version=\"1.0\" encoding=\"ISO-8859-1\"?>\n<RECORDS xmlns:xsi=\"http://www.w3.org/2001/XMLSchema-instance\">\n"
                          "<RECORD id=\"7\"><zeta>1</zeta><alfa>caf\xE9 &amp; &lt;b&gt;</alfa><_x0031__x0020_a/></RECORD>\n"
                          "<RECORD><alfa xsi:nil=\"true\"/><nuovo><x>a</x><y>b</y></nuovo><zeta> 2 </zeta></RECORD>\n"
                          "</RECORDS>\n"));
        QStringList fields;
        ReadOptions o;
        o.format = DataFormat::Xml;
        QStringList names;
        QList<QVariantList> records;
        QString error;
        QVERIFY2(DataReader::preview(path, o, 100, &names, &records, &error), qPrintable(error));
        // "nuovo" compare nel secondo record dopo "alfa": va subito dopo.
        QCOMPARE(names, (QStringList{QStringLiteral("zeta"), QStringLiteral("alfa"), QStringLiteral("nuovo"), QStringLiteral("1 a")}));
        QCOMPARE(records.size(), 2);
        QCOMPARE(records.at(0).at(1).toString(), QStringLiteral("café & <b>"));
        QCOMPARE(records.at(0).at(3).toString(), QString());
        QVERIFY(!records.at(0).at(3).isNull() && records.at(0).at(2).isNull());
        QVERIFY(records.at(1).at(1).isNull());
        QCOMPARE(records.at(1).at(2).toString(), QStringLiteral("ab"));
        QCOMPARE(records.at(1).at(0).toString(), QStringLiteral(" 2 "));
        // Elemento del record scelto, con gli attributi come campi.
        o.xmlRowTag = QStringLiteral("RECORD");
        o.xmlAttributes = true;
        QVERIFY2(DataReader::preview(path, o, 100, &names, &records, &error), qPrintable(error));
        QCOMPARE(names.first(), QStringLiteral("id"));
        QCOMPARE(records.at(0).at(0).toString(), QStringLiteral("7"));
        // Record annidati più in profondità.
        QVERIFY(writeFile(path, "<db><t><riga><a>1</a></riga><riga><a>2</a></riga></t></db>"));
        o.xmlRowTag = QStringLiteral("riga");
        QVERIFY2(DataReader::preview(path, o, 100, &names, &records, &error), qPrintable(error));
        QCOMPARE(records.size(), 2);
        QVERIFY(writeFile(path, "<a><b>1</b>"));
        QVERIFY(!DataReader::preview(path, o, 100, &names, &records, &error));
        QVERIFY2(error.contains(QLatin1String("line 1")), qPrintable(error));
    }

    void readXlsx()
    {
        // File come quelli di Excel: testi condivisi (anche a più parti), stili
        // di data, booleani, errori, formule, celle saltate, righe vuote.
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("esterno.xlsx"));
        {
            KZip zip(path);
            QVERIFY(zip.open(QIODevice::WriteOnly));
            zip.writeFile(QStringLiteral("_rels/.rels"),
                          "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\"><Relationship Id=\"r1\" "
                          "Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument\" Target=\"/xl/workbook.xml\"/></Relationships>");
            zip.writeFile(QStringLiteral("xl/workbook.xml"),
                          "<workbook xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\" xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\">"
                          "<sheets><sheet name=\"Note\" sheetId=\"2\" r:id=\"rId9\"/><sheet name=\"Dati\" sheetId=\"1\" r:id=\"rId1\"/></sheets></workbook>");
            zip.writeFile(QStringLiteral("xl/_rels/workbook.xml.rels"),
                          "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
                          "<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/worksheet\" Target=\"worksheets/dati.xml\"/>"
                          "<Relationship Id=\"rId9\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/worksheet\" Target=\"worksheets/note.xml\"/>"
                          "<Relationship Id=\"rId3\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/sharedStrings\" Target=\"testi.xml\"/>"
                          "<Relationship Id=\"rId4\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/styles\" Target=\"stili.xml\"/></Relationships>");
            zip.writeFile(QStringLiteral("xl/testi.xml"),
                          "<sst xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\"><si><t>codice</t></si><si><t>quando</t></si>"
                          "<si><r><t>val</t></r><r><t xml:space=\"preserve\">ore </t></r><rPh><t>X</t></rPh></si><si><t>ok</t></si><si><t>A1</t></si></sst>");
            zip.writeFile(QStringLiteral("xl/stili.xml"),
                          "<styleSheet xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\"><numFmts><numFmt numFmtId=\"170\" formatCode=\"[$-410]dd/mm/yyyy\\ hh:mm\"/>"
                          "<numFmt numFmtId=\"171\" formatCode=\"#,##0.00\\ &quot;€&quot;\"/></numFmts>"
                          "<cellXfs><xf numFmtId=\"0\"/><xf numFmtId=\"14\"/><xf numFmtId=\"170\"/><xf numFmtId=\"171\"/></cellXfs></styleSheet>");
            zip.writeFile(QStringLiteral("xl/worksheets/note.xml"), "<worksheet xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\"><sheetData/></worksheet>");
            zip.writeFile(QStringLiteral("xl/worksheets/dati.xml"),
                          "<worksheet xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\"><sheetData>"
                          "<row r=\"1\"><c r=\"A1\" t=\"s\"><v>0</v></c><c r=\"B1\" t=\"s\"><v>1</v></c><c r=\"D1\" t=\"s\"><v>2</v></c><c r=\"E1\" t=\"s\"><v>3</v></c></row>"
                          "<row r=\"2\"><c r=\"A2\" t=\"s\"><v>4</v></c><c r=\"B2\" s=\"1\"><v>46360</v></c><c r=\"C2\"><v>0.1</v></c>"
                          "<c r=\"D2\" s=\"3\"><v>1234.5</v></c><c r=\"E2\" t=\"b\"><v>1</v></c><c r=\"F2\"><v>99</v></c></row>"
                          "<row r=\"4\"><c r=\"A4\" t=\"inlineStr\"><is><t>B2</t></is></c><c r=\"B4\" s=\"2\"><v>46360.75</v></c>"
                          "<c r=\"D4\" t=\"e\"><v>#DIV/0!</v></c><c r=\"E4\" t=\"str\"><f>A4&amp;\"x\"</f><v>B2x</v></c></row>"
                          "<row r=\"5\"><c r=\"A5\"><v>0.30000000000000004</v></c></row>"
                          "<row r=\"6\"/></sheetData></worksheet>");
            QVERIFY(zip.close());
        }
        QString error;
        QCOMPARE(DataReader::sheets(path, &error), (QStringList{QStringLiteral("Note"), QStringLiteral("Dati")}));
        ReadOptions o;
        o.format = DataFormat::Xlsx;
        o.sheet = QStringLiteral("Dati");
        QStringList fields;
        QList<QVariantList> records;
        QVERIFY2(DataReader::preview(path, o, 100, &fields, &records, &error), qPrintable(error));
        // Titolo vuoto in C: nome della colonna; F oltre i titoli: ignorata.
        QCOMPARE(fields, (QStringList{QStringLiteral("codice"), QStringLiteral("quando"), QStringLiteral("C"), QStringLiteral("valore"), QStringLiteral("ok")}));
        auto text = [](const QVariantList &r) {
            QStringList cells;
            for (const QVariant &v : r) {
                cells.append(v.isNull() ? QStringLiteral("<NULL>") : v.toString());
            }
            return cells.join(QLatin1Char('|'));
        };
        QCOMPARE(records.size(), 3);
        QCOMPARE(text(records.at(0)), QStringLiteral("A1|2026-12-04|0.1|1234.5|true"));
        QCOMPARE(text(records.at(1)), QStringLiteral("B2|2026-12-04 18:00:00|<NULL>|<NULL>|B2x"));
        QCOMPARE(text(records.at(2)), QStringLiteral("0.3|<NULL>|<NULL>|<NULL>|<NULL>"));
        // Senza titoli, righe 2–4: colonne A…F.
        o.rows.fieldNameRow = 0;
        o.rows.firstDataRow = 2;
        o.rows.lastDataRow = 4;
        QVERIFY2(DataReader::preview(path, o, 100, &fields, &records, &error), qPrintable(error));
        QCOMPARE(fields, (QStringList{QStringLiteral("A"), QStringLiteral("B"), QStringLiteral("C"), QStringLiteral("D"), QStringLiteral("E"), QStringLiteral("F")}));
        QCOMPARE(records.size(), 2);
        QCOMPARE(records.at(0).at(5).toString(), QStringLiteral("99"));
        o.sheet = QStringLiteral("Manca");
        QVERIFY(!DataReader::preview(path, o, 100, &fields, &records, &error));
        QVERIFY(writeFile(path, "non è uno zip"));
        QVERIFY(!DataReader::preview(path, o, 100, &fields, &records, &error));
    }

    void exportFormats()
    {
        QTemporaryDir dir;
        auto c = connectTo(Engine::SQLite, QString(), false, dir.filePath(QStringLiteral("f.sqlite")));
        QVERIFY(c);
        QVERIFY(exec(c.get(), QStringLiteral("CREATE TABLE t (id INTEGER, nome TEXT, dato BLOB, prezzo REAL)")));
        QVERIFY(exec(c.get(), QStringLiteral("INSERT INTO t VALUES (1, 'a,b', X'00FF', 1.5), (2, NULL, NULL, NULL), (3, '', NULL, 2)")));
        DataExportOptions o;
        o.table = tableRef(Engine::SQLite, QStringLiteral("t"));
        const QString path = dir.filePath(QStringLiteral("t.out"));
        DataExporter exporter;
        DataExportStatus st;
        QString fatal;

        QVERIFY2(exporter.run(c.get(), o, path, nullptr, &st, &fatal), qPrintable(fatal));
        QCOMPARE(st.rows, 3);
        QCOMPARE(readFile(path), QByteArray("id,nome,dato,prezzo\n1,\"a,b\",AP8=,1.5\n2,,,\n3,\"\",,2\n"));

        o.format = DataFormat::Json;
        o.columns = {QStringLiteral("nome"), QStringLiteral("id")};
        o.where = QStringLiteral("id < 3");
        QVERIFY2(exporter.run(c.get(), o, path, nullptr, &st, &fatal), qPrintable(fatal));
        QCOMPARE(readFile(path), QByteArray("[\n  {\n    \"nome\": \"a,b\",\n    \"id\": 1\n  },\n  {\n    \"nome\": null,\n    \"id\": 2\n  }\n]\n"));

        o.format = DataFormat::SqlInsert;
        o.columns.clear();
        o.where.clear();
        o.rowsPerInsert = 2;
        o.sqlTable = QStringLiteral("copia");
        QVERIFY2(exporter.run(c.get(), o, path, nullptr, &st, &fatal), qPrintable(fatal));
        QCOMPARE(readFile(path),
                 QByteArray("INSERT INTO \"copia\" (\"id\", \"nome\", \"dato\", \"prezzo\") VALUES\n(1, 'a,b', X'00ff', 1.5),\n(2, NULL, NULL, NULL);\n"
                            "INSERT INTO \"copia\" (\"id\", \"nome\", \"dato\", \"prezzo\") VALUES\n(3, '', NULL, 2);\n"));
        // Il file si esegue.
        QVERIFY(exec(c.get(), QStringLiteral("CREATE TABLE copia AS SELECT * FROM t WHERE 0")));
        QVERIFY(exec(c.get(), QString::fromUtf8(readFile(path))));
        QCOMPARE(rows(c.get(), QStringLiteral("SELECT * FROM copia ORDER BY id")), rows(c.get(), QStringLiteral("SELECT * FROM t ORDER BY id")));

        // Testo con tabulatore, esadecimale, zeri vuoti, virgola decimale.
        o = DataExportOptions();
        o.table = tableRef(Engine::SQLite, QStringLiteral("t"));
        o.format = DataFormat::Text;
        o.csv.delimiter = QLatin1Char('\t');
        o.csv.lineEnd = QStringLiteral("\r\n");
        o.binary = BinaryEncoding::Hex;
        o.blankIfZero = true;
        o.values.decimalSymbol = QStringLiteral(",");
        QVERIFY(exec(c.get(), QStringLiteral("UPDATE t SET prezzo = 0 WHERE id = 3")));
        QVERIFY2(exporter.run(c.get(), o, path, nullptr, &st, &fatal), qPrintable(fatal));
        QCOMPARE(readFile(path), QByteArray("id\tnome\tdato\tprezzo\r\n1\ta,b\t00ff\t1,5\r\n2\t\t\t\r\n3\t\"\"\t\t\r\n"));
        // Accodare: senza una seconda intestazione.
        o.append = true;
        o.where = QStringLiteral("id = 1");
        QVERIFY2(exporter.run(c.get(), o, path, nullptr, &st, &fatal), qPrintable(fatal));
        QVERIFY2(readFile(path).endsWith("\r\n3\t\"\"\t\t\r\n1\ta,b\t00ff\t1,5\r\n"), readFile(path).constData());
        QCOMPARE(readFile(path).count("prezzo"), 1);
        // Accodare a un file che non c'è: con l'intestazione.
        const QString fresh = dir.filePath(QStringLiteral("nuovo.txt"));
        QVERIFY2(exporter.run(c.get(), o, fresh, nullptr, &st, &fatal), qPrintable(fatal));
        QCOMPARE(readFile(fresh), QByteArray("id\tnome\tdato\tprezzo\r\n1\ta,b\t00ff\t1,5\r\n"));
        QCOMPARE(DataExporter::extension(DataFormat::Text), QStringLiteral("txt"));
        // Codifica: Latin-1 e UTF-16 con BOM.
        QVERIFY(exec(c.get(), QStringLiteral("UPDATE t SET nome = 'caffè' WHERE id = 1")));
        o.append = false;
        o.csv.encoding = QStringLiteral("ISO-8859-1");
        QVERIFY2(exporter.run(c.get(), o, path, nullptr, &st, &fatal), qPrintable(fatal));
        QVERIFY(readFile(path).endsWith("1\tcaff\xE8\t00ff\t1,5\r\n"));
        o.csv.encoding = QStringLiteral("UTF-16LE");
        o.csv.bom = true;
        QVERIFY2(exporter.run(c.get(), o, path, nullptr, &st, &fatal), qPrintable(fatal));
        QVERIFY(readFile(path).startsWith(QByteArray("\xFF\xFEi\0d\0", 6)));
        QCOMPARE(parsed(path, DataFormat::Text, o.csv, DataRows()), QStringList{QStringLiteral("1|caffè|00ff|1,5")});
        o.csv.encoding = QStringLiteral("nessuna");
        QVERIFY(!exporter.run(c.get(), o, path, nullptr, &st, &fatal));
        o.csv = CsvOptions();

        // Date nel formato scelto.
        QVERIFY(exec(c.get(), QStringLiteral("CREATE TABLE d (giorno DATE, ora DATETIME, testo TEXT)")));
        QVERIFY(exec(c.get(), QStringLiteral("INSERT INTO d VALUES ('2026-09-04', '2026-09-04 10:30:00', '2026-09-04')")));
        o = DataExportOptions();
        o.table = tableRef(Engine::SQLite, QStringLiteral("d"));
        o.values.dateOrder = DateOrder::DMY;
        o.values.dateDelimiter = QStringLiteral("/");
        QVERIFY2(exporter.run(c.get(), o, path, nullptr, &st, &fatal), qPrintable(fatal));
        QCOMPARE(readFile(path), QByteArray("giorno,ora,testo\n04/09/2026,04/09/2026 10:30:00,2026-09-04\n"));
        o.format = DataFormat::Csv;
        o.table = tableRef(Engine::SQLite, QStringLiteral("t"));
        o.values = ValueFormat();

        // Tabella vuota; errore: il file esistente resta com'era.
        QVERIFY(exec(c.get(), QStringLiteral("DELETE FROM t")));
        o.format = DataFormat::Json;
        o.columns.clear();
        o.where.clear();
        QVERIFY(exporter.run(c.get(), o, path, nullptr, &st, &fatal));
        QCOMPARE(readFile(path), QByteArray("[]\n"));
        o.where = QStringLiteral("colonna_inesistente = 1");
        QVERIFY(!exporter.run(c.get(), o, path, nullptr, &st, &fatal));
        QVERIFY(!fatal.isEmpty());
        QCOMPARE(readFile(path), QByteArray("[]\n"));
        QCOMPARE(DataExporter::suggestedFileName(tableRef(Engine::SQLite, QStringLiteral("a/b")), DataFormat::Csv), QStringLiteral("a_b.csv"));
    }

    /// Export e import della stessa tabella: CSV e JSON restituiscono gli
    /// stessi valori; il file SQL si esegue.
    void roundTrip_data()
    {
        addEngines();
    }
    void roundTrip()
    {
        QFETCH(Engine, engine);
        if (engine != Engine::SQLite) {
            SKIP_WITHOUT_TEST_DB();
        }
        QTemporaryDir dir;
        // SQLNAV_KEEP_FILES: i file esportati restano, per controllarli con altri programmi.
        dir.setAutoRemove(!qEnvironmentVariableIsSet("SQLNAV_KEEP_FILES"));
        auto c = openScratch(engine, dir);
        QVERIFY(c);
        const ObjectRef source = tableRef(engine, QStringLiteral("origine"));
        const ObjectRef target = tableRef(engine, QStringLiteral("destinazione"));
        const QString src = kSelect.arg(QStringLiteral("origine"));
        const QString dst = kSelect.arg(QStringLiteral("destinazione"));
        const QStringList expected = rows(c.get(), src);
        QCOMPARE(expected.size(), 4);

        for (const DataFormat format : {DataFormat::Csv, DataFormat::Json, DataFormat::Xml, DataFormat::Xlsx}) {
            for (const bool semicolon : {false, true}) {
                if (!isDelimited(format) && semicolon) {
                    continue;
                }
                DataExportOptions eo;
                eo.format = format;
                eo.table = source;
                if (semicolon) {
                    eo.csv.delimiter = QLatin1Char(';');
                    eo.csv.lineEnd = QStringLiteral("\r\n");
                    eo.csv.bom = true;
                }
                const QString path = dir.filePath(QStringLiteral("export.") + DataExporter::extension(format));
                DataExporter exporter;
                QString fatal;
                QVERIFY2(exporter.run(c.get(), eo, path, nullptr, nullptr, &fatal), qPrintable(fatal));

                DataImportOptions io;
                io.format = format;
                io.csv = eo.csv;
                io.table = target;
                io.mode = ImportMode::Copy;
                DataImporter importer;
                DataImportStatus st;
                QVERIFY2(importer.run(c.get(), io, path, nullptr, &st, &fatal), qPrintable(fatal));
                QCOMPARE(st.read, 4);
                QCOMPARE(st.inserted, 4);
                QCOMPARE(st.errors, 0);
                QCOMPARE(rows(c.get(), dst), expected);
            }
        }

        DataExportOptions so;
        so.format = DataFormat::SqlInsert;
        so.table = source;
        so.sqlTable = QStringLiteral("destinazione");
        const QString sqlPath = dir.filePath(QStringLiteral("export.sql"));
        DataExporter exporter;
        QString fatal;
        QVERIFY2(exporter.run(c.get(), so, sqlPath, nullptr, nullptr, &fatal), qPrintable(fatal));
        QVERIFY(exec(c.get(), QStringLiteral("DELETE FROM destinazione")));
        QVERIFY(exec(c.get(), QString::fromUtf8(readFile(sqlPath))));
        QCOMPARE(rows(c.get(), dst), expected);
        dropScratch(c.get());
    }

    /// Modalità di import, mappatura, errori, interruzione.
    void importModes_data()
    {
        addEngines();
    }
    void importModes()
    {
        QFETCH(Engine, engine);
        if (engine != Engine::SQLite) {
            SKIP_WITHOUT_TEST_DB();
        }
        QTemporaryDir dir;
        auto c = openScratch(engine, dir);
        QVERIFY(c);
        const ObjectRef target = tableRef(engine, QStringLiteral("destinazione"));
        QVERIFY(exec(c.get(), QStringLiteral("INSERT INTO destinazione SELECT * FROM origine")));
        const QString path = dir.filePath(QStringLiteral("modi.csv"));
        auto run = [&](const QByteArray &csv, ImportMode mode, DataImportStatus *st, QString *fatal, bool continueOnError = false, const QList<FieldMapping> &mapping = {}) {
            if (!writeFile(path, csv)) {
                return false;
            }
            DataImportOptions o;
            o.table = target;
            o.mode = mode;
            o.continueOnError = continueOnError;
            o.mapping = mapping;
            DataImporter importer;
            return importer.run(c.get(), o, path, nullptr, st, fatal);
        };
        auto names = [&] {
            return rows(c.get(), QStringLiteral("SELECT id, nome FROM destinazione ORDER BY id")).join(QLatin1Char(','));
        };
        DataImportStatus st;
        QString fatal;

        // Update: solo i record con la chiave presente; le altre colonne restano.
        QVERIFY2(run("ID,Nome\n1,Nuovo\n9,Assente\n", ImportMode::Update, &st, &fatal), qPrintable(fatal));
        QCOMPARE(st.updated, 1);
        QCOMPARE(st.ignored, 1);
        QCOMPARE(names(), QStringLiteral("1|Nuovo,2|Bianchi; Verdi,3| spazi ,4|Ünïcødé €"));
        QCOMPARE(rows(c.get(), QStringLiteral("SELECT giorno FROM destinazione WHERE id = 1")), QStringList{QStringLiteral("2026-12-04")});

        // Aggiorna o aggiungi.
        QVERIFY2(run("id,nome\n2,Due\n9,Nove\n", ImportMode::AppendUpdate, &st, &fatal), qPrintable(fatal));
        QCOMPARE(st.updated, 1);
        QCOMPARE(st.inserted, 1);
        QCOMPARE(names(), QStringLiteral("1|Nuovo,2|Due,3| spazi ,4|Ünïcødé €,9|Nove"));

        // Append con una chiave doppia: senza "continua" non cambia niente.
        QVERIFY(!run("id,nome\n10,Dieci\n1,Doppio\n", ImportMode::Append, &st, &fatal));
        QVERIFY2(fatal.startsWith(QLatin1String("Record 2:")), qPrintable(fatal));
        QCOMPARE(names(), QStringLiteral("1|Nuovo,2|Due,3| spazi ,4|Ünïcødé €,9|Nove"));
        // Con "continua": il record doppio si conta, gli altri entrano.
        QStringList log;
        writeFile(path, "id,nome\n10,Dieci\n1,Doppio\n11,Undici\n");
        DataImportOptions o;
        o.table = target;
        o.continueOnError = true;
        DataImporter importer;
        importer.onLog = [&log](const QString &line) {
            log.append(line);
        };
        QVERIFY2(importer.run(c.get(), o, path, nullptr, &st, &fatal), qPrintable(fatal));
        QCOMPARE(st.inserted, 2);
        QCOMPARE(st.errors, 1);
        QCOMPARE(log.size(), 1);
        QVERIFY(log.first().startsWith(QLatin1String("Record 2:")));
        QCOMPARE(names(), QStringLiteral("1|Nuovo,2|Due,3| spazi ,4|Ünïcødé €,9|Nove,10|Dieci,11|Undici"));

        // Mappatura esplicita, campi del file con altri nomi.
        QVERIFY2(run("codice,descrizione,altro\n12,Dodici,x\n", ImportMode::Append, &st, &fatal, false,
                     {{QStringLiteral("codice"), QStringLiteral("id")}, {QStringLiteral("descrizione"), QStringLiteral("nome")}}),
                 qPrintable(fatal));
        QCOMPARE(st.inserted, 1);
        QVERIFY(names().endsWith(QLatin1String("12|Dodici")));
        QVERIFY(!run("codice\n13\n", ImportMode::Append, &st, &fatal, false, {{QStringLiteral("codice"), QStringLiteral("inesistente")}}));
        QVERIFY(!run("nessuno,campo\n1,2\n", ImportMode::Append, &st, &fatal));
        // Update senza la chiave fra i campi importati.
        QVERIFY(!run("nome\nX\n", ImportMode::Update, &st, &fatal));

        // Delete: i record con la chiave del file; quelli assenti si ignorano.
        QVERIFY2(run("id\n10\n11\n99\n", ImportMode::Delete, &st, &fatal), qPrintable(fatal));
        QCOMPARE(st.deleted, 2);
        QCOMPARE(st.ignored, 1);
        QCOMPARE(names(), QStringLiteral("1|Nuovo,2|Due,3| spazi ,4|Ünïcødé €,9|Nove,12|Dodici"));

        // Testo con tabulatore, date gg/mm/aa e numeri con la virgola, righe dei dati limitate.
        writeFile(path, "elenco\nid\tgiorno\timporto\n20\t4/9/26\t1.234,5\n21\t31/1/85\t-0,25\n22\t1/1/01\t0\n");
        o = DataImportOptions();
        o.table = target;
        o.format = DataFormat::Text;
        o.csv.delimiter = QLatin1Char('\t');
        o.rows.fieldNameRow = 2;
        o.rows.firstDataRow = 3;
        o.rows.lastDataRow = 4;
        o.values.dateOrder = DateOrder::DMY;
        o.values.dateDelimiter = QStringLiteral("/");
        o.values.fourDigitYears = false;
        o.values.decimalSymbol = QStringLiteral(",");
        o.values.thousandSeparator = QStringLiteral(".");
        QVERIFY2(DataImporter().run(c.get(), o, path, nullptr, &st, &fatal), qPrintable(fatal));
        QCOMPARE(st.read, 2);
        QCOMPARE(st.inserted, 2);
        QCOMPARE(rows(c.get(), QStringLiteral("SELECT id, giorno, importo FROM destinazione WHERE id >= 20 ORDER BY id")),
                 engine == Engine::SQLite ? (QStringList{QStringLiteral("20|2026-09-04|1234.5"), QStringLiteral("21|1985-01-31|-0.25")})
                                          : (QStringList{QStringLiteral("20|2026-09-04|1234.50"), QStringLiteral("21|1985-01-31|-0.25")}));

        // Tabella nuova, con la chiave scelta; poi Update sulla stessa chiave.
        ObjectRef fresh = tableRef(engine, QStringLiteral("nuova"));
        writeFile(path, "codice,descrizione\nA1,Primo\nB2,Secondo\n");
        o = DataImportOptions();
        o.table = fresh;
        o.createTable = true;
        o.keyColumns = {QStringLiteral("codice")};
        QVERIFY2(DataImporter().run(c.get(), o, path, nullptr, &st, &fatal), qPrintable(fatal));
        QCOMPARE(st.inserted, 2);
        QCOMPARE(rows(c.get(), QStringLiteral("SELECT codice, descrizione FROM nuova ORDER BY codice")),
                 (QStringList{QStringLiteral("A1|Primo"), QStringLiteral("B2|Secondo")}));
        writeFile(path, "codice,descrizione\nB2,Cambiato\n");
        o = DataImportOptions();
        o.table = fresh;
        o.mode = ImportMode::Update;
        QVERIFY2(DataImporter().run(c.get(), o, path, nullptr, &st, &fatal), qPrintable(fatal));
        QCOMPARE(st.updated, 1);
        QCOMPARE(rows(c.get(), QStringLiteral("SELECT descrizione FROM nuova WHERE codice = 'B2'")), QStringList{QStringLiteral("Cambiato")});
        // Tabella nuova con un record rifiutato (chiave doppia): non resta.
        fresh.name = QStringLiteral("rifiutata");
        writeFile(path, "codice\nX\nX\n");
        o = DataImportOptions();
        o.table = fresh;
        o.createTable = true;
        o.keyColumns = {QStringLiteral("codice")};
        QVERIFY(!DataImporter().run(c.get(), o, path, nullptr, &st, &fatal));
        QueryResult probe;
        DbError probeError;
        QVERIFY(!c->execute(QStringLiteral("SELECT * FROM rifiutata"), &probe, &probeError));
        // Mappatura con nomi nuovi per la tabella creata.
        fresh.name = QStringLiteral("rinominata");
        writeFile(path, "a,b\n1,2\n");
        o.table = fresh;
        o.keyColumns.clear();
        o.mapping = {{QStringLiteral("b"), QStringLiteral("seconda")}};
        QVERIFY2(DataImporter().run(c.get(), o, path, nullptr, &st, &fatal), qPrintable(fatal));
        QCOMPARE(rows(c.get(), QStringLiteral("SELECT * FROM rinominata")), QStringList{QStringLiteral("2")});

        // Copia interrotta: la tabella resta com'era (DELETE annullato).
        const QString before = names();
        writeFile(path, "id,nome\n1,Solo\n");
        o = DataImportOptions();
        o.table = target;
        o.mode = ImportMode::Copy;
        std::atomic_bool stop{true};
        QVERIFY(!DataImporter().run(c.get(), o, path, &stop, &st, &fatal));
        QCOMPARE(names(), before);
        // Copia: solo i record del file.
        QVERIFY2(DataImporter().run(c.get(), o, path, nullptr, &st, &fatal), qPrintable(fatal));
        QCOMPARE(names(), QStringLiteral("1|Solo"));
        dropScratch(c.get());
    }
};

QTEST_GUILESS_MAIN(DataTransferTest)

#include "datatransfertest.moc"
