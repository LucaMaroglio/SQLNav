// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only
//
// Test del catalogo. SQLite usa un file temporaneo creato dallo script di
// dev/init/sqlite; i tre server richiedono i DB di prova (SQLNAV_TEST_DB=1).

#include "core/catalog/catalog.h"
#include "core/connection/session.h"
#include "core/driver/connection.h"
#include "testenv.h"

#include <QFile>
#include <QTemporaryDir>
#include <QTest>

using namespace SQLNav::Core;

Q_DECLARE_METATYPE(SQLNav::Core::Engine)

namespace
{
const ObjectInfo *findObject(const QList<ObjectInfo> &objects, ObjectKind kind, const QString &name, const QString &table = QString())
{
    for (const auto &o : objects) {
        if (o.ref.kind == kind && o.ref.name == name && (table.isEmpty() || o.ref.table == table)) {
            return &o;
        }
    }
    return nullptr;
}

QString readFile(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        return {};
    }
    return QString::fromUtf8(f.readAll());
}
} // namespace

class CatalogTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir m_dir;
    std::unique_ptr<Connection> m_sqlite;

    std::unique_ptr<Connection> openSqlite(const QString &file, bool create)
    {
        ConnectParams p;
        p.engine = Engine::SQLite;
        p.sqliteFile = file;
        p.sqliteCreate = create;
        auto c = createConnection(Engine::SQLite);
        DbError err;
        if (!c->open(p, &err)) {
            qWarning("%s", qPrintable(err.message));
            return {};
        }
        return c;
    }

    static void networkEngines()
    {
        QTest::addColumn<Engine>("engine");
        QTest::newRow("mariadb") << Engine::MariaDB;
        QTest::newRow("mysql8") << Engine::MySQL;
        QTest::newRow("postgres") << Engine::PostgreSQL;
    }

    static std::unique_ptr<Session> openSession(Engine engine)
    {
        auto s = std::make_unique<Session>(TestEnv::profile(engine));
        const auto r = s->open({TestEnv::password(), {}});
        if (!r.ok) {
            qWarning("%s", qPrintable(r.error));
            return {};
        }
        return s;
    }

    /// Database/schema con gli oggetti di prova per ciascun motore.
    static QString testSchema(Engine engine)
    {
        return engine == Engine::PostgreSQL ? QStringLiteral("vendite") : QString();
    }

