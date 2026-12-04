// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "core/transfer/tablecopy.h"

#include "core/driver/sqldialect.h"

#include <KLocalizedString>

#include <QElapsedTimer>
#include <QRegularExpression>
#include <QSet>

#include <memory>

namespace SQLNav::Core
{

namespace
{

bool sameFamily(Engine a, Engine b)
{
    return a == b || (isMySqlFamily(a) && isMySqlFamily(b));
}

// --- Tipi ------------------------------------------------------------------------

/// Tipo scomposto: nome di base in minuscolo ("character varying"), argomenti
/// fra parentesi ("10,2"), modificatori (unsigned, with time zone, []).
struct ParsedType {
    QString base;
    QString args;
    bool isUnsigned = false;
    bool withTimeZone = false;
    bool array = false;
};

ParsedType parseType(const QString &type)
{
    ParsedType p;
    QString t = type.trimmed().toLower();
    if (t.endsWith(QLatin1String("[]"))) {
        p.array = true;
        t.chop(2);
    }
    QString rest;
    if (const qsizetype open = t.indexOf(QLatin1Char('(')); open >= 0) {
        const qsizetype close = t.indexOf(QLatin1Char(')'), open);
        p.args = t.mid(open + 1, close < 0 ? -1 : close - open - 1).remove(QLatin1Char(' '));
        rest = close < 0 ? QString() : t.mid(close + 1);
        t = t.left(open) + QLatin1Char(' ') + rest;
    }
    p.isUnsigned = t.contains(QLatin1String("unsigned"));
    p.withTimeZone = t.contains(QLatin1String("with time zone"));
    t.remove(QLatin1String("unsigned"));
    t.remove(QLatin1String("signed"));
    t.remove(QLatin1String("zerofill"));
    t.remove(QLatin1String("without time zone"));
    t.remove(QLatin1String("with time zone"));
    p.base = t.simplified();
    return p;
}

/// Tipi "canonici" attraverso cui passa la conversione.
enum class Kind {
    Bool,
    SmallInt,
    Int,
    BigInt,
    Decimal,
    Real,
    Double,
    Char,
    VarChar,
    Text,
    Blob,
    Date,
    Time,
    DateTime,
    TimestampTz,
    Json,
    Uuid,
    Enum,
};

struct Canonical {
    Kind kind = Kind::Text;
    QString args; // lunghezza o precisione, se c'è
};

Canonical canonical(const QString &type, Engine from)
{
    const ParsedType p = parseType(type);
    const QString &b = p.base;
    auto is = [&](std::initializer_list<const char *> names) {
        for (const char *n : names) {
            if (b == QLatin1String(n)) {
                return true;
            }
        }
        return false;
    };
    if (p.array) {
        return {Kind::Text, {}};
    }
    if (is({"bool", "boolean"})) {
        return {Kind::Bool, {}};
    }
    if (is({"tinyint", "smallint", "int2", "year"})) {
        return {p.isUnsigned && b == QLatin1String("smallint") ? Kind::Int : Kind::SmallInt, {}};
    }
    if (is({"mediumint", "int", "integer", "int4"})) {
        // SQLite: INTEGER è a 64 bit.
        if (from == Engine::SQLite && b == QLatin1String("integer")) {
            return {Kind::BigInt, {}};
        }
        return {p.isUnsigned ? Kind::BigInt : Kind::Int, {}};
    }
    if (is({"bigint", "int8"})) {
        return p.isUnsigned ? Canonical{Kind::Decimal, QStringLiteral("20,0")} : Canonical{Kind::BigInt, {}};
    }
    if (is({"decimal", "numeric", "dec", "fixed"})) {
        return {Kind::Decimal, p.args};
    }
    if (b == QLatin1String("money")) {
        return {Kind::Decimal, QStringLiteral("19,2")};
    }
    if (is({"float", "float4"}) || (b == QLatin1String("real") && !isMySqlFamily(from) && from != Engine::SQLite)) {
        return {Kind::Real, {}};
    }
    if (is({"double", "double precision", "float8", "real"})) {
        return {Kind::Double, {}};
    }
    if (is({"char", "character", "bpchar", "nchar"})) {
        return {Kind::Char, p.args.isEmpty() ? QStringLiteral("1") : p.args};
    }
    if (is({"varchar", "character varying", "nvarchar", "varchar2"})) {
        return p.args.isEmpty() ? Canonical{Kind::Text, {}} : Canonical{Kind::VarChar, p.args};
    }
    if (is({"tinytext", "text", "mediumtext", "longtext", "clob", "citext", "name", "xml"})) {
        return {Kind::Text, {}};
    }
    if (is({"binary", "varbinary", "tinyblob", "blob", "mediumblob", "longblob", "bytea"})) {
        return {Kind::Blob, {}};
    }
    if (b == QLatin1String("date")) {
        return {Kind::Date, {}};
    }
    if (is({"time", "timetz"})) {
        return {Kind::Time, p.args};
    }
    if (b == QLatin1String("timestamptz") || (b == QLatin1String("timestamp") && p.withTimeZone)) {
        return {Kind::TimestampTz, p.args};
    }
    if (is({"datetime", "timestamp"})) {
        return {Kind::DateTime, p.args};
    }
    if (is({"json", "jsonb"})) {
        return {Kind::Json, {}};
    }
    if (b == QLatin1String("uuid")) {
        return {Kind::Uuid, {}};
    }
    if (b == QLatin1String("bit") && isMySqlFamily(from)) {
        return {Kind::BigInt, {}};
    }
    if (is({"enum", "set"})) {
        return {Kind::Enum, {}};
    }
    if (from == Engine::SQLite) {
        // Regole di affinità di SQLite.
        if (b.contains(QLatin1String("int"))) {
            return {Kind::BigInt, {}};
        }
        if (b.contains(QLatin1String("char")) || b.contains(QLatin1String("clob")) || b.contains(QLatin1String("text"))) {
            return {Kind::Text, {}};
        }
        if (b.contains(QLatin1String("blob"))) {
            return {Kind::Blob, {}};
        }
        if (b.contains(QLatin1String("real")) || b.contains(QLatin1String("floa")) || b.contains(QLatin1String("doub"))) {
            return {Kind::Double, {}};
        }
        if (b.isEmpty()) {
            return {Kind::Text, {}};
        }
        return {Kind::Decimal, {}};
    }
    return {Kind::Text, {}};
}

QString render(const Canonical &c, Engine to, bool indexed)
{
    const bool pg = to == Engine::PostgreSQL;
    const bool sqlite = to == Engine::SQLite;
    auto withArgs = [&](const QString &name) {
        return c.args.isEmpty() ? name : QStringLiteral("%1(%2)").arg(name, c.args);
    };
    switch (c.kind) {
    case Kind::Bool:
        return pg ? QStringLiteral("boolean") : sqlite ? QStringLiteral("boolean") : QStringLiteral("tinyint(1)");
    case Kind::SmallInt:
        return sqlite ? QStringLiteral("integer") : QStringLiteral("smallint");
    case Kind::Int:
        return sqlite ? QStringLiteral("integer") : pg ? QStringLiteral("integer") : QStringLiteral("int");
    case Kind::BigInt:
        return sqlite ? QStringLiteral("integer") : QStringLiteral("bigint");
    case Kind::Decimal:
        if (c.args.isEmpty()) {
            return pg || sqlite ? QStringLiteral("numeric") : QStringLiteral("decimal(65,30)");
        }
        return withArgs(pg || sqlite ? QStringLiteral("numeric") : QStringLiteral("decimal"));
    case Kind::Real:
        return pg || sqlite ? QStringLiteral("real") : QStringLiteral("float");
    case Kind::Double:
        return pg ? QStringLiteral("double precision") : sqlite ? QStringLiteral("real") : QStringLiteral("double");
    case Kind::Char:
        if (!pg && !sqlite && c.args.toInt() > 255) {
            return QStringLiteral("varchar(%1)").arg(c.args);
        }
        return withArgs(QStringLiteral("char"));
    case Kind::VarChar:
        if (!pg && !sqlite && c.args.toInt() > 16383) {
            return indexed ? QStringLiteral("varchar(191)") : QStringLiteral("longtext");
        }
        return withArgs(QStringLiteral("varchar"));
    case Kind::Text:
    case Kind::Enum:
        if (pg || sqlite) {
            return QStringLiteral("text");
        }
        // MySQL: un TEXT non si indicizza senza lunghezza.
        // 191 caratteri utf8mb4 = 764 byte: entro il limite di 767 dei MySQL vecchi.
        return indexed ? QStringLiteral("varchar(191)") : QStringLiteral("longtext");
    case Kind::Blob:
        return pg ? QStringLiteral("bytea") : sqlite ? QStringLiteral("blob") : indexed ? QStringLiteral("varbinary(255)") : QStringLiteral("longblob");
    case Kind::Date:
        return QStringLiteral("date");
    case Kind::Time:
        return sqlite ? QStringLiteral("time") : withArgs(QStringLiteral("time"));
    case Kind::DateTime:
        return pg ? withArgs(QStringLiteral("timestamp")) : sqlite ? QStringLiteral("datetime") : withArgs(QStringLiteral("datetime"));
    case Kind::TimestampTz:
        return pg ? withArgs(QStringLiteral("timestamp")) + QStringLiteral(" with time zone") : sqlite ? QStringLiteral("datetime") : withArgs(QStringLiteral("datetime"));
    case Kind::Json:
        return pg ? QStringLiteral("jsonb") : sqlite ? QStringLiteral("text") : QStringLiteral("json");
    case Kind::Uuid:
        return pg ? QStringLiteral("uuid") : sqlite ? QStringLiteral("text") : QStringLiteral("char(36)");
    }
    return QStringLiteral("text");
}

bool isIntegerKind(Kind k)
{
    return k == Kind::SmallInt || k == Kind::Int || k == Kind::BigInt;
}

// --- Default ---------------------------------------------------------------------

/// Toglie le virgolette da un letterale stringa del motore `from`.
std::optional<QString> unquote(const QString &literal, Engine from)
{
    static const QRegularExpression quoted(QStringLiteral("^'((?:[^'\\\\]|''|\\\\.)*)'$"), QRegularExpression::DotMatchesEverythingOption);
    const auto m = quoted.match(literal);
    if (!m.hasMatch()) {
        return std::nullopt;
    }
    QString s = m.captured(1);
    if (isMySqlFamily(from)) {
        QString out;
        for (qsizetype i = 0; i < s.size(); ++i) {
            if (s.at(i) == QLatin1Char('\\') && i + 1 < s.size()) {
                const QChar n = s.at(++i);
                out += n == QLatin1Char('n') ? QStringLiteral("\n") : n == QLatin1Char('t') ? QStringLiteral("\t") : n == QLatin1Char('0') ? QString(QChar(u'\0')) : QString(n);
            } else if (s.at(i) == QLatin1Char('\'') && i + 1 < s.size() && s.at(i + 1) == QLatin1Char('\'')) {
                out += QLatin1Char('\'');
                ++i;
            } else {
                out += s.at(i);
            }
        }
        return out;
    }
    return s.replace(QStringLiteral("''"), QStringLiteral("'"));
}

/// Default di una colonna tradotto per `to`; nullopt se non traducibile.
std::optional<QString> convertDefault(const QString &value, Engine from, Engine to, Kind kind)
{
    QString v = value.trimmed();
    if (v.isEmpty() || v.compare(QLatin1String("NULL"), Qt::CaseInsensitive) == 0) {
        return QString();
    }
    // PostgreSQL: 'x'::tipo, (-1)
    static const QRegularExpression cast(QStringLiteral("^(.*?)::[a-z_ ]+(\\(\\d+(,\\d+)?\\))?(\\[\\])?$"), QRegularExpression::CaseInsensitiveOption);
    if (from == Engine::PostgreSQL) {
        if (const auto m = cast.match(v); m.hasMatch()) {
            v = m.captured(1).trimmed();
        }
        if (v.startsWith(QLatin1Char('(')) && v.endsWith(QLatin1Char(')'))) {
            v = v.mid(1, v.size() - 2).trimmed();
        }
    }
    static const QRegularExpression number(QStringLiteral("^[-+]?\\d+(\\.\\d+)?([eE][-+]?\\d+)?$"));
    if (number.match(v).hasMatch()) {
        if (kind == Kind::Bool && to == Engine::PostgreSQL) {
            return v.toDouble() != 0 ? QStringLiteral("true") : QStringLiteral("false");
        }
        return v;
    }
    const QString upper = v.toUpper();
    if (upper == QLatin1String("TRUE") || upper == QLatin1String("FALSE")) {
        if (to == Engine::PostgreSQL) {
            return v.toLower();
        }
        return upper == QLatin1String("TRUE") ? QStringLiteral("1") : QStringLiteral("0");
    }
    if (upper.startsWith(QLatin1String("CURRENT_TIMESTAMP")) || upper == QLatin1String("NOW()") || upper.startsWith(QLatin1String("LOCALTIMESTAMP"))) {
        if (kind == Kind::DateTime || kind == Kind::TimestampTz) {
            return QStringLiteral("CURRENT_TIMESTAMP");
        }
        return std::nullopt;
    }
    if (upper == QLatin1String("CURRENT_DATE") || upper == QLatin1String("CURDATE()")) {
        if (kind == Kind::Date && !isMySqlFamily(to)) {
            return QStringLiteral("CURRENT_DATE");
        }
        return std::nullopt;
    }
    if (const auto text = unquote(v, from)) {
        if (kind == Kind::Bool) {
            const QString t = text->toLower();
            const bool truth = t == QLatin1String("t") || t == QLatin1String("true") || t == QLatin1String("1") || t == QLatin1String("y");
            return to == Engine::PostgreSQL ? (truth ? QStringLiteral("true") : QStringLiteral("false")) : (truth ? QStringLiteral("1") : QStringLiteral("0"));
        }
        return SqlDialect(to).stringLiteral(*text);
    }
    return std::nullopt;
}

/// Converte gli identificatori quotati di un'espressione (`x` ↔ "x").
QString convertQuotes(const QString &expr, Engine from, Engine to)
{
    if (isMySqlFamily(from) == isMySqlFamily(to)) {
        return expr;
    }
    const QChar a = isMySqlFamily(from) ? QLatin1Char('`') : QLatin1Char('"');
    const QChar b = isMySqlFamily(to) ? QLatin1Char('`') : QLatin1Char('"');
    QString out;
    bool inString = false;
    for (const QChar ch : expr) {
        if (ch == QLatin1Char('\'')) {
            inString = !inString;
        }
        out += (!inString && ch == a) ? b : ch;
    }
    return out;
}

QString stripDefiner(const QString &sql)
{
    static const QRegularExpression re(QStringLiteral("\\s+DEFINER\\s*=\\s*(`[^`]*`|'[^']*'|[^\\s@]+)@(`[^`]*`|'[^']*'|[^\\s]+)"),
                                       QRegularExpression::CaseInsensitiveOption);
    QString s = sql;
    return s.replace(re, QString());
}

/// Nome di colonna di un elemento d'indice ("nome", "`nome`(10)"); vuoto se
/// è un'espressione.
QString indexColumn(const QString &item, const QStringList &columns)
{
    if (columns.contains(item)) {
        return item;
    }
    static const QRegularExpression prefix(QStringLiteral("^[`\"]?([^`\"]+)[`\"]?\\(\\d+\\)$"));
    if (const auto m = prefix.match(item); m.hasMatch() && columns.contains(m.captured(1))) {
        return m.captured(1);
    }
    return {};
}

/// Trigger: la tabella dopo ON diventa quella della copia.
QString retargetTrigger(const QString &definition, const QString &table, const QString &target)
{
    const QString name = QRegularExpression::escape(table);
    const QRegularExpression re(QStringLiteral("\\bON\\s+(?:(?:`[^`]+`|\"[^\"]+\"|[^\\s.`\"]+)\\.)?(?:`%1`|\"%1\"|%1)(?=\\s)").arg(name),
                                QRegularExpression::CaseInsensitiveOption);
    QString out = definition;
    const auto m = re.match(out);
    if (m.hasMatch()) {
        out.replace(m.capturedStart(), m.capturedLength(), QStringLiteral("ON ") + target);
    }
    return out;
}

/// Versione MySQL come numero (8.0.13 → 80013); 0 se non leggibile.
int mysqlVersion(const QString &text)
{
    static const QRegularExpression re(QStringLiteral("^(\\d+)\\.(\\d+)\\.(\\d+)"));
    const auto m = re.match(text);
    return m.hasMatch() ? m.captured(1).toInt() * 10000 + m.captured(2).toInt() * 100 + m.captured(3).toInt() : 0;
}

/// Segna tutti gli elementi come già esistenti (per il confronto successivo).
TableDesign asExisting(TableDesign d)
{
    d.originalName = d.name;
    for (auto &c : d.columns) {
        c.originalName = c.name;
    }
    for (auto &i : d.indexes) {
        i.originalName = i.name;
    }
    for (auto &f : d.foreignKeys) {
        f.originalName = f.name;
    }
    for (auto &c : d.checks) {
        c.originalName = c.name;
    }
    for (auto &t : d.triggers) {
        t.originalName = t.name;
    }
    return d;
}

} // namespace

QString TableCopier::convertType(const QString &type, Engine from, Engine to, bool indexed)
{
    if (sameFamily(from, to)) {
        return type;
    }
    return render(canonical(type, from), to, indexed);
}

TableDesign TableCopier::convertDesign(const TableDesign &s, Engine to, const QString &database, const QString &schema, QStringList *notes)
{
    const Engine from = s.engine;
    const bool same = sameFamily(from, to);
    const bool identical = from == to;
    auto note = [&](const QString &text) {
        if (notes) {
            notes->append(text);
        }
    };

    TableDesign d;
    d.engine = to;
    d.database = to == Engine::SQLite && database.isEmpty() ? QStringLiteral("main") : database;
    d.schema = to == Engine::PostgreSQL ? schema : QString();
    d.name = s.name;
    d.primaryKey = s.primaryKey;
    if (to != Engine::SQLite) {
        d.comment = s.comment;
    }
    if (identical) {
        d.collation = s.collation;
        d.withoutRowid = s.withoutRowid;
        d.strict = s.strict;
    }
    if (isMySqlFamily(to) && isMySqlFamily(from)) {
        d.mysqlEngine = s.mysqlEngine;
    }

    QStringList columnNames;
    for (const DesignColumn &c : s.columns) {
        columnNames.append(c.name);
    }
    // Colonne usate in chiavi e indici (MySQL: niente TEXT/BLOB senza lunghezza).
    QSet<QString> indexed(s.primaryKey.cbegin(), s.primaryKey.cend());
    for (const DesignIndex &i : s.indexes) {
        for (const QString &item : i.columns) {
            indexed.insert(indexColumn(item, columnNames));
        }
    }
    for (const DesignForeignKey &fk : s.foreignKeys) {
        for (const QString &c : fk.columns) {
            indexed.insert(c);
        }
    }

    for (const DesignColumn &sc : s.columns) {
        DesignColumn c;
        c.name = sc.name;
        c.notNull = sc.notNull;
        c.comment = to == Engine::SQLite ? QString() : sc.comment;
        if (same) {
            c.type = sc.type;
            c.defaultValue = sc.defaultValue;
            c.autoIncrement = sc.autoIncrement;
            c.identityAlways = sc.identityAlways;
            c.generated = sc.generated;
            c.generatedStored = sc.generatedStored;
            c.onUpdate = sc.onUpdate;
            if (identical) {
                c.collation = sc.collation;
            }
            if (to == Engine::PostgreSQL && sc.defaultValue.startsWith(QLatin1String("nextval("))) {
                // serial: la sequenza non esiste nella destinazione, si usa un'identità.
                c.defaultValue.clear();
                c.autoIncrement = true;
            }
            d.columns.append(c);
            continue;
        }
        Canonical canon = canonical(sc.type, from);
        if (from == Engine::SQLite && canon.kind == Kind::Text) {
            // SQLite: date e ore sono spesso TEXT con default CURRENT_TIMESTAMP.
            const QString def = sc.defaultValue.trimmed().toUpper();
            if (def == QLatin1String("CURRENT_TIMESTAMP")) {
                canon.kind = Kind::DateTime;
            } else if (def == QLatin1String("CURRENT_DATE")) {
                canon.kind = Kind::Date;
            }
        }
        c.type = render(canon, to, indexed.contains(sc.name));
        if (!sc.generated.isEmpty()) {
            note(i18n("%1.%2: calculated column copied as a normal column", s.name, sc.name));
        }
        c.autoIncrement = sc.autoIncrement || (from == Engine::PostgreSQL && sc.defaultValue.startsWith(QLatin1String("nextval(")));
        if (c.autoIncrement && !isIntegerKind(canon.kind)) {
            c.autoIncrement = false;
        }
        if (c.autoIncrement && to == Engine::SQLite && s.primaryKey != QStringList{sc.name}) {
            c.autoIncrement = false;
        }
        if (c.autoIncrement && to == Engine::SQLite) {
            c.type = QStringLiteral("INTEGER");
        }
        if (!c.autoIncrement && !sc.defaultValue.isEmpty() && !sc.defaultValue.startsWith(QLatin1String("nextval("))) {
            if (const auto def = convertDefault(sc.defaultValue, from, to, canon.kind)) {
                c.defaultValue = *def;
                // MySQL: TEXT, BLOB e JSON accettano solo default espressione (8.0.13+).
                const QString lower = c.type.toLower();
                if (to == Engine::MySQL && !c.defaultValue.isEmpty()
                    && (lower.endsWith(QLatin1String("text")) || lower.endsWith(QLatin1String("blob")) || lower == QLatin1String("json"))) {
                    c.defaultValue = QLatin1Char('(') + c.defaultValue + QLatin1Char(')');
                }
            } else {
                note(i18n("%1.%2: default %3 not copied", s.name, sc.name, sc.defaultValue));
            }
        }
        if (to == Engine::PostgreSQL && c.autoIncrement) {
            c.notNull = false; // implicito nell'identità
        }
        d.columns.append(c);
    }

    if (identical) {
        d.primaryKeyName = s.primaryKeyName;
    }

    for (const DesignIndex &si : s.indexes) {
        DesignIndex i;
        i.name = si.name;
        i.unique = si.unique;
        if (same) {
            i.columns = si.columns;
            i.method = si.method;
            i.where = si.where;
            i.constraint = si.constraint;
            d.indexes.append(i);
            continue;
        }
        if (!si.where.isEmpty()) {
            note(i18n("%1: partial index %2 not copied", s.name, si.name));
            continue;
        }
        bool ok = true;
        for (const QString &item : si.columns) {
            const QString col = indexColumn(item, columnNames);
            if (col.isEmpty()) {
                ok = false;
                break;
            }
            i.columns.append(col);
        }
        const QString method = si.method.toUpper();
        if (i.name.trimmed().isEmpty()) {
            i.name = QStringLiteral("%1_%2_%3").arg(s.name, i.columns.join(QLatin1Char('_')), i.unique ? QStringLiteral("key") : QStringLiteral("idx"));
        }
        if (!ok || method == QLatin1String("FULLTEXT") || method == QLatin1String("SPATIAL") || method == QLatin1String("GIN") || method == QLatin1String("GIST")) {
            note(i18n("%1: index %2 not copied (expression or index type of another engine)", s.name, si.name));
            continue;
        }
        d.indexes.append(i);
    }

    for (const DesignForeignKey &sf : s.foreignKeys) {
        DesignForeignKey f = sf;
        f.originalName.clear();
        // Riferimenti allo stesso database/schema: restano relativi alla destinazione.
        const QString sourceContainer = from == Engine::PostgreSQL ? s.schema : s.database;
        if (f.refSchema == sourceContainer || !same) {
            f.refSchema.clear();
        }
        d.foreignKeys.append(f);
    }

    for (const DesignCheck &sc : s.checks) {
        DesignCheck c;
        c.name = sc.name;
        c.expression = same ? sc.expression : convertQuotes(sc.expression, from, to);
        d.checks.append(c);
    }

    if (same) {
        for (const DesignTrigger &st : s.triggers) {
            DesignTrigger t;
            t.name = st.name;
            t.definition = isMySqlFamily(to) ? stripDefiner(st.definition) : st.definition;
            d.triggers.append(t);
        }
    } else if (!s.triggers.isEmpty()) {
        note(i18np("%2: %1 trigger not copied (different engine)", "%2: %1 triggers not copied (different engine)", s.triggers.size(), s.name));
    }
    return d;
}

QStringList TableCopier::existingTables(Connection *target, const QString &database, const QString &schema, DbError *error)
{
    QStringList names;
    if (!target) {
        return names;
    }
    const auto objects = Catalog::create(target->engine())->objects(target, database, schema, error);
    for (const ObjectInfo &o : objects) {
        if (o.ref.kind == ObjectKind::Table) {
            names.append(o.ref.name);
        }
    }
    return names;
}

// --- Copia -------------------------------------------------------------------------

namespace
{

class Copy
{
public:
    Copy(TableCopier *owner, Connection *src, Connection *dst, const TableCopyOptions &o, const std::atomic_bool *stop)
        : m_owner(owner)
        , m_src(src)
        , m_dst(dst)
        , m_o(o)
        , m_stop(stop)
        , m_from(src->engine())
        , m_to(dst->engine())
        , m_values(dst->engine())
    {
        m_clock.start();
    }

