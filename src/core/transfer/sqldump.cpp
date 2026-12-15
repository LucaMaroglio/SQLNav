// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "core/transfer/sqldump.h"

#include "sqlnav-version.h"
#include "core/catalog/catalog.h"
#include "core/sql/sqlscript.h"
#include "core/transfer/sqlfile.h"

#include <KLocalizedString>

#include <QDateTime>
#include <QElapsedTimer>
#include <QHash>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>
#include <map>
#include <set>

namespace SQLNav::Core
{

namespace
{

const QString kRule = QStringLiteral("-- ----------------------------\n");

bool isMySql(Engine e)
{
    return e == Engine::MySQL || e == Engine::MariaDB;
}

/// Colonna calcolata dal server: non si esporta il valore.
bool isGeneratedColumn(const ColumnInfo &col)
{
    const QString e = col.extra.toUpper();
    if (e.contains(QLatin1String("IDENTITY"))) {
        return false;
    }
    return e.contains(QLatin1String("VIRTUAL GENERATED")) || e.contains(QLatin1String("STORED GENERATED"))
        || e.contains(QLatin1String("PERSISTENT GENERATED")) || e.startsWith(QLatin1String("GENERATED ALWAYS AS ("))
        || e == QLatin1String("GENERATED VIRTUAL") || e == QLatin1String("GENERATED STORED");
}

/// DEFINER=`utente`@`host` (MySQL): si toglie, così il file si importa anche
/// con un altro utente; gli oggetti prendono come definer chi importa.
QString stripDefiner(const QString &sql)
{
    static const QRegularExpression re(QStringLiteral("\\s+DEFINER\\s*=\\s*(`[^`]*`|'[^']*'|[^\\s@]+)@(`[^`]*`|'[^']*'|[^\\s]+)"),
                                       QRegularExpression::CaseInsensitiveOption);
    QString out = sql;
    out.replace(re, QString());
    return out;
}

bool isTriggerStatement(const QString &sql)
{
    static const QRegularExpression re(QStringLiteral("^CREATE\\s+(OR\\s+REPLACE\\s+)?(DEFINER\\s*=\\s*\\S+\\s+)?(CONSTRAINT\\s+)?TRIGGER\\b"),
                                       QRegularExpression::CaseInsensitiveOption);
    return re.match(sql).hasMatch();
}

bool isCreateTable(const QString &sql)
{
    static const QRegularExpression re(QStringLiteral("^CREATE\\s+((GLOBAL\\s+|LOCAL\\s+)?(TEMPORARY|TEMP)\\s+|UNLOGGED\\s+)?TABLE\\b"),
                                       QRegularExpression::CaseInsensitiveOption);
    return re.match(sql).hasMatch();
}

bool isComment(const QString &sql)
{
    return sql.startsWith(QLatin1String("COMMENT ON"), Qt::CaseInsensitive);
}

/// PostgreSQL: toglie i vincoli FOREIGN KEY dal CREATE TABLE (generato dal
/// catalogo, una voce per riga) e li restituisce come ALTER TABLE, da eseguire
/// dopo i dati.
QString moveForeignKeys(const QString &create, const QString &table, QStringList *alters)
{
    const qsizetype open = create.indexOf(QStringLiteral("(\n"));
    const qsizetype close = create.lastIndexOf(QStringLiteral("\n)"));
    if (open < 0 || close <= open) {
        return create;
    }
    static const QRegularExpression fk(QStringLiteral("^\\s*CONSTRAINT\\s+(\"([^\"]|\"\")+\"|\\S+)\\s+FOREIGN\\s+KEY\\b"));
    const QStringList parts = create.mid(open + 2, close - open - 2).split(QStringLiteral(",\n"));
    QStringList kept;
    for (const QString &part : parts) {
        if (fk.match(part).hasMatch()) {
            alters->append(QStringLiteral("ALTER TABLE %1 ADD %2;").arg(table, part.trimmed()));
        } else {
            kept.append(part);
        }
    }
    if (kept.size() == parts.size()) {
        return create;
    }
    return create.left(open + 2) + kept.join(QStringLiteral(",\n")) + create.mid(close);
}

/// Ordinamento topologico: prima gli elementi da cui altri dipendono; a parità
/// (e per i cicli) in ordine alfabetico.
QStringList dependencyOrder(const QStringList &names, const QHash<QString, QSet<QString>> &dependsOn)
{
    QStringList sorted = names;
    std::sort(sorted.begin(), sorted.end(), [](const QString &a, const QString &b) {
        const int ci = a.compare(b, Qt::CaseInsensitive);
        return ci != 0 ? ci < 0 : a < b;
    });
    QStringList out;
    QSet<QString> done;
    const QSet<QString> all(names.cbegin(), names.cend());
    while (out.size() < sorted.size()) {
        bool progressed = false;
        for (const QString &n : std::as_const(sorted)) {
            if (done.contains(n)) {
                continue;
            }
            bool ready = true;
            for (const QString &d : dependsOn.value(n)) {
                if (d != n && all.contains(d) && !done.contains(d)) {
                    ready = false;
                    break;
                }
            }
            if (ready) {
                out.append(n);
                done.insert(n);
                progressed = true;
                break; // si riparte dall'inizio: ordine alfabetico tra i pronti
            }
        }
        if (!progressed) { // ciclo: il primo rimasto
            for (const QString &n : std::as_const(sorted)) {
                if (!done.contains(n)) {
                    out.append(n);
                    done.insert(n);
                    break;
                }
            }
        }
    }
    return out;
}

struct TableEntry {
    ObjectRef ref;
    QString key; // "schema.nome" (PostgreSQL) o "nome"
};

struct SequenceEntry {
    ObjectRef ref;
    QChar dependency; // 'i' identità, 'a' serial, 0 nessuna
    QString table; // tabella proprietaria (qualificata)
    QString tableKey;
    QString column;
    QString lastValue;
    bool isCalled = false;
};

class Dump
{
public:
    Dump(SqlDumper *owner, Connection *c, const SqlDumpOptions &o, const std::atomic_bool *stop)
        : m_owner(owner)
        , m_c(c)
        , m_o(o)
        , m_stop(stop)
        , m_engine(c->engine())
        , m_catalog(Catalog::create(c->engine()))
        // MySQL: il file imposta un SQL_MODE senza NO_BACKSLASH_ESCAPES, quindi
        // i letterali si scrivono sempre con l'escape del backslash.
        , m_values(c->engine())
    {
        m_clock.start();
    }