private Q_SLOTS:
    void initTestCase()
    {
        QVERIFY(m_dir.isValid());
        m_sqlite = openSqlite(m_dir.filePath(QStringLiteral("catalog.sqlite")), true);
        QVERIFY(m_sqlite);
        const QString script = readFile(QStringLiteral(SQLNAV_SOURCE_DIR "/dev/init/sqlite/01-schema-dati.sql"));
        QVERIFY(!script.isEmpty());
        DbError err;
        QVERIFY2(m_sqlite->execute(script, nullptr, &err), qPrintable(err.message));
    }

    // --- Quoting -------------------------------------------------------------
    void sqliteQuoting()
    {
        QCOMPARE(m_sqlite->quoteIdentifier(QStringLiteral("a\"b")), QStringLiteral("\"a\"\"b\""));
        const QString tricky = QStringLiteral("l'albero \\ \"x\" €");
        QueryResult r;
        DbError err;
        QVERIFY2(m_sqlite->execute(QStringLiteral("SELECT %1").arg(m_sqlite->quoteLiteral(tricky)), &r, &err), qPrintable(err.message));
        QCOMPARE(r.rows.value(0).value(0).toString(), tricky);
    }

    void serverQuoting_data()
    {
        networkEngines();
    }
    void serverQuoting()
    {
        SKIP_WITHOUT_TEST_DB();
        QFETCH(Engine, engine);
        auto s = openSession(engine);
        QVERIFY(s);
        auto lock = s->lock();
        Connection *c = s->connection();
        const QString tricky = QStringLiteral("l'albero \\ \"x\" `y` €");
        QueryResult r;
        DbError err;
        QVERIFY2(c->execute(QStringLiteral("SELECT %1 AS %2").arg(c->quoteLiteral(tricky), c->quoteIdentifier(QStringLiteral("strano `\" nome"))), &r, &err),
                 qPrintable(err.message));
        QCOMPARE(r.rows.value(0).value(0).toString(), tricky);
        QCOMPARE(r.columns.value(0), QStringLiteral("strano `\" nome"));
    }

    // --- SQLite --------------------------------------------------------------
    void sqliteObjects()
    {
        auto cat = Catalog::create(Engine::SQLite);
        QVERIFY(!cat->hasSchemas());
        DbError err;
        const auto objects = cat->objects(m_sqlite.get(), QStringLiteral("main"), QString(), &err);
        QVERIFY2(err.isEmpty(), qPrintable(err.message));

        const ObjectInfo *ordini = findObject(objects, ObjectKind::Table, QStringLiteral("ordini"));
        QVERIFY(ordini);
        QCOMPARE(ordini->property(QStringLiteral("hasIndexes")).toBool(), true);
        QCOMPARE(ordini->property(QStringLiteral("withoutRowid")).toBool(), false);
        QVERIFY(ordini->property(QStringLiteral("rootPage")).toLongLong() > 0);

        const ObjectInfo *righe = findObject(objects, ObjectKind::Table, QStringLiteral("righe_ordine"));
        QVERIFY(righe);
        QCOMPARE(righe->property(QStringLiteral("withoutRowid")).toBool(), true);
        QCOMPARE(righe->property(QStringLiteral("hasTriggers")).toBool(), true);

        QVERIFY(findObject(objects, ObjectKind::View, QStringLiteral("v_ordini_clienti")));
        const ObjectInfo *trg = findObject(objects, ObjectKind::Trigger, QStringLiteral("trg_righe_ordine_ai"));
        QVERIFY(trg);
        QCOMPARE(trg->ref.table, QStringLiteral("righe_ordine"));
        const ObjectInfo *ix = findObject(objects, ObjectKind::Index, QStringLiteral("ix_ordini_data"));
        QVERIFY(ix);
        QCOMPARE(ix->property(QStringLiteral("columns")).toString(), QStringLiteral("data_ordine"));

        // Oggetti interni nascosti, ordinamento per tipo.
        for (const auto &o : objects) {
            QVERIFY2(!o.ref.name.startsWith(QLatin1String("sqlite_")), qPrintable(o.ref.name));
        }
        for (qsizetype i = 1; i < objects.size(); ++i) {
            QVERIFY(int(objects.at(i - 1).ref.kind) <= int(objects.at(i).ref.kind));
        }
    }

    void sqliteColumns()
    {
        auto cat = Catalog::create(Engine::SQLite);
        DbError err;
        const auto cols = cat->columns(m_sqlite.get(), {QStringLiteral("main"), {}, ObjectKind::Table, QStringLiteral("prodotti"), {}, {}}, &err);
        QVERIFY2(err.isEmpty(), qPrintable(err.message));
        QVERIFY(cols.size() >= 5);
        QCOMPARE(cols.first().name, QStringLiteral("id"));
        QVERIFY(cols.first().primaryKey);
        const auto prezzo = std::find_if(cols.begin(), cols.end(), [](const ColumnInfo &c) {
            return c.name == QLatin1String("prezzo");
        });
        QVERIFY(prezzo != cols.end());
        QVERIFY(!prezzo->nullable);
        QCOMPARE(prezzo->defaultValue.toString(), QStringLiteral("0"));

        cat->columns(m_sqlite.get(), {QStringLiteral("main"), {}, ObjectKind::Table, QStringLiteral("non_esiste"), {}, {}}, &err);
        QVERIFY(!err.isEmpty());
    }

    /// Il DDL di tutti gli oggetti ricrea lo stesso schema in un database vuoto.
    void sqliteDdlRoundTrip()
    {
        auto cat = Catalog::create(Engine::SQLite);
        DbError err;
        const auto objects = cat->objects(m_sqlite.get(), QStringLiteral("main"), QString(), &err);
        QVERIFY2(err.isEmpty(), qPrintable(err.message));

        auto copy = openSqlite(m_dir.filePath(QStringLiteral("copy.sqlite")), true);
        QVERIFY(copy);
        // Tabelle (con i loro indici e trigger), poi le viste.
        for (ObjectKind kind : {ObjectKind::Table, ObjectKind::View}) {
            for (const auto &o : objects) {
                if (o.ref.kind != kind) {
                    continue;
                }
                const QString ddl = cat->ddl(m_sqlite.get(), o.ref, &err);
                QVERIFY2(err.isEmpty() && !ddl.isEmpty(), qPrintable(o.ref.name + QStringLiteral(": ") + err.message));
                QVERIFY(ddl.endsWith(QLatin1Char(';')));
                QVERIFY2(copy->execute(ddl, nullptr, &err), qPrintable(o.ref.name + QStringLiteral(": ") + err.message));
            }
        }
        const auto copied = cat->objects(copy.get(), QStringLiteral("main"), QString(), &err);
        QVERIFY2(err.isEmpty(), qPrintable(err.message));
        QCOMPARE(copied.size(), objects.size());
        for (qsizetype i = 0; i < objects.size(); ++i) {
            QCOMPARE(copied.at(i).ref, objects.at(i).ref);
        }
        // Il DDL di indici e trigger singoli è anche disponibile da solo.
        const QString ix = cat->ddl(m_sqlite.get(), {QStringLiteral("main"), {}, ObjectKind::Index, QStringLiteral("ix_ordini_data"), QStringLiteral("ordini"), {}}, &err);
        QVERIFY(ix.startsWith(QLatin1String("CREATE INDEX")));
    }

    // --- Server --------------------------------------------------------------
    void postgresSchemas()
    {
        SKIP_WITHOUT_TEST_DB();
        auto s = openSession(Engine::PostgreSQL);
        QVERIFY(s);
        auto lock = s->lock();
        auto cat = Catalog::create(Engine::PostgreSQL);
        QVERIFY(cat->hasSchemas());
        DbError err;
        const QStringList schemas = cat->schemas(s->connection(), &err);
        QVERIFY2(err.isEmpty(), qPrintable(err.message));
        QVERIFY(schemas.contains(QStringLiteral("vendite")));
        QVERIFY(schemas.contains(QStringLiteral("anagrafiche")));
        QVERIFY(schemas.contains(QStringLiteral("public")));
        QVERIFY(!schemas.contains(QStringLiteral("pg_catalog")));
        QVERIFY(!schemas.contains(QStringLiteral("information_schema")));
    }

    void postgresOtherDatabase()
    {
        SKIP_WITHOUT_TEST_DB();
        auto s = openSession(Engine::PostgreSQL);
        QVERIFY(s);
        auto lock = s->lock();
        DbError err;
        Connection *main = s->connectionFor(QStringLiteral("sqlnav_test"), &err);
        QCOMPARE(main, s->connection());
        Connection *other = s->connectionFor(QStringLiteral("postgres"), &err);
        QVERIFY2(other, qPrintable(err.message));
        QVERIFY(other != main);
        QCOMPARE(s->connectionFor(QStringLiteral("postgres"), &err), other); // riusata
        QueryResult r;
        QVERIFY(other->execute(QStringLiteral("SELECT current_database()"), &r, &err));
        QCOMPARE(r.rows.value(0).value(0).toString(), QStringLiteral("postgres"));
        QVERIFY(!s->connectionFor(QStringLiteral("non_esiste"), &err));
        QVERIFY(!err.isEmpty());
    }

    void serverObjects_data()
    {
        networkEngines();
    }
    void serverObjects()
    {
        SKIP_WITHOUT_TEST_DB();
        QFETCH(Engine, engine);
        auto s = openSession(engine);
        QVERIFY(s);
        auto lock = s->lock();
        auto cat = Catalog::create(engine);
        const QString db = QStringLiteral("sqlnav_test");
        const QString schema = testSchema(engine);
        DbError err;
        Connection *c = s->connectionFor(db, &err);
        QVERIFY(c);
        const auto objects = cat->objects(c, db, schema, &err);
        QVERIFY2(err.isEmpty(), qPrintable(err.message));

        const ObjectInfo *ordini = findObject(objects, ObjectKind::Table, QStringLiteral("ordini"));
        QVERIFY(ordini);
        QCOMPARE(ordini->ref.database, db);
        QCOMPARE(ordini->ref.schema, schema);
        QVERIFY(findObject(objects, ObjectKind::View, QStringLiteral("v_ordini_clienti")));
        const ObjectInfo *trg = findObject(objects, ObjectKind::Trigger, QStringLiteral("trg_righe_ordine_ai"));
        QVERIFY(trg);
        QCOMPARE(trg->ref.table, QStringLiteral("righe_ordine"));
        QCOMPARE(trg->property(QStringLiteral("timing")).toString(), QStringLiteral("AFTER"));
        QCOMPARE(trg->property(QStringLiteral("event")).toString(), QStringLiteral("INSERT"));

        const ObjectInfo *f = findObject(objects, ObjectKind::Function, QStringLiteral("f_totale_cliente"));
        QVERIFY(f);
        QVERIFY(f->property(QStringLiteral("arguments")).toString().contains(QLatin1String("p_cliente")));
        QVERIFY(!f->property(QStringLiteral("returns")).toString().isEmpty());

        if (engine == Engine::PostgreSQL) {
            QVERIFY(findObject(objects, ObjectKind::Procedure, QStringLiteral("p_annulla_ordine")));
            QVERIFY(findObject(objects, ObjectKind::MaterializedView, QStringLiteral("mv_vendite_mensili")));
            const ObjectInfo *seq = findObject(objects, ObjectKind::Sequence, QStringLiteral("numero_fattura"));
            QVERIFY(seq);
            QCOMPARE(seq->property(QStringLiteral("start")).toLongLong(), 1000);
            QCOMPARE(f->ref.displayName(), QStringLiteral("f_totale_cliente(p_cliente integer)"));
            const ObjectInfo *ix = findObject(objects, ObjectKind::Index, QStringLiteral("ix_ordini_cliente_stato"));
            QVERIFY(ix);
            QCOMPARE(ix->property(QStringLiteral("columns")).toString(), QStringLiteral("cliente_id, stato"));
            QCOMPARE(trg->property(QStringLiteral("level")).toString(), QStringLiteral("ROW"));
        } else {
            QVERIFY(findObject(objects, ObjectKind::Procedure, QStringLiteral("p_ordini_per_stato")));
            QCOMPARE(f->ref.displayName(), QStringLiteral("f_totale_cliente"));
            const ObjectInfo *pk = findObject(objects, ObjectKind::Index, QStringLiteral("PRIMARY"), QStringLiteral("ordini"));
            QVERIFY(pk);
            QVERIFY(pk->property(QStringLiteral("primary")).toBool());
            QVERIFY(pk->property(QStringLiteral("unique")).toBool());
            QCOMPARE(ordini->property(QStringLiteral("engine")).toString(), QStringLiteral("InnoDB"));
        }
    }

    void serverColumns_data()
    {
        networkEngines();
    }
    void serverColumns()
    {
        SKIP_WITHOUT_TEST_DB();
        QFETCH(Engine, engine);
        auto s = openSession(engine);
        QVERIFY(s);
        auto lock = s->lock();
        auto cat = Catalog::create(engine);
        DbError err;
        const ObjectRef ordini{QStringLiteral("sqlnav_test"), testSchema(engine), ObjectKind::Table, QStringLiteral("ordini"), {}, {}};
        const auto cols = cat->columns(s->connection(), ordini, &err);
        QVERIFY2(err.isEmpty(), qPrintable(err.message));
        QVERIFY(cols.size() >= 4);
        QCOMPARE(cols.first().name, QStringLiteral("id"));
        QVERIFY(cols.first().primaryKey);
        QVERIFY(!cols.first().nullable);
        for (const auto &col : cols) {
            QVERIFY2(!col.type.isEmpty(), qPrintable(col.name));
        }
    }

    /// Il DDL di ogni oggetto si legge senza errori e ha la forma attesa.
    void serverDdl_data()
    {
        networkEngines();
    }
    void serverDdl()
    {
        SKIP_WITHOUT_TEST_DB();
        QFETCH(Engine, engine);
        auto s = openSession(engine);
        QVERIFY(s);
        auto lock = s->lock();
        auto cat = Catalog::create(engine);
        DbError err;
        QStringList schemas{testSchema(engine)};
        if (engine == Engine::PostgreSQL) {
            schemas = {QStringLiteral("vendite"), QStringLiteral("anagrafiche"), QStringLiteral("public")};
        }
        int checked = 0;
        for (const QString &schema : std::as_const(schemas)) {
            const auto objects = cat->objects(s->connection(), QStringLiteral("sqlnav_test"), schema, &err);
            QVERIFY2(err.isEmpty(), qPrintable(err.message));
            for (const auto &o : objects) {
                err = {};
                const QString ddl = cat->ddl(s->connection(), o.ref, &err);
                if (err.code == DefinitionNotVisibleError) {
                    // MySQL 8: le routine create da root non sono visibili all'utente di prova.
                    QVERIFY(ddl.isEmpty());
                    QVERIFY(!err.message.isEmpty());
                    continue;
                }
                const QString what = objectKindId(o.ref.kind) + QLatin1Char(' ') + o.ref.displayName() + QStringLiteral(": ") + err.message;
                QVERIFY2(err.isEmpty(), qPrintable(what));
                QVERIFY2(ddl.endsWith(QLatin1Char(';')), qPrintable(what + ddl));
                QVERIFY2(ddl.contains(o.ref.name), qPrintable(what + ddl));
                ++checked;
            }
        }
        QVERIFY(checked > 10);

        const ObjectRef righe{QStringLiteral("sqlnav_test"), testSchema(engine), ObjectKind::Table, QStringLiteral("righe_ordine"), {}, {}};
        const QString ddl = cat->ddl(s->connection(), righe, &err);
        QVERIFY2(ddl.startsWith(QLatin1String("CREATE TABLE")), qPrintable(ddl));
        QVERIFY2(ddl.contains(QLatin1String("trg_righe_ordine_ai")), qPrintable(ddl)); // trigger inclusi
        QVERIFY2(ddl.contains(QLatin1String("FOREIGN KEY")), qPrintable(ddl));
        QVERIFY2(ddl.contains(QLatin1String("ix_righe_prodotto")), qPrintable(ddl));

        // Oggetto inesistente: errore, nessun DDL.
        const ObjectRef missing{QStringLiteral("sqlnav_test"), testSchema(engine), ObjectKind::Table, QStringLiteral("non_esiste"), {}, {}};
        err = {};
        QVERIFY(cat->ddl(s->connection(), missing, &err).isEmpty());
        QVERIFY(!err.isEmpty());
    }

    /// PostgreSQL: il DDL ricostruito di una tabella ricrea una tabella equivalente.
    void postgresTableRoundTrip()
    {
        SKIP_WITHOUT_TEST_DB();
        auto s = openSession(Engine::PostgreSQL);
        QVERIFY(s);
        auto lock = s->lock();
        Connection *c = s->connection();
        auto cat = Catalog::create(Engine::PostgreSQL);
        DbError err;
        QVERIFY2(c->execute(QStringLiteral("DROP SCHEMA IF EXISTS sqlnav_rt CASCADE; CREATE SCHEMA sqlnav_rt;"
                                           "CREATE TABLE sqlnav_rt.t (id integer GENERATED ALWAYS AS IDENTITY PRIMARY KEY, "
                                           "codice varchar(20) NOT NULL UNIQUE, prezzo numeric(10,2) DEFAULT 0 CHECK (prezzo >= 0), "
                                           "doppio numeric GENERATED ALWAYS AS (prezzo * 2) STORED, nome text COLLATE \"C\");"
                                           "COMMENT ON TABLE sqlnav_rt.t IS 'tabella l''esempio'; COMMENT ON COLUMN sqlnav_rt.t.nome IS 'nome';"
                                           "CREATE INDEX ix_t_nome ON sqlnav_rt.t (lower(nome));"),
                            nullptr,
                            &err),
                 qPrintable(err.message));
        const ObjectRef t{QStringLiteral("sqlnav_test"), QStringLiteral("sqlnav_rt"), ObjectKind::Table, QStringLiteral("t"), {}, {}};
        const QString original = cat->ddl(c, t, &err);
        QVERIFY2(err.isEmpty(), qPrintable(err.message));
        QVERIFY2(c->execute(QStringLiteral("DROP TABLE sqlnav_rt.t;") + original, nullptr, &err), qPrintable(err.message + QLatin1Char('\n') + original));
        const QString recreated = cat->ddl(c, t, &err);
        QVERIFY2(err.isEmpty(), qPrintable(err.message));
        QCOMPARE(recreated, original);
        QVERIFY(original.contains(QLatin1String("GENERATED ALWAYS AS IDENTITY")));
        QVERIFY(original.contains(QLatin1String("COLLATE \"C\"")));
        QVERIFY(original.contains(QLatin1String("'tabella l''esempio'")));
        c->execute(QStringLiteral("DROP SCHEMA sqlnav_rt CASCADE"), nullptr, &err);
    }
};

QTEST_GUILESS_MAIN(CatalogTest)
#include "catalogtest.moc"
