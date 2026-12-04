// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only
//
// Generatore visuale di query: testo della SELECT (campi, alias, join interni
// ed esterni, tabelle scollegate, condizioni, ordinamento, virgolette solo se
// servono) ed esecuzione del risultato su un file SQLite temporaneo.

#include "core/driver/connection.h"
#include "core/sql/querybuilder.h"

#include <QTemporaryDir>
#include <QTest>

using namespace SQLNav::Core;

namespace
{

QbTable table(const QString &db, const QString &name, const QStringList &columns, const QString &schema = QString())
{
    QbTable t;
    t.database = db;
    t.schema = schema;
    t.name = name;
    t.columns = columns;
    return t;
}

} // namespace

class QueryBuilderTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void identifiers()
    {
        QCOMPARE(qbIdentifier(Engine::MariaDB, QStringLiteral("nome")), QStringLiteral("nome"));
        QCOMPARE(qbIdentifier(Engine::MariaDB, QStringLiteral("Name")), QStringLiteral("Name"));
        QCOMPARE(qbIdentifier(Engine::MariaDB, QStringLiteral("order")), QStringLiteral("`order`"));
        QCOMPARE(qbIdentifier(Engine::MariaDB, QStringLiteral("data ordine")), QStringLiteral("`data ordine`"));
        QCOMPARE(qbIdentifier(Engine::PostgreSQL, QStringLiteral("Name")), QStringLiteral("\"Name\""));
        QCOMPARE(qbIdentifier(Engine::PostgreSQL, QStringLiteral("user")), QStringLiteral("\"user\""));
        QCOMPARE(qbTableReference(Engine::MariaDB, table(QStringLiteral("test"), QStringLiteral("t"), {})), QStringLiteral("test.t"));
        QCOMPARE(qbTableReference(Engine::PostgreSQL, table(QStringLiteral("db"), QStringLiteral("t"), {}, QStringLiteral("public"))), QStringLiteral("public.t"));
        QCOMPARE(qbTableReference(Engine::SQLite, table(QStringLiteral("main"), QStringLiteral("t"), {})), QStringLiteral("t"));
        QCOMPARE(qbTableReference(Engine::SQLite, table(QStringLiteral("aux"), QStringLiteral("t"), {})), QStringLiteral("aux.t"));
    }

    void select()
    {
        QueryDesign d;
        QCOMPARE(buildQuery(Engine::MariaDB, d), QString());
        d.tables.append(table(QStringLiteral("test"), QStringLiteral("tipi"), {QStringLiteral("ID"), QStringLiteral("Name")}));
        QCOMPARE(buildQuery(Engine::MariaDB, d), QStringLiteral("SELECT *\nFROM test.tipi"));
        d.fields = {{0, QStringLiteral("ID"), QString()}, {0, QStringLiteral("Name"), QStringLiteral("Nome tipo")}};
        d.where = QStringLiteral("test.tipi.ID > 1");
        d.groupBy = QStringLiteral("test.tipi.Name");
        d.having = QStringLiteral("count(*) > 0");
        d.orderBy = {{QStringLiteral("test.tipi.Name"), true}, {QStringLiteral("test.tipi.ID"), false}};
        QCOMPARE(buildQuery(Engine::MariaDB, d),
                 QStringLiteral("SELECT test.tipi.ID,\n       test.tipi.Name AS `Nome tipo`\nFROM test.tipi\nWHERE test.tipi.ID > 1\n"
                                "GROUP BY test.tipi.Name\nHAVING count(*) > 0\nORDER BY test.tipi.Name DESC, test.tipi.ID ASC"));
    }

    void joins()
    {
        QueryDesign d;
        d.tables = {table(QStringLiteral("db"), QStringLiteral("ordini"), {QStringLiteral("id"), QStringLiteral("cliente")}),
                    table(QStringLiteral("db"), QStringLiteral("clienti"), {QStringLiteral("id"), QStringLiteral("nome")}),
                    table(QStringLiteral("db"), QStringLiteral("righe"), {QStringLiteral("ordine"), QStringLiteral("cliente")}),
                    table(QStringLiteral("db"), QStringLiteral("varie"), {QStringLiteral("x")})};
        d.fields = {{0, QStringLiteral("*"), QString()}, {1, QStringLiteral("nome"), QString()}};
        // Tutti gli ordini (preservato left = ordini); righe → ordini interno,
        // più una seconda condizione fra righe e clienti (stesso ON).
        d.joins = {{0, QStringLiteral("cliente"), 1, QStringLiteral("id"), QbJoinType::LeftPreserved},
                   {2, QStringLiteral("ordine"), 0, QStringLiteral("id"), QbJoinType::Inner},
                   {2, QStringLiteral("cliente"), 1, QStringLiteral("id"), QbJoinType::Inner}};
        QCOMPARE(buildQuery(Engine::MariaDB, d),
                 QStringLiteral("SELECT db.ordini.*,\n       db.clienti.nome\nFROM db.ordini\n"
                                "LEFT JOIN db.clienti ON db.ordini.cliente = db.clienti.id\n"
                                "INNER JOIN db.righe ON db.righe.ordine = db.ordini.id AND db.righe.cliente = db.clienti.id,\n"
                                "     db.varie"));
        // Preservata la tabella che si aggiunge: RIGHT JOIN.
        d.joins.first().type = QbJoinType::RightPreserved;
        QVERIFY(buildQuery(Engine::MariaDB, d).contains(QStringLiteral("RIGHT JOIN db.clienti ON")));

        // Tabella ripetuta: alias automatico; togliendo una tabella i campi e
        // i join che la usano spariscono e gli indici scalano.
        d.tables.append(table(QStringLiteral("db"), QStringLiteral("clienti"), {QStringLiteral("id")}));
        d.assignAliases();
        QCOMPARE(d.tables.at(4).alias, QStringLiteral("clienti_2"));
        d.fields.append({4, QStringLiteral("id"), QStringLiteral("id2")});
        d.joins.append({4, QStringLiteral("id"), 0, QStringLiteral("cliente"), QbJoinType::Inner});
        const QString sql = buildQuery(Engine::MariaDB, d);
        QVERIFY2(sql.contains(QStringLiteral("INNER JOIN db.clienti AS clienti_2 ON clienti_2.id = db.ordini.cliente")), qPrintable(sql));
        QVERIFY2(sql.contains(QStringLiteral("clienti_2.id AS id2")), qPrintable(sql));
        d.removeTable(1);
        QCOMPARE(d.tables.size(), 4);
        QCOMPARE(d.fields.size(), 2);
        QCOMPARE(d.fields.at(1).table, 3);
        QCOMPARE(d.joins.size(), 2);
        d.assignAliases();
        QVERIFY(d.tables.at(3).alias.isEmpty());
    }

    void runsOnSqlite()
    {
        QTemporaryDir dir;
        auto c = createConnection(Engine::SQLite);
        ConnectParams p;
        p.engine = Engine::SQLite;
        p.sqliteFile = dir.filePath(QStringLiteral("qb.sqlite"));
        p.sqliteCreate = true;
        DbError e;
        QVERIFY(c->open(p, &e));
        for (const char *sql : {"CREATE TABLE clienti (id INTEGER PRIMARY KEY, \"Nome\" TEXT, \"order\" INTEGER)",
                                "CREATE TABLE ordini (id INTEGER PRIMARY KEY, cliente INTEGER)",
                                "INSERT INTO clienti VALUES (1, 'Rossi', 2), (2, 'Bianchi', 1), (3, 'Verdi', 3)",
                                "INSERT INTO ordini VALUES (10, 1), (11, 1), (12, 2)"}) {
            QVERIFY2(c->execute(QString::fromLatin1(sql), nullptr, &e), qPrintable(e.message));
        }
        QueryDesign d;
        d.tables = {table(QStringLiteral("main"), QStringLiteral("clienti"), {QStringLiteral("id"), QStringLiteral("Nome"), QStringLiteral("order")}),
                    table(QStringLiteral("main"), QStringLiteral("ordini"), {QStringLiteral("id"), QStringLiteral("cliente")})};
        d.fields = {{0, QStringLiteral("Nome"), QString()}, {0, QStringLiteral("order"), QString()}};
        d.joins = {{0, QStringLiteral("id"), 1, QStringLiteral("cliente"), QbJoinType::LeftPreserved}};
        d.groupBy = QStringLiteral("clienti.\"Nome\", clienti.\"order\"");
        d.orderBy = {{QStringLiteral("clienti.\"order\""), false}};
        const QString sql = buildQuery(Engine::SQLite, d);
        QVERIFY2(sql.contains(QStringLiteral("clienti.\"order\"")), qPrintable(sql));
        QueryResult r;
        QVERIFY2(c->execute(sql, &r, &e), qPrintable(e.message + QStringLiteral("\n") + sql));
        QCOMPARE(r.rows.size(), 3); // anche Verdi, senza ordini
        QCOMPARE(r.rows.at(0).value(0).toString(), QStringLiteral("Bianchi"));
    }
};

QTEST_GUILESS_MAIN(QueryBuilderTest)
#include "querybuildertest.moc"
