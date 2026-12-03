// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "core/design/tabledesign.h"
#include "core/design/tabledesign_p.h"

#include "core/sql/sqlscript.h"

#include <KLocalizedString>

#include <QSet>

namespace SQLNav::Core
{

namespace
{
using Type = SqlToken::Type;

struct Tok {
    Type type;
    QString text;
    int start;
    int end;
    QString upper() const
    {
        return type == Type::Word ? text.toUpper() : QString();
    }
};

QList<Tok> significantTokens(const QString &sql)
{
    QList<Tok> out;
    for (const SqlToken &t : tokenizeSql(sql, Engine::SQLite)) {
        if (t.type == Type::Whitespace || t.type == Type::Comment) {
            continue;
        }
        out.append({t.type, sql.mid(t.start, t.length), t.start, t.start + t.length});
    }
    return out;
}

/// Indice della parentesi che chiude quella in `open` (o -1).
int matchingParen(const QList<Tok> &t, int open)
{
    int depth = 0;
    for (int i = open; i < t.size(); ++i) {
        if (t.at(i).type != Type::Punctuation) {
            continue;
        }
        if (t.at(i).text == QLatin1String("(")) {
            ++depth;
        } else if (t.at(i).text == QLatin1String(")")) {
            if (--depth == 0) {
                return i;
            }
        }
    }
    return -1;
}

bool isPunct(const Tok &t, const char *p)
{
    return t.type == Type::Punctuation && t.text == QLatin1String(p);
}

/// Testo fra le parentesi open e close (escluse), dal sorgente originale.
QString inner(const QString &sql, const QList<Tok> &t, int open, int close)
{
    if (close <= open + 1) {
        return QString();
    }
    return sql.mid(t.at(open + 1).start, t.at(close).start - t.at(open + 1).start).trimmed();
}

/// Elementi separati da virgole al primo livello fra open e close.
QList<std::pair<int, int>> splitItems(const QList<Tok> &t, int open, int close)
{
    QList<std::pair<int, int>> items;
    int depth = 0;
    int first = open + 1;
    for (int i = open + 1; i < close; ++i) {
        if (isPunct(t.at(i), "(")) {
            ++depth;
        } else if (isPunct(t.at(i), ")")) {
            --depth;
        } else if (depth == 0 && isPunct(t.at(i), ",")) {
            items.append({first, i});
            first = i + 1;
        }
    }
    if (first < close) {
        items.append({first, close});
    }
    return items;
}
} // namespace

QString unquoteIdentifier(const QString &text)
{
    if (text.size() >= 2) {
        const QChar a = text.front();
        const QChar b = text.back();
        if ((a == QLatin1Char('"') && b == QLatin1Char('"')) || (a == QLatin1Char('`') && b == QLatin1Char('`'))) {
            QString inner = text.mid(1, text.size() - 2);
            inner.replace(QString(2, a), QString(a));
            return inner;
        }
        if (a == QLatin1Char('[') && b == QLatin1Char(']')) {
            return text.mid(1, text.size() - 2);
        }
        if (a == QLatin1Char('\'') && b == QLatin1Char('\'')) {
            return text.mid(1, text.size() - 2).replace(QStringLiteral("''"), QStringLiteral("'"));
        }
    }
    return text;
}

SqliteCreateTable parseSqliteCreateTable(const QString &sql)
{
    SqliteCreateTable out;
    const QList<Tok> t = significantTokens(sql);
    int open = -1;
    for (int i = 0; i < t.size(); ++i) {
        if (isPunct(t.at(i), "(")) {
            open = i;
            break;
        }
    }
    if (open < 0) {
        return out;
    }
    const int close = matchingParen(t, open);
    if (close < 0) {
        return out;
    }
    for (int i = close + 1; i < t.size(); ++i) {
        const QString w = t.at(i).upper();
        if (w == QLatin1String("ROWID")) {
            out.withoutRowid = true;
        } else if (w == QLatin1String("STRICT")) {
            out.strict = true;
        }
    }
    static const QSet<QString> tableConstraint{QStringLiteral("CONSTRAINT"), QStringLiteral("PRIMARY"), QStringLiteral("UNIQUE"), QStringLiteral("CHECK"), QStringLiteral("FOREIGN")};
    for (const auto &[first, last] : splitItems(t, open, close)) {
        if (first >= last) {
            continue;
        }
        const bool isConstraint = tableConstraint.contains(t.at(first).upper());
        QString columnKey;
        SqliteColumnDef def;
        QString pendingName;
        int i = first;
        if (!isConstraint) {
            columnKey = unquoteIdentifier(t.at(first).text).toLower();
            i = first + 1;
        }
        while (i < last) {
            const QString w = t.at(i).upper();
            if (w == QLatin1String("CONSTRAINT") && i + 1 < last) {
                pendingName = unquoteIdentifier(t.at(i + 1).text);
                i += 2;
                continue;
            }
            if (w == QLatin1String("CHECK") && i + 1 < last && isPunct(t.at(i + 1), "(")) {
                const int c = matchingParen(t, i + 1);
                DesignCheck check;
                check.name = check.originalName = pendingName;
                check.expression = inner(sql, t, i + 1, c);
                out.checks.append(check);
                pendingName.clear();
                i = c < 0 ? last : c + 1;
                continue;
            }
            if (w == QLatin1String("FOREIGN") || w == QLatin1String("REFERENCES")) {
                // FOREIGN KEY occupa tutto l'elemento; REFERENCES di colonna
                // prosegue con altri vincoli della colonna.
                out.foreignKeyNames.append(pendingName);
                pendingName.clear();
                i = w == QLatin1String("FOREIGN") ? last : i + 1;
                continue;
            }
            if (w == QLatin1String("COLLATE") && i + 1 < last) {
                def.collation = unquoteIdentifier(t.at(i + 1).text);
                i += 2;
                continue;
            }
            if (w == QLatin1String("AUTOINCREMENT")) {
                def.autoIncrement = true;
                ++i;
                continue;
            }
            if (w == QLatin1String("AS") && i + 1 < last && isPunct(t.at(i + 1), "(")) {
                const int c = matchingParen(t, i + 1);
                def.generated = inner(sql, t, i + 1, c);
                def.generatedStored = c >= 0 && c + 1 < last && t.at(c + 1).upper() == QLatin1String("STORED");
                i = c < 0 ? last : c + 1;
                continue;
            }
            if (isPunct(t.at(i), "(")) {
                const int c = matchingParen(t, i);
                i = c < 0 ? last : c + 1;
                continue;
            }
            if (w == QLatin1String("PRIMARY") || w == QLatin1String("UNIQUE") || w == QLatin1String("NOT") || w == QLatin1String("NULL")
                || w == QLatin1String("DEFAULT") || w == QLatin1String("GENERATED")) {
                pendingName.clear();
            }
            ++i;
        }
        if (!isConstraint) {
            out.columns.insert(columnKey, def);
        }
    }
    return out;
}

SqliteCreateIndex parseSqliteCreateIndex(const QString &sql)
{
    SqliteCreateIndex out;
    const QList<Tok> t = significantTokens(sql);
    int on = -1;
    for (int i = 0; i < t.size(); ++i) {
        if (t.at(i).upper() == QLatin1String("ON")) {
            on = i;
            break;
        }
    }
    int open = -1;
    for (int i = on + 1; on >= 0 && i < t.size(); ++i) {
        if (isPunct(t.at(i), "(")) {
            open = i;
            break;
        }
    }
    if (open < 0) {
        return out;
    }
    const int close = matchingParen(t, open);
    if (close < 0) {
        return out;
    }
    for (const auto &[first, last] : splitItems(t, open, close)) {
        if (last - first == 1 && (t.at(first).type == Type::Word || t.at(first).type == Type::QuotedIdentifier)) {
            out.columns.append(unquoteIdentifier(t.at(first).text));
        } else {
            out.columns.append(sql.mid(t.at(first).start, t.at(last - 1).end - t.at(first).start));
        }
    }
    if (close + 1 < t.size() && t.at(close + 1).upper() == QLatin1String("WHERE") && close + 2 < t.size()) {
        out.where = sql.mid(t.at(close + 2).start).trimmed();
        if (out.where.endsWith(QLatin1Char(';'))) {
            out.where.chop(1);
        }
    }
    return out;
}

// --- Utilità pubbliche -------------------------------------------------------

QString DesignScript::text() const
{
    QString out;
    auto add = [&out](const QString &sql) {
        out += sql.trimmed();
        if (!out.endsWith(QLatin1Char(';'))) {
            out += QLatin1Char(';');
        }
        out += QLatin1Char('\n');
    };
    for (const QString &s : pre) {
        add(s);
    }
    if (transactional && !body.isEmpty()) {
        add(QStringLiteral("BEGIN"));
    }
    for (const QString &s : body) {
        add(s);
    }
    if (transactional && !body.isEmpty()) {
        add(QStringLiteral("COMMIT"));
    }
    for (const QString &s : post) {
        add(s);
    }
    return out;
}

bool runDesignScript(Connection *c, const DesignScript &script, DbError *error, QString *failedStatement)
{
    auto exec = [&](const QString &sql, DbError *e) {
        QueryResult r;
        return c->execute(sql, &r, e);
    };
    DbError e;
    for (const QString &s : script.pre) {
        if (!exec(s, &e)) {
            if (error) {
                *error = e;
            }
            if (failedStatement) {
                *failedStatement = s;
            }
            return false;
        }
    }
    bool ok = true;
    if (script.transactional && !exec(c->dialect().beginTransaction(), &e)) {
        ok = false;
    }
    for (int i = 0; ok && i < script.body.size(); ++i) {
        if (!exec(script.body.at(i), &e)) {
            ok = false;
            if (failedStatement) {
                *failedStatement = script.body.at(i);
            }
        }
    }
    if (script.transactional) {
        DbError ignored;
        if (ok) {
            if (!exec(QStringLiteral("COMMIT"), &e)) {
                ok = false;
                exec(QStringLiteral("ROLLBACK"), &ignored);
            }
        } else {
            exec(QStringLiteral("ROLLBACK"), &ignored);
        }
    } else if (!ok) {
        // Senza transazione: ripristino di quanto già fatto (per quanto possibile).
        for (const QString &s : script.undo) {
            DbError ignored;
            exec(s, &ignored);
        }
    }
    // post sempre (ripristina le impostazioni cambiate da pre).
    for (const QString &s : script.post) {
        DbError ignored;
        exec(s, &ignored);
    }
    if (!ok && error) {
        *error = e;
    }
    return ok;
}

TableDesign newTableDesign(Engine engine, const QString &database, const QString &schema)
{
    TableDesign d;
    d.engine = engine;
    d.database = database;
    d.schema = schema;
    DesignColumn id;
    id.name = QStringLiteral("id");
    switch (engine) {
    case Engine::MySQL:
    case Engine::MariaDB:
        id.type = QStringLiteral("int unsigned");
        id.notNull = true;
        id.autoIncrement = true;
        d.mysqlEngine = QStringLiteral("InnoDB");
        break;
    case Engine::PostgreSQL:
        id.type = QStringLiteral("integer");
        id.autoIncrement = true;
        break;
    case Engine::SQLite:
        id.type = QStringLiteral("INTEGER");
        break;
    }
    d.columns.append(id);
    d.primaryKey = {id.name};
    return d;
}

QStringList validateDesign(const TableDesign &d)
{
    QStringList problems;
    if (d.name.trimmed().isEmpty()) {
        problems.append(i18n("The table has no name."));
    }
    if (d.columns.isEmpty()) {
        problems.append(i18n("The table has no fields."));
    }
    QSet<QString> names;
    for (const DesignColumn &col : d.columns) {
        if (col.name.trimmed().isEmpty()) {
            problems.append(i18n("A field has no name."));
            continue;
        }
        const QString key = col.name.toLower();
        if (names.contains(key)) {
            problems.append(i18n("The field name %1 is used more than once.", col.name));
        }
        names.insert(key);
        if (col.type.trimmed().isEmpty() && d.engine != Engine::SQLite) {
            problems.append(i18n("The field %1 has no type.", col.name));
        }
    }
    auto checkColumns = [&](const QStringList &cols, const QString &what) {
        for (const QString &c : cols) {
            if (!names.contains(c.toLower())) {
                problems.append(i18n("%1 uses the field %2, which does not exist.", what, c));
            }
        }
    };
    checkColumns(d.primaryKey, i18n("The primary key"));
    QSet<QString> objectNames;
    for (const DesignIndex &idx : d.indexes) {
        if (idx.columns.isEmpty()) {
            problems.append(i18n("The index %1 has no fields.", idx.name));
        }
        if (!idx.constraint && idx.name.trimmed().isEmpty()) {
            problems.append(i18n("An index has no name."));
        }
    }
    for (const DesignForeignKey &fk : d.foreignKeys) {
        const QString what = fk.name.isEmpty() ? i18n("A foreign key") : i18n("The foreign key %1", fk.name);
        checkColumns(fk.columns, what);
        if (fk.columns.isEmpty() || fk.refTable.trimmed().isEmpty()) {
            problems.append(i18n("%1 needs fields and a referenced table.", what));
        } else if (!fk.refColumns.isEmpty() && fk.refColumns.size() != fk.columns.size()) {
            problems.append(i18n("%1 has %2 fields but %3 referenced fields.", what, fk.columns.size(), fk.refColumns.size()));
        }
    }
    for (const DesignCheck &check : d.checks) {
        if (check.expression.trimmed().isEmpty()) {
            problems.append(i18n("A check constraint has no expression."));
        }
    }
    for (const DesignTrigger &t : d.triggers) {
        if (t.definition.trimmed().isEmpty()) {
            problems.append(i18n("The trigger %1 has no definition.", t.name));
        }
    }
    int autoIncrement = 0;
    for (const DesignColumn &col : d.columns) {
        autoIncrement += col.autoIncrement ? 1 : 0;
    }
    if (autoIncrement > 1 && d.engine != Engine::PostgreSQL) {
        problems.append(i18n("Only one field can be auto-increment."));
    }
    if (d.engine == Engine::SQLite) {
        for (const DesignColumn &col : d.columns) {
            if (col.autoIncrement && (d.primaryKey != QStringList{col.name} || col.type.compare(QLatin1String("INTEGER"), Qt::CaseInsensitive) != 0)) {
                problems.append(i18n("In SQLite AUTOINCREMENT needs an INTEGER field that is the only primary key."));
            }
        }
        if (d.withoutRowid && d.primaryKey.isEmpty()) {
            problems.append(i18n("A WITHOUT ROWID table needs a primary key."));
        }
    }
    problems.removeDuplicates();
    return problems;
}

QStringList commonTypes(Engine engine)
{
    switch (engine) {
    case Engine::MySQL:
    case Engine::MariaDB:
        return {QStringLiteral("int"),        QStringLiteral("int unsigned"), QStringLiteral("bigint"),     QStringLiteral("bigint unsigned"),
                QStringLiteral("smallint"),   QStringLiteral("tinyint"),      QStringLiteral("tinyint(1)"), QStringLiteral("decimal(10,2)"),
                QStringLiteral("double"),     QStringLiteral("float"),        QStringLiteral("varchar(255)"), QStringLiteral("char(10)"),
                QStringLiteral("text"),       QStringLiteral("mediumtext"),   QStringLiteral("longtext"),   QStringLiteral("json"),
                QStringLiteral("date"),       QStringLiteral("datetime"),     QStringLiteral("timestamp"),  QStringLiteral("time"),
                QStringLiteral("year"),       QStringLiteral("blob"),         QStringLiteral("longblob"),   QStringLiteral("varbinary(255)"),
                QStringLiteral("enum('a','b')"), QStringLiteral("bit(1)")};
    case Engine::PostgreSQL:
        return {QStringLiteral("integer"),   QStringLiteral("bigint"),         QStringLiteral("smallint"),  QStringLiteral("numeric(10,2)"),
                QStringLiteral("real"),      QStringLiteral("double precision"), QStringLiteral("boolean"), QStringLiteral("text"),
                QStringLiteral("character varying(255)"), QStringLiteral("character(10)"), QStringLiteral("date"),
                QStringLiteral("timestamp without time zone"), QStringLiteral("timestamp with time zone"), QStringLiteral("time without time zone"),
                QStringLiteral("interval"),  QStringLiteral("uuid"),           QStringLiteral("json"),      QStringLiteral("jsonb"),
                QStringLiteral("bytea"),     QStringLiteral("inet"),           QStringLiteral("integer[]"), QStringLiteral("text[]")};
    case Engine::SQLite:
        return {QStringLiteral("INTEGER"), QStringLiteral("TEXT"), QStringLiteral("REAL"), QStringLiteral("NUMERIC"), QStringLiteral("BLOB"), QStringLiteral("ANY")};
    }
    return {};
}

} // namespace SQLNav::Core