    bool run(const QString &path, SqlDumpStatus *status, QString *fatal);

private:
    // --- Supporto ---------------------------------------------------------
    bool stopped() const
    {
        return m_stop && m_stop->load();
    }
    bool write(const QString &text)
    {
        if (!m_writer.write(text)) {
            m_fatal = m_writer.errorString();
            return false;
        }
        m_status.bytes = m_writer.bytesWritten();
        return true;
    }
    void log(const QString &text)
    {
        if (m_owner->onLog) {
            m_owner->onLog(text);
        }
    }
    void report(bool force)
    {
        m_status.elapsedMs = m_clock.elapsed();
        if (m_owner->onProgress && (force || m_status.elapsedMs - m_lastReport >= 100)) {
            m_lastReport = m_status.elapsedMs;
            m_owner->onProgress(m_status);
        }
    }
    void objectError(const QString &object, const QString &message)
    {
        ++m_status.errors;
        log(i18n("Error on %1: %2", object, message));
        QString text = message;
        text.replace(QLatin1Char('\n'), QLatin1Char(' '));
        write(QStringLiteral("-- ERROR on %1: %2\n\n").arg(object, text));
    }
    /// Avviso nel registro (tradotto) e testo del commento per il file (in inglese).
    QString warning(const QString &text, const QString &comment)
    {
        ++m_warnings;
        log(i18n("Warning: %1", text));
        return QStringLiteral("-- WARNING: %1\n").arg(comment);
    }
    bool exec(const QString &sql, QueryResult *result, DbError *error)
    {
        return m_c->execute(sql, result, error);
    }
    QString id(const QString &name) const
    {
        return m_c->quoteIdentifier(name);
    }
    /// Nome nel file: qualificato con lo schema solo per PostgreSQL.
    QString fileName(const ObjectRef &ref) const
    {
        return m_engine == Engine::PostgreSQL ? id(ref.schema) + QLatin1Char('.') + id(ref.name) : id(ref.name);
    }
    /// Nome per leggere: qualificato con database (MySQL, SQLite) o schema.
    QString readName(const ObjectRef &ref) const
    {
        return m_engine == Engine::PostgreSQL ? id(ref.schema) + QLatin1Char('.') + id(ref.name) : id(ref.database) + QLatin1Char('.') + id(ref.name);
    }
    QString keyOf(const ObjectRef &ref) const
    {
        return m_engine == Engine::PostgreSQL ? ref.schema + QLatin1Char('.') + ref.name : ref.name;
    }
    static QString terminated(QString sql)
    {
        sql = sql.trimmed();
        return sql + (sql.endsWith(QLatin1Char(';')) ? QStringLiteral("\n") : QStringLiteral(";\n"));
    }
    /// Istruzione MySQL composta (routine, trigger): fra DELIMITER ;; e ;.
    QString compound(QString sql) const
    {
        sql = sql.trimmed();
        if (!isMySql(m_engine)) {
            return terminated(sql);
        }
        if (sql.endsWith(QLatin1Char(';'))) {
            sql.chop(1);
        }
        return QStringLiteral("DELIMITER ;;\n") + sql + QStringLiteral(";;\nDELIMITER ;\n");
    }

    // --- Fasi ---------------------------------------------------------------
    bool prepareSession();
    bool collect();
    bool writeHeader();
    bool writeTypes();
    bool collectSequences();
    bool writeSequences();
    bool writeTable(const TableEntry &table);
    bool writeData(const TableEntry &table);
    bool writePostData();
    bool writeRoutines();
    bool writeViews();
    bool writeTriggers();
    bool writeFooter();
    QHash<QString, QSet<QString>> foreignKeyDependencies();
    bool collectChildTables();
    /// Tutte le tabelle figlie (partizioni o INHERITS) sono nel dump.
    bool childrenIncluded(const QString &key) const;
    QString childTableWarning(const QString &key);

    SqlDumper *m_owner;
    Connection *m_c;
    const SqlDumpOptions &m_o;
    const std::atomic_bool *m_stop;
    const Engine m_engine;
    std::unique_ptr<Catalog> m_catalog;
    SqlDialect m_values;
    SqlFileWriter m_writer;
    SqlDumpStatus m_status;
    QElapsedTimer m_clock;
    qint64 m_lastReport = -1000;
    QString m_fatal;

