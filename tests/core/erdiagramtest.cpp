// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only
//
// Modello della vista ER: colonne, chiave primaria, chiavi esterne (anche
// composte e autoriferite) su SQLite, MariaDB (database sqlnav_er, come root
// del container) e PostgreSQL (schema sqlnav_er di sqlnav_test). Disposizione
// automatica senza sovrapposizioni.

#include "core/connection/session.h"
#include "core/design/erdiagram.h"
#include "core/sql/sqlscript.h"
#include "testenv.h"

#include <QRectF>
#include <QTemporaryDir>
#include <QTest>

using namespace SQLNav::Core;

Q_DECLARE_METATYPE(SQLNav::Core::Engine)

namespace
{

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

const ErRelation *relation(const ErModel &m, const QString &table, const QString &ref)
{
    for (const ErRelation &r : m.relations) {
        if (r.table == table && r.refTable == ref) {
            return &r;
        }
    }
    return nullptr;
}

} // namespace

class ErDiagramTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void load_data()
    {
        QTest::addColumn<Engine>("engine");
        QTest::newRow("sqlite") << Engine::SQLite;
        QTest::newRow("mariadb") << Engine::MariaDB;
        QTest::newRow("postgresql") << Engine::PostgreSQL;
    }

    void load()
    {
        QFETCH(Engine, engine);
        if (engine != Engine::SQLite && !TestEnv::dbTestsEnabled()) {
            QSKIP("DB di prova non abilitati (SQLNAV_TEST_DB=1)");
        }
        QTemporaryDir dir;
        auto c = connectTo(engine, dir.filePath(QStringLiteral("er.sqlite")));
        QVERIFY(c);
        QString database = QStringLiteral("main");
        QString schema;
        QString prefix;
        QString setup;
        if (engine == Engine::MariaDB) {
            database = QStringLiteral("sqlnav_er");
            setup = QStringLiteral("DROP DATABASE IF EXISTS sqlnav_er; CREATE DATABASE sqlnav_er; USE sqlnav_er;");
        } else if (engine == Engine::PostgreSQL) {
            database = QStringLiteral("sqlnav_test");
            schema = QStringLiteral("sqlnav_er");
            prefix = QStringLiteral("sqlnav_er.");
            setup = QStringLiteral("DROP SCHEMA IF EXISTS sqlnav_er CASCADE; CREATE SCHEMA sqlnav_er;");
        }
        setup += QStringLiteral(
                     "CREATE TABLE %1clienti (id integer PRIMARY KEY, nome varchar(80) NOT NULL);"
                     "CREATE TABLE %1ordini (anno integer NOT NULL, numero integer NOT NULL, cliente integer NOT NULL,"
                     " PRIMARY KEY (anno, numero), FOREIGN KEY (cliente) REFERENCES %1clienti (id));"
                     "CREATE TABLE %1righe (anno integer NOT NULL, numero integer NOT NULL, riga integer NOT NULL,"
                     " PRIMARY KEY (anno, numero, riga), FOREIGN KEY (anno, numero) REFERENCES %1ordini (anno, numero));"
                     "CREATE TABLE %1categorie (id integer PRIMARY KEY, padre integer, FOREIGN KEY (padre) REFERENCES %1categorie (id));"
                     "CREATE TABLE %1isolata (x integer)")
                     .arg(prefix);
        for (const SqlStatement &s : splitSql(setup, engine)) {
            QVERIFY(exec(c.get(), s.text));
        }

        ErModel m;
        DbError e;
        // "isolata" non viene chiesta: la relazione verso tabelle non mostrate sparisce.
        QVERIFY2(loadErModel(c.get(),
                             database,
                             schema,
                             {QStringLiteral("clienti"), QStringLiteral("ordini"), QStringLiteral("righe"), QStringLiteral("categorie")},
                             &m,
                             &e),
                 qPrintable(e.message));
        QCOMPARE(m.tables.size(), 4);
        for (const ErTable &t : std::as_const(m.tables)) {
            QVERIFY2(t.error.isEmpty(), qPrintable(t.error));
        }
        const ErTable &ordini = m.tables.at(m.indexOf(QStringLiteral("ordini")));
        QCOMPARE(ordini.columns.size(), 3);
        QVERIFY(ordini.columns.at(0).primaryKey && ordini.columns.at(1).primaryKey);
        QVERIFY(!ordini.columns.at(2).primaryKey && ordini.columns.at(2).foreignKey);
        QVERIFY(ordini.columns.at(2).notNull);
        QVERIFY(ordini.columns.at(0).type.contains(QStringLiteral("int"), Qt::CaseInsensitive));
        QCOMPARE(m.relations.size(), 3);
        QVERIFY(relation(m, QStringLiteral("ordini"), QStringLiteral("clienti")));
        const ErRelation *composite = relation(m, QStringLiteral("righe"), QStringLiteral("ordini"));
        QVERIFY(composite);
        QCOMPARE(composite->columns, QStringList({QStringLiteral("anno"), QStringLiteral("numero")}));
        QCOMPARE(composite->refColumns, QStringList({QStringLiteral("anno"), QStringLiteral("numero")}));
        QVERIFY(relation(m, QStringLiteral("categorie"), QStringLiteral("categorie")));

        // Tabella inesistente: errore sul riquadro, non sul modello.
        QVERIFY(loadErModel(c.get(), database, schema, {QStringLiteral("clienti"), QStringLiteral("manca")}, &m, &e));
        QCOMPARE(m.tables.size(), 2);
        QVERIFY(m.tables.at(0).error.isEmpty());
        QVERIFY(!m.tables.at(1).error.isEmpty());

        // Annullato.
        QVERIFY(!loadErModel(c.get(), database, schema, {QStringLiteral("clienti")}, &m, &e, [] {
            return true;
        }));

        if (engine == Engine::MariaDB) {
            exec(c.get(), QStringLiteral("DROP DATABASE sqlnav_er"));
        } else if (engine == Engine::PostgreSQL) {
            exec(c.get(), QStringLiteral("DROP SCHEMA sqlnav_er CASCADE"));
        }
    }

    void layout()
    {
        QList<QSizeF> sizes;
        for (int i = 0; i < 12; ++i) {
            sizes.append(QSizeF(120 + (i % 3) * 40, 80 + (i % 4) * 30));
        }
        // 0-1-2-3 catena, 4-5 coppia, gli altri isolati.
        const QList<QPair<int, int>> edges{{0, 1}, {1, 2}, {2, 3}, {4, 5}, {5, 5}, {7, 99}};
        const QList<QPointF> pos = layoutErDiagram(sizes, edges, 40);
        QCOMPARE(pos.size(), sizes.size());
        qreal right = 0;
        qreal bottom = 0;
        for (int i = 0; i < sizes.size(); ++i) {
            const QRectF a(pos.at(i), sizes.at(i));
            QVERIFY(a.left() >= 0 && a.top() >= 0);
            right = std::max(right, a.right());
            bottom = std::max(bottom, a.bottom());
            for (int j = i + 1; j < sizes.size(); ++j) {
                const QRectF b(pos.at(j), sizes.at(j));
                QVERIFY2(!a.adjusted(-39, -39, 39, 39).intersects(b), qPrintable(QStringLiteral("%1 %2").arg(i).arg(j)));
            }
        }
        // Proporzioni ragionevoli (né una riga né una colonna sola).
        QVERIFY(right < bottom * 4 && bottom < right * 4);
        // La catena (gruppo più grande) parte dall'angolo e resta sulla prima riga.
        QCOMPARE(pos.at(1).y(), 0.0);
        QCOMPARE(pos.at(2).y(), 0.0);
        QVERIFY(layoutErDiagram({}, {}).isEmpty());
    }
};

QTEST_GUILESS_MAIN(ErDiagramTest)
#include "erdiagramtest.moc"
