// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "core/design/objectsource.h"

#include "core/driver/sqldialect.h"

#include <KLocalizedString>

#include <QRegularExpression>

namespace SQLNav::Core
{

namespace
{

bool isMySql(Engine e)
{
    return e == Engine::MySQL || e == Engine::MariaDB;
}

const QString kIdent = QStringLiteral("(\"(?:[^\"]|\"\")+\"|`(?:[^`]|``)+`|\\[[^\\]]+\\]|[\\w$]+)");

/// Commenti iniziali (righe -- e blocchi /* */).
const QString kLeadingComments = QStringLiteral("(?:\\s*(?:--[^\\n]*(?:\\n|$)|/\\*.*?\\*/))*");

QString unquote(Engine engine, const QString &ident)
{
    if (ident.size() >= 2) {
        const QChar first = ident.front();
        if (first == QLatin1Char('"')) {
            return ident.mid(1, ident.size() - 2).replace(QStringLiteral("\"\""), QStringLiteral("\""));
        }
        if (first == QLatin1Char('`')) {
            return ident.mid(1, ident.size() - 2).replace(QStringLiteral("``"), QStringLiteral("`"));
        }
        if (first == QLatin1Char('[')) {
            return ident.mid(1, ident.size() - 2);
        }
    }
    // PostgreSQL porta in minuscolo i nomi senza virgolette.
    return engine == Engine::PostgreSQL ? ident.toLower() : ident;
}

QString stripDefiner(const QString &sql)
{
    static const QRegularExpression re(QStringLiteral("\\s+DEFINER\\s*=\\s*(`[^`]*`|'[^']*'|[^\\s@]+)@(`[^`]*`|'[^']*'|[^\\s]+)"),
                                       QRegularExpression::CaseInsensitiveOption);
    QString out = sql;
    out.replace(re, QString());
    return out;
}

/// Testo senza spazi finali né ";" conclusivo (un'unica istruzione).
QString statement(const QString &sql)
{
    QString s = sql.trimmed();
    while (s.endsWith(QLatin1Char(';'))) {
        s.chop(1);
        s = s.trimmed();
    }
    return s;
}

/// "CREATE …" → "CREATE OR REPLACE …" (se non c'è già).
QString orReplace(const QString &sql)
{
    static const QRegularExpression re(QStringLiteral("^(") + kLeadingComments + QStringLiteral("\\s*CREATE)\\s+(?!OR\\s+REPLACE\\b)"),
                                       QRegularExpression::CaseInsensitiveOption | QRegularExpression::DotMatchesEverythingOption);
    QString out = sql;
    out.replace(re, QStringLiteral("\\1 OR REPLACE "));
    return out;
}

QString kindKeyword(ObjectKind kind)
{
    switch (kind) {
    case ObjectKind::Table:
        return QStringLiteral("TABLE");
    case ObjectKind::View:
        return QStringLiteral("VIEW");
    case ObjectKind::MaterializedView:
        return QStringLiteral("MATERIALIZED VIEW");
    case ObjectKind::Function:
        return QStringLiteral("FUNCTION");
    case ObjectKind::Procedure:
        return QStringLiteral("PROCEDURE");
    default:
        return {};
    }
}

/// Argomenti per confronto: senza spazi, in minuscolo.
QString normalizedArguments(const QString &args)
{
    QString out = args.toLower();
    out.remove(QRegularExpression(QStringLiteral("\\s+")));
    return out;
}

} // namespace

bool loadObjectSource(Connection *connection, const ObjectRef &object, QString *sql, DbError *error)
{
    auto catalog = Catalog::create(connection->engine());
    DbError e;
    const QString ddl = catalog->ddl(connection, object, &e);
    if (!e.isEmpty() || ddl.trimmed().isEmpty()) {
        if (error) {
            *error = e;
            if (error->message.isEmpty()) {
                error->message = i18n("The definition of %1 is not available.", object.displayName());
            }
        }
        return false;
    }
    *sql = statement(isMySql(connection->engine()) ? stripDefiner(ddl) : ddl);
    return true;
}

QString newObjectSource(Engine engine, ObjectKind kind, const QString &database, const QString &schema)
{
    Q_UNUSED(database);
    const SqlDialect q(engine);
    auto name = [&](const QString &n) {
        return engine == Engine::PostgreSQL ? q.identifier(schema) + QLatin1Char('.') + q.identifier(n) : q.identifier(n);
    };
    switch (kind) {
    case ObjectKind::View:
        return QStringLiteral("CREATE VIEW %1 AS\nSELECT 1 AS colonna").arg(name(QStringLiteral("nuova_vista")));
    case ObjectKind::MaterializedView:
        return QStringLiteral("CREATE MATERIALIZED VIEW %1 AS\nSELECT 1 AS colonna").arg(name(QStringLiteral("nuova_vista_materializzata")));
    case ObjectKind::Function:
        if (engine == Engine::PostgreSQL) {
            return QStringLiteral("CREATE FUNCTION %1(p_valore integer)\nRETURNS integer\nLANGUAGE plpgsql\nAS $$\nBEGIN\n    RETURN p_valore;\nEND;\n$$")
                .arg(name(QStringLiteral("nuova_funzione")));
        }
        return QStringLiteral("CREATE FUNCTION %1(p_valore INT)\nRETURNS INT\nDETERMINISTIC\nBEGIN\n    RETURN p_valore;\nEND").arg(name(QStringLiteral("nuova_funzione")));
    case ObjectKind::Procedure:
        if (engine == Engine::PostgreSQL) {
            return QStringLiteral("CREATE PROCEDURE %1(p_valore integer)\nLANGUAGE plpgsql\nAS $$\nBEGIN\n    RAISE NOTICE 'valore: %', p_valore;\nEND;\n$$")
                .arg(name(QStringLiteral("nuova_procedura")));
        }
        return QStringLiteral("CREATE PROCEDURE %1(IN p_valore INT)\nBEGIN\n    SELECT p_valore;\nEND").arg(name(QStringLiteral("nuova_procedura")));
    default:
        return {};
    }
}

std::optional<ObjectRef> parseObjectHeader(Engine engine, const QString &sql)
{
    static const QRegularExpression re(QStringLiteral("^") + kLeadingComments
                                           + QStringLiteral("\\s*CREATE\\s+(?:OR\\s+REPLACE\\s+)?(?:ALGORITHM\\s*=\\s*\\w+\\s+)?(?:DEFINER\\s*=\\s*\\S+\\s+)?"
                                                            "(?:SQL\\s+SECURITY\\s+\\w+\\s+)?(?:TEMP(?:ORARY)?\\s+)?(?:RECURSIVE\\s+)?"
                                                            "(MATERIALIZED\\s+VIEW|VIEW|FUNCTION|PROCEDURE)\\s+(?:IF\\s+NOT\\s+EXISTS\\s+)?")
                                           + kIdent + QStringLiteral("(?:\\s*\\.\\s*") + kIdent + QStringLiteral(")?"),
                                       QRegularExpression::CaseInsensitiveOption | QRegularExpression::DotMatchesEverythingOption);
    const auto m = re.match(sql);
    if (!m.hasMatch()) {
        return std::nullopt;
    }
    ObjectRef ref;
    const QString kind = m.captured(1).toUpper().simplified();
    if (kind == QLatin1String("VIEW")) {
        ref.kind = ObjectKind::View;
    } else if (kind == QLatin1String("MATERIALIZED VIEW")) {
        ref.kind = ObjectKind::MaterializedView;
    } else if (kind == QLatin1String("FUNCTION")) {
        ref.kind = ObjectKind::Function;
    } else {
        ref.kind = ObjectKind::Procedure;
    }
    if (m.captured(3).isEmpty()) {
        ref.name = unquote(engine, m.captured(2));
    } else {
        // MySQL: database.nome; PostgreSQL: schema.nome; SQLite: main.nome.
        (engine == Engine::PostgreSQL ? ref.schema : ref.database) = unquote(engine, m.captured(2));
        ref.name = unquote(engine, m.captured(3));
    }
    if (ref.kind == ObjectKind::Function || ref.kind == ObjectKind::Procedure) {
        // Argomenti: dalla parentesi dopo il nome alla sua chiusura.
        qsizetype pos = m.capturedEnd(0);
        while (pos < sql.size() && sql.at(pos).isSpace()) {
            ++pos;
        }
        if (pos < sql.size() && sql.at(pos) == QLatin1Char('(')) {
            int depth = 0;
            for (qsizetype i = pos; i < sql.size(); ++i) {
                if (sql.at(i) == QLatin1Char('(')) {
                    ++depth;
                } else if (sql.at(i) == QLatin1Char(')') && --depth == 0) {
                    ref.arguments = sql.mid(pos + 1, i - pos - 1).trimmed();
                    break;
                }
            }
        }
    }
    return ref;
}

DesignScript objectSaveScript(Engine engine, const ObjectRef &original, const QString &originalSql, const QString &sql)
{
    DesignScript s;
    const SqlDialect q(engine);
    const QString text = statement(sql);
    if (text.isEmpty()) {
        return s;
    }
    const bool isNew = original.name.isEmpty();
    const auto header = parseObjectHeader(engine, text);
    const ObjectKind kind = header ? header->kind : original.kind;

    QString originalName;
    switch (engine) {
    case Engine::PostgreSQL:
        originalName = q.identifier(original.schema) + QLatin1Char('.') + q.identifier(original.name);
        if (original.kind == ObjectKind::Function || original.kind == ObjectKind::Procedure) {
            originalName += QLatin1Char('(') + original.arguments + QLatin1Char(')');
        }
        break;
    default:
        originalName = q.identifier(original.database.isEmpty() ? QStringLiteral("main") : original.database) + QLatin1Char('.') + q.identifier(original.name);
        break;
    }
    const QString dropOriginal = QStringLiteral("DROP %1 %2").arg(kindKeyword(original.kind), originalName);
    // Nome (o tipo) diverso nel testo: l'oggetto originale va eliminato.
    bool renamed = false;
    if (!isNew && header) {
        const QString headerSpace = engine == Engine::PostgreSQL ? header->schema : header->database;
        const QString originalSpace = engine == Engine::PostgreSQL ? original.schema : original.database;
        renamed = header->kind != original.kind || header->name != original.name || (!headerSpace.isEmpty() && headerSpace != originalSpace);
    }

    switch (engine) {
    case Engine::PostgreSQL:
        s.transactional = true;
        // I nomi senza schema vanno nello schema dell'oggetto (solo per questa transazione).
        s.body.append(QStringLiteral("SELECT set_config('search_path', %1 || ', ' || current_setting('search_path'), true)")
                          .arg(q.stringLiteral(q.identifier(original.schema.isEmpty() ? QStringLiteral("public") : original.schema))));
        if (isNew) {
            s.body.append(text);
        } else if (original.kind == ObjectKind::MaterializedView && !renamed) {
            s.body.append(dropOriginal);
            s.body.append(text);
            s.warnings.append(i18n("The materialized view is dropped and created again: its data is computed again and its indexes are lost."));
        } else {
            s.body.append(kind == ObjectKind::MaterializedView ? text : orReplace(text));
            if (renamed) {
                s.body.append(dropOriginal);
                s.notes.append(i18n("The name changes: %1 is created and %2 is deleted.", header->name, original.name));
            } else if ((kind == ObjectKind::Function || kind == ObjectKind::Procedure) && header
                       && normalizedArguments(header->arguments) != normalizedArguments(original.arguments)) {
                s.notes.append(i18n("The arguments differ from those of %1(%2): if the types change, PostgreSQL creates a new routine and keeps the previous one.",
                                    original.name,
                                    original.arguments));
            }
        }
        break;
    case Engine::MySQL:
    case Engine::MariaDB:
        s.transactional = false;
        if (!original.database.isEmpty()) {
            s.pre.append(QStringLiteral("USE ") + q.identifier(original.database));
        }
        if (isNew) {
            s.body.append(text);
        } else if (kind == ObjectKind::View && original.kind == ObjectKind::View) {
            s.body.append(orReplace(text));
            if (renamed) {
                s.body.append(dropOriginal);
            }
        } else {
            // Routine: MySQL non ha CREATE OR REPLACE; se la nuova definizione
            // non si crea, si ripristina la vecchia.
            s.body.append(QStringLiteral("DROP %1 IF EXISTS %2").arg(kindKeyword(original.kind), originalName));
            s.body.append(text);
            if (!originalSql.trimmed().isEmpty()) {
                s.undo.append(statement(originalSql));
            }
            s.notes.append(i18n("MySQL deletes the routine and creates it again; if the new definition fails, the previous one is restored."));
        }
        break;
    case Engine::SQLite:
        s.transactional = true;
        if (!isNew) {
            s.body.append(dropOriginal);
        }
        s.body.append(text);
        break;
    }
    if (renamed && engine != Engine::PostgreSQL && header) {
        s.notes.append(i18n("The name changes: %1 is created and %2 is deleted.", header->name, original.name));
    }
    return s;
}

namespace
{
/// Nome qualificato: schema.nome (PostgreSQL), database.nome (gli altri).
QString qualifiedName(Engine engine, const ObjectRef &object)
{
    const SqlDialect q(engine);
    if (engine == Engine::PostgreSQL) {
        return q.identifier(object.schema.isEmpty() ? QStringLiteral("public") : object.schema) + QLatin1Char('.') + q.identifier(object.name);
    }
    return q.identifier(object.database.isEmpty() ? QStringLiteral("main") : object.database) + QLatin1Char('.') + q.identifier(object.name);
}
} // namespace

QString dropObjectSql(Engine engine, const ObjectRef &object)
{
    const QString keyword = kindKeyword(object.kind);
    if (keyword.isEmpty() || object.name.isEmpty() || (engine == Engine::SQLite && object.kind != ObjectKind::Table && object.kind != ObjectKind::View)) {
        return {};
    }
    QString name = qualifiedName(engine, object);
    if (engine == Engine::PostgreSQL && (object.kind == ObjectKind::Function || object.kind == ObjectKind::Procedure)) {
        name += QLatin1Char('(') + object.arguments + QLatin1Char(')');
    }
    return QStringLiteral("DROP %1 %2").arg(keyword, name);
}

QString emptyTableSql(Engine engine, const ObjectRef &table)
{
    if (table.kind != ObjectKind::Table || table.name.isEmpty()) {
        return {};
    }
    return QStringLiteral("DELETE FROM %1").arg(qualifiedName(engine, table));
}

namespace
{
int runEach(Connection *c, const QList<ObjectRef> &objects, QString (*sqlFor)(Engine, const ObjectRef &), QList<std::pair<ObjectRef, QString>> *failed)
{
    QList<std::pair<ObjectRef, QString>> pending; // oggetto, istruzione
    for (const ObjectRef &o : objects) {
        const QString sql = sqlFor(c->engine(), o);
        if (sql.isEmpty()) {
            if (failed) {
                failed->append({o, i18n("Not supported for this kind of object.")});
            }
        } else {
            pending.append({o, sql});
        }
    }
    int done = 0;
    QStringList errors;
    bool progress = true;
    while (!pending.isEmpty() && progress) {
        progress = false;
        QList<std::pair<ObjectRef, QString>> next;
        errors.clear();
        for (const auto &[object, sql] : std::as_const(pending)) {
            DbError e;
            if (c->execute(sql, nullptr, &e)) {
                ++done;
                progress = true;
            } else {
                next.append({object, sql});
                errors.append(e.message);
            }
        }
        pending = next;
    }
    if (failed) {
        for (qsizetype i = 0; i < pending.size(); ++i) {
            failed->append({pending.at(i).first, errors.value(i)});
        }
    }
    return done;
}
} // namespace

int dropObjects(Connection *connection, const QList<ObjectRef> &objects, QList<std::pair<ObjectRef, QString>> *failed)
{
    return runEach(connection, objects, &dropObjectSql, failed);
}

int emptyTables(Connection *connection, const QList<ObjectRef> &tables, QList<std::pair<ObjectRef, QString>> *failed)
{
    return runEach(connection, tables, &emptyTableSql, failed);
}

} // namespace SQLNav::Core
