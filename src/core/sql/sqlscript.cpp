// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "core/sql/sqlscript.h"

#include <QRegularExpression>
#include <QSet>

namespace SQLNav::Core
{

using Type = SqlToken::Type;

// --- Lessico -------------------------------------------------------------------

namespace
{
bool isWordStart(QChar c)
{
    return c.isLetter() || c == QLatin1Char('_') || c.unicode() > 127;
}

bool isWordChar(QChar c, Engine engine)
{
    return c.isLetterOrNumber() || c == QLatin1Char('_') || c.unicode() > 127 || (c == QLatin1Char('$') && engine != Engine::SQLite);
}

/// Fine di una stringa che inizia con quote in pos; doubled: '' chiude e riapre.
int scanQuoted(const QString &s, int pos, QChar quote, bool backslashEscapes)
{
    const int n = int(s.size());
    int i = pos + 1;
    while (i < n) {
        const QChar c = s.at(i);
        if (backslashEscapes && c == QLatin1Char('\\') && i + 1 < n) {
            i += 2;
            continue;
        }
        if (c == quote) {
            if (i + 1 < n && s.at(i + 1) == quote) {
                i += 2;
                continue;
            }
            return i + 1;
        }
        ++i;
    }
    return n;
}

/// Tag di dollar quoting PostgreSQL ($tag$ o $$) in pos; vuoto se non è un tag.
QString dollarTag(const QString &s, int pos)
{
    const int n = int(s.size());
    int i = pos + 1;
    if (i < n && s.at(i) == QLatin1Char('$')) {
        return QStringLiteral("$$");
    }
    if (i >= n || !(s.at(i).isLetter() || s.at(i) == QLatin1Char('_'))) {
        return {}; // $1 è un parametro, non un tag
    }
    while (i < n && (s.at(i).isLetterOrNumber() || s.at(i) == QLatin1Char('_'))) {
        ++i;
    }
    if (i < n && s.at(i) == QLatin1Char('$')) {
        return s.mid(pos, i - pos + 1);
    }
    return {};
}

const QStringList kMultiCharOps{QStringLiteral("<=>"), QStringLiteral("<="), QStringLiteral(">="), QStringLiteral("<>"), QStringLiteral("!="),
                                QStringLiteral("::"),  QStringLiteral("||"), QStringLiteral(":="), QStringLiteral("->>"), QStringLiteral("->"),
                                QStringLiteral("<<"),  QStringLiteral(">>"), QStringLiteral("&&")};
} // namespace

QList<SqlToken> tokenizeSql(const QString &s, Engine engine)
{
    QList<SqlToken> out;
    const int n = int(s.size());
    const bool mysql = isMySqlFamily(engine);
    int i = 0;
    while (i < n) {
        const QChar c = s.at(i);
        const QChar next = i + 1 < n ? s.at(i + 1) : QChar();
        SqlToken t;
        t.start = i;
        int end = i + 1;
        if (c.isSpace()) {
            t.type = Type::Whitespace;
            while (end < n && s.at(end).isSpace()) {
                ++end;
            }
        } else if ((c == QLatin1Char('-') && next == QLatin1Char('-')) || (mysql && c == QLatin1Char('#'))) {
            t.type = Type::Comment;
            end = int(s.indexOf(QLatin1Char('\n'), i));
            end = end < 0 ? n : end;
        } else if (c == QLatin1Char('/') && next == QLatin1Char('*')) {
            t.type = Type::Comment;
            end = int(s.indexOf(QLatin1String("*/"), i + 2));
            end = end < 0 ? n : end + 2;
        } else if (c == QLatin1Char('\'')) {
            t.type = Type::String;
            // E'…' di PostgreSQL ammette i backslash; MySQL li usa sempre.
            const bool escapeString = engine == Engine::PostgreSQL && i > 0 && (s.at(i - 1) == QLatin1Char('E') || s.at(i - 1) == QLatin1Char('e'))
                && !out.isEmpty() && out.last().type == Type::Word && out.last().length == 1;
            end = scanQuoted(s, i, c, mysql || escapeString);
            if (escapeString) {
                t.start = out.last().start; // la E fa parte della stringa
                out.removeLast();
            }
        } else if (c == QLatin1Char('"')) {
            t.type = mysql ? Type::String : Type::QuotedIdentifier;
            end = scanQuoted(s, i, c, mysql);
        } else if (c == QLatin1Char('`') && engine != Engine::PostgreSQL) {
            t.type = Type::QuotedIdentifier;
            end = scanQuoted(s, i, c, false);
        } else if (c == QLatin1Char('[') && engine == Engine::SQLite) {
            t.type = Type::QuotedIdentifier;
            end = int(s.indexOf(QLatin1Char(']'), i + 1));
            end = end < 0 ? n : end + 1;
        } else if (c == QLatin1Char('$') && engine == Engine::PostgreSQL && !dollarTag(s, i).isEmpty()) {
            const QString tag = dollarTag(s, i);
            t.type = Type::String;
            end = int(s.indexOf(tag, i + tag.size()));
            end = end < 0 ? n : end + int(tag.size());
        } else if (c.isDigit() || (c == QLatin1Char('.') && next.isDigit())) {
            t.type = Type::Number;
            while (end < n && (s.at(end).isLetterOrNumber() || s.at(end) == QLatin1Char('.'))) {
                ++end;
            }
        } else if (isWordStart(c) || (c == QLatin1Char('@') && mysql) || (c == QLatin1Char('$') && !next.isNull() && next.isDigit())) {
            t.type = Type::Word;
            while (end < n && (isWordChar(s.at(end), engine) || (mysql && s.at(end) == QLatin1Char('@')))) {
                ++end;
            }
        } else {
            t.type = Type::Punctuation;
            for (const QString &op : kMultiCharOps) {
                if (QStringView(s).mid(i).startsWith(op)) {
                    end = i + int(op.size());
                    break;
                }
            }
        }
        t.length = end - t.start;
        out.append(t);
        i = end;
    }
    return out;
}

// --- Divisione in istruzioni -------------------------------------------------------

namespace
{
QString word(const QString &s, const SqlToken &t)
{
    return t.type == Type::Word ? s.mid(t.start, t.length).toUpper() : QString();
}

bool isSignificant(const SqlToken &t)
{
    return t.type != Type::Whitespace && t.type != Type::Comment;
}

/// true se l'istruzione (parole iniziali) crea un oggetto con corpo BEGIN…END.
bool hasCompoundBody(const QStringList &firstWords, Engine engine)
{
    int i = 0;
    if (firstWords.value(i) != QLatin1String("CREATE")) {
        return false;
    }
    ++i;
    // CREATE [OR REPLACE] [TEMP|TEMPORARY] [DEFINER = x] [IF NOT EXISTS] …
    static const QSet<QString> skip{QStringLiteral("OR"), QStringLiteral("REPLACE"), QStringLiteral("TEMP"), QStringLiteral("TEMPORARY"),
                                    QStringLiteral("DEFINER"), QStringLiteral("AGGREGATE"), QStringLiteral("SQL"), QStringLiteral("SECURITY"),
                                    QStringLiteral("INVOKER")};
    while (i < firstWords.size() && skip.contains(firstWords.at(i))) {
        ++i;
    }
    const QString what = firstWords.value(i);
    if (engine == Engine::SQLite) {
        return what == QLatin1String("TRIGGER");
    }
    if (isMySqlFamily(engine)) {
        return what == QLatin1String("PROCEDURE") || what == QLatin1String("FUNCTION") || what == QLatin1String("TRIGGER") || what == QLatin1String("EVENT")
            // DEFINER = `utente`@`host`: le parole dopo "=" non sono nell'elenco; si cerca più avanti.
            || firstWords.contains(QStringLiteral("PROCEDURE")) || firstWords.contains(QStringLiteral("FUNCTION")) || firstWords.contains(QStringLiteral("TRIGGER"))
            || firstWords.contains(QStringLiteral("EVENT"));
    }
    return false;
}
} // namespace

QList<SqlStatement> splitSql(const QString &s, Engine engine)
{
    QList<SqlStatement> out;
    const QList<SqlToken> tokens = tokenizeSql(s, engine);
    const bool mysql = isMySqlFamily(engine);
    QString delimiter = QStringLiteral(";");

    int stmtStart = -1; // primo token significativo dell'istruzione corrente
    int lastEnd = -1; // fine dell'ultimo token significativo
    bool hasContent = false; // contiene qualcosa oltre ai commenti
    QStringList firstWords; // prime parole, per riconoscere i corpi BEGIN…END
    int depth = 0;
    QString previousWord;

    const auto finish = [&](int delimiterEnd) {
        if (stmtStart >= 0 && hasContent) {
            SqlStatement st;
            st.start = stmtStart;
            st.end = lastEnd;
            st.delimiterEnd = delimiterEnd;
            st.text = s.mid(st.start, st.end - st.start);
            st.line = int(QStringView(s).left(st.start).count(QLatin1Char('\n')));
            out.append(st);
        }
        stmtStart = -1;
        lastEnd = -1;
        hasContent = false;
        firstWords.clear();
        depth = 0;
        previousWord.clear();
    };

    for (int k = 0; k < tokens.size(); ++k) {
        const SqlToken &t = tokens.at(k);
        if (t.type == Type::Whitespace) {
            continue;
        }
        // DELIMITER xx (client mysql): a inizio istruzione (dopo eventuali
        // commenti, che si scartano), fino a fine riga.
        if (mysql && !hasContent && word(s, t) == QLatin1String("DELIMITER")) {
            stmtStart = -1;
            lastEnd = -1;
            int eol = int(s.indexOf(QLatin1Char('\n'), t.start));
            eol = eol < 0 ? int(s.size()) : eol;
            const QString rest = s.mid(t.start + t.length, eol - t.start - t.length).trimmed();
            if (!rest.isEmpty()) {
                delimiter = rest.section(QRegularExpression(QStringLiteral("\\s+")), 0, 0);
            }
            while (k + 1 < tokens.size() && tokens.at(k + 1).start < eol) {
                ++k;
            }
            continue;
        }
        // Delimitatore (anche di più caratteri, es. // o $$) fuori dai corpi.
        if (t.type != Type::Comment && t.type != Type::String && t.type != Type::QuotedIdentifier && depth <= 0
            && QStringView(s).mid(t.start).startsWith(delimiter)) {
            const int delimiterEnd = t.start + int(delimiter.size());
            finish(delimiterEnd);
            while (k + 1 < tokens.size() && tokens.at(k + 1).start < delimiterEnd) {
                ++k;
            }
            continue;
        }
        if (stmtStart < 0) {
            stmtStart = t.start;
        }
        lastEnd = t.start + t.length;
        if (t.type != Type::Comment) {
            hasContent = true;
        }
        if (!isSignificant(t)) {
            continue;
        }
        const QString w = word(s, t);
        if (firstWords.size() < 12 && !w.isEmpty()) {
            firstWords.append(w);
        }
        // Corpi BEGIN…END (solo con il delimitatore standard e per gli oggetti che li hanno).
        if (!w.isEmpty() && delimiter == QLatin1String(";") && hasCompoundBody(firstWords, engine)) {
            if (w == QLatin1String("BEGIN") || (w == QLatin1String("CASE") && previousWord != QLatin1String("END"))) {
                ++depth;
            } else if (w == QLatin1String("END")) {
                // END IF / END LOOP / END WHILE / END REPEAT chiudono blocchi non contati.
                QString after;
                for (int j = k + 1; j < tokens.size(); ++j) {
                    if (isSignificant(tokens.at(j))) {
                        after = word(s, tokens.at(j));
                        break;
                    }
                }
                static const QSet<QString> notCounted{QStringLiteral("IF"), QStringLiteral("LOOP"), QStringLiteral("WHILE"), QStringLiteral("REPEAT")};
                if (!notCounted.contains(after)) {
                    --depth;
                }
            }
        }
        if (!w.isEmpty()) {
            previousWord = w;
        }
    }
    finish(lastEnd);
    // Una istruzione senza delimitatore finale termina dove finisce il testo.
    return out;
}

int statementIndexAt(const QList<SqlStatement> &statements, int position)
{
    int best = -1;
    for (int i = 0; i < statements.size(); ++i) {
        const SqlStatement &st = statements.at(i);
        if (position < st.start) {
            // Prima dell'inizio: vale la precedente, se il cursore è sulla sua riga
            // o subito dopo il suo delimitatore; altrimenti questa.
            return best >= 0 ? best : i;
        }
        best = i;
        if (position <= st.delimiterEnd) {
            return i;
        }
    }
    return best;
}

// --- Parole chiave -----------------------------------------------------------------

const QStringList &sqlKeywords(Engine engine)
{
    static const QStringList common{
        QStringLiteral("ADD"),        QStringLiteral("ALL"),       QStringLiteral("ALTER"),     QStringLiteral("AND"),        QStringLiteral("AS"),
        QStringLiteral("ASC"),        QStringLiteral("BEGIN"),     QStringLiteral("BETWEEN"),   QStringLiteral("BY"),         QStringLiteral("CASCADE"),
        QStringLiteral("CASE"),       QStringLiteral("CHECK"),     QStringLiteral("COLLATE"),   QStringLiteral("COLUMN"),     QStringLiteral("COMMIT"),
        QStringLiteral("CONSTRAINT"), QStringLiteral("CREATE"),    QStringLiteral("CROSS"),     QStringLiteral("DEFAULT"),    QStringLiteral("DELETE"),
        QStringLiteral("DESC"),       QStringLiteral("DISTINCT"),  QStringLiteral("DROP"),      QStringLiteral("ELSE"),       QStringLiteral("END"),
        QStringLiteral("EXCEPT"),     QStringLiteral("EXISTS"),    QStringLiteral("EXPLAIN"),   QStringLiteral("FALSE"),      QStringLiteral("FOREIGN"),
        QStringLiteral("FROM"),       QStringLiteral("FULL"),      QStringLiteral("GROUP"),     QStringLiteral("HAVING"),     QStringLiteral("IF"),
        QStringLiteral("IN"),         QStringLiteral("INDEX"),     QStringLiteral("INNER"),     QStringLiteral("INSERT"),     QStringLiteral("INTERSECT"),
        QStringLiteral("INTO"),       QStringLiteral("IS"),        QStringLiteral("JOIN"),      QStringLiteral("KEY"),        QStringLiteral("LEFT"),
        QStringLiteral("LIKE"),       QStringLiteral("LIMIT"),     QStringLiteral("NOT"),       QStringLiteral("NULL"),       QStringLiteral("OFFSET"),
        QStringLiteral("ON"),         QStringLiteral("OR"),        QStringLiteral("ORDER"),     QStringLiteral("OUTER"),      QStringLiteral("PRIMARY"),
        QStringLiteral("REFERENCES"), QStringLiteral("RENAME"),    QStringLiteral("REPLACE"),   QStringLiteral("RETURNING"),  QStringLiteral("RIGHT"),
        QStringLiteral("ROLLBACK"),   QStringLiteral("SELECT"),    QStringLiteral("SET"),       QStringLiteral("TABLE"),      QStringLiteral("THEN"),
        QStringLiteral("TO"),         QStringLiteral("TRANSACTION"), QStringLiteral("TRIGGER"), QStringLiteral("TRUE"),       QStringLiteral("TRUNCATE"),
        QStringLiteral("UNION"),      QStringLiteral("UNIQUE"),    QStringLiteral("UPDATE"),    QStringLiteral("USING"),      QStringLiteral("VALUES"),
        QStringLiteral("VIEW"),       QStringLiteral("WHEN"),      QStringLiteral("WHERE"),     QStringLiteral("WITH"),       QStringLiteral("RECURSIVE"),
        QStringLiteral("OVER"),       QStringLiteral("PARTITION"), QStringLiteral("WINDOW"),    QStringLiteral("NULLS"),      QStringLiteral("FIRST"),
        QStringLiteral("LAST"),       QStringLiteral("ROWS"),      QStringLiteral("RANGE"),     QStringLiteral("PRECEDING"),  QStringLiteral("FOLLOWING"),
        QStringLiteral("UNBOUNDED"),  QStringLiteral("CURRENT"),   QStringLiteral("ROW"),       QStringLiteral("FUNCTION"),   QStringLiteral("PROCEDURE"),
        QStringLiteral("RETURNS"),    QStringLiteral("DATABASE"),  QStringLiteral("SCHEMA"),    QStringLiteral("SAVEPOINT"),  QStringLiteral("RELEASE"),
        QStringLiteral("GRANT"),      QStringLiteral("REVOKE"),    QStringLiteral("CAST"),      QStringLiteral("NATURAL"),    QStringLiteral("ESCAPE"),
    };
    static const QStringList mysql = [] {
        QStringList k = common;
        k << QStringLiteral("AUTO_INCREMENT") << QStringLiteral("DELIMITER") << QStringLiteral("DUPLICATE") << QStringLiteral("ENGINE")
          << QStringLiteral("IGNORE") << QStringLiteral("REGEXP") << QStringLiteral("SHOW") << QStringLiteral("USE") << QStringLiteral("DESCRIBE")
          << QStringLiteral("STRAIGHT_JOIN") << QStringLiteral("UNSIGNED") << QStringLiteral("ZEROFILL") << QStringLiteral("CHARSET")
          << QStringLiteral("LOCK") << QStringLiteral("UNLOCK") << QStringLiteral("TABLES") << QStringLiteral("DECLARE") << QStringLiteral("CALL")
          << QStringLiteral("LOOP") << QStringLiteral("WHILE") << QStringLiteral("REPEAT") << QStringLiteral("DO") << QStringLiteral("EVENT");
        return k;
    }();
    static const QStringList postgres = [] {
        QStringList k = common;
        k << QStringLiteral("ILIKE") << QStringLiteral("SIMILAR") << QStringLiteral("LATERAL") << QStringLiteral("CONFLICT") << QStringLiteral("NOTHING")
          << QStringLiteral("SEQUENCE") << QStringLiteral("MATERIALIZED") << QStringLiteral("LANGUAGE") << QStringLiteral("DECLARE")
          << QStringLiteral("RETURN") << QStringLiteral("ANALYZE") << QStringLiteral("VACUUM") << QStringLiteral("CALL") << QStringLiteral("DO")
          << QStringLiteral("FETCH") << QStringLiteral("NEXT") << QStringLiteral("ONLY") << QStringLiteral("GENERATED") << QStringLiteral("ALWAYS")
          << QStringLiteral("IDENTITY") << QStringLiteral("SHOW") << QStringLiteral("TABLESPACE");
        return k;
    }();
    static const QStringList sqlite = [] {
        QStringList k = common;
        k << QStringLiteral("AUTOINCREMENT") << QStringLiteral("PRAGMA") << QStringLiteral("GLOB") << QStringLiteral("ATTACH") << QStringLiteral("DETACH")
          << QStringLiteral("VACUUM") << QStringLiteral("WITHOUT") << QStringLiteral("ROWID") << QStringLiteral("CONFLICT") << QStringLiteral("ABORT")
          << QStringLiteral("FAIL") << QStringLiteral("IGNORE") << QStringLiteral("INSTEAD") << QStringLiteral("OF") << QStringLiteral("EACH")
          << QStringLiteral("FOR") << QStringLiteral("TEMP") << QStringLiteral("TEMPORARY") << QStringLiteral("ANALYZE") << QStringLiteral("REINDEX")
          << QStringLiteral("UPSERT") << QStringLiteral("NOTHING") << QStringLiteral("DO");
        return k;
    }();
    if (isMySqlFamily(engine)) {
        return mysql;
    }
    return engine == Engine::PostgreSQL ? postgres : sqlite;
}

const QStringList &sqlFunctions(Engine engine)
{
    static const QStringList common{
        QStringLiteral("ABS"),      QStringLiteral("AVG"),      QStringLiteral("COALESCE"),  QStringLiteral("COUNT"),  QStringLiteral("LENGTH"),
        QStringLiteral("LOWER"),    QStringLiteral("MAX"),      QStringLiteral("MIN"),       QStringLiteral("NULLIF"), QStringLiteral("REPLACE"),
        QStringLiteral("ROUND"),    QStringLiteral("SUBSTR"),   QStringLiteral("SUM"),       QStringLiteral("TRIM"),   QStringLiteral("UPPER"),
        QStringLiteral("ROW_NUMBER"), QStringLiteral("RANK"),   QStringLiteral("DENSE_RANK"), QStringLiteral("LAG"),   QStringLiteral("LEAD"),
        QStringLiteral("CURRENT_DATE"), QStringLiteral("CURRENT_TIMESTAMP"),
    };
    static const QStringList mysql = [] {
        QStringList f = common;
        f << QStringLiteral("CONCAT") << QStringLiteral("CONCAT_WS") << QStringLiteral("DATE_FORMAT") << QStringLiteral("DATE_ADD") << QStringLiteral("DATEDIFF")
          << QStringLiteral("GROUP_CONCAT") << QStringLiteral("IFNULL") << QStringLiteral("JSON_EXTRACT") << QStringLiteral("JSON_OBJECT")
          << QStringLiteral("LAST_INSERT_ID") << QStringLiteral("NOW") << QStringLiteral("STR_TO_DATE") << QStringLiteral("SUBSTRING") << QStringLiteral("IF");
        return f;
    }();
    static const QStringList postgres = [] {
        QStringList f = common;
        f << QStringLiteral("ARRAY_AGG") << QStringLiteral("STRING_AGG") << QStringLiteral("TO_CHAR") << QStringLiteral("TO_DATE") << QStringLiteral("NOW")
          << QStringLiteral("DATE_TRUNC") << QStringLiteral("EXTRACT") << QStringLiteral("GENERATE_SERIES") << QStringLiteral("JSONB_BUILD_OBJECT")
          << QStringLiteral("JSON_AGG") << QStringLiteral("NEXTVAL") << QStringLiteral("CURRVAL") << QStringLiteral("SUBSTRING") << QStringLiteral("CONCAT");
        return f;
    }();
    static const QStringList sqlite = [] {
        QStringList f = common;
        f << QStringLiteral("DATE") << QStringLiteral("DATETIME") << QStringLiteral("STRFTIME") << QStringLiteral("GROUP_CONCAT") << QStringLiteral("IFNULL")
          << QStringLiteral("INSTR") << QStringLiteral("JSON_EXTRACT") << QStringLiteral("PRINTF") << QStringLiteral("TYPEOF") << QStringLiteral("HEX");
        return f;
    }();
    if (isMySqlFamily(engine)) {
        return mysql;
    }
    return engine == Engine::PostgreSQL ? postgres : sqlite;
}

// --- Formattazione -----------------------------------------------------------------

namespace
{
constexpr int kIndent = 4;

struct Formatter {
    const QString &s;
    Engine engine;
    QSet<QString> keywords;
    QString out;
    int level = 0; // rientro base (sottoquery)

