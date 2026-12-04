// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only
//
// Designer di tabelle: lettura del progetto, generazione di CREATE/ALTER ed
// esecuzione. SQLite usa file temporanei; i tre server richiedono i DB di
// prova (SQLNAV_TEST_DB=1). Sui server il test scrive solo nel database
// sqlnav_dt (MySQL/MariaDB) o nello schema sqlnav_dt di sqlnav_test
// (PostgreSQL), che crea ed elimina.

#include "core/catalog/catalog.h"
#include "core/connection/session.h"
#include "core/design/objectsource.h"
#include "core/design/tabledesign.h"
#include "core/design/tabledesign_p.h"
#include "core/driver/connection.h"
#include "testenv.h"

#include <QFile>
#include <QTemporaryDir>
#include <QTest>

using namespace SQLNav::Core;

Q_DECLARE_METATYPE(SQLNav::Core::Engine)

namespace
{
const QString kScratch = QStringLiteral("sqlnav_dt");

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

QStringList column(Connection *c, const QString &sql)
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

/// Progetto senza ciò che dipende da dove sta la tabella: per confrontare un
/// progetto atteso con quello riletto dal database.
TableDesign normalized(TableDesign d)
{
    d.database.clear();
    d.schema.clear();
    d.originalName.clear();
    d.autoIncrementValue.clear();
    for (auto &c : d.columns) {
        c.originalName.clear();
    }
    for (auto &i : d.indexes) {
        i.originalName.clear();
    }
    for (auto &f : d.foreignKeys) {
        f.originalName.clear();
    }
    for (auto &c : d.checks) {
        c.originalName.clear();
    }
    for (auto &t : d.triggers) {
        t.originalName.clear();
    }
    return d;
}

QString describe(const TableDesign &d)
{
    QStringList out;
    out.append(QStringLiteral("table %1 pk=%2(%3) engine=%4 coll=%5 comment=%6 wr=%7 strict=%8")
                   .arg(d.name, d.primaryKeyName, d.primaryKey.join(QLatin1Char(',')), d.mysqlEngine, d.collation, d.comment)
                   .arg(d.withoutRowid)
                   .arg(d.strict));
    for (const auto &c : d.columns) {
        out.append(QStringLiteral("  col %1 [%2] nn=%3 def=%4 ai=%5/%6 gen=%7/%8 coll=%9 onupd=%10 comment=%11")
                       .arg(c.name, c.type)
                       .arg(c.notNull)
                       .arg(c.defaultValue)
                       .arg(c.autoIncrement)
                       .arg(c.identityAlways)
                       .arg(c.generated)
                       .arg(c.generatedStored)
                       .arg(c.collation, c.onUpdate, c.comment));
    }
    for (const auto &i : d.indexes) {
        out.append(QStringLiteral("  idx %1 (%2) u=%3 m=%4 where=%5 cons=%6").arg(i.name, i.columns.join(QLatin1Char(','))).arg(i.unique).arg(i.method, i.where).arg(i.constraint));
    }
    for (const auto &f : d.foreignKeys) {
        out.append(QStringLiteral("  fk %1 (%2) -> %3.%4(%5) del=%6 upd=%7")
                       .arg(f.name, f.columns.join(QLatin1Char(',')), f.refSchema, f.refTable, f.refColumns.join(QLatin1Char(',')), f.onDelete, f.onUpdate));
    }
    for (const auto &c : d.checks) {
        out.append(QStringLiteral("  check %1: %2").arg(c.name, c.expression));
    }
    for (const auto &t : d.triggers) {
        out.append(QStringLiteral("  trigger %1: %2").arg(t.name, t.definition.simplified()));
    }
    return out.join(QLatin1Char('\n'));
}

#define COMPARE_DESIGN(actual, expected)                                                                                                                       \
    do {                                                                                                                                                       \
        const QString a_ = describe(normalized(actual));                                                                                                       \
        const QString e_ = describe(normalized(expected));                                                                                                     \
        if (a_ != e_)                                                                                                                                          \
            qWarning("atteso:\n%s\nletto:\n%s", qPrintable(e_), qPrintable(a_));                                                                               \
        QCOMPARE(a_, e_);                                                                                                                                      \
        QVERIFY(normalized(actual) == normalized(expected));                                                                                                  \
    } while (false)

struct Source {
    QString database; // MySQL; "main" per SQLite
    QString schema; // PostgreSQL
    QString table;
};

/// Tabelle del database di prova.
QList<Source> sourceTables(Connection *c, const QString &database)
{
    auto catalog = Catalog::create(c->engine());
    DbError e;
    QStringList schemas{QString()};
    if (c->engine() == Engine::PostgreSQL) {
        schemas = catalog->schemas(c, &e);
        schemas.removeAll(kScratch);
    }
    QList<Source> out;
    for (const QString &schema : std::as_const(schemas)) {
        const QList<ObjectInfo> objects = catalog->objects(c, database, schema, &e);
        for (const ObjectInfo &o : objects) {
            if (o.ref.kind == ObjectKind::Table) {
                out.append({database, schema, o.ref.name});
            }
        }
    }
    return out;
}

QString sqliteTestCopy(const QTemporaryDir &dir)
{
    const QString file = dir.filePath(QStringLiteral("prova.sqlite"));
    QFile::copy(QStringLiteral(SQLNAV_SOURCE_DIR "/dev/data/sqlnav_test.sqlite"), file);
    QFile::setPermissions(file, QFile::ReadOwner | QFile::WriteOwner);
    return file;
}

bool apply(Connection *c, const DesignScript &script)
{
    DbError e;
    QString failed;
    if (!runDesignScript(c, script, &e, &failed)) {
        qWarning("%s\n→ %s\nscript:\n%s", qPrintable(failed), qPrintable(e.message), qPrintable(script.text()));
        return false;
    }
    return true;
}

/// Spazio di prova sui server: database (MySQL) o schema (PostgreSQL).
std::unique_ptr<Connection> openScratch(Engine engine)
{
    if (engine == Engine::PostgreSQL) {
        auto c = connectTo(engine, QStringLiteral("sqlnav_test"));
        if (c && exec(c.get(), QStringLiteral("DROP SCHEMA IF EXISTS sqlnav_dt CASCADE")) && exec(c.get(), QStringLiteral("CREATE SCHEMA sqlnav_dt"))) {
            return c;
        }
        return nullptr;
    }
    // Come root: con il log binario, solo chi ha SUPER crea i trigger.
    auto c = connectTo(engine, QString(), true);
    if (c && exec(c.get(), QStringLiteral("DROP DATABASE IF EXISTS sqlnav_dt"))
        && exec(c.get(), QStringLiteral("CREATE DATABASE sqlnav_dt CHARACTER SET utf8mb4 COLLATE utf8mb4_unicode_ci")) && exec(c.get(), QStringLiteral("USE sqlnav_dt"))) {
        return c;
    }
    return nullptr;
}

void dropScratch(Connection *c)
{
    if (c->engine() == Engine::PostgreSQL) {
        exec(c, QStringLiteral("DROP SCHEMA IF EXISTS sqlnav_dt CASCADE"));
    } else if (c->engine() != Engine::SQLite) {
        exec(c, QStringLiteral("DROP DATABASE IF EXISTS sqlnav_dt"));
    }
}

void addEngines()
{
    QTest::addColumn<Engine>("engine");
    QTest::newRow("sqlite") << Engine::SQLite;
    QTest::newRow("mariadb") << Engine::MariaDB;
    QTest::newRow("mysql") << Engine::MySQL;
    QTest::newRow("postgresql") << Engine::PostgreSQL;
}
} // namespace

class TableDesignTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void parseSqlite()
    {
        const SqliteCreateTable t = parseSqliteCreateTable(QStringLiteral(
            "CREATE TABLE \"a b\" (\n"
            "  id INTEGER PRIMARY KEY AUTOINCREMENT,\n"
            "  nome TEXT COLLATE NOCASE NOT NULL CHECK (length(nome) > 0),\n"
            "  doppio INTEGER GENERATED ALWAYS AS (id * 2) STORED,\n"
            "  [padre] INTEGER REFERENCES \"a b\"(id) ON DELETE CASCADE,\n"
            "  CONSTRAINT ck_x CHECK (id > 0 AND nome <> 'x, y'),\n"
            "  CONSTRAINT fk_y FOREIGN KEY (padre) REFERENCES \"a b\" (id)\n"
            ") WITHOUT ROWID, STRICT"));
        QVERIFY(t.columns.value(QStringLiteral("id")).autoIncrement);
        QCOMPARE(t.columns.value(QStringLiteral("nome")).collation, QStringLiteral("NOCASE"));
        QCOMPARE(t.columns.value(QStringLiteral("doppio")).generated, QStringLiteral("id * 2"));
        QVERIFY(t.columns.value(QStringLiteral("doppio")).generatedStored);
        QVERIFY(t.columns.contains(QStringLiteral("padre")));
        QCOMPARE(t.checks.size(), 2);
        QCOMPARE(t.checks.at(0).expression, QStringLiteral("length(nome) > 0"));
        QCOMPARE(t.checks.at(1).name, QStringLiteral("ck_x"));
        QCOMPARE(t.checks.at(1).expression, QStringLiteral("id > 0 AND nome <> 'x, y'"));
        QCOMPARE(t.foreignKeyNames, (QStringList{QString(), QStringLiteral("fk_y")}));
        QVERIFY(t.withoutRowid);
        QVERIFY(t.strict);

        const SqliteCreateIndex i = parseSqliteCreateIndex(QStringLiteral("CREATE UNIQUE INDEX ix ON t (lower(nome), \"id\" DESC) WHERE id > 10"));
        QCOMPARE(i.columns, (QStringList{QStringLiteral("lower(nome)"), QStringLiteral("\"id\" DESC")}));
        QCOMPARE(i.where, QStringLiteral("id > 10"));
    }

    void validate()
    {
        TableDesign d = newTableDesign(Engine::MySQL, QStringLiteral("db"), QString());
        QVERIFY(!validateDesign(d).isEmpty()); // senza nome
        d.name = QStringLiteral("t");
        QVERIFY(validateDesign(d).isEmpty());
        d.columns.append(d.columns.first());
        QVERIFY(!validateDesign(d).isEmpty()); // colonna doppia
    }

    void createScriptText()
    {
        TableDesign d = newTableDesign(Engine::SQLite, QStringLiteral("main"), QString());
        d.name = QStringLiteral("t");
        DesignColumn c;
        c.name = QStringLiteral("nome");
        c.type = QStringLiteral("TEXT");
        c.notNull = true;
        c.defaultValue = QStringLiteral("'x'");
        d.columns.append(c);
        d.indexes.append({QString(), QStringLiteral("ix_nome"), {QStringLiteral("nome")}, false, QString(), QString(), false});
        const DesignScript s = designScript({}, d);
        QCOMPARE(s.body.size(), 2);
        QCOMPARE(s.body.at(0), QStringLiteral("CREATE TABLE \"main\".\"t\" (\n    \"id\" INTEGER PRIMARY KEY,\n    \"nome\" TEXT NOT NULL DEFAULT 'x'\n)"));
        QCOMPARE(s.body.at(1), QStringLiteral("CREATE INDEX \"main\".\"ix_nome\" ON \"t\" (\"nome\")"));
        QVERIFY(s.text().startsWith(QStringLiteral("BEGIN;\n")));
    }

    /// Il progetto di ogni tabella confrontato con sé stesso non genera SQL.
    void unchangedIsEmpty_data()
    {
        addEngines();
    }
    void unchangedIsEmpty()
    {
        QFETCH(Engine, engine);
        QTemporaryDir dir;
        std::unique_ptr<Connection> c;
        QString database = QStringLiteral("sqlnav_test");
        if (engine == Engine::SQLite) {
            c = connectTo(engine, QString(), false, sqliteTestCopy(dir));
            database = QStringLiteral("main");
        } else {
            SKIP_WITHOUT_TEST_DB();
            c = connectTo(engine, database);
        }
        QVERIFY(c);
        const QList<Source> tables = sourceTables(c.get(), database);
        QVERIFY(tables.size() >= 6);
        for (const Source &t : tables) {
            TableDesign d;
            DbError e;
            QVERIFY2(loadTableDesign(c.get(), t.database, t.schema, t.table, &d, &e), qPrintable(t.table + QStringLiteral(": ") + e.message));
            QCOMPARE(d.name, t.table);
            QVERIFY(!d.columns.isEmpty());
            QVERIFY2(validateDesign(d).isEmpty(), qPrintable(validateDesign(d).join(QLatin1Char('\n'))));
            const DesignScript s = designScript(d, d);
            QVERIFY2(s.isEmpty(), qPrintable(t.table + QStringLiteral(":\n") + s.text()));
        }
    }

    /// Ogni tabella ricreata da CREATE (senza trigger) si rilegge uguale.
    void recreate_data()
    {
        addEngines();
    }
    void recreate()
    {
        QFETCH(Engine, engine);
        QTemporaryDir dir;
        std::unique_ptr<Connection> source, target;
        QString database = QStringLiteral("sqlnav_test");
        if (engine == Engine::SQLite) {
            source = connectTo(engine, QString(), false, sqliteTestCopy(dir));
            target = connectTo(engine, QString(), false, dir.filePath(QStringLiteral("vuoto.sqlite")));
            database = QStringLiteral("main");
        } else {
            SKIP_WITHOUT_TEST_DB();
            source = connectTo(engine, database);
            target = openScratch(engine);
        }
        QVERIFY(source && target);

        QList<TableDesign> pending;
        for (const Source &t : sourceTables(source.get(), database)) {
            TableDesign d;
            DbError e;
            QVERIFY2(loadTableDesign(source.get(), t.database, t.schema, t.table, &d, &e), qPrintable(e.message));
            pending.append(d);
        }
        // Ordine di creazione: prima le tabelle a cui puntano le chiavi
        // esterne nello stesso database/schema.
        QStringList created;
        QList<TableDesign> sources;
        while (!pending.isEmpty()) {
            qsizetype pick = -1;
            for (qsizetype i = 0; i < pending.size() && pick < 0; ++i) {
                bool ready = true;
                for (const DesignForeignKey &fk : pending.at(i).foreignKeys) {
                    if (fk.refSchema.isEmpty() && fk.refTable != pending.at(i).name && !created.contains(fk.refTable)) {
                        ready = false;
                    }
                }
                if (ready) {
                    pick = i;
                }
            }
            QVERIFY2(pick >= 0, "dipendenze circolari tra le tabelle di prova");
            sources.append(pending.takeAt(pick));
            created.append(sources.last().name);
        }
        for (const TableDesign &original : std::as_const(sources)) {
            TableDesign d = original;
            d.originalName.clear();
            d.triggers.clear();
            d.database = engine == Engine::SQLite ? QStringLiteral("main") : kScratch;
            d.schema = kScratch;
            const DesignScript s = designScript({}, d);
            QVERIFY(!s.isEmpty());
            QVERIFY(apply(target.get(), s));

            TableDesign back;
            DbError e;
            QVERIFY2(loadTableDesign(target.get(), d.database, d.schema, d.name, &back, &e), qPrintable(e.message));
            TableDesign expected = original;
            expected.triggers.clear();
            COMPARE_DESIGN(back, expected);
        }
        dropScratch(target.get());
    }

    /// Modifiche su una tabella con dati: campi rinominati, spostati, nuovi ed
    /// eliminati, cambi di tipo, indici, vincoli, trigger, nome della tabella.
    void modify_data()
    {
        addEngines();
    }
    void modify()
    {
        QFETCH(Engine, engine);
        QTemporaryDir dir;
        std::unique_ptr<Connection> c;
        if (engine == Engine::SQLite) {
            c = connectTo(engine, QString(), false, dir.filePath(QStringLiteral("m.sqlite")));
        } else {
            SKIP_WITHOUT_TEST_DB();
            c = openScratch(engine);
        }
        QVERIFY(c);
        const bool mysql = engine == Engine::MySQL || engine == Engine::MariaDB;
        const bool pg = engine == Engine::PostgreSQL;
        const QString db = engine == Engine::SQLite ? QStringLiteral("main") : kScratch;
        auto qualified = [&](const QString &table) {
            return (pg ? c->quoteIdentifier(kScratch) : c->quoteIdentifier(db)) + QLatin1Char('.') + c->quoteIdentifier(table);
        };
        auto reload = [&](const QString &table, TableDesign *out) {
            DbError e;
            const bool ok = loadTableDesign(c.get(), db, kScratch, table, out, &e);
            if (!ok) {
                qWarning("%s", qPrintable(e.message));
            }
            return ok;
        };

        // Tabella di riferimento per le chiavi esterne.
        TableDesign ref = newTableDesign(engine, db, kScratch);
        ref.name = QStringLiteral("gruppi");
        QVERIFY(apply(c.get(), designScript({}, ref)));
        QVERIFY(exec(c.get(), QStringLiteral("INSERT INTO %1 (id) VALUES (1), (2)").arg(qualified(QStringLiteral("gruppi")))));

        // Tabella iniziale.
        const QString intType = mysql ? QStringLiteral("int") : (pg ? QStringLiteral("integer") : QStringLiteral("INTEGER"));
        const QString textType = mysql ? QStringLiteral("varchar(50)") : (pg ? QStringLiteral("character varying(50)") : QStringLiteral("TEXT"));
        TableDesign d = newTableDesign(engine, db, kScratch);
        d.name = QStringLiteral("prova");
        d.columns.append({QString(), QStringLiteral("nome"), textType, true, QStringLiteral("'senza nome'"), false, false, {}, false, {}, {}, {}});
        d.columns.append({QString(), QStringLiteral("qta"), intType, false, {}, false, false, {}, false, {}, {}, {}});
        d.columns.append({QString(), QStringLiteral("vecchio"), intType, false, {}, false, false, {}, false, {}, {}, {}});
        d.columns.append({QString(), QStringLiteral("gruppo"), ref.columns.first().type, false, {}, false, false, {}, false, {}, {}, {}});
        d.indexes.append({QString(), QStringLiteral("ix_prova_nome"), {QStringLiteral("nome")}, false, {}, {}, false});
        d.foreignKeys.append({QString(), QStringLiteral("fk_prova_gruppo"), {QStringLiteral("gruppo")}, {}, QStringLiteral("gruppi"), {QStringLiteral("id")}, {}, {}});
        if (pg) {
            d.primaryKeyName = QStringLiteral("prova_pkey");
        }
        QVERIFY(validateDesign(d).isEmpty());
        QVERIFY(apply(c.get(), designScript({}, d)));
        QVERIFY(exec(c.get(),
                     QStringLiteral("INSERT INTO %1 (id, nome, qta, vecchio, gruppo) VALUES (1, 'uno', 10, 7, 1), (2, 'due', 20, 7, 2), (3, 'tre', NULL, 7, NULL)")
                         .arg(qualified(QStringLiteral("prova")))));
        if (mysql) {
            // Collation predefinita del database e indice che InnoDB crea per
            // la chiave esterna.
            d.collation = QStringLiteral("utf8mb4_unicode_ci");
            d.indexes.prepend({QString(), QStringLiteral("fk_prova_gruppo"), {QStringLiteral("gruppo")}, false, {}, {}, false});
        }

        TableDesign original;
        QVERIFY(reload(QStringLiteral("prova"), &original));
        COMPARE_DESIGN(original, d);
        QVERIFY(designScript(original, original).isEmpty());

        // Modifiche.
        TableDesign m = original;
        m.name = QStringLiteral("prova2");
        DesignColumn &nome = m.columns[1];
        nome.name = QStringLiteral("descrizione"); // rinomina
        m.columns[2].type = mysql ? QStringLiteral("bigint") : (pg ? QStringLiteral("bigint") : QStringLiteral("REAL")); // cambio di tipo
        m.columns[2].defaultValue = QStringLiteral("0");
        m.columns.removeAt(3); // elimina "vecchio"
        DesignColumn nota{QString(), QStringLiteral("nota"), textType, false, {}, false, false, {}, false, {}, {}, {}};
        if (!pg) {
            // Riordino: "qta" prima di "descrizione", "nota" in mezzo.
            m.columns.move(2, 1);
            m.columns.insert(2, nota);
        } else {
            m.columns.append(nota);
        }
        DesignIndex &ixNome = m.indexes[mysql ? 1 : 0];
        QCOMPARE(ixNome.name, QStringLiteral("ix_prova_nome"));
        ixNome.name = QStringLiteral("ix_prova_descr");
        ixNome.columns = {QStringLiteral("descrizione")};
        m.indexes.append({QString(), QStringLiteral("ux_prova_qta_nota"), {QStringLiteral("qta"), QStringLiteral("nota")}, true, {}, {}, false});
        // Forma in cui il server restituisce l'espressione (MySQL la riscrive).
        if (supportsCheckConstraints(c.get())) { // MySQL < 8.0.16 li ignora
            m.checks.append({QString(), QStringLiteral("ck_prova_qta"), mysql ? QStringLiteral("`qta` >= 0") : QStringLiteral("qta >= 0")});
        }
        m.foreignKeys.first().onDelete = QStringLiteral("SET NULL");
        QString trigger;
        switch (engine) {
        case Engine::SQLite:
            trigger = QStringLiteral("CREATE TRIGGER trg_prova AFTER INSERT ON prova2 BEGIN UPDATE prova2 SET nota = 'nuovo' WHERE id = NEW.id; END");
            break;
        case Engine::PostgreSQL:
            QVERIFY(exec(c.get(),
                         QStringLiteral("CREATE FUNCTION sqlnav_dt.trg_prova_fn() RETURNS trigger LANGUAGE plpgsql AS $$ BEGIN NEW.nota := 'nuovo'; RETURN NEW; END $$")));
            trigger = QStringLiteral("CREATE TRIGGER trg_prova BEFORE INSERT ON sqlnav_dt.prova2 FOR EACH ROW EXECUTE FUNCTION sqlnav_dt.trg_prova_fn()");
            break;
        default:
            trigger = QStringLiteral("CREATE TRIGGER trg_prova BEFORE INSERT ON prova2 FOR EACH ROW SET NEW.nota = 'nuovo'");
            break;
        }
        m.triggers.append({QString(), QStringLiteral("trg_prova"), trigger});
        QVERIFY(validateDesign(m).isEmpty());

        const DesignScript s = designScript(original, m);
        QVERIFY(!s.isEmpty());
        QVERIFY2(s.warnings.join(QLatin1Char('\n')).contains(QStringLiteral("vecchio")), qPrintable(s.warnings.join(QLatin1Char('\n'))));
        qDebug("%s", qPrintable(s.text()));
        QVERIFY(apply(c.get(), s));

        TableDesign after;
        QVERIFY(reload(QStringLiteral("prova2"), &after));
        // Il trigger riletto è il testo salvato dal server: si confronta a parte.
        QCOMPARE(after.triggers.size(), 1);
        QCOMPARE(after.triggers.first().name, QStringLiteral("trg_prova"));
        TableDesign expected = m;
        expected.triggers.clear();
        after.triggers.clear();
        COMPARE_DESIGN(after, expected);

        // Dati conservati.
        const QString t2 = qualified(QStringLiteral("prova2"));
        QCOMPARE(column(c.get(), QStringLiteral("SELECT id, descrizione, qta, gruppo FROM %1 ORDER BY id").arg(t2)),
                 (QStringList{QStringLiteral("1|uno|10|1"), QStringLiteral("2|due|20|2"), QStringLiteral("3|tre|<NULL>|<NULL>")}));
        // Il trigger e la chiave esterna funzionano.
        QVERIFY(exec(c.get(), QStringLiteral("INSERT INTO %1 (id, descrizione, qta) VALUES (4, 'quattro', 1)").arg(t2)));
        QCOMPARE(column(c.get(), QStringLiteral("SELECT nota FROM %1 WHERE id = 4").arg(t2)), QStringList{QStringLiteral("nuovo")});
        if (engine == Engine::SQLite) {
            QVERIFY(exec(c.get(), QStringLiteral("PRAGMA foreign_keys = ON")));
        }
        QVERIFY(exec(c.get(), QStringLiteral("DELETE FROM %1 WHERE id = 1").arg(qualified(QStringLiteral("gruppi")))));
        QCOMPARE(column(c.get(), QStringLiteral("SELECT gruppo FROM %1 WHERE id = 1").arg(t2)), QStringList{QStringLiteral("<NULL>")});
        // Il vincolo CHECK c'è.
        QueryResult r;
        DbError e;
        if (!m.checks.isEmpty()) {
            QVERIFY(!c->execute(QStringLiteral("INSERT INTO %1 (id, descrizione, qta) VALUES (5, 'x', -1)").arg(t2), &r, &e));
        }

        // Di nuovo nessuna differenza; poi si toglie tutto ciò che si è aggiunto.
        TableDesign current;
        QVERIFY(reload(QStringLiteral("prova2"), &current));
        QVERIFY2(designScript(current, current).isEmpty(), qPrintable(designScript(current, current).text()));
        TableDesign stripped = current;
        stripped.indexes.clear();
        stripped.checks.clear();
        stripped.foreignKeys.clear();
        stripped.triggers.clear();
        stripped.primaryKey.clear();
        stripped.columns.first().autoIncrement = false; // MySQL: AUTO_INCREMENT solo su una chiave
        QVERIFY(apply(c.get(), designScript(current, stripped)));
        TableDesign last;
        QVERIFY(reload(QStringLiteral("prova2"), &last));
        if (pg) {
            stripped.primaryKeyName.clear();
        }
        COMPARE_DESIGN(last, stripped);

        dropScratch(c.get());
    }

    // --- Viste e routine -------------------------------------------------------

    void checkSupport()
    {
        QTemporaryDir dir;
        auto sqlite = connectTo(Engine::SQLite, QString(), false, dir.filePath(QStringLiteral("c.sqlite")));
        QVERIFY(supportsCheckConstraints(sqlite.get()));
        if (!TestEnv::dbTestsEnabled()) {
            return;
        }
        // I container di prova (MySQL 8.4, MariaDB 11) applicano i CHECK.
        for (Engine e : {Engine::MariaDB, Engine::MySQL, Engine::PostgreSQL}) {
            auto c = openScratch(e);
            QVERIFY(c);
            if (e != Engine::MySQL || qEnvironmentVariableIsEmpty("SQLNAV_TEST_MYSQL_PORT")) {
                QVERIFY2(supportsCheckConstraints(c.get()), qPrintable(engineId(e)));
            }
        }
    }

    void objectHeader()
    {
        auto h = parseObjectHeader(Engine::PostgreSQL, QStringLiteral("-- nota\nCREATE OR REPLACE FUNCTION Vendite.\"Totale\"(p integer, q numeric(10,2)) RETURNS int"));
        QVERIFY(h);
        QCOMPARE(h->kind, ObjectKind::Function);
        QCOMPARE(h->schema, QStringLiteral("vendite"));
        QCOMPARE(h->name, QStringLiteral("Totale"));
        QCOMPARE(h->arguments, QStringLiteral("p integer, q numeric(10,2)"));
        h = parseObjectHeader(Engine::MariaDB, QStringLiteral("CREATE ALGORITHM=UNDEFINED DEFINER=`root`@`%` SQL SECURITY DEFINER VIEW `v_x` AS select 1"));
        QVERIFY(h);
        QCOMPARE(h->kind, ObjectKind::View);
        QCOMPARE(h->name, QStringLiteral("v_x"));
        h = parseObjectHeader(Engine::PostgreSQL, QStringLiteral("create materialized view mv as select 1"));
        QVERIFY(h);
        QCOMPARE(h->kind, ObjectKind::MaterializedView);
        QVERIFY(!parseObjectHeader(Engine::SQLite, QStringLiteral("CREATE TABLE t (x)")));

        // CREATE OR REPLACE aggiunto per le viste esistenti (MySQL).
        ObjectRef v;
        v.database = QStringLiteral("db");
        v.kind = ObjectKind::View;
        v.name = QStringLiteral("v_x");
        const DesignScript s = objectSaveScript(Engine::MySQL, v, {}, QStringLiteral("CREATE VIEW `v_x` AS SELECT 2;"));
        QCOMPARE(s.pre, QStringList{QStringLiteral("USE `db`")});
        QCOMPARE(s.body, QStringList{QStringLiteral("CREATE OR REPLACE VIEW `v_x` AS SELECT 2")});
    }

    /// Ogni vista e routine dei DB di prova si legge e il testo riconosce l'oggetto.
    void loadSources_data()
    {
        addEngines();
    }
    void loadSources()
    {
        QFETCH(Engine, engine);
        QTemporaryDir dir;
        std::unique_ptr<Connection> c;
        QString database = QStringLiteral("sqlnav_test");
        if (engine == Engine::SQLite) {
            c = connectTo(engine, QString(), false, sqliteTestCopy(dir));
            database = QStringLiteral("main");
        } else {
            SKIP_WITHOUT_TEST_DB();
            // MySQL 8: il corpo delle routine si legge solo con SHOW_ROUTINE.
            c = connectTo(engine, database, engine == Engine::MySQL);
        }
        QVERIFY(c);
        auto catalog = Catalog::create(engine);
        DbError e;
        QStringList schemas{QString()};
        if (engine == Engine::PostgreSQL) {
            schemas = catalog->schemas(c.get(), &e);
        }
        int count = 0;
        for (const QString &schema : std::as_const(schemas)) {
            for (const ObjectInfo &o : catalog->objects(c.get(), database, schema, &e)) {
                const ObjectKind k = o.ref.kind;
                if (k != ObjectKind::View && k != ObjectKind::MaterializedView && k != ObjectKind::Function && k != ObjectKind::Procedure) {
                    continue;
                }
                QString sql;
                DbError le;
                QVERIFY2(loadObjectSource(c.get(), o.ref, &sql, &le), qPrintable(o.ref.name + QStringLiteral(": ") + le.message));
                QVERIFY(!sql.endsWith(QLatin1Char(';')));
                QVERIFY2(!sql.contains(QStringLiteral("DEFINER=")), qPrintable(sql));
                const auto h = parseObjectHeader(engine, sql);
                QVERIFY2(h, qPrintable(sql.left(200)));
                QCOMPARE(h->kind, k);
                QCOMPARE(h->name, o.ref.name);
                // Salvare il testo invariato è possibile (non lo si esegue qui).
                QVERIFY(!objectSaveScript(engine, o.ref, sql, sql).isEmpty());
                ++count;
            }
        }
        QVERIFY(count >= (engine == Engine::SQLite ? 1 : 3));
    }

    /// Crea, modifica, rinomina e (MySQL) ripristina dopo un errore.
    void saveObjects_data()
    {
        addEngines();
    }
    void saveObjects()
    {
        QFETCH(Engine, engine);
        QTemporaryDir dir;
        std::unique_ptr<Connection> c;
        if (engine == Engine::SQLite) {
            c = connectTo(engine, QString(), false, dir.filePath(QStringLiteral("o.sqlite")));
        } else {
            SKIP_WITHOUT_TEST_DB();
            c = openScratch(engine);
        }
        QVERIFY(c);
        const bool pg = engine == Engine::PostgreSQL;
        const QString db = engine == Engine::SQLite ? QStringLiteral("main") : kScratch;
        auto ref = [&](ObjectKind kind, const QString &name, const QString &args = QString()) {
            ObjectRef r;
            r.database = pg ? QStringLiteral("sqlnav_test") : db;
            r.schema = pg ? kScratch : QString();
            r.kind = kind;
            r.name = name;
            r.arguments = args;
            return r;
        };
        auto save = [&](const ObjectRef &original, const QString &before, const QString &after) {
            return apply(c.get(), objectSaveScript(engine, original, before, after));
        };
        auto names = [&](const QString &sqlList) {
            return column(c.get(), sqlList);
        };
        const QString viewList = pg ? QStringLiteral("SELECT viewname FROM pg_views WHERE schemaname = 'sqlnav_dt' ORDER BY 1")
            : engine == Engine::SQLite ? QStringLiteral("SELECT name FROM sqlite_schema WHERE type = 'view' ORDER BY 1")
                                       : QStringLiteral("SELECT TABLE_NAME FROM information_schema.VIEWS WHERE TABLE_SCHEMA = 'sqlnav_dt' ORDER BY 1");

        // Vista: nuova dal modello, modificata, rinominata.
        QString sql = newObjectSource(engine, ObjectKind::View, db, kScratch);
        QVERIFY(save(ref(ObjectKind::View, QString()), QString(), sql));
        QCOMPARE(names(viewList), QStringList{QStringLiteral("nuova_vista")});
        const ObjectRef view = ref(ObjectKind::View, QStringLiteral("nuova_vista"));
        QVERIFY(loadObjectSource(c.get(), view, &sql, nullptr));
        QVERIFY(sql.contains(QStringLiteral("nuova_vista")));
        // Il server riformatta la definizione: il testo nuovo si scrive per intero.
        QString changed = QStringLiteral("CREATE VIEW %1nuova_vista AS SELECT 2 AS colonna, 3 AS altra").arg(pg ? QStringLiteral("sqlnav_dt.") : QString());
        QVERIFY(save(view, sql, changed));
        const QString viewTable = pg ? QStringLiteral("sqlnav_dt.nuova_vista") : c->quoteIdentifier(db) + QStringLiteral(".nuova_vista");
        QCOMPARE(column(c.get(), QStringLiteral("SELECT colonna, altra FROM %1").arg(viewTable)), QStringList{QStringLiteral("2|3")});
        QString renamed = changed;
        renamed.replace(QStringLiteral("nuova_vista"), QStringLiteral("vista_due"));
        QVERIFY(save(view, changed, renamed));
        QCOMPARE(names(viewList), QStringList{QStringLiteral("vista_due")});
        // Errore: niente cambia (transazione o CREATE OR REPLACE fallito).
        const ObjectRef view2 = ref(ObjectKind::View, QStringLiteral("vista_due"));
        QVERIFY(!apply(c.get(), objectSaveScript(engine, view2, renamed, QStringLiteral("CREATE VIEW vista_due AS SELEC 1"))));
        QCOMPARE(names(viewList), QStringList{QStringLiteral("vista_due")});

        if (engine == Engine::SQLite) {
            return; // niente routine
        }

        // Funzione: nuova, modificata, definizione errata (resta la precedente).
        sql = newObjectSource(engine, ObjectKind::Function, db, kScratch);
        QVERIFY(save(ref(ObjectKind::Function, QString()), QString(), sql));
        const QString call = pg ? QStringLiteral("SELECT sqlnav_dt.nuova_funzione(5)") : QStringLiteral("SELECT sqlnav_dt.nuova_funzione(5)");
        QCOMPARE(column(c.get(), call), QStringList{QStringLiteral("5")});
        const ObjectRef fn = ref(ObjectKind::Function, QStringLiteral("nuova_funzione"), pg ? QStringLiteral("p_valore integer") : QString());
        QVERIFY(loadObjectSource(c.get(), fn, &sql, nullptr));
        changed = sql;
        changed.replace(QStringLiteral("RETURN p_valore"), QStringLiteral("RETURN p_valore * 10"));
        QVERIFY(changed != sql);
        QVERIFY(save(fn, sql, changed));
        QCOMPARE(column(c.get(), call), QStringList{QStringLiteral("50")});
        QString broken = changed;
        broken.replace(QStringLiteral("RETURN p_valore * 10"), QStringLiteral("RETURN ("));
        QVERIFY(!save(fn, changed, broken));
        QCOMPARE(column(c.get(), call), QStringList{QStringLiteral("50")}); // ripristinata / invariata

        // Procedura nuova.
        sql = newObjectSource(engine, ObjectKind::Procedure, db, kScratch);
        QVERIFY(save(ref(ObjectKind::Procedure, QString()), QString(), sql));
        QVERIFY(exec(c.get(), QStringLiteral("CALL sqlnav_dt.nuova_procedura(1)")));

        dropScratch(c.get());
    }

    void dropAndEmpty_data()
    {
        addEngines();
    }
    void dropAndEmpty()
    {
        QFETCH(Engine, engine);
        QTemporaryDir dir;
        std::unique_ptr<Connection> c;
        if (engine == Engine::SQLite) {
            c = connectTo(engine, QString(), false, dir.filePath(QStringLiteral("d.sqlite")));
            QVERIFY(c);
            QVERIFY(exec(c.get(), QStringLiteral("PRAGMA foreign_keys = ON")));
        } else {
            SKIP_WITHOUT_TEST_DB();
            c = openScratch(engine);
        }
        QVERIFY(c);
        const bool pg = engine == Engine::PostgreSQL;
        const bool sqlite = engine == Engine::SQLite;
        const QString db = sqlite ? QStringLiteral("main") : kScratch;
        const QString p = sqlite ? QString() : QStringLiteral("sqlnav_dt.");
        auto ref = [&](ObjectKind kind, const QString &name, const QString &args = QString()) {
            ObjectRef r;
            r.database = pg ? QStringLiteral("sqlnav_test") : db;
            r.schema = pg ? kScratch : QString();
            r.kind = kind;
            r.name = name;
            r.arguments = args;
            return r;
        };
        QVERIFY(exec(c.get(), QStringLiteral("CREATE TABLE %1padre (id INTEGER PRIMARY KEY)").arg(p)));
        QVERIFY(exec(c.get(), QStringLiteral("CREATE TABLE %1figlio (id INTEGER PRIMARY KEY, padre INTEGER REFERENCES %1padre(id))").arg(p)));
        QVERIFY(exec(c.get(), QStringLiteral("CREATE VIEW %1vista AS SELECT id FROM %1figlio").arg(p)));
        QVERIFY(exec(c.get(), QStringLiteral("INSERT INTO %1padre VALUES (1), (2)").arg(p)));
        QVERIFY(exec(c.get(), QStringLiteral("INSERT INTO %1figlio VALUES (10, 1), (11, 2)").arg(p)));
        QList<ObjectRef> objects{ref(ObjectKind::Table, QStringLiteral("padre")), ref(ObjectKind::Table, QStringLiteral("figlio"))};
        if (pg) {
            QVERIFY(exec(c.get(), QStringLiteral("CREATE FUNCTION sqlnav_dt.f1(a integer) RETURNS integer LANGUAGE sql AS 'SELECT a'")));
            QVERIFY(exec(c.get(), QStringLiteral("CREATE FUNCTION sqlnav_dt.f1(a text) RETURNS text LANGUAGE sql AS 'SELECT a'")));
            QVERIFY(exec(c.get(), QStringLiteral("CREATE PROCEDURE sqlnav_dt.p1() LANGUAGE plpgsql AS $$ BEGIN END $$")));
        } else if (!sqlite) {
            QVERIFY(exec(c.get(), QStringLiteral("CREATE FUNCTION sqlnav_dt.f1(a INT) RETURNS INT DETERMINISTIC RETURN a")));
            QVERIFY(exec(c.get(), QStringLiteral("CREATE PROCEDURE sqlnav_dt.p1() BEGIN END")));
        }
        const QString count = QStringLiteral("SELECT COUNT(*) FROM %1");

        // Svuota: padre prima di figlio fallisce al primo giro, poi riesce.
        QList<std::pair<ObjectRef, QString>> failed;
        QCOMPARE(emptyTables(c.get(), objects, &failed), 2);
        QVERIFY(failed.isEmpty());
        QCOMPARE(column(c.get(), count.arg(p + QStringLiteral("padre"))), QStringList{QStringLiteral("0")});
        QCOMPARE(column(c.get(), count.arg(p + QStringLiteral("figlio"))), QStringList{QStringLiteral("0")});
        // La vista non si svuota.
        QCOMPARE(emptyTables(c.get(), {ref(ObjectKind::View, QStringLiteral("vista"))}, &failed), 0);
        QCOMPARE(failed.size(), 1);
        failed.clear();

        // Elimina: la tabella usata dalla vista resta (niente CASCADE) su
        // PostgreSQL; padre si elimina dopo figlio.
        QVERIFY(exec(c.get(), QStringLiteral("INSERT INTO %1padre VALUES (1)").arg(p)));
        QVERIFY(exec(c.get(), QStringLiteral("INSERT INTO %1figlio VALUES (10, 1)").arg(p)));
        if (pg) {
            QCOMPARE(dropObjects(c.get(), objects, &failed), 0);
            QCOMPARE(failed.size(), 2); // padre ← figlio ← vista
            QVERIFY(!failed.first().second.isEmpty());
            failed.clear();
        }
        objects.prepend(ref(ObjectKind::View, QStringLiteral("vista")));
        if (pg) {
            objects.append(ref(ObjectKind::Function, QStringLiteral("f1"), QStringLiteral("a integer")));
            objects.append(ref(ObjectKind::Procedure, QStringLiteral("p1")));
        } else if (!sqlite) {
            objects.append(ref(ObjectKind::Function, QStringLiteral("f1")));
            objects.append(ref(ObjectKind::Procedure, QStringLiteral("p1")));
        }
        std::reverse(objects.begin(), objects.end()); // figlio dopo padre: serve il secondo giro
        QCOMPARE(dropObjects(c.get(), objects, &failed), int(objects.size()));
        for (const auto &[o, message] : std::as_const(failed)) {
            qWarning("%s: %s", qPrintable(o.name), qPrintable(message));
        }
        QVERIFY(failed.isEmpty());
        if (sqlite) {
            QCOMPARE(column(c.get(), QStringLiteral("SELECT COUNT(*) FROM sqlite_master WHERE type IN ('table', 'view')")), QStringList{QStringLiteral("0")});
        } else {
            QCOMPARE(column(c.get(), QStringLiteral("SELECT COUNT(*) FROM information_schema.tables WHERE table_schema = 'sqlnav_dt'")),
                     QStringList{QStringLiteral("0")});
            // PostgreSQL: resta solo l'altro overload di f1.
            QCOMPARE(column(c.get(), QStringLiteral("SELECT COUNT(*) FROM information_schema.routines WHERE routine_schema = 'sqlnav_dt'")),
                     QStringList{pg ? QStringLiteral("1") : QStringLiteral("0")});
        }
        dropScratch(c.get());
    }
};

QTEST_GUILESS_MAIN(TableDesignTest)

#include "tabledesigntest.moc"
