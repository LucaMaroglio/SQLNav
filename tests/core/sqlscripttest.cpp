// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "core/sql/queryhistory.h"
#include "core/sql/snippets.h"
#include "core/sql/sqlscript.h"

#include <QFile>
#include <QTemporaryDir>

#include <QTest>

using namespace SQLNav::Core;

namespace
{
QStringList texts(const QList<SqlStatement> &list)
{
    QStringList out;
    for (const auto &st : list) {
        out.append(st.text);
    }
    return out;
}
} // namespace

class SqlScriptTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void tokensQuotesAndComments()
    {
        const QString s = QStringLiteral("SELECT 'a;''b', \"c;d\" -- x;y\nFROM t /* ; */ WHERE x <> 1");
        const auto tokens = tokenizeSql(s, Engine::PostgreSQL);
        QStringList strings, comments, idents;
        for (const auto &t : tokens) {
            const QString text = s.mid(t.start, t.length);
            if (t.type == SqlToken::Type::String) {
                strings << text;
            } else if (t.type == SqlToken::Type::Comment) {
                comments << text;
            } else if (t.type == SqlToken::Type::QuotedIdentifier) {
                idents << text;
            } else if (t.type == SqlToken::Type::Punctuation && t.length > 1) {
                QCOMPARE(text, QStringLiteral("<>"));
            }
        }
        QCOMPARE(strings, QStringList{QStringLiteral("'a;''b'")});
        QCOMPARE(idents, QStringList{QStringLiteral("\"c;d\"")});
        QCOMPARE(comments, (QStringList{QStringLiteral("-- x;y"), QStringLiteral("/* ; */")}));
        // In MySQL le virgolette doppie sono stringhe, il backslash è un escape, # un commento.
        const QString m = QStringLiteral("SELECT 'a\\';b', \"x\" # c;\n");
        const auto mt = tokenizeSql(m, Engine::MariaDB);
        int mysqlStrings = 0;
        for (const auto &t : mt) {
            mysqlStrings += t.type == SqlToken::Type::String;
        }
        QCOMPARE(mysqlStrings, 2);
        QCOMPARE(splitSql(m, Engine::MariaDB).size(), 1);
    }

    void splitBasic()
    {
        const QString s = QStringLiteral("-- solo commento\n;\nSELECT 1;\n\n  SELECT 'x;y' ;INSERT INTO t VALUES (1)");
        const auto list = splitSql(s, Engine::SQLite);
        QCOMPARE(texts(list), (QStringList{QStringLiteral("SELECT 1"), QStringLiteral("SELECT 'x;y'"), QStringLiteral("INSERT INTO t VALUES (1)")}));
        QCOMPARE(list.at(0).line, 2);
        QCOMPARE(s.mid(list.at(1).start, list.at(1).end - list.at(1).start), QStringLiteral("SELECT 'x;y'"));
        QCOMPARE(list.at(2).delimiterEnd, list.at(2).end);
    }

    void splitPostgresDollarQuotes()
    {
        const QString body = QStringLiteral(
            "CREATE FUNCTION f() RETURNS int AS $body$\nBEGIN\n  RETURN 1;\nEND;\n$body$ LANGUAGE plpgsql");
        const QString s = body + QStringLiteral(";\nDO $$ BEGIN PERFORM 1; END $$;\nSELECT $1::int");
        const auto list = splitSql(s, Engine::PostgreSQL);
        QCOMPARE(list.size(), 3);
        QCOMPARE(list.at(0).text, body);
        QCOMPARE(list.at(1).text, QStringLiteral("DO $$ BEGIN PERFORM 1; END $$"));
        QCOMPARE(list.at(2).text, QStringLiteral("SELECT $1::int"));
    }

    void splitMySqlDelimiter()
    {
        const QString s = QStringLiteral(
            "DELIMITER //\n"
            "CREATE PROCEDURE p()\nBEGIN\n  SELECT 1;\n  SELECT 2;\nEND//\n"
            "DELIMITER ;\n"
            "CALL p();");
        const auto list = splitSql(s, Engine::MySQL);
        QCOMPARE(list.size(), 2);
        QVERIFY(list.at(0).text.startsWith(QLatin1String("CREATE PROCEDURE")));
        QVERIFY(list.at(0).text.endsWith(QLatin1String("END")));
        QCOMPARE(list.at(1).text, QStringLiteral("CALL p()"));
    }

    void splitMySqlDelimiterAfterComments()
    {
        // Come nei dump: righe di commento subito prima di DELIMITER.
        const QString s = QStringLiteral(
            "-- ------\n-- Triggers\n-- ------\n"
            "DELIMITER ;;\n"
            "CREATE TRIGGER t AFTER INSERT ON a FOR EACH ROW BEGIN\n  INSERT INTO b VALUES (1);\nEND;;\n"
            "DELIMITER ;\n"
            "/* fine */ SELECT 1;");
        const auto list = splitSql(s, Engine::MariaDB);
        QCOMPARE(list.size(), 2);
        QVERIFY(list.at(0).text.startsWith(QLatin1String("CREATE TRIGGER")));
        QVERIFY(list.at(0).text.endsWith(QLatin1String("END")));
        QCOMPARE(list.at(0).line, 4);
        QCOMPARE(list.at(1).text, QStringLiteral("/* fine */ SELECT 1"));
    }

    void splitMySqlRoutineWithoutDelimiter()
    {
        const QString s = QStringLiteral(
            "CREATE DEFINER=`root`@`%` PROCEDURE p(IN x INT)\nBEGIN\n"
            "  IF x > 0 THEN SELECT 1; END IF;\n"
            "  CASE x WHEN 1 THEN SELECT 2; ELSE BEGIN END; END CASE;\n"
            "  WHILE x > 0 DO SET x = x - 1; END WHILE;\n"
            "END;\nSELECT 3;");
        const auto list = splitSql(s, Engine::MariaDB);
        QCOMPARE(list.size(), 2);
        QVERIFY(list.at(0).text.endsWith(QLatin1String("END")));
        QCOMPARE(list.at(1).text, QStringLiteral("SELECT 3"));
    }

    void splitSqliteTrigger()
    {
        const QString s = QStringLiteral(
            "CREATE TRIGGER tr AFTER INSERT ON t BEGIN\n  UPDATE t SET a = 1;\n  DELETE FROM u;\nEND;\n"
            "SELECT [a;b] FROM t;");
        const auto list = splitSql(s, Engine::SQLite);
        QCOMPARE(list.size(), 2);
        QVERIFY(list.at(0).text.endsWith(QLatin1String("END")));
        QCOMPARE(list.at(1).text, QStringLiteral("SELECT [a;b] FROM t"));
    }

    void statementAtCursor()
    {
        const QString s = QStringLiteral("SELECT 1;\nSELECT 2;\n\nSELECT 3");
        const auto list = splitSql(s, Engine::SQLite);
        QCOMPARE(list.size(), 3);
        QCOMPARE(statementIndexAt(list, 0), 0);
        QCOMPARE(statementIndexAt(list, 9), 0); // subito dopo il ";"
        QCOMPARE(statementIndexAt(list, 12), 1);
        QCOMPARE(statementIndexAt(list, int(s.size())), 2);
        QCOMPARE(statementIndexAt({}, 0), -1);
    }

    void formatSelect()
    {
        const QString s = QStringLiteral("select a, count(*) as n from t left join u on u.id = t.uid and u.x = 1 where a > 1 or b = 'x' group by a order by n desc");
        const QString f = formatSql(s, Engine::PostgreSQL);
        const QString expected = QStringLiteral(
            "SELECT\n"
            "    a,\n"
            "    COUNT(*) AS n\n"
            "FROM t\n"
            "LEFT JOIN u ON u.id = t.uid\n"
            "    AND u.x = 1\n"
            "WHERE a > 1\n"
            "    OR b = 'x'\n"
            "GROUP BY\n"
            "    a\n"
            "ORDER BY\n"
            "    n DESC;");
        QCOMPARE(f, expected);
        // La formattazione non cambia il significato: minify identico.
        QCOMPARE(minifySql(f, Engine::PostgreSQL).toLower(), minifySql(s, Engine::PostgreSQL).toLower() + QLatin1Char(';'));
    }

    void formatSubquery()
    {
        const QString f = formatSql(QStringLiteral("select * from (select id from t where x in (1,2)) s"), Engine::MySQL);
        QVERIFY2(f.contains(QLatin1String("FROM (\n")) || f.contains(QLatin1String("FROM (SELECT")) || f.contains(QLatin1String("(\n")), qPrintable(f));
        QVERIFY2(f.contains(QLatin1String("IN (1, 2)")) || f.contains(QLatin1String("IN (1,2)")), qPrintable(f));
        QVERIFY(f.endsWith(QLatin1String(") s;")));
    }

    void minify()
    {
        const QString s = QStringLiteral("SELECT  a ,\n  b -- c\nFROM t /* x */ WHERE a = 'x  y' /*!40101 SET x=1 */");
        QCOMPARE(minifySql(s, Engine::MySQL), QStringLiteral("SELECT a,b FROM t WHERE a = 'x  y' /*!40101 SET x=1 */"));
    }

    void keywordLists()
    {
        QVERIFY(sqlKeywords(Engine::MySQL).contains(QStringLiteral("AUTO_INCREMENT")));
        QVERIFY(sqlKeywords(Engine::PostgreSQL).contains(QStringLiteral("ILIKE")));
        QVERIFY(sqlKeywords(Engine::SQLite).contains(QStringLiteral("PRAGMA")));
        QVERIFY(sqlFunctions(Engine::PostgreSQL).contains(QStringLiteral("STRING_AGG")));
    }

    void history()
    {
        QTemporaryDir dir;
        QueryHistory h(dir.filePath(QStringLiteral("sub/history.jsonl")), 2000);
        QVERIFY(h.load().isEmpty());
        for (int i = 0; i < 40; ++i) {
            HistoryEntry e;
            e.time = QDateTime::currentDateTime();
            e.connection = QStringLiteral("prova");
            e.database = QStringLiteral("db");
            e.sql = QStringLiteral("SELECT %1 -- \"riga\"\nFROM t").arg(i);
            e.ok = i % 2 == 0;
            e.rows = i;
            QVERIFY(h.append(e));
        }
        // Solo il proprietario può leggere il file.
        QCOMPARE(QFile::permissions(h.path()) & (QFileDevice::ReadGroup | QFileDevice::ReadOther), QFileDevice::Permissions());
        // Il file si è accorciato: restano le voci più recenti, dalla più nuova.
        QVERIFY(QFile(h.path()).size() <= 2000 + 200);
        const auto list = h.load();
        QVERIFY(!list.isEmpty() && list.size() < 40);
        QCOMPARE(list.first().sql, QStringLiteral("SELECT 39 -- \"riga\"\nFROM t"));
        QCOMPARE(list.first().rows, qint64(39));
        QVERIFY(!list.first().ok);
        QCOMPARE(h.load(3).size(), 3);
        QVERIFY(h.clear());
        QVERIFY(h.load().isEmpty());
    }

    void snippets()
    {
        for (Engine e : {Engine::MySQL, Engine::PostgreSQL, Engine::SQLite}) {
            const auto list = builtinSnippets(e);
            QVERIFY(list.size() > 10);
            for (const auto &sn : list) {
                QVERIFY(sn.builtin);
                // Ogni modello predefinito, senza segnaposto, è SQL divisibile.
                QVERIFY2(!splitSql(snippetPlainText(sn.text), e).isEmpty(), qPrintable(sn.name));
            }
        }
        QCOMPARE(snippetPlainText(QStringLiteral("SELECT ${a} FROM ${t}${cursor};")), QStringLiteral("SELECT a FROM t;"));
        QTemporaryDir dir;
        SnippetStore store(dir.filePath(QStringLiteral("snippets.json")));
        QVERIFY(store.load().isEmpty());
        QList<Snippet> user{{QStringLiteral("Mio"), QStringLiteral("utente"), QStringLiteral("SELECT 1;"), false},
                            {QStringLiteral("Predefinito"), QStringLiteral("DML"), QStringLiteral("SELECT 2;"), true}};
        QVERIFY(store.save(user));
        const auto loaded = store.load();
        QCOMPARE(loaded.size(), 1); // i predefiniti non si salvano
        QCOMPARE(loaded.first().name, QStringLiteral("Mio"));
        QCOMPARE(loaded.first().label, QStringLiteral("utente"));
        QVERIFY(!loaded.first().builtin);
    }
};

QTEST_GUILESS_MAIN(SqlScriptTest)
#include "sqlscripttest.moc"