    bool run(TableCopyStatus *status, QString *fatal);

private:
    struct Entry {
        ObjectRef source;
        TableDesign sourceDesign;
        TableDesign design; // progetto completo nella destinazione
        TableDesign created; // com'è stata creata (senza FK, check, trigger)
        bool ok = false;
        bool replace = false; // tabella già presente da eliminare
    };

    bool stopped() const
    {
        return m_stop && m_stop->load();
    }
    void log(const QString &text)
    {
        if (m_owner->onLog) {
            m_owner->onLog(text);
        }
    }
    void warn(const QString &text)
    {
        ++m_status.warnings;
        log(text);
    }
    void fail(const QString &table, const QString &text)
    {
        ++m_status.errors;
        log(i18n("Table %1: %2", table, text));
    }
    void report(bool force)
    {
        const qint64 now = m_clock.elapsed();
        if (!force && now - m_lastReport < 100) {
            return;
        }
        m_lastReport = now;
        m_status.elapsedMs = now;
        if (m_owner->onProgress) {
            m_owner->onProgress(m_status);
        }
    }
    bool exec(Connection *c, const QString &sql, DbError *e = nullptr)
    {
        QueryResult r;
        DbError local;
        return c->execute(sql, &r, e ? e : &local);
    }
    QString sourceName(const ObjectRef &ref) const
    {
        const SqlDialect d(m_from);
        if (m_from == Engine::PostgreSQL) {
            return d.qualified(ref.schema, ref.name);
        }
        return d.qualified(ref.database.isEmpty() && m_from == Engine::SQLite ? QStringLiteral("main") : ref.database, ref.name);
    }
    QString targetName(const QString &name) const
    {
        const SqlDialect d(m_to);
        if (m_to == Engine::PostgreSQL) {
            return d.qualified(m_o.targetSchema, name);
        }
        return d.qualified(m_o.targetDatabase.isEmpty() && m_to == Engine::SQLite ? QStringLiteral("main") : m_o.targetDatabase, name);
    }