    bool m_whole = true;
    QStringList m_schemas; // PostgreSQL
    QList<TableEntry> m_tables;
    QHash<QString, QStringList> m_children; // PostgreSQL: figlie dirette, per tabella madre
    QSet<QString> m_partitioned; // PostgreSQL: tabelle madri con PARTITION BY
    QSet<QString> m_tableKeys;
    int m_warnings = 0;
    QList<ObjectRef> m_views;
    QList<ObjectRef> m_routines;
    QList<SequenceEntry> m_sequences;
    QStringList m_postData; // indici, vincoli
    QStringList m_foreignKeys; // PostgreSQL
    QStringList m_triggers;
};

bool Dump::prepareSession()
{
    QueryResult r;
    DbError e;
    if (isMySql(m_engine)) {
        if (!exec(QStringLiteral("USE %1").arg(id(m_o.database)), &r, &e)) {
            m_fatal = e.message;
            return false;
        }
        // I TIMESTAMP si leggono in UTC e il file imposta lo stesso fuso.
        exec(QStringLiteral("SET time_zone = '+00:00'"), &r, &e);
    } else if (m_engine == Engine::PostgreSQL) {
        // Formati di uscita stabili e numeri a virgola mobile senza perdita.
        exec(QStringLiteral("SET datestyle = ISO, YMD; SET intervalstyle = postgres; SET extra_float_digits = 3"), &r, &e);
    }
    return true;
}

bool Dump::collect()
{
    DbError e;
    m_whole = m_o.tables.isEmpty();
    QList<ObjectInfo> objects;
    if (m_engine == Engine::PostgreSQL) {
        m_schemas = m_o.schemas;
        if (m_schemas.isEmpty()) {
            m_schemas = m_catalog->schemas(m_c, &e);
            if (!e.isEmpty()) {
                m_fatal = e.message;
                return false;
            }
        }
        for (const QString &schema : std::as_const(m_schemas)) {
            objects += m_catalog->objects(m_c, m_o.database, schema, &e);
            if (!e.isEmpty()) {
                m_fatal = e.message;
                return false;
            }
        }
    } else {
        objects = m_catalog->objects(m_c, m_o.database, QString(), &e);
        if (!e.isEmpty()) {
            m_fatal = e.message;
            return false;
        }
    }
    const QSet<QString> wanted(m_o.tables.cbegin(), m_o.tables.cend());
    for (const ObjectInfo &info : std::as_const(objects)) {
        const ObjectRef &ref = info.ref;
        switch (ref.kind) {
        case ObjectKind::Table:
            if (m_whole || wanted.contains(ref.name) || wanted.contains(ref.schema + QLatin1Char('.') + ref.name)) {
                m_tables.append({ref, keyOf(ref)});
            }
            break;
        case ObjectKind::View:
        case ObjectKind::MaterializedView:
            if (m_whole && m_o.structure) {
                m_views.append(ref);
            }
            break;
        case ObjectKind::Function:
        case ObjectKind::Procedure:
            if (m_whole && m_o.structure) {
                m_routines.append(ref);
            }
            break;
        default: // indici e trigger arrivano con le tabelle, le sequenze a parte
            break;
        }
    }
    if (!m_whole && m_tables.isEmpty()) {
        m_fatal = i18n("None of the selected tables exists.");
        return false;
    }
    // Ordine di dipendenza per le chiavi esterne.
    const auto deps = foreignKeyDependencies();
    QStringList keys;
    QHash<QString, TableEntry> byKey;
    for (const TableEntry &t : std::as_const(m_tables)) {
        keys.append(t.key);
        byKey.insert(t.key, t);
    }
    m_tables.clear();
    for (const QString &k : dependencyOrder(keys, deps)) {
        m_tables.append(byKey.value(k));
        m_tableKeys.insert(k);
    }
    return collectChildTables();
}

bool Dump::collectChildTables()
{
    if (m_engine != Engine::PostgreSQL) {
        return true;
    }
    QueryResult r;
    DbError e;
    if (!exec(QStringLiteral("SELECT pn.nspname || '.' || p.relname, cn.nspname || '.' || c.relname, p.relkind = 'p' FROM pg_inherits i "
                             "JOIN pg_class p ON p.oid = i.inhparent JOIN pg_namespace pn ON pn.oid = p.relnamespace "
                             "JOIN pg_class c ON c.oid = i.inhrelid JOIN pg_namespace cn ON cn.oid = c.relnamespace "
                             "WHERE p.relkind IN ('r', 'p')"),
              &r,
              &e)) {
        m_fatal = e.message;
        return false;
    }
    for (const auto &row : std::as_const(r.rows)) {
        const QString parent = row.value(0).toString();
        m_children[parent].append(row.value(1).toString());
        if (row.value(2).toString().startsWith(QLatin1Char('t'))) {
            m_partitioned.insert(parent);
        }
    }
    return true;
}

bool Dump::childrenIncluded(const QString &key) const
{
    const QStringList children = m_children.value(key);
    return std::all_of(children.cbegin(), children.cend(), [this](const QString &child) {
        return m_tableKeys.contains(child);
    });
}

QString Dump::childTableWarning(const QString &key)
{
    if (!m_children.contains(key)) {
        return {};
    }
    const bool included = childrenIncluded(key);
    if (m_partitioned.contains(key)) {
        if (included) {
            return warning(i18n("%1 is partitioned: its partitions are written as ordinary tables with their own data, and %1 will be empty.", key),
                           QStringLiteral("%1 is partitioned: its partitions are written as ordinary tables with their own data, and %1 will be empty.").arg(key));
        }
        return warning(i18n("%1 is partitioned and the dump does not include all its partitions: running the file may fail.", key),
                       QStringLiteral("%1 is partitioned and the dump does not include all its partitions: running the file may fail.").arg(key));
    }
    if (included) {
        return warning(i18n("%1 has child tables (INHERITS): they are written as independent tables.", key),
                       QStringLiteral("%1 has child tables (INHERITS): they are written as independent tables.").arg(key));
    }
    return {};
}

QHash<QString, QSet<QString>> Dump::foreignKeyDependencies()
{
    QHash<QString, QSet<QString>> deps;
    QueryResult r;
    DbError e;
    switch (m_engine) {
    case Engine::MySQL:
    case Engine::MariaDB:
        if (exec(QStringLiteral("SELECT TABLE_NAME, REFERENCED_TABLE_NAME FROM information_schema.REFERENTIAL_CONSTRAINTS "
                                "WHERE CONSTRAINT_SCHEMA = %1 AND UNIQUE_CONSTRAINT_SCHEMA = %1")
                     .arg(m_c->quoteLiteral(m_o.database)),
                 &r,
                 &e)) {
            for (const auto &row : std::as_const(r.rows)) {
                deps[row.value(0).toString()].insert(row.value(1).toString());
            }
        }
        break;
    case Engine::PostgreSQL:
        if (exec(QStringLiteral("SELECT cn.nspname || '.' || c.relname, fn.nspname || '.' || f.relname FROM pg_constraint k "
                                "JOIN pg_class c ON c.oid = k.conrelid JOIN pg_namespace cn ON cn.oid = c.relnamespace "
                                "JOIN pg_class f ON f.oid = k.confrelid JOIN pg_namespace fn ON fn.oid = f.relnamespace "
                                "WHERE k.contype = 'f'"),
                 &r,
                 &e)) {
            for (const auto &row : std::as_const(r.rows)) {
                deps[row.value(0).toString()].insert(row.value(1).toString());
            }
        }
        break;
    case Engine::SQLite:
        for (const TableEntry &t : std::as_const(m_tables)) {
            if (exec(QStringLiteral("PRAGMA %1.foreign_key_list(%2)").arg(id(m_o.database), id(t.ref.name)), &r, &e)) {
                for (const auto &row : std::as_const(r.rows)) {
                    deps[t.key].insert(row.value(2).toString());
                }
            }
        }
        break;
    }
    return deps;
}

bool Dump::writeHeader()
{
    QString content;
    if (m_o.structure && m_o.data) {
        content = QStringLiteral("structure and data");
    } else if (m_o.structure) {
        content = QStringLiteral("structure only");
    } else {
        content = QStringLiteral("data only");
    }
    QString scope = m_o.database;
    if (m_engine == Engine::PostgreSQL) {
        scope += QStringLiteral(" (schemas: %1)").arg(m_schemas.join(QStringLiteral(", ")));
    }
    QString header = QStringLiteral("-- SQLNav %1 SQL dump\n").arg(QStringLiteral(SQLNAV_VERSION_STRING));
    header += QStringLiteral("--\n-- Server type:    %1\n").arg(engineDisplayName(m_engine));
    header += QStringLiteral("-- Server version: %1\n").arg(m_c->serverVersion());
    header += QStringLiteral("-- Database:       %1\n").arg(scope);
    if (!m_whole) {
        QStringList names;
        for (const TableEntry &t : std::as_const(m_tables)) {
            names.append(t.key);
        }
        header += QStringLiteral("-- Tables:         %1\n").arg(names.join(QStringLiteral(", ")));
    }
    header += QStringLiteral("-- Content:        %1\n").arg(content);
    header += QStringLiteral("-- Encoding:       UTF-8\n");
    header += QStringLiteral("-- Date:           %1\n\n").arg(QDateTime::currentDateTime().toString(Qt::ISODate));

    switch (m_engine) {
    case Engine::MySQL:
    case Engine::MariaDB:
        header += QStringLiteral(
            "SET NAMES utf8mb4;\n"
            "SET @OLD_FOREIGN_KEY_CHECKS = @@FOREIGN_KEY_CHECKS, FOREIGN_KEY_CHECKS = 0;\n"
            "SET @OLD_UNIQUE_CHECKS = @@UNIQUE_CHECKS, UNIQUE_CHECKS = 0;\n"
            "SET @OLD_SQL_MODE = @@SQL_MODE, SQL_MODE = 'NO_AUTO_VALUE_ON_ZERO';\n"
            "SET @OLD_TIME_ZONE = @@TIME_ZONE, TIME_ZONE = '+00:00';\n\n");
        break;
    case Engine::PostgreSQL:
        header += QStringLiteral(
            "SET client_encoding = 'UTF8';\n"
            "SET standard_conforming_strings = on;\n"
            "SET check_function_bodies = false;\n"
            "SET client_min_messages = warning;\n\n");
        if (m_whole && m_o.structure) {
            for (const QString &schema : std::as_const(m_schemas)) {
                header += QStringLiteral("CREATE SCHEMA IF NOT EXISTS %1;\n").arg(id(schema));
            }
            header += QLatin1Char('\n');
        }
        break;
    case Engine::SQLite:
        header += QStringLiteral("PRAGMA foreign_keys = OFF;\n\n");
        break;
    }
    return write(header);
}

bool Dump::writeFooter()
{
    QString footer;
    switch (m_engine) {
    case Engine::MySQL:
    case Engine::MariaDB:
        footer = QStringLiteral(
            "SET TIME_ZONE = @OLD_TIME_ZONE;\n"
            "SET SQL_MODE = @OLD_SQL_MODE;\n"
            "SET UNIQUE_CHECKS = @OLD_UNIQUE_CHECKS;\n"
            "SET FOREIGN_KEY_CHECKS = @OLD_FOREIGN_KEY_CHECKS;\n");
        break;
    case Engine::PostgreSQL:
        break;
    case Engine::SQLite:
        footer = QStringLiteral("PRAGMA foreign_keys = ON;\n");
        break;
    }
    footer += QStringLiteral("\n-- Dump completed: %1\n").arg(QDateTime::currentDateTime().toString(Qt::ISODate));
    return write(footer);
}

bool Dump::writeTypes()
{
    if (m_engine != Engine::PostgreSQL || !m_whole || !m_o.structure) {
        return true;
    }
    QString out;
    for (const QString &schema : std::as_const(m_schemas)) {
        QueryResult r;
        DbError e;
        const QString notExtension = QStringLiteral("NOT EXISTS (SELECT 1 FROM pg_depend d WHERE d.objid = t.oid AND d.deptype = 'e')");
        if (!exec(QStringLiteral("SELECT t.typname, string_agg(quote_literal(e.enumlabel), ', ' ORDER BY e.enumsortorder) FROM pg_type t "
                                 "JOIN pg_enum e ON e.enumtypid = t.oid JOIN pg_namespace n ON n.oid = t.typnamespace "
                                 "WHERE n.nspname = %1 AND %2 GROUP BY t.typname ORDER BY t.typname")
                      .arg(m_c->quoteLiteral(schema), notExtension),
                  &r,
                  &e)) {
            objectError(schema, e.message);
            continue;
        }
        for (const auto &row : std::as_const(r.rows)) {
            const QString name = id(schema) + QLatin1Char('.') + id(row.value(0).toString());
            if (m_o.dropObjects) {
                out += QStringLiteral("DROP TYPE IF EXISTS %1 CASCADE;\n").arg(name);
            }
            out += QStringLiteral("CREATE TYPE %1 AS ENUM (%2);\n").arg(name, row.value(1).toString());
        }
        if (!exec(QStringLiteral("SELECT t.typname, format_type(t.typbasetype, t.typtypmod), t.typnotnull, t.typdefault, "
                                 "(SELECT string_agg(' CONSTRAINT ' || quote_ident(k.conname) || ' ' || pg_get_constraintdef(k.oid), '' ORDER BY k.conname) "
                                 "FROM pg_constraint k WHERE k.contypid = t.oid) "
                                 "FROM pg_type t JOIN pg_namespace n ON n.oid = t.typnamespace "
                                 "WHERE t.typtype = 'd' AND n.nspname = %1 AND %2 ORDER BY t.typname")
                      .arg(m_c->quoteLiteral(schema), notExtension),
                  &r,
                  &e)) {
            objectError(schema, e.message);
            continue;
        }
        for (const auto &row : std::as_const(r.rows)) {
            const QString name = id(schema) + QLatin1Char('.') + id(row.value(0).toString());
            if (m_o.dropObjects) {
                out += QStringLiteral("DROP DOMAIN IF EXISTS %1 CASCADE;\n").arg(name);
            }
            QString sql = QStringLiteral("CREATE DOMAIN %1 AS %2").arg(name, row.value(1).toString());
            if (!row.value(3).isNull()) {
                sql += QStringLiteral(" DEFAULT ") + row.value(3).toString();
            }
            const QString nn = row.value(2).toString();
            if (nn == QLatin1String("t") || nn == QLatin1String("true") || nn == QLatin1String("1")) {
                sql += QStringLiteral(" NOT NULL");
            }
            sql += row.value(4).toString();
            out += sql + QStringLiteral(";\n");
        }
    }
    if (out.isEmpty()) {
        return true;
    }
    return write(kRule + QStringLiteral("-- Types\n") + kRule + out + QLatin1Char('\n'));
}

bool Dump::collectSequences()
{
    if (m_engine != Engine::PostgreSQL) {
        return true;
    }
    QSet<QString> tableKeys;
    for (const TableEntry &t : std::as_const(m_tables)) {
        tableKeys.insert(t.key);
    }
    for (const QString &schema : std::as_const(m_schemas)) {
        QueryResult r;
        DbError e;
        if (!exec(QStringLiteral("SELECT c.relname, d.deptype, tn.nspname, t.relname, a.attname FROM pg_class c "
                                 "JOIN pg_namespace n ON n.oid = c.relnamespace "
                                 "LEFT JOIN pg_depend d ON d.objid = c.oid AND d.classid = 'pg_class'::regclass "
                                 "AND d.refclassid = 'pg_class'::regclass AND d.deptype IN ('a', 'i') "
                                 "LEFT JOIN pg_class t ON t.oid = d.refobjid LEFT JOIN pg_namespace tn ON tn.oid = t.relnamespace "
                                 "LEFT JOIN pg_attribute a ON a.attrelid = d.refobjid AND a.attnum = d.refobjsubid "
                                 "WHERE c.relkind = 'S' AND n.nspname = %1 ORDER BY c.relname")
                      .arg(m_c->quoteLiteral(schema)),
                  &r,
                  &e)) {
            objectError(schema, e.message);
            continue;
        }
        for (const auto &row : std::as_const(r.rows)) {
            SequenceEntry s;
            s.ref.database = m_o.database;
            s.ref.schema = schema;
            s.ref.kind = ObjectKind::Sequence;
            s.ref.name = row.value(0).toString();
            const QString dep = row.value(1).toString();
            s.dependency = dep.isEmpty() ? QChar() : dep.at(0);
            if (!row.value(3).isNull()) {
                s.table = id(row.value(2).toString()) + QLatin1Char('.') + id(row.value(3).toString());
                s.tableKey = row.value(2).toString() + QLatin1Char('.') + row.value(3).toString();
                s.column = row.value(4).toString();
            }
            // Parziale: solo le sequenze delle tabelle scelte.
            if (!m_whole && !tableKeys.contains(s.tableKey)) {
                continue;
            }
            QueryResult v;
            DbError ve;
            if (exec(QStringLiteral("SELECT last_value, is_called FROM %1.%2").arg(id(schema), id(s.ref.name)), &v, &ve) && !v.rows.isEmpty()) {
                s.lastValue = v.rows.first().value(0).toString();
                const QString called = v.rows.first().value(1).toString();
                s.isCalled = called == QLatin1String("t") || called == QLatin1String("true") || called == QLatin1String("1");
            }
            m_sequences.append(s);
        }
    }
    return true;
}

bool Dump::writeSequences()
{
    if (!m_o.structure) {
        return true;
    }
    QString out;
    for (const SequenceEntry &s : std::as_const(m_sequences)) {
        if (s.dependency == QLatin1Char('i')) {
            continue; // la crea la colonna IDENTITY
        }
        DbError e;
        const QString ddl = m_catalog->ddl(m_c, s.ref, &e);
        if (!e.isEmpty()) {
            objectError(s.ref.schema + QLatin1Char('.') + s.ref.name, e.message);
            continue;
        }
        if (m_o.dropObjects) {
            out += QStringLiteral("DROP SEQUENCE IF EXISTS %1.%2 CASCADE;\n").arg(id(s.ref.schema), id(s.ref.name));
        }
        out += terminated(ddl);
    }
    if (out.isEmpty()) {
        return true;
    }
    return write(kRule + QStringLiteral("-- Sequences\n") + kRule + out + QLatin1Char('\n'));
}

bool Dump::writeTable(const TableEntry &table)
{
    m_status.currentObject = table.key;
    log(i18n("Table %1: structure", table.key));
    report(true);
    DbError e;
    const QString ddl = m_catalog->ddl(m_c, table.ref, &e);
    if (!e.isEmpty() || ddl.isEmpty()) {
        objectError(table.key, e.isEmpty() ? i18n("empty definition") : e.message);
        return !stopped() && m_fatal.isEmpty();
    }
    QString create;
    for (const SqlStatement &st : splitSql(ddl, m_engine)) {
        QString sql = st.text;
        if (isMySql(m_engine)) {
            sql = stripDefiner(sql);
        }
        if (isCreateTable(sql) && create.isEmpty()) {
            if (m_engine == Engine::PostgreSQL) {
                sql = moveForeignKeys(sql, fileName(table.ref), &m_foreignKeys);
            }
            create += terminated(sql);
        } else if (isComment(sql)) {
            create += terminated(sql);
        } else if (isTriggerStatement(sql)) {
            m_triggers.append(compound(sql));
        } else {
            m_postData.append(terminated(sql));
        }
    }
    QString out = kRule + QStringLiteral("-- Table structure for %1\n").arg(table.key) + kRule + childTableWarning(table.key);
    if (m_o.dropObjects) {
        out += QStringLiteral("DROP TABLE IF EXISTS %1%2;\n").arg(fileName(table.ref), m_engine == Engine::PostgreSQL ? QStringLiteral(" CASCADE") : QString());
    }
    out += create + QLatin1Char('\n');
    return write(out);
}

bool Dump::writeData(const TableEntry &table)
{
    m_status.currentObject = table.key;
    log(i18n("Table %1: data", table.key));
    report(true);
    DbError e;
    const QList<ColumnInfo> columns = m_catalog->columns(m_c, table.ref, &e);
    if (!e.isEmpty()) {
        objectError(table.key, e.message);
        return !stopped() && m_fatal.isEmpty();
    }
    QStringList names;
    bool overriding = false;
    for (const ColumnInfo &col : columns) {
        if (isGeneratedColumn(col)) {
            continue;
        }
        if (col.extra.contains(QLatin1String("GENERATED ALWAYS AS IDENTITY"), Qt::CaseInsensitive)) {
            overriding = true;
        }
        names.append(id(col.name));
    }
    if (names.isEmpty()) {
        return true;
    }
    const QString columnList = names.join(QStringLiteral(", "));
    const QString insertHead = QStringLiteral("INSERT INTO %1 (%2)%3 VALUES\n")
                                   .arg(fileName(table.ref), columnList, overriding ? QStringLiteral(" OVERRIDING SYSTEM VALUE") : QString());
    const int perInsert = qMax(1, m_o.rowsPerInsert);
    const qint64 maxBytes = qMax<qint64>(1024, m_o.maxInsertBytes);

    QString statement; // INSERT in costruzione
    int rowsInStatement = 0;
    qint64 tableRows = 0;
    bool writeOk = true;
    bool begun = false;
    auto flush = [&]() {
        if (rowsInStatement == 0) {
            return true;
        }
        statement += QStringLiteral(";\n");
        const bool ok = write(statement);
        statement.clear();
        rowsInStatement = 0;
        return ok;
    };
    // PostgreSQL: una tabella madre restituisce anche le righe delle figlie. Se
    // le figlie sono nel dump con i loro dati, qui si leggono solo le sue.
    const bool only = m_children.contains(table.key) && childrenIncluded(table.key);
    const QString select = QStringLiteral("SELECT %1 FROM %2%3").arg(columnList, only ? QStringLiteral("ONLY ") : QString(), readName(table.ref));
    DbError queryError;
    const bool ok = m_c->query(
        select,
        1000,
        [&](const QList<ColumnMeta> &, QList<QVariantList> &&rows) {
            for (const QVariantList &row : rows) {
                if (!begun) {
                    begun = true;
                    if (!write(kRule + QStringLiteral("-- Records of %1\n").arg(table.key) + kRule + QStringLiteral("BEGIN;\n"))) {
                        writeOk = false;
                        return false;
                    }
                }
                QString values = QStringLiteral("(");
                for (int i = 0; i < row.size(); ++i) {
                    if (i > 0) {
                        values += QStringLiteral(", ");
                    }
                    values += m_values.literal(row.at(i));
                }
                values += QLatin1Char(')');
                if (rowsInStatement == 0) {
                    statement = insertHead;
                } else {
                    statement += QStringLiteral(",\n");
                }
                statement += values;
                ++rowsInStatement;
                ++tableRows;
                ++m_status.rows;
                if (rowsInStatement >= perInsert || statement.size() >= maxBytes) {
                    if (!flush()) {
                        writeOk = false;
                        return false;
                    }
                }
            }
            report(false);
            return !stopped();
        },
        &queryError);
    if (!writeOk) {
        return false;
    }
    if (!ok) {
        m_fatal = i18n("Cannot read the data of %1: %2", table.key, queryError.message);
        return false;
    }
    if (stopped()) {
        return false;
    }
    if (!flush()) {
        return false;
    }
    if (begun && !write(QStringLiteral("COMMIT;\n\n"))) {
        return false;
    }
    log(i18np("Table %2: %1 record", "Table %2: %1 records", tableRows, table.key));
    return true;
}

bool Dump::writePostData()
{
    QString out;
    if (m_o.structure) {
        for (const QString &sql : std::as_const(m_postData)) {
            out += sql;
        }
        for (const QString &sql : std::as_const(m_foreignKeys)) {
            out += sql;
        }
        for (const SequenceEntry &s : std::as_const(m_sequences)) {
            if (s.dependency == QLatin1Char('a') && !s.table.isEmpty()) {
                out += QStringLiteral("ALTER SEQUENCE %1.%2 OWNED BY %3.%4;\n").arg(id(s.ref.schema), id(s.ref.name), s.table, id(s.column));
            }
        }
    }
    if (!out.isEmpty()) {
        if (!write(kRule + QStringLiteral("-- Indexes and constraints\n") + kRule + out + QLatin1Char('\n'))) {
            return false;
        }
    }
    // Valori delle sequenze, dopo i dati.
    QString seq;
    for (const SequenceEntry &s : std::as_const(m_sequences)) {
        if (s.lastValue.isEmpty() || (!m_o.data && !s.dependency.isNull())) {
            continue;
        }
        const QString called = s.isCalled ? QStringLiteral("true") : QStringLiteral("false");
        if (s.dependency == QLatin1Char('i')) {
            seq += QStringLiteral("SELECT pg_catalog.setval(pg_catalog.pg_get_serial_sequence(%1, %2), %3, %4);\n")
                       .arg(m_c->quoteLiteral(s.table), m_c->quoteLiteral(s.column), s.lastValue, called);
        } else {
            seq += QStringLiteral("SELECT pg_catalog.setval(%1, %2, %3);\n").arg(m_c->quoteLiteral(id(s.ref.schema) + QLatin1Char('.') + id(s.ref.name)), s.lastValue, called);
        }
    }
    if (!seq.isEmpty()) {
        return write(kRule + QStringLiteral("-- Sequence values\n") + kRule + seq + QLatin1Char('\n'));
    }
    return true;
}

bool Dump::writeRoutines()
{
    std::sort(m_routines.begin(), m_routines.end(), [](const ObjectRef &a, const ObjectRef &b) {
        return std::tie(a.schema, a.name, a.arguments) < std::tie(b.schema, b.name, b.arguments);
    });
    for (const ObjectRef &ref : std::as_const(m_routines)) {
        if (stopped()) {
            return false;
        }
        const QString key = keyOf(ref);
        m_status.currentObject = key;
        log(i18n("Routine %1", ref.displayName()));
        DbError e;
        QString ddl = m_catalog->ddl(m_c, ref, &e);
        if (!e.isEmpty() || ddl.isEmpty()) {
            objectError(ref.displayName(), e.isEmpty() ? i18n("empty definition") : e.message);
            ++m_status.objectsDone;
            continue;
        }
        const bool procedure = ref.kind == ObjectKind::Procedure;
        QString out = kRule + QStringLiteral("-- %1 %2\n").arg(procedure ? QStringLiteral("Procedure") : QStringLiteral("Function"), ref.displayName()) + kRule;
        if (isMySql(m_engine)) {
            ddl = stripDefiner(ddl);
            if (m_o.dropObjects) {
                out += QStringLiteral("DROP %1 IF EXISTS %2;\n").arg(procedure ? QStringLiteral("PROCEDURE") : QStringLiteral("FUNCTION"), id(ref.name));
            }
        }
        out += compound(ddl) + QLatin1Char('\n');
        if (!write(out)) {
            return false;
        }
        ++m_status.objectsDone;
        report(true);
    }
    return true;
}

bool Dump::writeViews()
{
    // DDL di tutte le viste, poi l'ordine di dipendenza (una vista che ne usa
    // un'altra viene dopo).
    QHash<QString, QString> ddls;
    QHash<QString, ObjectRef> refs;
    QStringList keys;
    for (const ObjectRef &ref : std::as_const(m_views)) {
        const QString key = keyOf(ref);
        DbError e;
        QString ddl = m_catalog->ddl(m_c, ref, &e);
        if (!e.isEmpty() || ddl.isEmpty()) {
            objectError(key, e.isEmpty() ? i18n("empty definition") : e.message);
            ++m_status.objectsDone;
            continue;
        }
        if (isMySql(m_engine)) {
            ddl = stripDefiner(ddl);
        }
        ddls.insert(key, ddl);
        refs.insert(key, ref);
        keys.append(key);
    }
    QHash<QString, QSet<QString>> deps;
    for (const QString &a : std::as_const(keys)) {
        const QString &text = ddls[a];
        for (const QString &b : std::as_const(keys)) {
            if (a == b) {
                continue;
            }
            const ObjectRef &rb = refs[b];
            const QString quoted = id(rb.name);
            bool uses = text.contains(fileName(rb)) || text.contains(QLatin1Char('.') + quoted);
            if (!uses) {
                // Nome non quotato come parola intera.
                const QRegularExpression word(QStringLiteral("(?<![\\w\"`.])%1(?![\\w\"`])").arg(QRegularExpression::escape(rb.name)));
                uses = word.match(text).hasMatch();
            }
            if (uses) {
                deps[a].insert(b);
            }
        }
    }
    for (const QString &key : dependencyOrder(keys, deps)) {
        if (stopped()) {
            return false;
        }
        const ObjectRef &ref = refs[key];
        m_status.currentObject = key;
        log(i18n("View %1", key));
        const bool materialized = ref.kind == ObjectKind::MaterializedView;
        QString out = kRule + QStringLiteral("-- %1 structure for %2\n").arg(materialized ? QStringLiteral("Materialized view") : QStringLiteral("View"), key) + kRule;
        if (m_o.dropObjects) {
            out += QStringLiteral("DROP %1 IF EXISTS %2%3;\n")
                       .arg(materialized ? QStringLiteral("MATERIALIZED VIEW") : QStringLiteral("VIEW"),
                            fileName(ref),
                            m_engine == Engine::PostgreSQL ? QStringLiteral(" CASCADE") : QString());
        }
        for (const SqlStatement &st : splitSql(ddls[key], m_engine)) {
            out += terminated(st.text);
        }
        if (!write(out + QLatin1Char('\n'))) {
            return false;
        }
        ++m_status.objectsDone;
        report(true);
    }
    return true;
}

bool Dump::writeTriggers()
{
    if (!m_o.structure || m_triggers.isEmpty()) {
        return true;
    }
    QString out = kRule + QStringLiteral("-- Triggers\n") + kRule;
    for (const QString &sql : std::as_const(m_triggers)) {
        out += sql;
    }
    return write(out + QLatin1Char('\n'));
}

bool Dump::run(const QString &path, SqlDumpStatus *status, QString *fatal)
{
    auto finish = [&](bool ok) {
        m_status.elapsedMs = m_clock.elapsed();
        if (!ok && m_fatal.isEmpty() && stopped()) {
            m_fatal = i18n("Interrupted by the user.");
        }
        if (ok) {
            QString error;
            if (!m_writer.commit(&error)) {
                m_fatal = error;
                ok = false;
            }
        } else {
            m_writer.discard();
        }
        m_status.bytes = m_writer.bytesWritten();
        report(true);
        if (status) {
            *status = m_status;
        }
        if (fatal) {
            *fatal = m_fatal;
        }
        return ok;
    };
    if (!m_o.structure && !m_o.data) {
        m_fatal = i18n("Nothing to dump: choose structure, data or both.");
        return finish(false);
    }
    if (!prepareSession() || !collect() || !collectSequences()) {
        return finish(false);
    }
    m_status.objectsTotal = int(m_tables.size() + m_views.size() + m_routines.size());
    report(true);
    if (!m_writer.open(path, &m_fatal)) {
        return finish(false);
    }
    if (!writeHeader() || !writeTypes() || !writeSequences()) {
        return finish(false);
    }
    if (m_o.structure) {
        for (const TableEntry &t : std::as_const(m_tables)) {
            if (stopped() || !writeTable(t)) {
                return finish(false);
            }
        }
    }
    for (const TableEntry &t : std::as_const(m_tables)) {
        if (stopped()) {
            return finish(false);
        }
        if (m_o.data && !writeData(t)) {
            return finish(false);
        }
        ++m_status.objectsDone;
        report(true);
    }
    if (!writePostData() || !writeRoutines() || !writeViews() || !writeTriggers() || !writeFooter()) {
        return finish(false);
    }
    if (m_warnings > 0) {
        log(i18np("%1 warning: check the log before using the file.", "%1 warnings: check the log before using the file.", m_warnings));
    }
    log(m_status.errors == 0 ? i18n("Finished successfully.") : i18np("Finished with %1 error.", "Finished with %1 errors.", m_status.errors));
    return finish(!stopped());
}

} // namespace

bool SqlDumper::run(Connection *connection, const SqlDumpOptions &options, const QString &path, const std::atomic_bool *stop, SqlDumpStatus *status, QString *fatal)
{
    if (!connection || !connection->isOpen()) {
        if (fatal) {
            *fatal = i18n("The connection is not open.");
        }
        return false;
    }
    Dump dump(this, connection, options, stop);
    return dump.run(path, status, fatal);
}

QString SqlDumper::suggestedFileName(const QString &database, const QStringList &tables, bool gzip)
{
    QString base = database.isEmpty() ? QStringLiteral("dump") : database;
    if (tables.size() == 1) {
        base += QLatin1Char('.') + tables.first();
    }
    static const QRegularExpression unsafe(QStringLiteral("[/\\\\:*?\"<>|]"));
    base.replace(unsafe, QStringLiteral("_"));
    return base + (gzip ? QStringLiteral(".sql.gz") : QStringLiteral(".sql"));
}

} // namespace SQLNav::Core
