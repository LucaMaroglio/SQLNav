// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only
//
// Copia di tabelle fra connessioni (anche di motori diversi). Sorgenti: i
// database di esempio (in sola lettura). Destinazioni: un file SQLite
// temporaneo, il database sqlnav_ct (MySQL/MariaDB) o lo schema sqlnav_ct di
// sqlnav_test (PostgreSQL), creati ed eliminati dal test.

#include "core/connection/session.h"
#include "core/design/tabledesign.h"
#include "core/driver/connection.h"
#include "core/transfer/tablecopy.h"
#include "testenv.h"

#include <QFile>
#include <QTemporaryDir>
#include <QTest>

using namespace SQLNav::Core;

Q_DECLARE_METATYPE(SQLNav::Core::Engine)

namespace
{
const QString kScratch = QStringLiteral("sqlnav_ct");
const QStringList kTables{QStringLiteral("categorie"), QStringLiteral("prodotti"), QStringLiteral("clienti"), QStringLiteral("ordini"), QStringLiteral("righe_ordine")};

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
    QueryResult r;
    DbError e;
    if (!c->execute(sql, &r, &e)) {
        qWarning("%s: %s", qPrintable(sql), qPrintable(e.message));
        return false;
    }
    return true;
}

qint64 count(Connection *c, const QString &qualified)
{
    QueryResult r;
    DbError e;
    if (!c->execute(QStringLiteral("SELECT COUNT(*) FROM ") + qualified, &r, &e) || r.rows.isEmpty()) {
        qWarning("conteggio %s: %s", qPrintable(qualified), qPrintable(e.message));
        return -1;
    }
    return r.rows.first().value(0).toLongLong();
}

/// Tabella di esempio nella sorgente (PostgreSQL: schemi anagrafiche e vendite).
ObjectRef sampleRef(Engine engine, const QString &table)
{
    ObjectRef ref;
    ref.kind = ObjectKind::Table;
    ref.name = table;
    switch (engine) {
    case Engine::SQLite:
        ref.database = QStringLiteral("main");
        break;
    case Engine::PostgreSQL:
        ref.database = QStringLiteral("sqlnav_test");
        ref.schema = table == QLatin1String("ordini") || table == QLatin1String("righe_ordine") ? QStringLiteral("vendite") : QStringLiteral("anagrafiche");
        break;
    default:
        ref.database = QStringLiteral("sqlnav_test");
        break;
    }
    return ref;
}

QString qualified(Connection *c, const QString &container, const QString &table)
{
    return c->quoteIdentifier(container) + QLatin1Char('.') + c->quoteIdentifier(table);
}

struct Side {
    std::unique_ptr<Connection> connection;
    QString database;
    QString schema;
    QString container() const
    {
        return schema.isEmpty() ? database : schema;
    }
};

Side openSource(Engine engine, const QTemporaryDir &dir)
{
    Side s;
    if (engine == Engine::SQLite) {
        const QString file = dir.filePath(QStringLiteral("sorgente.sqlite"));
        QFile::copy(QStringLiteral(SQLNAV_SOURCE_DIR "/dev/data/sqlnav_test.sqlite"), file);
        QFile::setPermissions(file, QFile::ReadOwner | QFile::WriteOwner);
        s.connection = connectTo(engine, QString(), false, file);
        s.database = QStringLiteral("main");
    } else {
        s.connection = connectTo(engine, QStringLiteral("sqlnav_test"));
        s.database = QStringLiteral("sqlnav_test");
    }
    return s;
}