    void prepareSessions();
    void restoreSessions();
    bool applyStep(Entry &e, const TableDesign &next, const QString &what);
    bool copyData(Entry &e);
    void finishTable(Entry &e);
    QString valueLiteral(const QVariant &v, Kind targetKind, Kind sourceKind) const;

    TableCopier *m_owner;
    Connection *m_src;
    Connection *m_dst;
    const TableCopyOptions &m_o;
    const std::atomic_bool *m_stop;
    const Engine m_from;
    const Engine m_to;
    SqlDialect m_values;
    TableCopyStatus m_status;
    QElapsedTimer m_clock;
    qint64 m_lastReport = -1000;
    QString m_sqliteForeignKeys; // valore di PRAGMA foreign_keys da ripristinare
};

void Copy::prepareSessions()
{
    if (isMySqlFamily(m_from)) {
        exec(m_src, QStringLiteral("SET time_zone = '+00:00'"));
    } else if (m_from == Engine::PostgreSQL) {
        exec(m_src, QStringLiteral("SET datestyle = ISO, YMD; SET intervalstyle = postgres; SET extra_float_digits = 3; SET TIME ZONE 'UTC'"));
    }
    if (isMySqlFamily(m_to)) {
        exec(m_dst, QStringLiteral("SET time_zone = '+00:00'"));
        exec(m_dst, QStringLiteral("SET FOREIGN_KEY_CHECKS = 0"));
    } else if (m_to == Engine::PostgreSQL) {
        exec(m_dst, QStringLiteral("SET datestyle = ISO, YMD"));
    } else {
        QueryResult r;
        DbError e;
        if (m_dst->execute(QStringLiteral("PRAGMA foreign_keys"), &r, &e) && !r.rows.isEmpty()) {
            m_sqliteForeignKeys = r.rows.first().value(0).toString();
        }
        exec(m_dst, QStringLiteral("PRAGMA foreign_keys = OFF"));
    }
}

void Copy::restoreSessions()
{
    if (isMySqlFamily(m_to)) {
        exec(m_dst, QStringLiteral("SET FOREIGN_KEY_CHECKS = 1"));
    } else if (m_to == Engine::SQLite && !m_sqliteForeignKeys.isEmpty()) {
        exec(m_dst, QStringLiteral("PRAGMA foreign_keys = %1").arg(m_sqliteForeignKeys == QLatin1String("1") ? QStringLiteral("ON") : QStringLiteral("OFF")));
    }
}

bool Copy::applyStep(Entry &e, const TableDesign &next, const QString &what)
{
    const DesignScript script = designScript(e.created, next);
    if (script.isEmpty()) {
        e.created = asExisting(next);
        return true;
    }
    DbError error;
    QString failed;
    if (!runDesignScript(m_dst, script, &error, &failed)) {
        warn(i18n("Table %1: %2 not created: %3", e.design.name, what, error.message));
        return false;
    }
    e.created = asExisting(next);
    return true;
}

QString Copy::valueLiteral(const QVariant &v, Kind kind, Kind sourceKind) const
{
    if (!v.isValid() || v.isNull()) {
        return QStringLiteral("NULL");
    }
    if (sourceKind == Kind::TimestampTz && m_to != Engine::PostgreSQL) {
        // Letti in UTC: si toglie il fuso, che MySQL non accetta.
        static const QRegularExpression utc(QStringLiteral("[+-]00(:?00)?$"));
        QString text = v.toString();
        text.remove(utc);
        return m_values.stringLiteral(text);
    }
    if (kind == Kind::Bool || sourceKind == Kind::Bool) {
        bool truth;
        if (v.typeId() == QMetaType::Bool) {
            truth = v.toBool();
        } else {
            const QString t = v.toString().toLower();
            truth = !(t == QLatin1String("0") || t == QLatin1String("f") || t == QLatin1String("false") || t == QLatin1String("n") || t.isEmpty());
        }
        if (m_to == Engine::PostgreSQL && kind == Kind::Bool) {
            return truth ? QStringLiteral("true") : QStringLiteral("false");
        }
        return truth ? QStringLiteral("1") : QStringLiteral("0");
    }
    if (v.typeId() == QMetaType::QByteArray && isIntegerKind(kind)) {
        // MySQL BIT(n): byte big-endian.
        quint64 n = 0;
        for (const char ch : v.toByteArray()) {
            n = (n << 8) | quint8(ch);
        }
        return QString::number(n);
    }
    return m_values.literal(v);
}

bool Copy::copyData(Entry &e)
{
    QStringList sourceColumns;
    QStringList targetColumns;
    QList<Kind> kinds;
    QList<Kind> sourceKinds;
    bool overriding = false;
    const SqlDialect src(m_from);
    const SqlDialect dst(m_to);
    for (int i = 0; i < e.design.columns.size(); ++i) {
        const DesignColumn &c = e.design.columns.at(i);
        const DesignColumn &sc = e.sourceDesign.columns.at(i);
        if (!sc.generated.isEmpty()) {
            continue; // copiata più sotto, se nella copia è una colonna normale
        }
        if (!c.generated.isEmpty()) {
            continue;
        }
        sourceColumns.append(src.identifier(sc.name));
        targetColumns.append(dst.identifier(c.name));
        kinds.append(canonical(c.type, m_to).kind);
        sourceKinds.append(canonical(sc.type, m_from).kind);
        overriding = overriding || (m_to == Engine::PostgreSQL && c.autoIncrement && c.identityAlways);
    }
    // Colonne calcolate nella sorgente, normali nella copia (motori diversi).
    for (int i = 0; i < e.design.columns.size(); ++i) {
        const DesignColumn &c = e.design.columns.at(i);
        const DesignColumn &sc = e.sourceDesign.columns.at(i);
        if (!sc.generated.isEmpty() && c.generated.isEmpty()) {
            sourceColumns.append(src.identifier(sc.name));
            targetColumns.append(dst.identifier(c.name));
            kinds.append(canonical(c.type, m_to).kind);
            sourceKinds.append(canonical(sc.type, m_from).kind);
        }
    }
    if (targetColumns.isEmpty()) {
        return true;
    }
    if (m_o.sameContainer) {
        // Stesso database: una sola istruzione sul server.
        DbError error;
        QueryResult r;
        const QString sql = QStringLiteral("INSERT INTO %1 (%2)%3 SELECT %4 FROM %5")
                                .arg(targetName(e.design.name),
                                     targetColumns.join(QStringLiteral(", ")),
                                     overriding ? QStringLiteral(" OVERRIDING SYSTEM VALUE") : QString(),
                                     sourceColumns.join(QStringLiteral(", ")),
                                     sourceName(e.source));
        if (!m_dst->execute(sql, &r, &error)) {
            fail(e.design.name, i18n("data not copied: %1", error.message));
            return false;
        }
        m_status.rows += qMax<qint64>(0, r.affectedRows);
        log(i18np("Table %2: %1 record copied", "Table %2: %1 records copied", qMax<qint64>(0, r.affectedRows), e.design.name));
        return true;
    }
    const QString head = QStringLiteral("INSERT INTO %1 (%2)%3 VALUES ")
                             .arg(targetName(e.design.name), targetColumns.join(QStringLiteral(", ")), overriding ? QStringLiteral(" OVERRIDING SYSTEM VALUE") : QString());
    const int perInsert = qMax(1, m_o.rowsPerInsert);
    const qint64 maxBytes = qMax<qint64>(1024, m_o.maxInsertBytes);

    DbError writeError;
    bool writeOk = true;
    QString statement;
    int inStatement = 0;
    qint64 tableRows = 0;
    auto flush = [&]() {
        if (inStatement == 0) {
            return true;
        }
        inStatement = 0;
        QueryResult r;
        const bool ok = m_dst->execute(statement, &r, &writeError);
        statement.clear();
        return ok;
    };

    if (!exec(m_dst, dst.beginTransaction(), &writeError)) {
        fail(e.design.name, writeError.message);
        return false;
    }
    DbError readError;
    const bool readOk = m_src->query(
        QStringLiteral("SELECT %1 FROM %2").arg(sourceColumns.join(QStringLiteral(", ")), sourceName(e.source)),
        1000,
        [&](const QList<ColumnMeta> &, QList<QVariantList> &&rows) {
            for (const QVariantList &row : rows) {
                QString values = QStringLiteral("(");
                for (int i = 0; i < row.size(); ++i) {
                    if (i > 0) {
                        values += QStringLiteral(", ");
                    }
                    values += valueLiteral(row.at(i), kinds.value(i), sourceKinds.value(i, Kind::Text));
                }
                values += QLatin1Char(')');
                statement += inStatement == 0 ? head : QStringLiteral(", ");
                statement += values;
                ++inStatement;
                ++tableRows;
                ++m_status.rows;
                if (inStatement >= perInsert || statement.size() >= maxBytes) {
                    if (!flush()) {
                        writeOk = false;
                        return false;
                    }
                }
            }
            report(false);
            return !stopped();
        },
        &readError);
    if (writeOk && readOk && !stopped()) {
        writeOk = flush();
    }
    if (!writeOk || !readOk || stopped()) {
        exec(m_dst, QStringLiteral("ROLLBACK"));
        if (!writeOk) {
            fail(e.design.name, i18n("data not copied: %1", writeError.message));
        } else if (!readOk) {
            fail(e.design.name, i18n("cannot read the data: %1", readError.message));
        }
        return false;
    }
    if (!exec(m_dst, QStringLiteral("COMMIT"), &writeError)) {
        fail(e.design.name, i18n("data not copied: %1", writeError.message));
        return false;
    }
    // PostgreSQL: le identità ripartono dopo il valore più alto copiato.
    if (m_to == Engine::PostgreSQL) {
        for (const DesignColumn &c : std::as_const(e.design.columns)) {
            if (c.autoIncrement) {
                exec(m_dst,
                     QStringLiteral("SELECT setval(pg_get_serial_sequence(%1, %2), COALESCE(MAX(%3), 0) + 1, false) FROM %4")
                         .arg(m_values.stringLiteral(targetName(e.design.name)), m_values.stringLiteral(c.name), dst.identifier(c.name), targetName(e.design.name)));
            }
        }
    }
    log(i18np("Table %2: %1 record copied", "Table %2: %1 records copied", tableRows, e.design.name));
    return true;
}

void Copy::finishTable(Entry &e)
{
    // Chiavi esterne, check e trigger, uno alla volta.
    for (const DesignForeignKey &fk : std::as_const(e.design.foreignKeys)) {
        if (m_to == Engine::SQLite) {
            break; // già nel CREATE TABLE
        }
        TableDesign next = e.created;
        next.foreignKeys.append(fk);
        applyStep(e, next, i18n("foreign key %1", fk.name));
    }
    if (!sameFamily(m_from, m_to) && !e.design.checks.isEmpty()) {
        if (m_to == Engine::SQLite) {
            TableDesign next = e.created;
            next.checks = e.design.checks;
            applyStep(e, next, i18n("check constraints"));
        } else {
            for (const DesignCheck &c : std::as_const(e.design.checks)) {
                TableDesign next = e.created;
                next.checks.append(c);
                applyStep(e, next, i18n("check %1", c.name));
            }
        }
    }
    for (const DesignTrigger &t : std::as_const(e.design.triggers)) {
        TableDesign next = e.created;
        next.triggers.append(t);
        applyStep(e, next, i18n("trigger %1", t.name));
    }
}

bool Copy::run(TableCopyStatus *status, QString *fatal)
{
    m_status.tablesTotal = int(m_o.tables.size());
    report(true);

    DbError error;
    if (isMySqlFamily(m_to) && !m_o.targetDatabase.isEmpty()) {
        if (!exec(m_dst, QStringLiteral("USE ") + m_dst->quoteIdentifier(m_o.targetDatabase), &error)) {
            *fatal = error.message;
            return false;
        }
    }
    QStringList existing = TableCopier::existingTables(m_dst, m_o.targetDatabase, m_o.targetSchema, &error);
    if (!error.isEmpty()) {
        *fatal = error.message;
        return false;
    }
    const bool checksSupported = supportsCheckConstraints(m_dst);
    const int targetVersion = m_to == Engine::MySQL ? mysqlVersion(m_dst->serverVersion()) : 0;
    prepareSessions();

    // 1. Strutture lette dalla sorgente e convertite.
    QList<Entry> entries;
    QSet<QString> usedIndexNames;
    for (const ObjectRef &ref : m_o.tables) {
        if (stopped()) {
            break;
        }
        Entry e;
        e.source = ref;
        m_status.currentTable = ref.name;
        report(true);
        DbError loadError;
        if (!loadTableDesign(m_src, ref.database, ref.schema, ref.name, &e.sourceDesign, &loadError)) {
            fail(ref.name, i18n("cannot read the structure: %1", loadError.message));
            ++m_status.tablesDone;
            continue;
        }
        QStringList notes;
        e.design = TableCopier::convertDesign(e.sourceDesign, m_to, m_o.targetDatabase, m_o.targetSchema, &notes);
        if (m_o.sameContainer) {
            QString name = e.design.name + QStringLiteral("_copy");
            for (int n = 2; existing.contains(name, Qt::CaseInsensitive); ++n) {
                name = e.design.name + QStringLiteral("_copy%1").arg(n);
            }
            e.design.name = name;
            existing.append(name);
            // Nomi unici nel database/schema: si lasciano scegliere al server
            // (indici: nome derivato da quello della copia).
            e.design.primaryKeyName.clear();
            for (DesignIndex &i : e.design.indexes) {
                i.name = name + QLatin1Char('_') + i.name;
            }
            if (!e.design.triggers.isEmpty()) {
                notes.append(i18n("%1: triggers not copied (copy in the same database)", ref.name));
                e.design.triggers.clear();
            }
        } else if (existing.contains(e.design.name, Qt::CaseInsensitive)) {
            if (!m_o.replace.contains(e.design.name, Qt::CaseInsensitive)) {
                ++m_status.skipped;
                ++m_status.tablesDone;
                log(i18n("Table %1: already present, skipped", e.design.name));
                continue;
            }
            e.replace = true;
        }
        for (DesignTrigger &t : e.design.triggers) {
            t.definition = retargetTrigger(t.definition, ref.name, m_to == Engine::PostgreSQL ? targetName(e.design.name) : SqlDialect(m_to).identifier(e.design.name));
        }
        // Nomi per chiavi esterne e check senza nome (SQLite) o copiati nello
        // stesso database: servono per aggiungerli uno alla volta.
        if (m_to != Engine::SQLite || m_o.sameContainer) {
            for (DesignForeignKey &fk : e.design.foreignKeys) {
                if (fk.name.trimmed().isEmpty() || m_o.sameContainer) {
                    fk.name = e.design.name + QLatin1Char('_') + fk.columns.join(QLatin1Char('_')) + QStringLiteral("_fkey");
                }
            }
            int n = 0;
            for (DesignCheck &c : e.design.checks) {
                ++n;
                if (c.name.trimmed().isEmpty() || m_o.sameContainer) {
                    c.name = e.design.name + QStringLiteral("_check%1").arg(n);
                }
            }
        }
        if (m_to == Engine::MySQL && targetVersion > 0) {
            // MySQL vecchi: niente JSON (< 5.7.8), niente default espressione (< 8.0.13).
            for (DesignColumn &c : e.design.columns) {
                if (targetVersion < 50708 && c.type.compare(QLatin1String("json"), Qt::CaseInsensitive) == 0) {
                    c.type = QStringLiteral("longtext");
                }
                if (targetVersion < 80013 && c.defaultValue.startsWith(QLatin1Char('('))) {
                    notes.append(i18n("%1.%2: default %3 not copied (not supported by the target server)", e.design.name, c.name, c.defaultValue));
                    c.defaultValue.clear();
                }
            }
        }
        if (!checksSupported && !e.design.checks.isEmpty()) {
            notes.append(i18n("%1: check constraints not copied (not supported by the target server)", ref.name));
            e.design.checks.clear();
        }
        // PostgreSQL e SQLite: nomi di indice unici nello schema.
        if (m_to != Engine::PostgreSQL && m_to != Engine::SQLite) {
            usedIndexNames.clear();
        }
        for (DesignIndex &i : e.design.indexes) {
            if ((m_to == Engine::PostgreSQL || m_to == Engine::SQLite) && usedIndexNames.contains(i.name.toLower())) {
                i.name = e.design.name + QLatin1Char('_') + i.name;
            }
            usedIndexNames.insert(i.name.toLower());
        }
        for (const QString &n : std::as_const(notes)) {
            warn(n);
        }
        entries.append(e);
    }

    // Tabelle da sostituire: PostgreSQL le elimina in una sola istruzione,
    // così le chiavi esterne fra loro non lo impediscono.
    QStringList toDrop;
    for (const Entry &e : std::as_const(entries)) {
        if (e.replace) {
            toDrop.append(targetName(e.design.name));
        }
    }
    bool dropped = false;
    if (m_to == Engine::PostgreSQL && toDrop.size() > 1) {
        DbError dropError;
        dropped = exec(m_dst, QStringLiteral("DROP TABLE %1").arg(toDrop.join(QStringLiteral(", "))), &dropError);
    }
    for (qsizetype i = 0; i < entries.size();) {
        Entry &e = entries[i];
        if (e.replace && !dropped) {
            DbError dropError;
            if (!exec(m_dst, QStringLiteral("DROP TABLE %1").arg(targetName(e.design.name)), &dropError)) {
                fail(e.design.name, i18n("cannot replace the existing table: %1", dropError.message));
                ++m_status.tablesDone;
                entries.removeAt(i);
                continue;
            }
        }
        if (e.replace) {
            log(i18n("Table %1: existing table dropped", e.design.name));
        }
        ++i;
    }

    // Chiavi esterne verso tabelle copiate insieme: puntano alla copia.
    auto containerOf = [this](const ObjectRef &ref) {
        return m_from == Engine::PostgreSQL ? ref.schema : ref.database;
    };
    QHash<QString, QString> copied; // contenitore \x1f nome sorgente -> nome nella destinazione
    for (const Entry &e : std::as_const(entries)) {
        copied.insert(containerOf(e.source) + QChar(0x1f) + e.source.name, e.design.name);
    }
    for (Entry &e : entries) {
        for (int i = 0; i < e.design.foreignKeys.size() && i < e.sourceDesign.foreignKeys.size(); ++i) {
            const DesignForeignKey &sf = e.sourceDesign.foreignKeys.at(i);
            const QString container = m_from == Engine::SQLite || sf.refSchema.isEmpty() ? containerOf(e.source) : sf.refSchema;
            const auto it = copied.constFind(container + QChar(0x1f) + sf.refTable);
            if (it != copied.cend()) {
                e.design.foreignKeys[i].refSchema.clear();
                e.design.foreignKeys[i].refTable = it.value();
            }
        }
    }

    // 2. Tabelle senza chiavi esterne (SQLite: con), check fra motori diversi e trigger.
    for (Entry &e : entries) {
        if (stopped()) {
            break;
        }
        m_status.currentTable = e.design.name;
        report(true);
        TableDesign first = e.design;
        first.triggers.clear();
        if (m_to != Engine::SQLite) {
            first.foreignKeys.clear();
        }
        if (!sameFamily(m_from, m_to)) {
            first.checks.clear();
        }
        const QStringList problems = validateDesign(first);
        if (!problems.isEmpty()) {
            fail(e.design.name, problems.join(QStringLiteral("; ")));
            ++m_status.tablesDone;
            continue;
        }
        DbError createError;
        QString failed;
        bool created = runDesignScript(m_dst, designScript(TableDesign{}, first), &createError, &failed);
        if (!created && isMySqlFamily(m_to) && createError.code == 1101) {
            // MySQL < 8.0.13: niente default su TEXT/BLOB/JSON.
            for (DesignColumn &c : first.columns) {
                const QString lower = c.type.toLower();
                if (!c.defaultValue.isEmpty() && (lower.endsWith(QLatin1String("text")) || lower.endsWith(QLatin1String("blob")) || lower == QLatin1String("json"))) {
                    warn(i18n("%1.%2: default %3 not copied (not supported by the target server)", e.design.name, c.name, c.defaultValue));
                    c.defaultValue.clear();
                    for (DesignColumn &full : e.design.columns) {
                        if (full.name == c.name) {
                            full.defaultValue.clear();
                        }
                    }
                }
            }
            created = runDesignScript(m_dst, designScript(TableDesign{}, first), &createError, &failed);
        }
        if (!created) {
            fail(e.design.name, i18n("cannot create the table: %1", createError.message));
            ++m_status.tablesDone;
            continue;
        }
        e.created = asExisting(first);
        e.ok = true;
        log(i18n("Table %1: structure created", e.design.name));
        if (!m_o.data) {
            ++m_status.tablesDone;
        }
    }

    // 3. Dati.
    if (m_o.data) {
        for (Entry &e : entries) {
            if (stopped()) {
                break;
            }
            if (!e.ok) {
                continue;
            }
            m_status.currentTable = e.design.name;
            report(true);
            copyData(e);
            ++m_status.tablesDone;
            report(true);
        }
    }

    // 4. Chiavi esterne, check, trigger, con i controlli di nuovo attivi
    // (MySQL: una chiave esterna verso una tabella assente dà errore).
    restoreSessions();
    for (Entry &e : entries) {
        if (stopped()) {
            break;
        }
        if (e.ok) {
            m_status.currentTable = e.design.name;
            report(true);
            finishTable(e);
        }
    }
    m_status.currentTable.clear();
    report(true);
    *status = m_status;
    if (stopped()) {
        *fatal = i18n("Interrupted.");
        return false;
    }
    return true;
}

} // namespace

bool TableCopier::run(Connection *source, Connection *target, const TableCopyOptions &options, const std::atomic_bool *stop, TableCopyStatus *status, QString *fatal)
{
    TableCopyStatus localStatus;
    QString localFatal;
    if (!source || !target) {
        (fatal ? *fatal : localFatal) = i18n("No connection.");
        return false;
    }
    Copy copy(this, source, target, options, stop);
    return copy.run(status ? status : &localStatus, fatal ? fatal : &localFatal);
}

} // namespace SQLNav::Core
