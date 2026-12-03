// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only
//
// Test della griglia dati lato core: dialetto SQL, query di tabella, lettura a
// blocchi e modifiche in transazione. SQLite usa un file temporaneo; i tre
// server richiedono i DB di prova (SQLNAV_TEST_DB=1). Sui server il test crea
// ed elimina la tabella sqlnav_griglia_test.

#include "core/connection/session.h"
#include "core/data/tablequery.h"
#include "core/driver/connection.h"
#include "testenv.h"

#include <QTemporaryDir>
#include <QTest>

using namespace SQLNav::Core;

Q_DECLARE_METATYPE(SQLNav::Core::Engine)

namespace
{
constexpr int kRows = 1050;
const QString kTable = QStringLiteral("sqlnav_griglia_test");

QString createTableSql(Engine engine)
{
    switch (engine) {
    case Engine::MySQL:
    case Engine::MariaDB:
        return QStringLiteral("CREATE TABLE sqlnav_griglia_test (id INT PRIMARY KEY, nome VARCHAR(100) NOT NULL, dati LONGBLOB, valore DECIMAL(10,2)) ENGINE=InnoDB");
    case Engine::PostgreSQL:
        return QStringLiteral("CREATE TABLE public.sqlnav_griglia_test (id integer PRIMARY KEY, nome varchar(100) NOT NULL, dati bytea, valore numeric(10,2))");
    case Engine::SQLite:
        return QStringLiteral("CREATE TABLE sqlnav_griglia_test (id INTEGER PRIMARY KEY, nome TEXT NOT NULL, dati BLOB, valore NUMERIC)");
    }
    return {};
}

ObjectRef tableRef(Engine engine)
{
    ObjectRef ref;
    ref.kind = ObjectKind::Table;
    ref.name = kTable;
    switch (engine) {
    case Engine::MySQL:
    case Engine::MariaDB:
        ref.database = QStringLiteral("sqlnav_test");
        break;
    case Engine::PostgreSQL:
        ref.database = QStringLiteral("sqlnav_test");
        ref.schema = QStringLiteral("public");
        break;
    case Engine::SQLite:
        ref.database = QStringLiteral("main");
        break;
    }
    return ref;
}

QVariant scalar(Connection *c, const QString &sql)
{
    QueryResult r;
    DbError e;
    if (!c->execute(sql, &r, &e)) {
        qWarning("%s: %s", qPrintable(sql), qPrintable(e.message));
        return {};
    }
    return r.rows.isEmpty() ? QVariant() : r.rows.first().value(0);
}

/// Legge tutte le righe di una query con query() (blocchi da blockSize).
struct Collected {
    bool ok = false;
    QList<ColumnMeta> columns;
    QList<QVariantList> rows;
    int blocks = 0;
    DbError error;
};

Collected collect(Connection *c, const QString &sql, int blockSize, int stopAfterBlocks = -1)
{
    Collected out;
    out.ok = c->query(
        sql,
        blockSize,
        [&](const QList<ColumnMeta> &cols, QList<QVariantList> &&rows) {
            out.columns = cols;
            out.rows += rows;
            ++out.blocks;
            return stopAfterBlocks < 0 || out.blocks < stopAfterBlocks;
        },
        &out.error);
    return out;
}
} // namespace

class TableDataTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir m_dir;
    std::unique_ptr<Session> m_session;
    Connection *m_conn = nullptr;

    void connect(Engine engine)
    {
        m_conn = nullptr;
        m_session.reset();
        ConnectionProfile p;
        if (engine == Engine::SQLite) {
            p.name = QStringLiteral("sqlite");
            p.engine = Engine::SQLite;
            p.sqliteFile = m_dir.filePath(QStringLiteral("griglia.sqlite"));
            QFile::remove(p.sqliteFile);
        } else {
            if (!TestEnv::dbTestsEnabled()) {
                return;
            }
            p = TestEnv::profile(engine);
        }
        m_session = std::make_unique<Session>(p);
        const auto r = m_session->open({TestEnv::password(), {}}, false, engine == Engine::SQLite);
        if (!r.ok) {
            qWarning("%s", qPrintable(r.error));
            m_session.reset();
            return;
        }
        m_conn = m_session->connection();
    }

    /// Crea la tabella di prova con kRows righe (id 1..kRows).
    bool createTable(Engine engine)
    {
        DbError e;
        const QString drop = engine == Engine::PostgreSQL ? QStringLiteral("DROP TABLE IF EXISTS public.sqlnav_griglia_test") : QStringLiteral("DROP TABLE IF EXISTS sqlnav_griglia_test");
        if (!m_conn->execute(drop, nullptr, &e) || !m_conn->execute(createTableSql(engine), nullptr, &e)) {
            qWarning("%s", qPrintable(e.message));
            return false;
        }
        const SqlDialect d = m_conn->dialect();
        QStringList values;
        for (int i = 1; i <= kRows; ++i) {
            values.append(QStringLiteral("(%1, %2, NULL, %3)").arg(i).arg(d.stringLiteral(QStringLiteral("riga %1").arg(i))).arg(i % 7));
        }
        const QString insert = QStringLiteral("INSERT INTO %1 (id, nome, dati, valore) VALUES %2").arg(TableQuery::tableName(d, tableRef(engine)), values.join(QLatin1Char(',')));
        if (!m_conn->execute(insert, nullptr, &e)) {
            qWarning("%s", qPrintable(e.message));
            return false;
        }
        return true;
    }

    void dropTable(Engine engine)
    {
        if (m_conn) {
            DbError e;
            m_conn->execute(engine == Engine::PostgreSQL ? QStringLiteral("DROP TABLE IF EXISTS public.sqlnav_griglia_test") : QStringLiteral("DROP TABLE IF EXISTS sqlnav_griglia_test"),
                            nullptr,
                            &e);
        }
    }

    static void allEngines()
    {
        QTest::addColumn<Engine>("engine");
        QTest::newRow("sqlite") << Engine::SQLite;
        QTest::newRow("mariadb") << Engine::MariaDB;
        QTest::newRow("mysql8") << Engine::MySQL;
        QTest::newRow("postgres") << Engine::PostgreSQL;
    }

#define OPEN_OR_SKIP(engine)                                                                                                                                   \
    do {                                                                                                                                                       \
        if ((engine) != Engine::SQLite)                                                                                                                        \
            SKIP_WITHOUT_TEST_DB();                                                                                                                            \
        connect(engine);                                                                                                                                       \
        QVERIFY(m_conn);                                                                                                                                       \
        QVERIFY(createTable(engine));                                                                                                                          \
    } while (false)