Side openTarget(Engine engine, const QTemporaryDir &dir)
{
    Side s;
    if (engine == Engine::SQLite) {
        s.connection = connectTo(engine, QString(), false, dir.filePath(QStringLiteral("destinazione.sqlite")));
        s.database = QStringLiteral("main");
    } else if (engine == Engine::PostgreSQL) {
        s.connection = connectTo(engine, QStringLiteral("sqlnav_test"));
        s.database = QStringLiteral("sqlnav_test");
        s.schema = kScratch;
        if (!s.connection || !exec(s.connection.get(), QStringLiteral("DROP SCHEMA IF EXISTS sqlnav_ct CASCADE"))
            || !exec(s.connection.get(), QStringLiteral("CREATE SCHEMA sqlnav_ct"))) {
            s.connection.reset();
        }
    } else {
        // Come root: con il log binario, solo chi ha SUPER crea i trigger.
        s.connection = connectTo(engine, QString(), true);
        s.database = kScratch;
        if (!s.connection || !exec(s.connection.get(), QStringLiteral("DROP DATABASE IF EXISTS sqlnav_ct"))
            || !exec(s.connection.get(), QStringLiteral("CREATE DATABASE sqlnav_ct CHARACTER SET utf8mb4 COLLATE utf8mb4_unicode_ci"))) {
            s.connection.reset();
        }
    }
    return s;
}

void dropTarget(Side &t)
{
    if (!t.connection) {
        return;
    }
    if (t.connection->engine() == Engine::PostgreSQL) {
        exec(t.connection.get(), QStringLiteral("DROP SCHEMA IF EXISTS sqlnav_ct CASCADE"));
    } else if (t.connection->engine() != Engine::SQLite) {
        exec(t.connection.get(), QStringLiteral("DROP DATABASE IF EXISTS sqlnav_ct"));
    }
}

bool copy(Side &from, Side &to, const QList<ObjectRef> &tables, bool data, const QStringList &replace, bool same, TableCopyStatus *status, QStringList *log)
{
    TableCopyOptions o;
    o.tables = tables;
    o.targetDatabase = to.database;
    o.targetSchema = to.schema;
    o.data = data;
    o.replace = replace;
    o.sameContainer = same;
    o.rowsPerInsert = 300; // più INSERT per tabella
    TableCopier copier;
    copier.onLog = [log](const QString &line) {
        log->append(line);
    };
    QString fatal;
    const bool ok = copier.run(from.connection.get(), to.connection.get(), o, nullptr, status, &fatal);
    if (!ok) {
        qWarning("copia: %s", qPrintable(fatal));
    }
    return ok;
}

} // namespace

class TableCopyTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void convertTypes()
    {
        QCOMPARE(TableCopier::convertType(QStringLiteral("int unsigned"), Engine::MySQL, Engine::PostgreSQL), QStringLiteral("bigint"));
        QCOMPARE(TableCopier::convertType(QStringLiteral("varchar(80)"), Engine::MySQL, Engine::PostgreSQL), QStringLiteral("varchar(80)"));
        QCOMPARE(TableCopier::convertType(QStringLiteral("decimal(12,2)"), Engine::MariaDB, Engine::PostgreSQL), QStringLiteral("numeric(12,2)"));
        QCOMPARE(TableCopier::convertType(QStringLiteral("datetime"), Engine::MySQL, Engine::PostgreSQL), QStringLiteral("timestamp"));
        QCOMPARE(TableCopier::convertType(QStringLiteral("enum('a','b')"), Engine::MySQL, Engine::PostgreSQL), QStringLiteral("text"));
        QCOMPARE(TableCopier::convertType(QStringLiteral("longblob"), Engine::MySQL, Engine::PostgreSQL), QStringLiteral("bytea"));
        QCOMPARE(TableCopier::convertType(QStringLiteral("text"), Engine::PostgreSQL, Engine::MySQL), QStringLiteral("longtext"));
        QCOMPARE(TableCopier::convertType(QStringLiteral("text"), Engine::PostgreSQL, Engine::MySQL, true), QStringLiteral("varchar(191)"));
        QCOMPARE(TableCopier::convertType(QStringLiteral("boolean"), Engine::PostgreSQL, Engine::MySQL), QStringLiteral("tinyint(1)"));
        QCOMPARE(TableCopier::convertType(QStringLiteral("timestamp(3) with time zone"), Engine::PostgreSQL, Engine::MySQL), QStringLiteral("datetime(3)"));
        QCOMPARE(TableCopier::convertType(QStringLiteral("character varying(50)"), Engine::PostgreSQL, Engine::SQLite), QStringLiteral("varchar(50)"));
        QCOMPARE(TableCopier::convertType(QStringLiteral("double precision"), Engine::PostgreSQL, Engine::MySQL), QStringLiteral("double"));
        QCOMPARE(TableCopier::convertType(QStringLiteral("INTEGER"), Engine::SQLite, Engine::MySQL), QStringLiteral("bigint"));
        QCOMPARE(TableCopier::convertType(QStringLiteral(""), Engine::SQLite, Engine::PostgreSQL), QStringLiteral("text"));
        QCOMPARE(TableCopier::convertType(QStringLiteral("int(11) unsigned zerofill"), Engine::MySQL, Engine::MariaDB), QStringLiteral("int(11) unsigned zerofill"));
    }

    void convertDefaults()
    {
        TableDesign s;
        s.engine = Engine::MySQL;
        s.name = QStringLiteral("t");
        s.columns = {
            {QString(), QStringLiteral("a"), QStringLiteral("varchar(10)"), true, QStringLiteral("'it\\'s'"), false, false, {}, false, {}, {}, {}},
            {QString(), QStringLiteral("b"), QStringLiteral("timestamp"), false, QStringLiteral("CURRENT_TIMESTAMP"), false, false, {}, false, {}, QStringLiteral("CURRENT_TIMESTAMP"), {}},
            {QString(), QStringLiteral("c"), QStringLiteral("tinyint(1)"), false, QStringLiteral("1"), false, false, {}, false, {}, {}, {}},
            {QString(), QStringLiteral("d"), QStringLiteral("int"), false, QStringLiteral("(rand())"), false, false, {}, false, {}, {}, {}},
        };
        QStringList notes;
        const TableDesign d = TableCopier::convertDesign(s, Engine::PostgreSQL, QStringLiteral("db"), QStringLiteral("public"), &notes);
        QCOMPARE(d.columns.at(0).defaultValue, QStringLiteral("'it''s'"));
        QCOMPARE(d.columns.at(1).defaultValue, QStringLiteral("CURRENT_TIMESTAMP"));
        QVERIFY(d.columns.at(1).onUpdate.isEmpty());
        QCOMPARE(d.columns.at(2).defaultValue, QStringLiteral("1"));
        QVERIFY(d.columns.at(3).defaultValue.isEmpty());
        QCOMPARE(notes.size(), 1);

        TableDesign p;
        p.engine = Engine::PostgreSQL;
        p.name = QStringLiteral("t");
        p.primaryKey = {QStringLiteral("id")};
        p.columns = {
            {QString(), QStringLiteral("id"), QStringLiteral("integer"), true, QStringLiteral("nextval('t_id_seq'::regclass)"), false, false, {}, false, {}, {}, {}},
            {QString(), QStringLiteral("ok"), QStringLiteral("boolean"), false, QStringLiteral("true"), false, false, {}, false, {}, {}, {}},
            {QString(), QStringLiteral("n"), QStringLiteral("character varying(20)"), false, QStringLiteral("'x'::character varying"), false, false, {}, false, {}, {}, {}},
        };
        const TableDesign m = TableCopier::convertDesign(p, Engine::MySQL, QStringLiteral("db"), QString(), &notes);
        QVERIFY(m.columns.at(0).autoIncrement);
        QVERIFY(m.columns.at(0).defaultValue.isEmpty());
        QCOMPARE(m.columns.at(1).defaultValue, QStringLiteral("1"));
        QCOMPARE(m.columns.at(2).defaultValue, QStringLiteral("'x'"));
        const TableDesign q = TableCopier::convertDesign(p, Engine::SQLite, QStringLiteral("main"), QString(), &notes);
        QVERIFY(q.columns.at(0).autoIncrement);
        QCOMPARE(q.columns.at(0).type, QStringLiteral("INTEGER"));
        QVERIFY(validateDesign(q).isEmpty());
        // PostgreSQL → PostgreSQL: serial diventa identità.
        const TableDesign r = TableCopier::convertDesign(p, Engine::PostgreSQL, QStringLiteral("db"), QStringLiteral("altro"), &notes);
        QVERIFY(r.columns.at(0).autoIncrement);
        QVERIFY(r.columns.at(0).defaultValue.isEmpty());
    }

    void copyBetweenEngines_data()
    {
        QTest::addColumn<Engine>("from");
        QTest::addColumn<Engine>("to");
        const QList<std::pair<const char *, Engine>> engines{{"sqlite", Engine::SQLite},
                                                              {"mariadb", Engine::MariaDB},
                                                              {"mysql", Engine::MySQL},
                                                              {"postgresql", Engine::PostgreSQL}};
        for (const auto &[fromName, from] : engines) {
            for (const auto &[toName, to] : engines) {
                QTest::newRow(qPrintable(QStringLiteral("%1→%2").arg(QLatin1String(fromName), QLatin1String(toName)))) << from << to;
            }
        }
    }

    void copyBetweenEngines()
    {
        QFETCH(Engine, from);
        QFETCH(Engine, to);
        if (from != Engine::SQLite || to != Engine::SQLite) {
            SKIP_WITHOUT_TEST_DB();
        }
        QTemporaryDir dir;
        Side source = openSource(from, dir);
        QVERIFY(source.connection);
        Side target = openTarget(to, dir);
        QVERIFY(target.connection);
        Connection *src = source.connection.get();
        Connection *dst = target.connection.get();

        QList<ObjectRef> tables;
        for (const QString &t : kTables) {
            tables.append(sampleRef(from, t));
        }
        TableCopyStatus status;
        QStringList log;
        QVERIFY(copy(source, target, tables, true, {}, false, &status, &log));
        QVERIFY2(status.errors == 0, qPrintable(log.join(QLatin1Char('\n'))));
        QCOMPARE(status.tablesDone, int(kTables.size()));

        qint64 rows = 0;
        for (const QString &t : kTables) {
            const ObjectRef ref = sampleRef(from, t);
            const qint64 expected = count(src, qualified(src, from == Engine::PostgreSQL ? ref.schema : ref.database, t));
            QVERIFY(expected > 0);
            QCOMPARE(count(dst, qualified(dst, target.container(), t)), expected);
            rows += expected;

            // Chiavi esterne e indici ricreati; i trigger solo fra motori della stessa famiglia.
            TableDesign a;
            TableDesign b;
            DbError e;
            QVERIFY(loadTableDesign(src, ref.database, ref.schema, t, &a, &e));
            QVERIFY2(loadTableDesign(dst, target.database, target.schema, t, &b, &e), qPrintable(e.message));
            QCOMPARE(b.columns.size(), a.columns.size());
            QCOMPARE(b.primaryKey, a.primaryKey);
            QVERIFY2(b.foreignKeys.size() == a.foreignKeys.size(), qPrintable(t + QLatin1Char('\n') + log.join(QLatin1Char('\n'))));
            for (const DesignForeignKey &fk : std::as_const(b.foreignKeys)) {
                QVERIFY2(fk.refSchema.isEmpty() || fk.refSchema == target.container(), qPrintable(fk.refSchema));
            }
            const bool sameFamily = from == to || (isMySqlFamily(from) && isMySqlFamily(to));
            QCOMPARE(b.triggers.size(), sameFamily ? a.triggers.size() : 0);
        }
        QCOMPARE(status.rows, rows);

        // Il trigger copiato agisce sulla copia (non sulla tabella sorgente).
        // (PostgreSQL: la funzione del trigger di esempio aggiorna vendite.ordini.)
        if (from == to && isMySqlFamily(to)) {
            const QString ordini = qualified(dst, target.container(), QStringLiteral("ordini"));
            const QString righe = qualified(dst, target.container(), QStringLiteral("righe_ordine"));
            QueryResult r;
            DbError e;
            QVERIFY(dst->execute(QStringLiteral("SELECT MIN(id) FROM ") + ordini, &r, &e));
            const QString id = r.rows.first().value(0).toString();
            QVERIFY(dst->execute(QStringLiteral("SELECT totale FROM %1 WHERE id = %2").arg(ordini, id), &r, &e));
            const double before = r.rows.first().value(0).toDouble();
            QVERIFY(exec(dst,
                         QStringLiteral("INSERT INTO %1 (ordine_id, riga, prodotto_id, quantita, prezzo_unitario) SELECT %2, 999, MIN(id), 2, 5 FROM %3")
                             .arg(righe, id, qualified(dst, target.container(), QStringLiteral("prodotti")))));
            QVERIFY(dst->execute(QStringLiteral("SELECT totale FROM %1 WHERE id = %2").arg(ordini, id), &r, &e));
            QCOMPARE(r.rows.first().value(0).toDouble(), before + 10);
        }

        // Di nuovo: le tabelle presenti si saltano…
        log.clear();
        QVERIFY(copy(source, target, tables, true, {}, false, &status, &log));
        QCOMPARE(status.skipped, int(kTables.size()));
        QCOMPARE(status.rows, 0);
        // …o si sostituiscono (qui con la sola struttura).
        log.clear();
        QVERIFY(copy(source, target, tables, false, kTables, false, &status, &log));
        QVERIFY2(status.errors == 0, qPrintable(log.join(QLatin1Char('\n'))));
        for (const QString &t : kTables) {
            QCOMPARE(count(dst, qualified(dst, target.container(), t)), 0);
        }
        dropTarget(target);
    }

    void copyInSameDatabase_data()
    {
        QTest::addColumn<Engine>("engine");
        QTest::newRow("sqlite") << Engine::SQLite;
        QTest::newRow("mariadb") << Engine::MariaDB;
        QTest::newRow("mysql") << Engine::MySQL;
        QTest::newRow("postgresql") << Engine::PostgreSQL;
    }

    void copyInSameDatabase()
    {
        QFETCH(Engine, engine);
        if (engine != Engine::SQLite) {
            SKIP_WITHOUT_TEST_DB();
        }
        QTemporaryDir dir;
        Side source = openSource(engine, dir);
        Side target = openTarget(engine, dir);
        QVERIFY(source.connection && target.connection);
        QList<ObjectRef> tables;
        for (const QString &t : kTables) {
            tables.append(sampleRef(engine, t));
        }
        TableCopyStatus status;
        QStringList log;
        QVERIFY(copy(source, target, tables, true, {}, false, &status, &log));

        // Copia nello stesso database: clienti_copy e ordini_copy, con la
        // chiave esterna di ordini_copy verso clienti_copy.
        Side same;
        same.database = target.database;
        same.schema = target.schema;
        same.connection = std::move(target.connection);
        ObjectRef clienti{same.database, same.schema, ObjectKind::Table, QStringLiteral("clienti"), {}, {}};
        ObjectRef ordini{same.database, same.schema, ObjectKind::Table, QStringLiteral("ordini"), {}, {}};
        log.clear();
        // Stessa connessione per lettura e scrittura: si usa INSERT … SELECT.
        TableCopyOptions o;
        o.tables = {clienti, ordini};
        o.targetDatabase = same.database;
        o.targetSchema = same.schema;
        o.sameContainer = true;
        TableCopier copier;
        copier.onLog = [&log](const QString &line) {
            log.append(line);
        };
        QString fatal;
        QVERIFY2(copier.run(same.connection.get(), same.connection.get(), o, nullptr, &status, &fatal), qPrintable(fatal));
        QVERIFY2(status.errors == 0, qPrintable(log.join(QLatin1Char('\n'))));
        Connection *c = same.connection.get();
        QCOMPARE(count(c, qualified(c, same.container(), QStringLiteral("ordini_copy"))), count(c, qualified(c, same.container(), QStringLiteral("ordini"))));
        TableDesign d;
        DbError e;
        QVERIFY(loadTableDesign(c, same.database, same.schema, QStringLiteral("ordini_copy"), &d, &e));
        QCOMPARE(d.foreignKeys.size(), 1);
        QCOMPARE(d.foreignKeys.first().refTable, QStringLiteral("clienti_copy"));
        // Seconda copia: nome successivo.
        QVERIFY(copier.run(c, c, TableCopyOptions{{clienti}, same.database, same.schema, false, {}, true}, nullptr, &status, &fatal));
        QVERIFY(TableCopier::existingTables(c, same.database, same.schema, &e).contains(QStringLiteral("clienti_copy2")));
        dropTarget(same);
    }
};

QTEST_GUILESS_MAIN(TableCopyTest)
#include "tablecopytest.moc"
