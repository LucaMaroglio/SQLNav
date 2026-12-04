// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only
//
// Confronto e sincronizzazione della struttura. Origine e destinazione:
// SQLite: due file temporanei; MySQL/MariaDB: i database sqlnav_ss1 e
// sqlnav_ss2 (come root del container, creati ed eliminati dal test);
// PostgreSQL: gli schemi sqlnav_ss1 e sqlnav_ss2 di sqlnav_test.
//
// Si confronta, si esegue lo script (anche le eliminazioni) e si confronta di
// nuovo: non deve restare nessuna differenza.

#include "core/connection/session.h"
#include "core/design/structuresync.h"
#include "core/sql/sqlscript.h"
#include "testenv.h"

#include <QTemporaryDir>
#include <QTest>

using namespace SQLNav::Core;

Q_DECLARE_METATYPE(SQLNav::Core::Engine)

namespace
{

const QString kSource = QStringLiteral("sqlnav_ss1");
const QString kTarget = QStringLiteral("sqlnav_ss2");

std::unique_ptr<Connection> connectTo(Engine engine, const QString &sqliteFile = QString())
{
    auto c = createConnection(engine);
    DbError e;
    if (engine == Engine::SQLite) {
        ConnectParams p;
        p.engine = Engine::SQLite;
        p.sqliteFile = sqliteFile;
        p.sqliteCreate = true;
        return c->open(p, &e) ? std::move(c) : nullptr;
    }
    ConnectionProfile p = TestEnv::profile(engine);
    Secrets secrets;
    secrets.password = TestEnv::password();
    if (engine != Engine::PostgreSQL) {
        p.user = QStringLiteral("root");
        secrets.password = TestEnv::env("SQLNAV_TEST_ROOT_PASSWORD", QStringLiteral("sqlnav_root_pw"));
    }
    if (!c->open(Session::makeParams(p, secrets), &e)) {
        qWarning("connessione %s: %s", qPrintable(engineId(engine)), qPrintable(e.message));
        return nullptr;
    }
    return c;
}

bool exec(Connection *c, const QString &sql)
{
    DbError e;
    if (!c->execute(sql, nullptr, &e)) {
        qWarning("%s\n→ %s", qPrintable(sql), qPrintable(e.message));
        return false;
    }
    return true;
}

bool runScript(Connection *c, Engine engine, const QString &script)
{
    for (const SqlStatement &s : splitSql(script, engine)) {
        if (!exec(c, s.text)) {
            return false;
        }
    }
    return true;
}

const SyncItem *find(const QList<SyncItem> &items, ObjectKind kind, const QString &name)
{
    for (const SyncItem &i : items) {
        if (i.kind == kind && i.name == name) {
            return &i;
        }
    }
    return nullptr;
}

QString describe(const QList<SyncItem> &items)
{
    QStringList out;
    for (const SyncItem &i : items) {
        out.append(QStringLiteral("%1 %2 op=%3%4").arg(objectKindId(i.kind), i.displayName()).arg(int(i.operation)).arg(i.error.isEmpty() ? QString() : QStringLiteral(" error=") + i.error));
        if (i.operation != SyncOperation::None && !i.script.isEmpty()) {
            out.append(QStringLiteral("    ") + i.script.text().trimmed().replace(QLatin1Char('\n'), QStringLiteral("\n    ")));
        }
    }
    return out.join(QLatin1Char('\n'));
}

} // namespace

class StructureSyncTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void remap()
    {
        QCOMPARE(remapQualifier(Engine::MariaDB, QStringLiteral("select `a`.`t`.`id` from `a`.`t` where x = 'a.b' -- a.c"), QStringLiteral("a"), QStringLiteral("b")),
                 QStringLiteral("select `b`.`t`.`id` from `b`.`t` where x = 'a.b' -- a.c"));
        QCOMPARE(remapQualifier(Engine::PostgreSQL, QStringLiteral("SELECT s1.t.id FROM s1.t JOIN \"s1\".u ON true, x.s1.t"), QStringLiteral("s1"), QStringLiteral("s2")),
                 QStringLiteral("SELECT s2.t.id FROM s2.t JOIN \"s2\".u ON true, x.s1.t"));
        QCOMPARE(remapQualifier(Engine::PostgreSQL, QStringLiteral("SELECT a FROM s1"), QStringLiteral("s1"), QStringLiteral("s2")), QStringLiteral("SELECT a FROM s1"));
        // Corpi $…$ delle funzioni PostgreSQL; le stringhe '…' restano.
        QCOMPARE(remapQualifier(Engine::PostgreSQL, QStringLiteral("AS $f$ SELECT * FROM s1.t WHERE x = 's1.t' $f$; SELECT $$s1.u$$"), QStringLiteral("s1"), QStringLiteral("s2")),
                 QStringLiteral("AS $f$ SELECT * FROM s2.t WHERE x = 's1.t' $f$; SELECT $$s2.u$$"));
    }

    void roundTrip_data()
    {
        QTest::addColumn<Engine>("engine");
        QTest::newRow("sqlite") << Engine::SQLite;
        QTest::newRow("mariadb") << Engine::MariaDB;
        QTest::newRow("mysql") << Engine::MySQL;
        QTest::newRow("postgresql") << Engine::PostgreSQL;
    }

    void roundTrip()
    {
        QFETCH(Engine, engine);
        if (engine != Engine::SQLite && !TestEnv::dbTestsEnabled()) {
            QSKIP("DB di prova non abilitati (SQLNAV_TEST_DB=1)");
        }
        QTemporaryDir dir;
        std::unique_ptr<Connection> src;
        std::unique_ptr<Connection> tgt;
        SyncSide from;
        SyncSide to;
        const bool pg = engine == Engine::PostgreSQL;
        const bool mysql = engine == Engine::MySQL || engine == Engine::MariaDB;
        if (engine == Engine::SQLite) {
            src = connectTo(engine, dir.filePath(QStringLiteral("a.sqlite")));
            tgt = connectTo(engine, dir.filePath(QStringLiteral("b.sqlite")));
            from.database = to.database = QStringLiteral("main");
        } else {
            src = connectTo(engine);
            tgt = connectTo(engine);
            QVERIFY(src && tgt);
            for (const QString &name : {kSource, kTarget}) {
                if (pg) {
                    QVERIFY(exec(src.get(), QStringLiteral("DROP SCHEMA IF EXISTS %1 CASCADE").arg(name)));
                    QVERIFY(exec(src.get(), QStringLiteral("CREATE SCHEMA %1").arg(name)));
                } else {
                    QVERIFY(exec(src.get(), QStringLiteral("DROP DATABASE IF EXISTS %1").arg(name)));
                    QVERIFY(exec(src.get(), QStringLiteral("CREATE DATABASE %1 CHARACTER SET utf8mb4 COLLATE utf8mb4_unicode_ci").arg(name)));
                }
            }
            if (pg) {
                from.database = to.database = QStringLiteral("sqlnav_test");
                from.schema = kSource;
                to.schema = kTarget;
                QVERIFY(exec(src.get(), QStringLiteral("SET search_path TO %1").arg(kSource)));
                QVERIFY(exec(tgt.get(), QStringLiteral("SET search_path TO %1").arg(kTarget)));
            } else {
                from.database = kSource;
                to.database = kTarget;
                QVERIFY(exec(src.get(), QStringLiteral("USE %1").arg(kSource)));
                QVERIFY(exec(tgt.get(), QStringLiteral("USE %1").arg(kTarget)));
            }
        }
        QVERIFY(src && tgt);
        const QString text = mysql ? QStringLiteral("varchar(50)") : QStringLiteral("varchar(50)");
        const QString shortText = QStringLiteral("varchar(20)");
        const QString serial = mysql ? QStringLiteral("INT AUTO_INCREMENT PRIMARY KEY") : pg ? QStringLiteral("INT GENERATED BY DEFAULT AS IDENTITY PRIMARY KEY") : QStringLiteral("INTEGER PRIMARY KEY");

        // Origine.
        for (const QString &sql : {
                 QStringLiteral("CREATE TABLE clienti (id %1, nome %2 NOT NULL, citta %2)").arg(serial, text),
                 QStringLiteral("CREATE INDEX ix_clienti_nome ON clienti (nome)"),
                 QStringLiteral("CREATE TABLE uguale (id INT PRIMARY KEY, nota %1)").arg(text),
                 // Nuove: a_figlia riferisce z_padre (in ordine alfabetico verrebbe prima).
                 QStringLiteral("CREATE TABLE z_padre (id INT PRIMARY KEY)"),
                 // MySQL 8 ignora REFERENCES nella definizione della colonna.
                 QStringLiteral("CREATE TABLE a_figlia (id INT PRIMARY KEY, padre INT, FOREIGN KEY (padre) REFERENCES z_padre (id))"),
                 QStringLiteral("CREATE VIEW v_clienti AS SELECT id, nome FROM clienti"),
             }) {
            QVERIFY(exec(src.get(), sql));
        }
        // Destinazione: clienti diversa, uguale uguale, solo_qui da eliminare,
        // v_clienti con un'altra definizione.
        for (const QString &sql : {
                 QStringLiteral("CREATE TABLE clienti (id %1, nome %2, vecchia INT)").arg(serial, shortText),
                 QStringLiteral("CREATE TABLE uguale (id INT PRIMARY KEY, nota %1)").arg(text),
                 QStringLiteral("CREATE TABLE solo_qui (id INT PRIMARY KEY)"),
                 QStringLiteral("CREATE VIEW v_clienti AS SELECT id FROM clienti"),
             }) {
            QVERIFY(exec(tgt.get(), sql));
        }
        if (mysql) {
            QVERIFY(exec(src.get(), QStringLiteral("CREATE FUNCTION doppio(x INT) RETURNS INT DETERMINISTIC BEGIN RETURN x * 2; END")));
        } else if (pg) {
            QVERIFY(exec(src.get(), QStringLiteral("CREATE FUNCTION doppio(x integer) RETURNS integer LANGUAGE sql AS $$ SELECT x * 2 $$")));
        }

        QList<SyncItem> items;
        DbError e;
        QVERIFY2(compareStructure(src.get(), from, tgt.get(), to, SyncOptions{}, &items, &e), qPrintable(e.message));
        const QString d = describe(items);
        auto op = [&](ObjectKind kind, const QString &name) {
            const SyncItem *i = find(items, kind, name);
            return i ? int(i->operation) : -1;
        };
        QVERIFY2(op(ObjectKind::Table, QStringLiteral("clienti")) == int(SyncOperation::Modify), qPrintable(d));
        QVERIFY2(op(ObjectKind::Table, QStringLiteral("uguale")) == int(SyncOperation::None), qPrintable(d));
        QVERIFY2(op(ObjectKind::Table, QStringLiteral("z_padre")) == int(SyncOperation::Create), qPrintable(d));
        QVERIFY2(op(ObjectKind::Table, QStringLiteral("a_figlia")) == int(SyncOperation::Create), qPrintable(d));
        QVERIFY2(op(ObjectKind::Table, QStringLiteral("solo_qui")) == int(SyncOperation::Drop), qPrintable(d));
        QVERIFY2(op(ObjectKind::View, QStringLiteral("v_clienti")) == int(SyncOperation::Modify), qPrintable(d));
        if (mysql || pg) {
            QVERIFY2(op(ObjectKind::Function, QStringLiteral("doppio")) == int(SyncOperation::Create), qPrintable(d));
        }
        for (const SyncItem &i : items) {
            QVERIFY2(i.error.isEmpty(), qPrintable(d));
            QCOMPARE(i.selected, i.operation == SyncOperation::Modify || i.operation == SyncOperation::Create);
        }
        QVERIFY(!find(items, ObjectKind::Table, QStringLiteral("clienti"))->sourceDdl.isEmpty());
        QVERIFY(!find(items, ObjectKind::Table, QStringLiteral("clienti"))->targetDdl.isEmpty());

        // Senza le eliminazioni lo script non tocca solo_qui; con, sì.
        QString script = deploymentScript(engine, items);
        QVERIFY(!script.contains(QStringLiteral("solo_qui")));
        for (SyncItem &i : items) {
            i.selected = i.operation != SyncOperation::None;
        }
        script = deploymentScript(engine, items);
        QVERIFY2(script.contains(QStringLiteral("solo_qui")), qPrintable(script));
        QVERIFY2(script.indexOf(QStringLiteral("z_padre")) < script.indexOf(QStringLiteral("a_figlia")), qPrintable(script));
        if (mysql) {
            QVERIFY(script.startsWith(QStringLiteral("SET FOREIGN_KEY_CHECKS=0;")));
        }
        QVERIFY2(runScript(tgt.get(), engine, script), qPrintable(script));

        // Dopo la sincronizzazione: nessuna differenza.
        QVERIFY2(compareStructure(src.get(), from, tgt.get(), to, SyncOptions{}, &items, &e), qPrintable(e.message));
        for (const SyncItem &i : items) {
            QVERIFY2(i.operation == SyncOperation::None, qPrintable(describe(items)));
        }
        QVERIFY(deploymentScript(engine, items).isEmpty());

        // Le opzioni: senza confronto degli indici, un indice in più nella
        // destinazione non conta.
        QVERIFY(exec(tgt.get(), QStringLiteral("CREATE INDEX ix_extra ON uguale (nota)")));
        QVERIFY2(compareStructure(src.get(), from, tgt.get(), to, SyncOptions{}, &items, &e), qPrintable(e.message));
        QCOMPARE(find(items, ObjectKind::Table, QStringLiteral("uguale"))->operation, SyncOperation::Modify);
        SyncOptions noIndexes;
        noIndexes.indexes = false;
        QVERIFY2(compareStructure(src.get(), from, tgt.get(), to, noIndexes, &items, &e), qPrintable(e.message));
        QCOMPARE(find(items, ObjectKind::Table, QStringLiteral("uguale"))->operation, SyncOperation::None);

        if (engine != Engine::SQLite) {
            for (const QString &name : {kSource, kTarget}) {
                exec(src.get(), pg ? QStringLiteral("DROP SCHEMA %1 CASCADE").arg(name) : QStringLiteral("DROP DATABASE %1").arg(name));
            }
        }
    }

    // PostgreSQL: funzione SQL che usa tabelle nuove (corpo controllato alla
    // creazione), vista che usa una colonna aggiunta, riferimenti allo schema
    // d'origine dentro il corpo $$…$$.
    void postgresDependencies()
    {
        if (!TestEnv::dbTestsEnabled()) {
            QSKIP("DB di prova non abilitati (SQLNAV_TEST_DB=1)");
        }
        auto src = connectTo(Engine::PostgreSQL);
        auto tgt = connectTo(Engine::PostgreSQL);
        QVERIFY(src && tgt);
        const QString setup = QStringLiteral(
            "DROP SCHEMA IF EXISTS sqlnav_ss1 CASCADE; DROP SCHEMA IF EXISTS sqlnav_ss2 CASCADE;"
            "CREATE SCHEMA sqlnav_ss1; CREATE SCHEMA sqlnav_ss2;"
            "CREATE TABLE sqlnav_ss1.clienti (id integer GENERATED BY DEFAULT AS IDENTITY PRIMARY KEY, ragione_sociale varchar(120) NOT NULL,"
            " partita_iva varchar(11), email varchar(200), creato timestamp DEFAULT now());"
            "CREATE INDEX ix_clienti_piva ON sqlnav_ss1.clienti (partita_iva);"
            "CREATE TABLE sqlnav_ss1.prodotti (id integer PRIMARY KEY, prezzo numeric(10,2));"
            "CREATE TABLE sqlnav_ss1.ordini (id integer PRIMARY KEY, cliente integer NOT NULL REFERENCES sqlnav_ss1.clienti (id));"
            "CREATE TABLE sqlnav_ss1.righe (ordine integer REFERENCES sqlnav_ss1.ordini (id), prodotto integer REFERENCES sqlnav_ss1.prodotti (id),"
            " quantita integer NOT NULL DEFAULT 1, PRIMARY KEY (ordine, prodotto));"
            "CREATE VIEW sqlnav_ss1.v_clienti AS SELECT id, ragione_sociale, email FROM sqlnav_ss1.clienti;"
            "CREATE FUNCTION sqlnav_ss1.totale(o integer) RETURNS numeric LANGUAGE sql AS $$"
            " SELECT sum(r.quantita * p.prezzo) FROM sqlnav_ss1.righe r JOIN sqlnav_ss1.prodotti p ON p.id = r.prodotto WHERE r.ordine = o $$;"
            "CREATE TABLE sqlnav_ss2.clienti (id integer GENERATED BY DEFAULT AS IDENTITY PRIMARY KEY, ragione_sociale varchar(80), partita_iva varchar(11), fax varchar(20));"
            "CREATE TABLE sqlnav_ss2.prodotti (id integer PRIMARY KEY, prezzo numeric(10,2));"
            "CREATE VIEW sqlnav_ss2.v_clienti AS SELECT id, ragione_sociale FROM sqlnav_ss2.clienti;");
        for (const SqlStatement &st : splitSql(setup, Engine::PostgreSQL)) {
            QVERIFY(exec(src.get(), st.text));
        }
        SyncSide from{QStringLiteral("sqlnav_test"), kSource};
        SyncSide to{QStringLiteral("sqlnav_test"), kTarget};
        QList<SyncItem> items;
        DbError e;
        QVERIFY2(compareStructure(src.get(), from, tgt.get(), to, SyncOptions{}, &items, &e), qPrintable(e.message));
        const SyncItem *fn = find(items, ObjectKind::Function, QStringLiteral("totale"));
        QVERIFY(fn);
        QVERIFY2(!fn->script.text().contains(QStringLiteral("sqlnav_ss1")), qPrintable(fn->script.text()));
        const QString script = deploymentScript(Engine::PostgreSQL, items);
        QStringList errors;
        for (const SqlStatement &st : splitSql(script, Engine::PostgreSQL)) {
            DbError err;
            if (!tgt->execute(st.text, nullptr, &err)) {
                errors.append(st.text.left(120) + QStringLiteral(" → ") + err.message);
            }
        }
        QVERIFY2(errors.isEmpty(), qPrintable(errors.join(QLatin1Char('\n')) + QStringLiteral("\n\n") + script));
        QVERIFY2(compareStructure(src.get(), from, tgt.get(), to, SyncOptions{}, &items, &e), qPrintable(e.message));
        for (const SyncItem &i : items) {
            QVERIFY2(i.operation == SyncOperation::None, qPrintable(describe(items)));
        }
        exec(src.get(), QStringLiteral("DROP SCHEMA sqlnav_ss1 CASCADE"));
        exec(src.get(), QStringLiteral("DROP SCHEMA sqlnav_ss2 CASCADE"));
    }

    void differentEngines()
    {
        QVERIFY(canSynchronize(Engine::MySQL, Engine::MariaDB));
        QVERIFY(!canSynchronize(Engine::MySQL, Engine::PostgreSQL));
        QVERIFY(!canSynchronize(Engine::SQLite, Engine::PostgreSQL));
    }
};

QTEST_GUILESS_MAIN(StructureSyncTest)
#include "structuresynctest.moc"