private Q_SLOTS:
    void initTestCase()
    {
        QVERIFY(m_dir.isValid());
    }

    void cleanup()
    {
        m_conn = nullptr;
        m_session.reset();
    }

    // --- SQL generato (non serve un database) --------------------------------

    void literals()
    {
        const SqlDialect my(Engine::MySQL);
        QCOMPARE(my.stringLiteral(QStringLiteral("l'a\\b")), QStringLiteral("'l\\'a\\\\b'"));
        const SqlDialect myNoBs(Engine::MySQL, true);
        QCOMPARE(myNoBs.stringLiteral(QStringLiteral("l'a\\b")), QStringLiteral("'l''a\\b'"));
        const SqlDialect pg(Engine::PostgreSQL);
        QCOMPARE(pg.stringLiteral(QStringLiteral("l'a")), QStringLiteral("'l''a'"));
        QCOMPARE(pg.stringLiteral(QStringLiteral("a\\b'")), QStringLiteral("E'a\\\\b'''"));
        QCOMPARE(pg.binaryLiteral(QByteArray("\x00\x27", 2)), QStringLiteral("decode('0027', 'hex')"));
        const SqlDialect lite(Engine::SQLite);
        QCOMPARE(lite.binaryLiteral(QByteArray("\xff", 1)), QStringLiteral("X'ff'"));
        QCOMPARE(lite.literal(QVariant()), QStringLiteral("NULL"));
        QCOMPARE(lite.literal(qint64(42)), QStringLiteral("42"));
        QCOMPARE(lite.literal(QStringLiteral("42")), QStringLiteral("'42'"));
        QCOMPARE(my.identifier(QStringLiteral("a`b")), QStringLiteral("`a``b`"));
        QCOMPARE(pg.identifier(QStringLiteral("a\"b")), QStringLiteral("\"a\"\"b\""));
    }

    void selectSql()
    {
        ObjectRef ref;
        ref.database = QStringLiteral("db");
        ref.schema = QStringLiteral("s");
        ref.name = QStringLiteral("t");
        TableQuery q;
        q.object = ref;
        QCOMPARE(q.selectSql(SqlDialect(Engine::MySQL)), QStringLiteral("SELECT * FROM `db`.`t` LIMIT 0,1000"));
        QCOMPARE(q.selectSql(SqlDialect(Engine::PostgreSQL)), QStringLiteral("SELECT * FROM \"s\".\"t\" LIMIT 1000 OFFSET 0"));

        q.withRowid = true;
        q.offset = 2000;
        q.limit = -1;
        q.sort = {{QStringLiteral("a"), true}, {QStringLiteral("b"), false}};
        QCOMPARE(q.selectSql(SqlDialect(Engine::SQLite)),
                 QStringLiteral("SELECT *, rowid AS \"__sqlnav_rowid\" FROM \"db\".\"t\" ORDER BY \"a\" ASC, \"b\" DESC LIMIT -1 OFFSET 2000"));

        q = TableQuery();
        q.object = ref;
        q.limit = 10;
        q.filter.conditions = {
            {true, QStringLiteral("nome"), FilterOperator::Contains, QStringLiteral("x'y"), {}},
            {true, QStringLiteral("id"), FilterOperator::Between, QStringLiteral("1"), QStringLiteral("5")},
            {false, QStringLiteral("id"), FilterOperator::IsNull, {}, {}},
            {true, QStringLiteral("citta"), FilterOperator::InList, QStringLiteral("Alba, Asti"), {}},
        };
        QCOMPARE(q.whereClause(SqlDialect(Engine::PostgreSQL)),
                 QStringLiteral("(\"nome\"::text ILIKE '%x''y%') AND (\"id\" BETWEEN '1' AND '5') AND (\"citta\" IN ('Alba', 'Asti'))"));
        q.filter.matchAll = false;
        q.filter.conditions = {
            {true, QStringLiteral("note"), FilterOperator::IsEmpty, {}, {}},
            {true, {}, FilterOperator::Custom, QStringLiteral("id > 3"), {}},
        };
        QCOMPARE(q.selectSql(SqlDialect(Engine::MySQL)), QStringLiteral("SELECT * FROM `db`.`t` WHERE (`note` = '') OR (id > 3) LIMIT 0,10"));
        QCOMPARE(q.countSql(SqlDialect(Engine::MySQL)), QStringLiteral("SELECT COUNT(*) FROM `db`.`t` WHERE (`note` = '') OR (id > 3)"));
        QVERIFY(q.filter.isActive());
        q.filter.conditions[0].enabled = false;
        q.filter.conditions[1].enabled = false;
        QVERIFY(!q.filter.isActive());
        QCOMPARE(q.whereClause(SqlDialect(Engine::MySQL)), QString());
    }

    void editStatements()
    {
        EditTarget target;
        target.object.database = QStringLiteral("main");
        target.object.name = QStringLiteral("t");
        target.keyColumns = {QStringLiteral("a"), QStringLiteral("b")};
        QList<RowEdit> edits;
        edits.append({RowEdit::Kind::Insert, {}, {{QStringLiteral("a"), qint64(1)}, {QStringLiteral("c"), QVariant()}}});
        edits.append({RowEdit::Kind::Update, {qint64(2), QVariant()}, {{QStringLiteral("c"), QStringLiteral("x")}}});
        edits.append({RowEdit::Kind::Delete, {qint64(3), QStringLiteral("k")}, {}});
        edits.append({RowEdit::Kind::Insert, {}, {}});
        const QStringList sql = buildEditStatements(SqlDialect(Engine::SQLite), target, edits);
        QCOMPARE(sql,
                 (QStringList{
                     QStringLiteral("DELETE FROM \"main\".\"t\" WHERE \"a\" = 3 AND \"b\" = 'k';"),
                     QStringLiteral("UPDATE \"main\".\"t\" SET \"c\" = 'x' WHERE \"a\" = 2 AND \"b\" IS NULL;"),
                     QStringLiteral("INSERT INTO \"main\".\"t\" (\"a\", \"c\") VALUES (1, NULL);"),
                     QStringLiteral("INSERT INTO \"main\".\"t\" DEFAULT VALUES;"),
                 }));
        // Senza chiave: solo inserimenti.
        target.keyColumns.clear();
        QCOMPARE(buildEditStatements(SqlDialect(Engine::SQLite), target, edits).size(), 2);
    }

    // --- Con un database ------------------------------------------------------

    void blockReading_data()
    {
        allEngines();
    }

    void blockReading()
    {
        QFETCH(Engine, engine);
        OPEN_OR_SKIP(engine);
        const SqlDialect d = m_conn->dialect();
        TableQuery q;
        q.object = tableRef(engine);
        q.limit = -1;
        q.sort = {{QStringLiteral("id"), true}};

        const Collected all = collect(m_conn, q.selectSql(d), 100);
        QVERIFY2(all.ok, qPrintable(all.error.message));
        QCOMPARE(all.rows.size(), kRows);
        QCOMPARE(all.blocks, 11);
        QCOMPARE(all.columns.size(), 4);
        QCOMPARE(all.columns.at(1).name, QStringLiteral("nome"));
        QVERIFY(all.columns.at(0).numeric);
        QVERIFY(!all.columns.at(1).numeric);
        QVERIFY(all.columns.at(2).binary);
        QCOMPARE(all.rows.first().value(1).toString(), QStringLiteral("riga 1"));
        QCOMPARE(all.rows.last().value(0).toLongLong(), qint64(kRows));
        QVERIFY(all.rows.first().value(2).isNull());

        // Interruzione dopo il primo blocco: la connessione resta utilizzabile.
        const Collected first = collect(m_conn, q.selectSql(d), 100, 1);
        QVERIFY2(first.ok, qPrintable(first.error.message));
        QCOMPARE(first.rows.size(), 100);
        QCOMPARE(scalar(m_conn, q.countSql(d)).toLongLong(), qint64(kRows));

        // Risultato vuoto: una chiamata con le colonne e nessuna riga.
        q.filter.conditions = {{true, QStringLiteral("id"), FilterOperator::Less, QStringLiteral("0"), {}}};
        const Collected none = collect(m_conn, q.selectSql(d), 100);
        QVERIFY(none.ok);
        QCOMPARE(none.blocks, 1);
        QCOMPARE(none.columns.size(), 4);
        QCOMPARE(none.rows.size(), 0);

        // Errore SQL.
        const Collected bad = collect(m_conn, QStringLiteral("SELECT * FROM tabella_che_non_esiste"), 100);
        QVERIFY(!bad.ok);
        QVERIFY(!bad.error.message.isEmpty());
        QCOMPARE(scalar(m_conn, QStringLiteral("SELECT 1")).toInt(), 1);
        dropTable(engine);
    }

    void pagingAndFilter_data()
    {
        allEngines();
    }

    void pagingAndFilter()
    {
        QFETCH(Engine, engine);
        OPEN_OR_SKIP(engine);
        const SqlDialect d = m_conn->dialect();
        TableQuery q;
        q.object = tableRef(engine);
        q.sort = {{QStringLiteral("id"), false}};
        q.offset = 1000;
        q.limit = 1000;
        const Collected page = collect(m_conn, q.selectSql(d), 200);
        QVERIFY2(page.ok, qPrintable(page.error.message));
        QCOMPARE(page.rows.size(), kRows - 1000);
        QCOMPARE(page.rows.first().value(0).toLongLong(), qint64(kRows - 1000));

        q.offset = 0;
        q.filter.conditions = {
            {true, QStringLiteral("nome"), FilterOperator::EndsWith, QStringLiteral("5"), {}},
            {true, QStringLiteral("valore"), FilterOperator::GreaterOrEqual, QStringLiteral("3"), {}},
        };
        // id che terminano per 5 (105) con id % 7 >= 3.
        int expected = 0;
        for (int i = 1; i <= kRows; ++i) {
            expected += (i % 10 == 5 && i % 7 >= 3) ? 1 : 0;
        }
        QCOMPARE(scalar(m_conn, q.countSql(d)).toLongLong(), qint64(expected));
        q.filter.conditions = {{true, QStringLiteral("nome"), FilterOperator::Contains, QStringLiteral("RIGA 10"), {}}};
        // Senza distinzione maiuscole/minuscole: riga 10, 100-109, 1000-1050.
        QCOMPARE(scalar(m_conn, q.countSql(d)).toLongLong(), qint64(1 + 10 + 51));
        q.filter.conditions = {{true, QStringLiteral("id"), FilterOperator::InList, QStringLiteral("3, 5,999999"), {}}};
        QCOMPARE(scalar(m_conn, q.countSql(d)).toLongLong(), qint64(2));
        q.filter.conditions = {{true, QStringLiteral("dati"), FilterOperator::IsNotNull, {}, {}}};
        QCOMPARE(scalar(m_conn, q.countSql(d)).toLongLong(), qint64(0));
        dropTable(engine);
    }

    void applyEditsRoundTrip_data()
    {
        allEngines();
    }

    void applyEditsRoundTrip()
    {
        QFETCH(Engine, engine);
        OPEN_OR_SKIP(engine);
        const SqlDialect d = m_conn->dialect();
        EditTarget target;
        target.object = tableRef(engine);
        target.keyColumns = {QStringLiteral("id")};

        const QString tricky = QStringLiteral("l'apostrofo \\ backslash \"virgolette\" àèìòù €");
        const QByteArray bytes("\x00\x27\x5c\xff\x01", 5);
        QList<RowEdit> edits;
        edits.append({RowEdit::Kind::Update, {qint64(1)}, {{QStringLiteral("nome"), tricky}, {QStringLiteral("dati"), bytes}}});
        edits.append({RowEdit::Kind::Update, {QStringLiteral("2")}, {{QStringLiteral("valore"), QVariant()}}});
        edits.append({RowEdit::Kind::Delete, {qint64(3)}, {}});
        edits.append({RowEdit::Kind::Insert, {}, {{QStringLiteral("id"), QStringLiteral("5000")}, {QStringLiteral("nome"), QStringLiteral("nuova")}}});
        const ApplyResult ok = applyEdits(m_conn, buildEditStatements(d, target, edits));
        QVERIFY2(ok.ok, qPrintable(ok.error.message));

        TableQuery q;
        q.object = tableRef(engine);
        q.filter.conditions = {{true, QStringLiteral("id"), FilterOperator::InList, QStringLiteral("1,2,3,5000"), {}}};
        q.sort = {{QStringLiteral("id"), true}};
        const Collected rows = collect(m_conn, q.selectSql(d), 10);
        QVERIFY(rows.ok);
        QCOMPARE(rows.rows.size(), 3);
        QCOMPARE(rows.rows.at(0).value(1).toString(), tricky);
        QCOMPARE(rows.rows.at(0).value(2).toByteArray(), bytes);
        QVERIFY(rows.rows.at(1).value(3).isNull());
        QCOMPARE(rows.rows.at(2).value(0).toLongLong(), qint64(5000));
        QCOMPARE(rows.rows.at(2).value(1).toString(), QStringLiteral("nuova"));

        // Una riga inesistente annulla tutta la transazione.
        edits.clear();
        edits.append({RowEdit::Kind::Update, {qint64(4)}, {{QStringLiteral("nome"), QStringLiteral("non deve restare")}}});
        edits.append({RowEdit::Kind::Delete, {qint64(999999)}, {}});
        const ApplyResult failed = applyEdits(m_conn, buildEditStatements(d, target, edits));
        QVERIFY(!failed.ok);
        QCOMPARE(failed.failedStatement, 0); // le eliminazioni vengono prima
        QVERIFY(!failed.error.message.isEmpty());
        QCOMPARE(scalar(m_conn, QStringLiteral("SELECT nome FROM %1 WHERE id = 4").arg(TableQuery::tableName(d, target.object))).toString(), QStringLiteral("riga 4"));

        // Aggiornamento allo stesso valore: conta come riga trovata (CLIENT_FOUND_ROWS su MySQL).
        edits.clear();
        edits.append({RowEdit::Kind::Update, {qint64(4)}, {{QStringLiteral("nome"), QStringLiteral("riga 4")}}});
        const ApplyResult same = applyEdits(m_conn, buildEditStatements(d, target, edits));
        QVERIFY2(same.ok, qPrintable(same.error.message));

        // Errore del server (NOT NULL): rollback e messaggio.
        edits.clear();
        edits.append({RowEdit::Kind::Update, {qint64(5)}, {{QStringLiteral("valore"), QStringLiteral("9")}}});
        edits.append({RowEdit::Kind::Update, {qint64(6)}, {{QStringLiteral("nome"), QVariant()}}});
        const ApplyResult notNull = applyEdits(m_conn, buildEditStatements(d, target, edits));
        QVERIFY(!notNull.ok);
        QCOMPARE(notNull.failedStatement, 1);
        QCOMPARE(scalar(m_conn, QStringLiteral("SELECT valore FROM %1 WHERE id = 5").arg(TableQuery::tableName(d, target.object))).toDouble(), 5.0);
        dropTable(engine);
    }

    void sqliteRowid()
    {
        connect(Engine::SQLite);
        QVERIFY(m_conn);
        DbError e;
        QVERIFY(m_conn->execute(QStringLiteral("CREATE TABLE senza_pk (a TEXT, b INTEGER); INSERT INTO senza_pk VALUES ('x', 1), ('x', 1), ('y', 2);"), nullptr, &e));
        const SqlDialect d = m_conn->dialect();
        TableQuery q;
        q.object.database = QStringLiteral("main");
        q.object.name = QStringLiteral("senza_pk");
        q.withRowid = true;
        const Collected rows = collect(m_conn, q.selectSql(d), 100);
        QVERIFY(rows.ok);
        QCOMPARE(rows.columns.last().name, QString::fromLatin1(RowidColumn));
        // Due righe identiche: la chiave rowid le distingue.
        EditTarget target;
        target.object = q.object;
        target.keyColumns = {QStringLiteral("rowid")};
        const QVariant rowid = rows.rows.at(1).last();
        const ApplyResult r = applyEdits(m_conn, buildEditStatements(d, target, {{RowEdit::Kind::Update, {rowid}, {{QStringLiteral("a"), QStringLiteral("z")}}}}));
        QVERIFY2(r.ok, qPrintable(r.error.message));
        QCOMPARE(scalar(m_conn, QStringLiteral("SELECT group_concat(a, '') FROM senza_pk")).toString(), QStringLiteral("xzy"));
    }

    // --- Editor SQL: righe interessate e connessioni dedicate -----------------

    void affectedRows_data()
    {
        allEngines();
    }
    void affectedRows()
    {
        QFETCH(Engine, engine);
        OPEN_OR_SKIP(engine);
        const QString table = TableQuery::tableName(m_conn->dialect(), tableRef(engine));
        qint64 affected = 0;
        DbError e;
        int calls = 0;
        const auto count = [&](const QList<ColumnMeta> &, QList<QVariantList> &&) {
            ++calls;
            return true;
        };
        QVERIFY2(m_conn->query(QStringLiteral("UPDATE %1 SET valore = 9 WHERE id <= 5").arg(table), 100, count, &e, &affected), qPrintable(e.message));
        QCOMPARE(affected, qint64(5));
        QCOMPARE(calls, 0);
        QVERIFY(m_conn->query(QStringLiteral("SELECT id FROM %1 WHERE id = 1").arg(table), 100, count, &e, &affected));
        QCOMPARE(affected, qint64(-1));
        QCOMPARE(calls, 1);
        dropTable(engine);
    }

    void dedicatedConnections_data()
    {
        allEngines();
    }
    void dedicatedConnections()
    {
        QFETCH(Engine, engine);
        if (engine != Engine::SQLite) {
            SKIP_WITHOUT_TEST_DB();
        }
        connect(engine);
        QVERIFY(m_conn);
        DbError e;
        // Database del navigatore e database alternativo visibile all'utente di prova.
        const QString mainDb = engine == Engine::SQLite ? QString() : QStringLiteral("sqlnav_test");
        const QString otherDb = isMySqlFamily(engine) ? QStringLiteral("information_schema") : engine == Engine::PostgreSQL ? QStringLiteral("postgres") : QString();
        const QString currentDbSql = isMySqlFamily(engine) ? QStringLiteral("SELECT DATABASE()")
            : engine == Engine::PostgreSQL                 ? QStringLiteral("SELECT current_database()")
                                                           : QStringLiteral("SELECT 'main'");
        {
            auto h = m_session->dedicated(QStringLiteral("a"), mainDb, &e);
            QVERIFY2(h.connection, qPrintable(e.message));
            QVERIFY(h.connection != m_conn);
            if (!mainDb.isEmpty()) {
                QCOMPARE(scalar(h.connection, currentDbSql).toString(), mainDb);
            }
            // Le tabelle temporanee sono per connessione: invisibili alla principale.
            QVERIFY2(h.connection->execute(QStringLiteral("CREATE TEMPORARY TABLE sqlnav_tmp_q (x INT)"), nullptr, &e), qPrintable(e.message));
        }
        DbError ignored;
        QVERIFY(!m_conn->execute(QStringLiteral("SELECT * FROM sqlnav_tmp_q"), nullptr, &ignored));
        if (!otherDb.isEmpty()) {
            auto h = m_session->dedicated(QStringLiteral("a"), otherDb, &e);
            QVERIFY2(h.connection, qPrintable(e.message));
            QCOMPARE(scalar(h.connection, currentDbSql).toString(), otherDb);
            QCOMPARE(m_session->dedicatedDatabase(QStringLiteral("a")), otherDb);
        }
        // Una seconda chiave è una connessione distinta; release la chiude.
        {
            auto h = m_session->dedicated(QStringLiteral("b"), mainDb, &e);
            QVERIFY(h.connection);
        }
        m_session->releaseDedicated(QStringLiteral("b"));
        QVERIFY(m_session->dedicatedDatabase(QStringLiteral("b")).isEmpty());
        // Chiusa la sessione, le connessioni dedicate non si riaprono.
        m_session->close();
        auto h = m_session->dedicated(QStringLiteral("a"), mainDb, &e);
        QVERIFY(!h.connection);
        QVERIFY(!e.isEmpty());
    }
};

QTEST_GUILESS_MAIN(TableDataTest)

#include "tabledatatest.moc"
