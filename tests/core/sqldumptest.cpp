// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only
//
// Dump ed esecuzione di file SQL. Round-trip: dump del DB di prova →
// esecuzione del file in un database vuoto → stesso DDL, stessi dati, stesse
// sequenze. SQLite usa una copia del file di prova; i tre server richiedono i
// DB di prova (SQLNAV_TEST_DB=1). Sui server il test crea ed elimina il
// database sqlnav_rt.

#include "core/catalog/catalog.h"
#include "core/connection/session.h"
#include "core/driver/connection.h"
#include "core/transfer/sqldump.h"
#include "core/transfer/sqlfile.h"
#include "core/transfer/sqlimport.h"
#include "testenv.h"

#include <QFile>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QTest>

using namespace SQLNav::Core;

Q_DECLARE_METATYPE(SQLNav::Core::Engine)

namespace
{
const QString kRestore = QStringLiteral("sqlnav_rt");

QString rootPassword()
{
    return TestEnv::env("SQLNAV_TEST_ROOT_PASSWORD", QStringLiteral("sqlnav_root_pw"));
}

std::unique_ptr<Connection> connectTo(Engine engine, const QString &database, bool root = false, const QString &sqliteFile = QString())
{
    ConnectionProfile p = TestEnv::profile(engine);
    p.initialDatabase = database;
    Secrets secrets;
    secrets.password = TestEnv::password();
    if (root) {
        p.user = QStringLiteral("root");
        secrets.password = rootPassword();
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

/// Tutto ciò che il round-trip deve conservare: DDL di ogni oggetto, righe di
/// ogni tabella (ordinate), valori delle sequenze.
struct Snapshot {
    QMap<QString, QString> ddl;
    QMap<QString, QStringList> rows;
    QStringList sequences;
};

QString normalizeDdl(Engine engine, const QString &database, QString ddl)
{
    if (engine == Engine::MySQL || engine == Engine::MariaDB) {
        static const QRegularExpression definer(QStringLiteral("\\s+DEFINER\\s*=\\s*\\S+@\\S+"));
        ddl.replace(definer, QString());
        // Il DDL degli indici è qualificato con il nome del database.
        ddl.replace(QLatin1Char('`') + database + QStringLiteral("`."), QString());
    }
    return ddl;
}

Snapshot snapshot(Connection *c, const QString &database)
{
    Snapshot s;
    const Engine engine = c->engine();
    auto catalog = Catalog::create(engine);
    DbError e;
    if (engine == Engine::MySQL || engine == Engine::MariaDB) {
        exec(c, QStringLiteral("USE %1").arg(c->quoteIdentifier(database)));
    }
    QStringList schemas{QString()};
    if (engine == Engine::PostgreSQL) {
        schemas = catalog->schemas(c, &e);
    }
    for (const QString &schema : std::as_const(schemas)) {
        const QList<ObjectInfo> objects = catalog->objects(c, database, schema, &e);
        for (const ObjectInfo &o : objects) {
            const QString key = objectKindId(o.ref.kind) + QLatin1Char(':') + o.ref.schema + QLatin1Char('.') + o.ref.displayName();
            DbError de;
            s.ddl.insert(key, normalizeDdl(engine, database, catalog->ddl(c, o.ref, &de)));
            if (o.ref.kind == ObjectKind::Table) {
                const QString name = engine == Engine::PostgreSQL ? c->quoteIdentifier(schema) + QLatin1Char('.') + c->quoteIdentifier(o.ref.name)
                                                                  : c->quoteIdentifier(database) + QLatin1Char('.') + c->quoteIdentifier(o.ref.name);
                QueryResult r;
                DbError qe;
                c->execute(QStringLiteral("SELECT * FROM %1").arg(name), &r, &qe);
                QStringList rows;
                for (const QVariantList &row : std::as_const(r.rows)) {
                    QStringList cells;
                    for (const QVariant &v : row) {
                        cells.append(v.isNull() ? QStringLiteral("<NULL>") : (v.typeId() == QMetaType::QByteArray ? QString::fromLatin1(v.toByteArray().toHex()) : v.toString()));
                    }
                    rows.append(cells.join(QLatin1Char('|')));
                }
                rows.sort();
                s.rows.insert(key, rows);
            }
        }
    }
    if (engine == Engine::PostgreSQL) {
        QueryResult r;
        DbError qe;
        c->execute(QStringLiteral("SELECT schemaname || '.' || sequencename || '=' || coalesce(last_value::text, 'null') FROM pg_sequences ORDER BY 1"), &r, &qe);
        for (const auto &row : std::as_const(r.rows)) {
            s.sequences.append(row.value(0).toString());
        }
    }
    return s;
}

void compareSnapshots(const Snapshot &a, const Snapshot &b)
{
    QCOMPARE(b.ddl.keys(), a.ddl.keys());
    for (auto it = a.ddl.cbegin(); it != a.ddl.cend(); ++it) {
        QVERIFY2(!it.value().isEmpty(), qPrintable(it.key()));
        QCOMPARE(b.ddl.value(it.key()), it.value());
    }
    QCOMPARE(b.rows.keys(), a.rows.keys());
    for (auto it = a.rows.cbegin(); it != a.rows.cend(); ++it) {
        QCOMPARE(b.rows.value(it.key()).size(), it.value().size());
        QCOMPARE(b.rows.value(it.key()), it.value());
    }
    QCOMPARE(b.sequences, a.sequences);
}

QString readAll(const QString &path)
{
    SqlFileReader reader;
    QString error;
    if (!reader.open(path, &error)) {
        return {};
    }
    QByteArray all;
    while (!reader.atEnd()) {
        all += reader.read(1 << 20, &error);
    }
    return QString::fromUtf8(all);
}

bool runImport(Connection *c, const QString &path, SqlImportOptions options, SqlImportStatus *status, QStringList *errors)
{
    SqlImporter importer;
    importer.onError = [errors](const SqlImportError &e) {
        errors->append(QStringLiteral("riga %1: %2 — %3").arg(e.line).arg(e.error.message, e.sql.left(200)));
    };
    QString fatal;
    const bool ok = importer.run(c, path, options, nullptr, status, &fatal);
    if (!ok) {
        errors->append(fatal);
    }
    return ok;
}
} // namespace

class SqlDumpTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void fileWriterAndReader()
    {
        QTemporaryDir dir;
        for (const QString &name : {QStringLiteral("a.sql"), QStringLiteral("a.sql.gz")}) {
            const QString path = dir.filePath(name);
            {
                SqlFileWriter w;
                QString error;
                QVERIFY(w.open(path, &error));
                QVERIFY(!QFile::exists(path)); // solo .part finché non si conferma
                for (int i = 0; i < 20000; ++i) {
                    QVERIFY(w.write(QStringLiteral("SELECT 'àèìòù €', %1;\n").arg(i)));
                }
                QVERIFY(w.commit(&error));
            }
            QVERIFY(QFile::exists(path));
            QVERIFY(!QFile::exists(path + QStringLiteral(".part")));
            SqlFileReader r;
            QString error;
            QVERIFY(r.open(path, &error));
            QCOMPARE(r.isCompressed(), isGzipPath(path));
            const QString text = readAll(path);
            QCOMPARE(text.count(QLatin1Char('\n')), 20000);
            QVERIFY(text.contains(QStringLiteral("'àèìòù €', 19999;")));
        }
        // Senza commit non resta nulla.
        {
            SqlFileWriter w;
            QString error;
            QVERIFY(w.open(dir.filePath(QStringLiteral("b.sql")), &error));
            w.write(QStringLiteral("x"));
        }
        QVERIFY(!QFile::exists(dir.filePath(QStringLiteral("b.sql"))));
        QVERIFY(!QFile::exists(dir.filePath(QStringLiteral("b.sql.part"))));
        QCOMPARE(SqlDumper::suggestedFileName(QStringLiteral("db"), {}, false), QStringLiteral("db.sql"));
        QCOMPARE(SqlDumper::suggestedFileName(QStringLiteral("db"), {QStringLiteral("t")}, true), QStringLiteral("db.t.sql.gz"));
    }

    void importChunksAndErrors()
    {
        // Istruzioni e caratteri multibyte a cavallo dei blocchi, corpi
        // BEGIN…END dei trigger, errori con e senza "continua".
        QTemporaryDir dir;
        const QString db = dir.filePath(QStringLiteral("i.sqlite"));
        auto c = connectTo(Engine::SQLite, QString(), false, db);
        QVERIFY(c);
        const QString path = dir.filePath(QStringLiteral("i.sql"));
        {
            SqlFileWriter w;
            QString error;
            QVERIFY(w.open(path, &error));
            w.write(QStringLiteral("CREATE TABLE t (id INTEGER PRIMARY KEY, testo TEXT);\nCREATE TABLE log (n INTEGER);\n"));
            w.write(QStringLiteral("CREATE TRIGGER trg AFTER INSERT ON t BEGIN\n  INSERT INTO log VALUES (NEW.id);\n  INSERT INTO log VALUES (-NEW.id);\nEND;\n"));
            for (int i = 1; i <= 300; ++i) {
                w.write(QStringLiteral("INSERT INTO t VALUES (%1, '%2'); -- commento ; con punto e virgola\n").arg(i).arg(QString(i % 7 + 1, QChar(0x20ac))));
            }
            w.write(QStringLiteral("INSERT INTO non_esiste VALUES (1);\nINSERT INTO t VALUES (1000, 'fine')"));
            QVERIFY(w.commit(&error));
        }
        SqlImportOptions options;
        options.chunkSize = 97; // blocchi minuscoli: ogni istruzione ne attraversa diversi
        SqlImportStatus status;
        QStringList errors;
        QVERIFY(!runImport(c.get(), path, options, &status, &errors)); // si ferma al primo errore
        QCOMPARE(status.errors, 1);
        QVERIFY2(errors.first().startsWith(QStringLiteral("riga 307:")), qPrintable(errors.join(QLatin1Char('\n'))));

        QVERIFY(exec(c.get(), QStringLiteral("DROP TABLE t; DROP TABLE log;")));
        options.continueOnError = true;
        errors.clear();
        QVERIFY(runImport(c.get(), path, options, &status, &errors));
        QCOMPARE(status.errors, 1);
        QCOMPARE(status.statements, 305);
        QCOMPARE(status.filePosition, status.fileSize);
        QueryResult r;
        DbError e;
        QVERIFY(c->execute(QStringLiteral("SELECT count(*), sum(length(testo)) FROM t"), &r, &e));
        QCOMPARE(r.rows.first().value(0).toInt(), 301);
        QVERIFY(c->execute(QStringLiteral("SELECT count(*) FROM log"), &r, &e));
        QCOMPARE(r.rows.first().value(0).toInt(), 602);
        QVERIFY(c->execute(QStringLiteral("SELECT testo FROM t WHERE id = 6"), &r, &e));
        QCOMPARE(r.rows.first().value(0).toString(), QString(7, QChar(0x20ac)));

        // Tutto in una transazione: con un errore non resta nulla.
        QVERIFY(exec(c.get(), QStringLiteral("DROP TABLE t; DROP TABLE log;")));
        options.continueOnError = false;
        options.singleTransaction = true;
        errors.clear();
        QVERIFY(!runImport(c.get(), path, options, &status, &errors));
        QVERIFY(c->execute(QStringLiteral("SELECT count(*) FROM sqlite_schema WHERE name = 't'"), &r, &e));
        QCOMPARE(r.rows.first().value(0).toInt(), 0);
    }

    void roundTrip_data()
    {
        QTest::addColumn<Engine>("engine");
        QTest::addColumn<bool>("gzip");
        QTest::addColumn<int>("rowsPerInsert");
        QTest::newRow("sqlite") << Engine::SQLite << false << 500;
        QTest::newRow("sqlite-gz-1") << Engine::SQLite << true << 1;
        QTest::newRow("mariadb") << Engine::MariaDB << false << 500;
        QTest::newRow("mysql-gz") << Engine::MySQL << true << 37;
        QTest::newRow("postgresql") << Engine::PostgreSQL << false << 500;
        QTest::newRow("postgresql-gz") << Engine::PostgreSQL << true << 1;
    }

    void roundTrip()
    {
        QFETCH(Engine, engine);
        QFETCH(bool, gzip);
        QFETCH(int, rowsPerInsert);
        if (engine != Engine::SQLite) {
            SKIP_WITHOUT_TEST_DB();
        }
        QTemporaryDir dir;
        const QString dumpPath = dir.filePath(gzip ? QStringLiteral("dump.sql.gz") : QStringLiteral("dump.sql"));

        // Sorgente.
        QString sourceDb = QStringLiteral("sqlnav_test");
        QString sourceFile;
        if (engine == Engine::SQLite) {
            sourceDb = QStringLiteral("main");
            sourceFile = dir.filePath(QStringLiteral("sorgente.sqlite"));
            QVERIFY(QFile::copy(QStringLiteral(SQLNAV_SOURCE_DIR "/dev/data/sqlnav_test.sqlite"), sourceFile));
        }
        // MySQL 8: le routine create da root si leggono solo con SHOW_ROUTINE,
        // che l'utente di prova non ha: la sorgente si legge come root.
        auto source = connectTo(engine, engine == Engine::SQLite ? QString() : sourceDb, engine == Engine::MySQL, sourceFile);
        QVERIFY(source);

        SqlDumper dumper;
        QStringList log;
        dumper.onLog = [&log](const QString &line) {
            log.append(line);
        };
        SqlDumpOptions options;
        options.database = sourceDb;
        options.rowsPerInsert = rowsPerInsert;
        SqlDumpStatus status;
        QString fatal;
        QVERIFY2(dumper.run(source.get(), options, dumpPath, nullptr, &status, &fatal), qPrintable(fatal));
        QVERIFY2(status.errors == 0, qPrintable(log.join(QLatin1Char('\n'))));
        QVERIFY(status.rows > 1000);
        QCOMPARE(status.objectsDone, status.objectsTotal);
        QVERIFY(QFile::exists(dumpPath));
        const Snapshot before = snapshot(source.get(), sourceDb);
        QVERIFY(!before.ddl.isEmpty());

        // Destinazione vuota.
        std::unique_ptr<Connection> target;
        QString targetDb = kRestore;
        QString targetFile;
        switch (engine) {
        case Engine::SQLite:
            targetDb = QStringLiteral("main");
            targetFile = dir.filePath(QStringLiteral("destinazione.sqlite"));
            target = connectTo(engine, QString(), false, targetFile);
            break;
        case Engine::MySQL:
        case Engine::MariaDB:
            // Come root: con il log binario attivo, solo chi ha SUPER crea
            // funzioni e trigger senza log_bin_trust_function_creators.
            target = connectTo(engine, QString(), true);
            QVERIFY(target);
            QVERIFY(exec(target.get(), QStringLiteral("DROP DATABASE IF EXISTS sqlnav_rt")));
            QVERIFY(exec(target.get(), QStringLiteral("CREATE DATABASE sqlnav_rt CHARACTER SET utf8mb4 COLLATE utf8mb4_unicode_ci")));
            QVERIFY(exec(target.get(), QStringLiteral("USE sqlnav_rt")));
            break;
        case Engine::PostgreSQL: {
            auto admin = connectTo(engine, QStringLiteral("postgres"));
            QVERIFY(admin);
            QVERIFY(exec(admin.get(), QStringLiteral("DROP DATABASE IF EXISTS sqlnav_rt")));
            QVERIFY(exec(admin.get(), QStringLiteral("CREATE DATABASE sqlnav_rt")));
            target = connectTo(engine, kRestore);
            break;
        }
        }
        QVERIFY(target);

        SqlImportOptions importOptions;
        importOptions.chunkSize = 4096; // anche DELIMITER e corpi $$ a cavallo dei blocchi
        SqlImportStatus importStatus;
        QStringList errors;
        const bool imported = runImport(target.get(), dumpPath, importOptions, &importStatus, &errors);
        if (!imported) {
            const QString text = readAll(dumpPath);
            qWarning("%s", qPrintable(text.left(4000)));
        }
        QVERIFY2(imported, qPrintable(errors.join(QLatin1Char('\n'))));
        QCOMPARE(importStatus.errors, 0);

        const Snapshot after = snapshot(target.get(), targetDb);
        compareSnapshots(before, after);

        // Il file si può rieseguire sullo stesso database (DROP … IF EXISTS).
        errors.clear();
        QVERIFY2(runImport(target.get(), dumpPath, importOptions, &importStatus, &errors), qPrintable(errors.join(QLatin1Char('\n'))));
        compareSnapshots(before, snapshot(target.get(), targetDb));

        // Pulizia.
        target.reset();
        if (engine == Engine::MySQL || engine == Engine::MariaDB) {
            auto root = connectTo(engine, QString(), true);
            QVERIFY(root && exec(root.get(), QStringLiteral("DROP DATABASE sqlnav_rt")));
        } else if (engine == Engine::PostgreSQL) {
            auto admin = connectTo(engine, QStringLiteral("postgres"));
            QVERIFY(admin && exec(admin.get(), QStringLiteral("DROP DATABASE sqlnav_rt")));
        }
    }

    /// PostgreSQL: con partizioni e INHERITS ogni riga si scrive una volta sola,
    /// il file si può eseguire e il dump avvisa.
    void childTables()
    {
        SKIP_WITHOUT_TEST_DB();
        const auto scalar = [](Connection *c, const QString &sql) {
            QueryResult r;
            DbError e;
            return c->execute(sql, &r, &e) ? r.rows.value(0).value(0).toString() : e.message;
        };
        auto admin = connectTo(Engine::PostgreSQL, QStringLiteral("postgres"));
        QVERIFY(admin);
        for (const char *sql : {"DROP DATABASE IF EXISTS sqlnav_pa", "DROP DATABASE IF EXISTS sqlnav_pb", "CREATE DATABASE sqlnav_pa", "CREATE DATABASE sqlnav_pb"}) {
            QVERIFY(exec(admin.get(), QString::fromLatin1(sql)));
        }
        auto source = connectTo(Engine::PostgreSQL, QStringLiteral("sqlnav_pa"));
        QVERIFY(source);
        QVERIFY(exec(source.get(),
                     QStringLiteral("CREATE TABLE vendite (id int, data date) PARTITION BY RANGE (data);"
                                    "CREATE TABLE vendite_2025 PARTITION OF vendite FOR VALUES FROM ('2025-01-01') TO ('2026-01-01');"
                                    "CREATE TABLE vendite_2026 PARTITION OF vendite FOR VALUES FROM ('2026-01-01') TO ('2027-01-01') PARTITION BY LIST (id);"
                                    "CREATE TABLE vendite_2026_a PARTITION OF vendite_2026 DEFAULT;"
                                    "INSERT INTO vendite VALUES (1, '2025-05-01'), (2, '2026-05-01');"
                                    "CREATE TABLE base (id int);"
                                    "CREATE TABLE figlia (extra int) INHERITS (base);"
                                    "INSERT INTO base VALUES (1);"
                                    "INSERT INTO figlia VALUES (2, 20);")));
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("p.sql"));
        SqlDumper dumper;
        QStringList log;
        dumper.onLog = [&log](const QString &line) {
            log.append(line);
        };
        SqlDumpOptions options;
        options.database = QStringLiteral("sqlnav_pa");
        SqlDumpStatus status;
        QString fatal;
        QVERIFY2(dumper.run(source.get(), options, path, nullptr, &status, &fatal), qPrintable(fatal));
        QCOMPARE(status.errors, 0);
        QCOMPARE(status.rows, 4); // 2 + 1 + 1, senza ripetizioni
        QCOMPARE(readAll(path).count(QStringLiteral("-- WARNING:")), 3); // vendite, vendite_2026, base
        QCOMPARE(log.filter(QStringLiteral("public.vendite is partitioned")).size(), 1);

        auto target = connectTo(Engine::PostgreSQL, QStringLiteral("sqlnav_pb"));
        QVERIFY(target);
        SqlImportStatus importStatus;
        QStringList errors;
        QVERIFY2(runImport(target.get(), path, SqlImportOptions(), &importStatus, &errors), qPrintable(errors.join(QLatin1Char('\n'))));
        QCOMPARE(scalar(target.get(), QStringLiteral("SELECT count(*) FROM vendite")), QStringLiteral("0"));
        QCOMPARE(scalar(target.get(), QStringLiteral("SELECT count(*) FROM vendite_2025")), QStringLiteral("1"));
        QCOMPARE(scalar(target.get(), QStringLiteral("SELECT count(*) FROM vendite_2026_a")), QStringLiteral("1"));
        QCOMPARE(scalar(target.get(), QStringLiteral("SELECT count(*) FROM base")), QStringLiteral("1"));
        QCOMPARE(scalar(target.get(), QStringLiteral("SELECT extra FROM figlia")), QStringLiteral("20"));

        // Solo la tabella madre: si leggono tutte le righe e l'avviso è diverso.
        log.clear();
        options.tables = {QStringLiteral("public.vendite")};
        QVERIFY2(dumper.run(source.get(), options, path, nullptr, &status, &fatal), qPrintable(fatal));
        QCOMPARE(status.rows, 2);
        QCOMPARE(log.filter(QStringLiteral("does not include all its partitions")).size(), 1);

        source.reset();
        target.reset();
        QVERIFY(exec(admin.get(), QStringLiteral("DROP DATABASE sqlnav_pa")));
        QVERIFY(exec(admin.get(), QStringLiteral("DROP DATABASE sqlnav_pb")));
    }