    struct Paren {
        bool subquery = false;
        int savedLevel = 0;
        QString savedClause;
    };
    QList<Paren> parens;
    QString clause; // clausola corrente: SELECT, WHERE…

    void newline(int extra = 0)
    {
        while (out.endsWith(QLatin1Char(' '))) {
            out.chop(1);
        }
        if (!out.isEmpty() && !out.endsWith(QLatin1Char('\n'))) {
            out += QLatin1Char('\n');
        }
        out += QString((level + extra) * kIndent, QLatin1Char(' '));
    }

    void space()
    {
        if (!out.isEmpty() && !out.endsWith(QLatin1Char(' ')) && !out.endsWith(QLatin1Char('\n')) && !out.endsWith(QLatin1Char('('))
            && !out.endsWith(QLatin1Char('.')) && !out.endsWith(QLatin1String("::"))) {
            out += QLatin1Char(' ');
        }
    }

    bool inlineParen() const
    {
        return !parens.isEmpty() && !parens.last().subquery;
    }

    QString format(const QList<SqlToken> &all)
    {
        QList<SqlToken> tokens;
        for (const auto &t : all) {
            if (t.type != Type::Whitespace) {
                tokens.append(t);
            }
        }
        static const QSet<QString> clauses{QStringLiteral("SELECT"), QStringLiteral("FROM"),   QStringLiteral("WHERE"),     QStringLiteral("GROUP"),
                                           QStringLiteral("ORDER"),  QStringLiteral("HAVING"), QStringLiteral("LIMIT"),     QStringLiteral("OFFSET"),
                                           QStringLiteral("UNION"),  QStringLiteral("EXCEPT"), QStringLiteral("INTERSECT"), QStringLiteral("VALUES"),
                                           QStringLiteral("SET"),    QStringLiteral("RETURNING"), QStringLiteral("INSERT"),  QStringLiteral("UPDATE"),
                                           QStringLiteral("DELETE"), QStringLiteral("WINDOW")};
        static const QSet<QString> joins{QStringLiteral("JOIN"), QStringLiteral("LEFT"), QStringLiteral("RIGHT"), QStringLiteral("INNER"),
                                         QStringLiteral("FULL"), QStringLiteral("CROSS"), QStringLiteral("NATURAL"), QStringLiteral("STRAIGHT_JOIN")};
        static const QSet<QString> lists{QStringLiteral("SELECT"), QStringLiteral("SET"), QStringLiteral("GROUP"), QStringLiteral("ORDER")};
        static const QSet<QString> conditions{QStringLiteral("WHERE"), QStringLiteral("HAVING"), QStringLiteral("ON")};

        QString prevWord; // ultima parola chiave (maiuscola) o identificatore
        bool prevIsJoinWord = false;
        for (int k = 0; k < tokens.size(); ++k) {
            const SqlToken &t = tokens.at(k);
            const QString text = s.mid(t.start, t.length);
            const QString upper = text.toUpper();
            const bool isKeyword = t.type == Type::Word && keywords.contains(upper);
            const QString nextUpper = k + 1 < tokens.size() && tokens.at(k + 1).type == Type::Word ? s.mid(tokens.at(k + 1).start, tokens.at(k + 1).length).toUpper()
                                                                                                    : QString();

            if (t.type == Type::Comment) {
                space();
                out += text;
                if (!text.startsWith(QLatin1String("/*"))) {
                    newline(clause.isEmpty() ? 0 : 1);
                }
                continue;
            }
            if (t.type == Type::Punctuation) {
                const QChar c = text.at(0);
                if (text == QLatin1String("(")) {
                    const bool subquery = nextUpper == QLatin1String("SELECT") || nextUpper == QLatin1String("WITH");
                    // Chiamata di funzione (identificatore subito prima): nessuno spazio.
                    const bool functionCall = !prevWord.isEmpty() && !keywords.contains(prevWord) && !out.endsWith(QLatin1Char(' '));
                    if (!functionCall) {
                        space();
                    }
                    out += QLatin1Char('(');
                    parens.append({subquery, level, clause});
                    if (subquery) {
                        level += 2;
                        clause.clear();
                    }
                    prevWord.clear();
                    continue;
                }
                if (text == QLatin1String(")")) {
                    if (!parens.isEmpty()) {
                        const Paren p = parens.takeLast();
                        if (p.subquery) {
                            level = p.savedLevel;
                            newline(1);
                        }
                        clause = p.savedClause;
                    }
                    out += QLatin1Char(')');
                    prevWord.clear();
                    continue;
                }
                if (c == QLatin1Char(',')) {
                    out += QLatin1Char(',');
                    if (!inlineParen() && lists.contains(clause)) {
                        newline(1);
                    }
                    continue;
                }
                if (text == QLatin1String(".") || text == QLatin1String("::")) {
                    while (out.endsWith(QLatin1Char(' '))) {
                        out.chop(1);
                    }
                    out += text;
                    continue;
                }
                if (text == QLatin1String(";")) {
                    out += text;
                    continue;
                }
                space();
                out += text;
                continue;
            }

            if (isKeyword && !inlineParen()) {
                const bool isClause = clauses.contains(upper);
                const bool isJoin = joins.contains(upper) && !prevIsJoinWord;
                if ((isClause && !out.trimmed().isEmpty() && !out.endsWith(QLatin1Char('('))) || isJoin) {
                    // INSERT … SELECT, UNION ALL…: a capo al livello base.
                    if (!(upper == QLatin1String("SELECT") && out.endsWith(QLatin1Char('(')))) {
                        newline();
                    }
                }
                if (isClause) {
                    clause = upper;
                } else if (upper == QLatin1String("ON") && !clause.isEmpty() && prevWord != QLatin1String("DUPLICATE")) {
                    clause = QStringLiteral("ON");
                } else if ((upper == QLatin1String("AND") || upper == QLatin1String("OR")) && conditions.contains(clause) && prevWord != QLatin1String("BETWEEN")) {
                    newline(1);
                }
                prevIsJoinWord = joins.contains(upper) || upper == QLatin1String("OUTER");
            } else if (t.type == Type::Word) {
                prevIsJoinWord = false;
            }

            const bool afterListClause = lists.contains(clause) && (prevWord == clause || ((clause == QLatin1String("GROUP") || clause == QLatin1String("ORDER")) && prevWord == QLatin1String("BY")));
            if (isKeyword && (upper == QLatin1String("BY")) && (prevWord == QLatin1String("GROUP") || prevWord == QLatin1String("ORDER"))) {
                space();
                out += upper;
                newline(1);
                prevWord = upper;
                continue;
            }
            if (afterListClause && !inlineParen() && out.endsWith(clause) && clause != QLatin1String("SET")) {
                newline(1);
            } else {
                space();
            }
            QString emitted = text;
            if (t.type == Type::Word && (isKeyword || sqlFunctions(engine).contains(upper))) {
                emitted = upper;
            }
            out += emitted;
            if (isKeyword && upper == QLatin1String("SELECT") && !inlineParen() && nextUpper != QLatin1String("DISTINCT")) {
                newline(1);
            } else if (isKeyword && upper == QLatin1String("DISTINCT") && prevWord == QLatin1String("SELECT")) {
                newline(1);
            } else if (isKeyword && upper == QLatin1String("SET") && clause == QLatin1String("SET") && !inlineParen()) {
                newline(1);
            }
            if (t.type == Type::Word) {
                prevWord = isKeyword ? upper : text;
            } else {
                prevWord.clear();
            }
        }
        // Spazi finali e righe vuote residue.
        QStringList lines = out.split(QLatin1Char('\n'));
        for (QString &l : lines) {
            while (l.endsWith(QLatin1Char(' '))) {
                l.chop(1);
            }
        }
        lines.removeAll(QString());
        return lines.join(QLatin1Char('\n'));
    }
};
} // namespace

QString formatSql(const QString &script, Engine engine)
{
    const QList<SqlStatement> statements = splitSql(script, engine);
    if (statements.isEmpty()) {
        return script;
    }
    // Script con DELIMITER (MySQL) o corpi procedurali: solo maiuscole sulle
    // parole chiave, senza ridisporre le righe.
    QStringList parts;
    QSet<QString> keywords;
    for (const QString &k : sqlKeywords(engine)) {
        keywords.insert(k);
    }
    for (const SqlStatement &st : statements) {
        const QList<SqlToken> tokens = tokenizeSql(st.text, engine);
        QStringList first;
        for (const auto &t : tokens) {
            if (t.type == Type::Word && first.size() < 12) {
                first.append(st.text.mid(t.start, t.length).toUpper());
            }
        }
        const bool procedural = hasCompoundBody(first, engine) || first.value(0) == QLatin1String("DO")
            || std::any_of(tokens.cbegin(), tokens.cend(), [&](const SqlToken &t) {
                   return t.type == Type::String && st.text.at(t.start) == QLatin1Char('$');
               });
        if (procedural) {
            QString text = st.text;
            for (int i = int(tokens.size()) - 1; i >= 0; --i) {
                const SqlToken &t = tokens.at(i);
                if (t.type == Type::Word && keywords.contains(text.mid(t.start, t.length).toUpper())) {
                    text.replace(t.start, t.length, text.mid(t.start, t.length).toUpper());
                }
            }
            parts.append(text);
            continue;
        }
        Formatter f{st.text, engine, keywords, {}, 0, {}, {}};
        parts.append(f.format(tokens));
    }
    const bool customDelimiter = isMySqlFamily(engine) && script.contains(QRegularExpression(QStringLiteral("(^|\\n)\\s*DELIMITER\\s"), QRegularExpression::CaseInsensitiveOption));
    if (customDelimiter) {
        return script; // la disposizione dipende dai DELIMITER: non si tocca
    }
    return parts.join(QStringLiteral(";\n\n")) + QLatin1Char(';');
}

QString minifySql(const QString &script, Engine engine)
{
    const QList<SqlToken> tokens = tokenizeSql(script, engine);
    const bool mysql = isMySqlFamily(engine);
    QString out;
    bool pendingSpace = false;
    const auto wordLike = [](QChar c) {
        return c.isLetterOrNumber() || c == QLatin1Char('_') || c == QLatin1Char('$') || c == QLatin1Char('@') || c.unicode() > 127;
    };
    for (int k = 0; k < tokens.size(); ++k) {
        const SqlToken &t = tokens.at(k);
        const QString text = script.mid(t.start, t.length);
        if (t.type == Type::Whitespace) {
            pendingSpace = true;
            continue;
        }
        if (t.type == Type::Comment && !text.startsWith(QLatin1String("/*!"))) {
            pendingSpace = true;
            continue;
        }
        // DELIMITER (MySQL): la riga resta intera e separata.
        if (mysql && t.type == Type::Word && text.compare(QLatin1String("DELIMITER"), Qt::CaseInsensitive) == 0
            && (t.start == 0 || script.lastIndexOf(QLatin1Char('\n'), t.start - 1) >= script.lastIndexOf(QRegularExpression(QStringLiteral("\\S")), t.start - 1))) {
            int eol = int(script.indexOf(QLatin1Char('\n'), t.start));
            eol = eol < 0 ? int(script.size()) : eol;
            if (!out.isEmpty()) {
                out += QLatin1Char('\n');
            }
            out += script.mid(t.start, eol - t.start).trimmed() + QLatin1Char('\n');
            while (k + 1 < tokens.size() && tokens.at(k + 1).start < eol) {
                ++k;
            }
            pendingSpace = false;
            continue;
        }
        if (pendingSpace && !out.isEmpty() && !out.endsWith(QLatin1Char('\n')) && wordLike(out.back()) && wordLike(text.front())) {
            out += QLatin1Char(' ');
        } else if (pendingSpace && !out.isEmpty() && !out.endsWith(QLatin1Char('\n')) && t.type != Type::Punctuation && out.back() != QLatin1Char('(')
                   && out.back() != QLatin1Char(',') && out.back() != QLatin1Char('.')) {
            out += QLatin1Char(' ');
        } else if (pendingSpace && !out.isEmpty() && t.type == Type::Punctuation && text != QLatin1String(",") && text != QLatin1String(")")
                   && text != QLatin1String(";") && text != QLatin1String(".") && text != QLatin1String("(") && !out.endsWith(QLatin1Char('\n'))) {
            out += QLatin1Char(' ');
        }
        pendingSpace = false;
        out += text;
    }
    return out.trimmed();
}

} // namespace SQLNav::Core