    void partialDump()
    {
        // Solo alcune tabelle, solo struttura o solo dati (SQLite).
        QTemporaryDir dir;
        const QString sourceFile = dir.filePath(QStringLiteral("s.sqlite"));
        QVERIFY(QFile::copy(QStringLiteral(SQLNAV_SOURCE_DIR "/dev/data/sqlnav_test.sqlite"), sourceFile));
        auto source = connectTo(Engine::SQLite, QString(), false, sourceFile);
        QVERIFY(source);
        SqlDumper dumper;
        SqlDumpOptions options;
        options.database = QStringLiteral("main");
        options.tables = {QStringLiteral("prodotti"), QStringLiteral("categorie")};
        options.data = false;
        const QString path = dir.filePath(QStringLiteral("p.sql"));
        QString fatal;
        SqlDumpStatus status;
        QVERIFY2(dumper.run(source.get(), options, path, nullptr, &status, &fatal), qPrintable(fatal));
        const QString text = readAll(path);
        QVERIFY(text.contains(QStringLiteral("CREATE TABLE categorie")) || text.contains(QStringLiteral("CREATE TABLE \"categorie\"")));
        QVERIFY(!text.contains(QStringLiteral("INSERT INTO")));
        QVERIFY(!text.contains(QStringLiteral("clienti")));
        QVERIFY(!text.contains(QStringLiteral("CREATE VIEW")));
        // categorie prima di prodotti (chiave esterna).
        QVERIFY(text.indexOf(QStringLiteral("structure for categorie")) < text.indexOf(QStringLiteral("structure for prodotti")));

        options.structure = false;
        options.data = true;
        QVERIFY2(dumper.run(source.get(), options, path, nullptr, &status, &fatal), qPrintable(fatal));
        const QString data = readAll(path);
        QVERIFY(!data.contains(QStringLiteral("CREATE TABLE")));
        QVERIFY(data.contains(QStringLiteral("INSERT INTO \"prodotti\"")));

        options.tables = {QStringLiteral("non_esiste")};
        QVERIFY(!dumper.run(source.get(), options, path, nullptr, &status, &fatal));
        QVERIFY(!fatal.isEmpty());
    }

    void stopRemovesFile()
    {
        QTemporaryDir dir;
        const QString sourceFile = dir.filePath(QStringLiteral("s.sqlite"));
        QVERIFY(QFile::copy(QStringLiteral(SQLNAV_SOURCE_DIR "/dev/data/sqlnav_test.sqlite"), sourceFile));
        auto source = connectTo(Engine::SQLite, QString(), false, sourceFile);
        QVERIFY(source);
        std::atomic_bool stop{false};
        SqlDumper dumper;
        dumper.onLog = [&stop](const QString &line) {
            if (line.contains(QLatin1String("data"))) {
                stop = true; // all'inizio dei dati
            }
        };
        SqlDumpOptions options;
        options.database = QStringLiteral("main");
        const QString path = dir.filePath(QStringLiteral("x.sql"));
        QString fatal;
        SqlDumpStatus status;
        QVERIFY(!dumper.run(source.get(), options, path, &stop, &status, &fatal));
        QVERIFY(!fatal.isEmpty());
        QVERIFY(!QFile::exists(path));
        QVERIFY(!QFile::exists(path + QStringLiteral(".part")));
    }
};

QTEST_GUILESS_MAIN(SqlDumpTest)
#include "sqldumptest.moc"
