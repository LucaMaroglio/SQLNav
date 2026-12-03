// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

// Lettura del progetto di una tabella esistente: information_schema (MySQL),
// cataloghi pg_* (PostgreSQL), PRAGMA e testo del CREATE TABLE (SQLite).

#include "core/design/tabledesign.h"
#include "core/design/tabledesign_p.h"

#include "core/catalog/catalog.h"
#include "core/sql/sqlscript.h"

#include <KLocalizedString>

#include <QMap>
#include <QRegularExpression>

namespace SQLNav::Core
{

namespace
{

bool run(Connection *c, const QString &sql, QueryResult *r, DbError *error)
{
    DbError e;
    if (!c->execute(sql, r, &e)) {
        if (error) {
            *error = e;
        }
        return false;
    }
    return true;
}

/// true se la colonna esiste nella vista di information_schema: i server più
/// vecchi (MySQL < 5.7, < 8.0.13; MariaDB < 10.2) non hanno tutte le colonne.
bool hasInfoColumn(Connection *c, const QString &view, const QString &column)
{
    QueryResult r;
    DbError e;
    return c->execute(QStringLiteral("SELECT %1 FROM information_schema.%2 WHERE 1 = 0").arg(column, view), &r, &e);
}

bool pgTrue(const QVariant &v)
{
    const QString s = v.toString();
    return s == QLatin1String("t") || s == QLatin1String("true") || s == QLatin1String("1");
}

QStringList lines(const QVariant &v)
{
    const QString s = v.toString();
    return s.isEmpty() ? QStringList() : s.split(QLatin1Char('\n'));
}

/// Toglie una coppia di parentesi che racchiude tutta l'espressione.
QString stripOuterParens(QString e)
{
    e = e.trimmed();
    while (e.startsWith(QLatin1Char('(')) && e.endsWith(QLatin1Char(')'))) {
        int depth = 0;
        bool encloses = true;
        for (int i = 0; i < e.size(); ++i) {
            if (e.at(i) == QLatin1Char('(')) {
                ++depth;
            } else if (e.at(i) == QLatin1Char(')')) {
                --depth;
                if (depth == 0 && i < e.size() - 1) {
                    encloses = false;
                    break;
                }
            }
        }
        if (!encloses) {
            break;
        }
        e = e.mid(1, e.size() - 2).trimmed();
    }
    return e;
}

QString pgAction(const QString &code)
{
    switch (code.isEmpty() ? 'a' : code.at(0).toLatin1()) {
    case 'r':
        return QStringLiteral("RESTRICT");
    case 'c':
        return QStringLiteral("CASCADE");
    case 'n':
        return QStringLiteral("SET NULL");
    case 'd':
        return QStringLiteral("SET DEFAULT");
    default:
        return QString(); // NO ACTION (predefinito)
    }
}

/// MySQL/MariaDB: in InnoDB RESTRICT e NO ACTION sono la stessa regola (quella
/// predefinita); MariaDB la riporta come RESTRICT, MySQL come NO ACTION.
QString normalizeAction(const QString &rule)
{
    const QString r = rule.trimmed().toUpper();
    return r == QLatin1String("NO ACTION") || r == QLatin1String("RESTRICT") ? QString() : r;
}

// --- MySQL / MariaDB -----------------------------------------------------------

bool loadMySql(Connection *c, TableDesign *d, DbError *error)
{
    const bool maria = d->engine == Engine::MariaDB;
    const QString db = c->quoteLiteral(d->database);
    const QString table = c->quoteLiteral(d->name);
    QueryResult r;
    if (!run(c,
             QStringLiteral("SELECT ENGINE, TABLE_COLLATION, TABLE_COMMENT, AUTO_INCREMENT FROM information_schema.TABLES "
                            "WHERE TABLE_SCHEMA = %1 AND TABLE_NAME = %2 AND TABLE_TYPE = 'BASE TABLE'")
                 .arg(db, table),
             &r,
             error)) {
        return false;
    }
    if (r.rows.isEmpty()) {
        if (error) {
            error->message = i18n("Table %1 not found.", d->name);
        }
        return false;
    }
    d->mysqlEngine = r.rows.first().value(0).toString();
    d->collation = r.rows.first().value(1).toString();
    d->comment = r.rows.first().value(2).toString();
    d->autoIncrementValue = r.rows.first().value(3).toString();

    // Colonne generate: MySQL 5.7+, MariaDB 10.2+.
    const QString generation = hasInfoColumn(c, QStringLiteral("COLUMNS"), QStringLiteral("GENERATION_EXPRESSION"))
        ? QStringLiteral("GENERATION_EXPRESSION")
        : QStringLiteral("''");
    if (!run(c,
             QStringLiteral("SELECT COLUMN_NAME, COLUMN_TYPE, IS_NULLABLE, COLUMN_DEFAULT, EXTRA, COLLATION_NAME, COLUMN_COMMENT, "
                            "%3, DATA_TYPE FROM information_schema.COLUMNS "
                            "WHERE TABLE_SCHEMA = %1 AND TABLE_NAME = %2 ORDER BY ORDINAL_POSITION")
                 .arg(db, table, generation),
             &r,
             error)) {
        return false;
    }
    static const QStringList numericTypes{QStringLiteral("tinyint"),
                                          QStringLiteral("smallint"),
                                          QStringLiteral("mediumint"),
                                          QStringLiteral("int"),
                                          QStringLiteral("integer"),
                                          QStringLiteral("bigint"),
                                          QStringLiteral("decimal"),
                                          QStringLiteral("numeric"),
                                          QStringLiteral("float"),
                                          QStringLiteral("double"),
                                          QStringLiteral("real")};
    for (const auto &row : std::as_const(r.rows)) {
        DesignColumn col;
        col.name = col.originalName = row.value(0).toString();
        col.type = row.value(1).toString();
        // MariaDB (e MySQL 5) riportano la larghezza di visualizzazione degli
        // interi, che non cambia i valori: conta solo con ZEROFILL.
        static const QRegularExpression intWidth(QStringLiteral("^(tinyint|smallint|mediumint|int|bigint)\\(\\d+\\)"));
        if (!col.type.contains(QLatin1String("zerofill"))) {
            col.type.replace(intWidth, QStringLiteral("\\1"));
        }
        col.notNull = row.value(2).toString() != QLatin1String("YES");
        const QString extra = row.value(4).toString();
        const QString extraLower = extra.toLower();
        const QVariant def = row.value(3);
        if (!def.isNull()) {
            const QString v = def.toString();
            if (maria) {
                // MariaDB: già un'espressione SQL; "NULL" = nessun default.
                if (v != QLatin1String("NULL")) {
                    col.defaultValue = v;
                }
            } else if (extraLower.contains(QLatin1String("default_generated"))) {
                const QString upper = v.toUpper();
                col.defaultValue = upper.startsWith(QLatin1String("CURRENT_TIMESTAMP")) || upper.startsWith(QLatin1String("NOW(")) ? v : QLatin1Char('(') + v + QLatin1Char(')');
            } else if (numericTypes.contains(row.value(8).toString().toLower())) {
                col.defaultValue = v;
            } else if (v.toUpper().startsWith(QLatin1String("CURRENT_TIMESTAMP"))
                       && QStringList{QStringLiteral("timestamp"), QStringLiteral("datetime")}.contains(row.value(8).toString().toLower())) {
                // MySQL 5.x: CURRENT_TIMESTAMP senza DEFAULT_GENERATED in EXTRA.
                col.defaultValue = v;
            } else {
                col.defaultValue = c->quoteLiteral(v);
            }
        }
        col.autoIncrement = extraLower.contains(QLatin1String("auto_increment"));
        if (const qsizetype on = extraLower.indexOf(QLatin1String("on update ")); on >= 0) {
            col.onUpdate = extra.mid(on + 10).trimmed();
        }
        if (extraLower.contains(QLatin1String(" generated"))) {
            col.generated = row.value(7).toString();
            col.generatedStored = !extraLower.contains(QLatin1String("virtual"));
        }
        const QString collation = row.value(5).toString();
        if (!collation.isEmpty() && collation != d->collation) {
            col.collation = collation;
        }
        col.comment = row.value(6).toString();
        d->columns.append(col);
    }

    // Indici e chiave primaria. Indici funzionali: MySQL 8.0.13+.
    const bool expressionIndexes = !maria && hasInfoColumn(c, QStringLiteral("STATISTICS"), QStringLiteral("EXPRESSION"));
    if (!run(c,
             QStringLiteral("SELECT INDEX_NAME, NON_UNIQUE, COLUMN_NAME, SUB_PART, INDEX_TYPE%3 FROM information_schema.STATISTICS "
                            "WHERE TABLE_SCHEMA = %1 AND TABLE_NAME = %2 ORDER BY INDEX_NAME = 'PRIMARY' DESC, INDEX_NAME, SEQ_IN_INDEX")
                 .arg(db, table, expressionIndexes ? QStringLiteral(", EXPRESSION") : QString()),
             &r,
             error)) {
        return false;
    }
    QMap<QString, int> indexPos;
    for (const auto &row : std::as_const(r.rows)) {
        const QString name = row.value(0).toString();
        QString column = row.value(2).toString();
        if (column.isEmpty() && expressionIndexes) {
            column = QLatin1Char('(') + row.value(5).toString() + QLatin1Char(')'); // indice funzionale
        } else if (!row.value(3).isNull()) {
            column = c->quoteIdentifier(column) + QLatin1Char('(') + row.value(3).toString() + QLatin1Char(')');
        }
        if (name == QLatin1String("PRIMARY")) {
            d->primaryKey.append(column);
            continue;
        }
        if (!indexPos.contains(name)) {
            DesignIndex idx;
            idx.name = idx.originalName = name;
            idx.unique = row.value(1).toString() == QLatin1String("0");
            const QString type = row.value(4).toString().toUpper();
            idx.method = type == QLatin1String("BTREE") ? QString() : type;
            indexPos.insert(name, int(d->indexes.size()));
            d->indexes.append(idx);
        }
        d->indexes[indexPos.value(name)].columns.append(column);
    }

    // Chiavi esterne.
    if (!run(c,
             QStringLiteral("SELECT k.CONSTRAINT_NAME, k.COLUMN_NAME, k.REFERENCED_TABLE_SCHEMA, k.REFERENCED_TABLE_NAME, k.REFERENCED_COLUMN_NAME, "
                            "rc.UPDATE_RULE, rc.DELETE_RULE FROM information_schema.KEY_COLUMN_USAGE k "
                            "JOIN information_schema.REFERENTIAL_CONSTRAINTS rc ON rc.CONSTRAINT_SCHEMA = k.CONSTRAINT_SCHEMA "
                            "AND rc.CONSTRAINT_NAME = k.CONSTRAINT_NAME AND rc.TABLE_NAME = k.TABLE_NAME "
                            "WHERE k.TABLE_SCHEMA = %1 AND k.TABLE_NAME = %2 AND k.REFERENCED_TABLE_NAME IS NOT NULL "
                            "ORDER BY k.CONSTRAINT_NAME, k.ORDINAL_POSITION")
                 .arg(db, table),
             &r,
             error)) {
        return false;
    }
    QMap<QString, int> fkPos;
    for (const auto &row : std::as_const(r.rows)) {
        const QString name = row.value(0).toString();
        if (!fkPos.contains(name)) {
            DesignForeignKey fk;
            fk.name = fk.originalName = name;
            const QString refSchema = row.value(2).toString();
            fk.refSchema = refSchema == d->database ? QString() : refSchema;
            fk.refTable = row.value(3).toString();
            fk.onUpdate = normalizeAction(row.value(5).toString());
            fk.onDelete = normalizeAction(row.value(6).toString());
            fkPos.insert(name, int(d->foreignKeys.size()));
            d->foreignKeys.append(fk);
        }
        DesignForeignKey &fk = d->foreignKeys[fkPos.value(name)];
        fk.columns.append(row.value(1).toString());
        fk.refColumns.append(row.value(4).toString());
    }

    // Vincoli CHECK.
    const QString checkSql = maria ? QStringLiteral("SELECT CONSTRAINT_NAME, CHECK_CLAUSE, LEVEL FROM information_schema.CHECK_CONSTRAINTS "
                                                    "WHERE CONSTRAINT_SCHEMA = %1 AND TABLE_NAME = %2 ORDER BY CONSTRAINT_NAME")
                                   : QStringLiteral("SELECT cc.CONSTRAINT_NAME, cc.CHECK_CLAUSE, 'Table' FROM information_schema.TABLE_CONSTRAINTS tc "
                                                    "JOIN information_schema.CHECK_CONSTRAINTS cc ON cc.CONSTRAINT_SCHEMA = tc.CONSTRAINT_SCHEMA "
                                                    "AND cc.CONSTRAINT_NAME = tc.CONSTRAINT_NAME "
                                                    "WHERE tc.TABLE_SCHEMA = %1 AND tc.TABLE_NAME = %2 AND tc.CONSTRAINT_TYPE = 'CHECK' "
                                                    "ORDER BY cc.CONSTRAINT_NAME");
    DbError checkError;
    if (run(c, checkSql.arg(db, table), &r, &checkError)) { // assente nei server più vecchi
        for (const auto &row : std::as_const(r.rows)) {
            const QString name = row.value(0).toString();
            const QString clause = stripOuterParens(row.value(1).toString());
            if (row.value(2).toString() == QLatin1String("Column")) {
                // MariaDB: il tipo JSON è longtext con CHECK (json_valid(col)).
                bool json = false;
                for (DesignColumn &col : d->columns) {
                    if (col.name == name && clause == QStringLiteral("json_valid(%1)").arg(c->quoteIdentifier(name)) && col.type == QLatin1String("longtext")) {
                        col.type = QStringLiteral("json");
                        json = true;
                    }
                }
                if (json) {
                    continue;
                }
            }
            DesignCheck check;
            check.name = check.originalName = name;
            check.expression = clause;
            d->checks.append(check);
        }
    }

    // Trigger: definizione dal catalogo.
    if (!run(c,
             QStringLiteral("SELECT TRIGGER_NAME FROM information_schema.TRIGGERS WHERE EVENT_OBJECT_SCHEMA = %1 AND EVENT_OBJECT_TABLE = %2 "
                            "ORDER BY ACTION_TIMING, EVENT_MANIPULATION, ACTION_ORDER")
                 .arg(db, table),
             &r,
             error)) {
        return false;
    }
    auto catalog = Catalog::create(d->engine);
    for (const auto &row : std::as_const(r.rows)) {
        ObjectRef ref;
        ref.database = d->database;
        ref.kind = ObjectKind::Trigger;
        ref.name = row.value(0).toString();
        ref.table = d->name;
        DesignTrigger t;
        t.name = t.originalName = ref.name;
        DbError e;
        t.definition = catalog->ddl(c, ref, &e).trimmed();
        if (t.definition.endsWith(QLatin1Char(';'))) {
            t.definition.chop(1);
        }
        d->triggers.append(t);
    }
    return true;
}

// --- PostgreSQL -------------------------------------------------------------------

bool loadPostgres(Connection *c, TableDesign *d, DbError *error)
{
    QueryResult r;
    if (!run(c,
             QStringLiteral("SELECT c.oid, obj_description(c.oid, 'pg_class') FROM pg_class c JOIN pg_namespace n ON n.oid = c.relnamespace "
                            "WHERE n.nspname = %1 AND c.relname = %2 AND c.relkind IN ('r', 'p')")
                 .arg(c->quoteLiteral(d->schema), c->quoteLiteral(d->name)),
             &r,
             error)) {
        return false;
    }
    if (r.rows.isEmpty()) {
        if (error) {
            error->message = i18n("Table %1 not found.", d->name);
        }
        return false;
    }
    const QString oid = r.rows.first().value(0).toString();
    d->comment = r.rows.first().value(1).toString();

    if (!run(c,
             QStringLiteral("SELECT a.attname, format_type(a.atttypid, a.atttypmod), a.attnotnull, pg_get_expr(ad.adbin, ad.adrelid), "
                            "a.attidentity, a.attgenerated, co.collname, col_description(a.attrelid, a.attnum) "
                            "FROM pg_attribute a JOIN pg_type t ON t.oid = a.atttypid "
                            "LEFT JOIN pg_attrdef ad ON ad.adrelid = a.attrelid AND ad.adnum = a.attnum "
                            "LEFT JOIN pg_collation co ON co.oid = a.attcollation AND a.attcollation <> t.typcollation "
                            "WHERE a.attrelid = %1 AND a.attnum > 0 AND NOT a.attisdropped ORDER BY a.attnum")
                 .arg(oid),
             &r,
             error)) {
        return false;
    }
    for (const auto &row : std::as_const(r.rows)) {
        DesignColumn col;
        col.name = col.originalName = row.value(0).toString();
        col.type = row.value(1).toString();
        col.notNull = pgTrue(row.value(2));
        const QString expr = row.value(3).toString();
        const QString identity = row.value(4).toString();
        const QString generated = row.value(5).toString();
        if (!generated.isEmpty()) {
            col.generated = expr;
            col.generatedStored = generated == QLatin1String("s");
        } else {
            col.defaultValue = expr;
            // 'testo'::character varying su una colonna varchar(50): il cast
            // al tipo della colonna lo aggiunge il server, non chi scrive.
            static const QRegularExpression castLiteral(QStringLiteral("^('(?:[^']|'')*')::(.+)$"), QRegularExpression::DotMatchesEverythingOption);
            if (const auto m = castLiteral.match(expr); m.hasMatch()) {
                const QString cast = m.captured(2);
                if (col.type == cast || col.type.startsWith(cast + QLatin1Char('('))) {
                    col.defaultValue = m.captured(1);
                }
            }
        }
        if (!identity.isEmpty()) {
            col.autoIncrement = true;
            col.identityAlways = identity == QLatin1String("a");
            col.notNull = false; // implicito nell'identità
        }
        col.collation = row.value(6).toString();
        col.comment = row.value(7).toString();
        d->columns.append(col);
    }

    // Vincoli: chiave primaria, UNIQUE, CHECK, chiavi esterne.
    const QString keyNames = QStringLiteral(
        "array_to_string(ARRAY(SELECT a.attname FROM unnest(%1) WITH ORDINALITY u(n, o) "
        "JOIN pg_attribute a ON a.attrelid = %2 AND a.attnum = u.n ORDER BY u.o), E'\\n')");
    if (!run(c,
             QStringLiteral("SELECT k.conname, k.contype, pg_get_constraintdef(k.oid, true), %1, %2, fn.nspname, f.relname, k.confupdtype, k.confdeltype "
                            "FROM pg_constraint k LEFT JOIN pg_class f ON f.oid = k.confrelid LEFT JOIN pg_namespace fn ON fn.oid = f.relnamespace "
                            "WHERE k.conrelid = %3 AND k.contype IN ('p', 'u', 'c', 'f') ORDER BY k.conname")
                 .arg(keyNames.arg(QStringLiteral("k.conkey"), QStringLiteral("k.conrelid")), keyNames.arg(QStringLiteral("k.confkey"), QStringLiteral("k.confrelid")), oid),
             &r,
             error)) {
        return false;
    }
    for (const auto &row : std::as_const(r.rows)) {
        const QString name = row.value(0).toString();
        const QString type = row.value(1).toString();
        if (type == QLatin1String("p")) {
            d->primaryKeyName = name;
            d->primaryKey = lines(row.value(3));
        } else if (type == QLatin1String("u")) {
            DesignIndex idx;
            idx.name = idx.originalName = name;
            idx.columns = lines(row.value(3));
            idx.unique = true;
            idx.constraint = true;
            d->indexes.append(idx);
        } else if (type == QLatin1String("c")) {
            QString def = row.value(2).toString();
            def.remove(QRegularExpression(QStringLiteral("\\s+NOT VALID$")));
            if (def.startsWith(QLatin1String("CHECK "))) {
                def = def.mid(6);
            }
            DesignCheck check;
            check.name = check.originalName = name;
            check.expression = stripOuterParens(def);
            d->checks.append(check);
        } else if (type == QLatin1String("f")) {
            DesignForeignKey fk;
            fk.name = fk.originalName = name;
            fk.columns = lines(row.value(3));
            fk.refColumns = lines(row.value(4));
            const QString refSchema = row.value(5).toString();
            fk.refSchema = refSchema == d->schema ? QString() : refSchema;
            fk.refTable = row.value(6).toString();
            fk.onUpdate = pgAction(row.value(7).toString());
            fk.onDelete = pgAction(row.value(8).toString());
            d->foreignKeys.append(fk);
        }
    }

    // Indici che non vengono da vincoli.
    if (!run(c,
             QStringLiteral("SELECT i.relname, ix.indisunique, am.amname, pg_get_expr(ix.indpred, ix.indrelid), "
                            "array_to_string(ARRAY(SELECT pg_get_indexdef(ix.indexrelid, k, true) FROM generate_series(1, ix.indnkeyatts) k), E'\\n') "
                            "FROM pg_index ix JOIN pg_class i ON i.oid = ix.indexrelid JOIN pg_am am ON am.oid = i.relam "
                            "WHERE ix.indrelid = %1 AND NOT EXISTS (SELECT 1 FROM pg_constraint k WHERE k.conindid = ix.indexrelid "
                            "AND k.conrelid = ix.indrelid AND k.contype IN ('p', 'u', 'x')) ORDER BY i.relname")
                 .arg(oid),
             &r,
             error)) {
        return false;
    }
    for (const auto &row : std::as_const(r.rows)) {
        DesignIndex idx;
        idx.name = idx.originalName = row.value(0).toString();
        idx.unique = pgTrue(row.value(1));
        const QString method = row.value(2).toString();
        idx.method = method == QLatin1String("btree") ? QString() : method;
        idx.where = row.value(3).toString();
        idx.columns = lines(row.value(4));
        d->indexes.append(idx);
    }

    if (!run(c, QStringLiteral("SELECT tgname, pg_get_triggerdef(oid, true) FROM pg_trigger WHERE tgrelid = %1 AND NOT tgisinternal ORDER BY tgname").arg(oid), &r, error)) {
        return false;
    }
    for (const auto &row : std::as_const(r.rows)) {
        DesignTrigger t;
        t.name = t.originalName = row.value(0).toString();
        t.definition = row.value(1).toString();
        d->triggers.append(t);
    }
    return true;
}

// --- SQLite ---------------------------------------------------------------------

bool loadSqlite(Connection *c, TableDesign *d, DbError *error)
{
    const QString db = c->quoteIdentifier(d->database);
    QueryResult r;
    if (!run(c,
             QStringLiteral("SELECT sql FROM %1.sqlite_schema WHERE type = 'table' AND name = %2").arg(db, c->quoteLiteral(d->name)),
             &r,
             error)) {
        return false;
    }
    if (r.rows.isEmpty()) {
        if (error) {
            error->message = i18n("Table %1 not found.", d->name);
        }
        return false;
    }
    const SqliteCreateTable parsed = parseSqliteCreateTable(r.rows.first().value(0).toString());
    d->withoutRowid = parsed.withoutRowid;
    d->strict = parsed.strict;

    if (!run(c, QStringLiteral("PRAGMA %1.table_xinfo(%2)").arg(db, c->quoteIdentifier(d->name)), &r, error)) {
        return false;
    }
    QMap<int, QString> pk;
    for (const auto &row : std::as_const(r.rows)) {
        // cid, name, type, notnull, dflt_value, pk, hidden
        const int hidden = row.value(6).toInt();
        if (hidden == 1) {
            continue; // colonne nascoste delle tabelle virtuali
        }
        DesignColumn col;
        col.name = col.originalName = row.value(1).toString();
        col.type = row.value(2).toString();
        col.notNull = row.value(3).toInt() != 0;
        col.defaultValue = row.value(4).toString();
        if (const int k = row.value(5).toInt(); k > 0) {
            pk.insert(k, col.name);
        }
        const SqliteColumnDef def = parsed.columns.value(col.name.toLower());
        col.collation = def.collation;
        col.autoIncrement = def.autoIncrement;
        col.generated = def.generated;
        col.generatedStored = def.generatedStored;
        d->columns.append(col);
    }
    d->primaryKey = pk.values();
    d->checks = parsed.checks;

    // Indici: quelli creati con CREATE INDEX hanno il loro SQL; i vincoli
    // UNIQUE della tabella hanno indici automatici.
    if (!run(c, QStringLiteral("PRAGMA %1.index_list(%2)").arg(db, c->quoteIdentifier(d->name)), &r, error)) {
        return false;
    }
    const QList<QVariantList> indexRows = r.rows;
    for (const auto &row : indexRows) {
        // seq, name, unique, origin, partial
        const QString name = row.value(1).toString();
        const QString origin = row.value(3).toString();
        if (origin == QLatin1String("pk")) {
            continue;
        }
        DesignIndex idx;
        idx.unique = row.value(2).toInt() != 0;
        if (origin == QLatin1String("u")) {
            idx.constraint = true;
            QueryResult info;
            if (!run(c, QStringLiteral("PRAGMA %1.index_info(%2)").arg(db, c->quoteIdentifier(name)), &info, error)) {
                return false;
            }
            for (const auto &i : std::as_const(info.rows)) {
                idx.columns.append(i.value(2).toString());
            }
            idx.originalName = name; // nome automatico: identifica il vincolo
            d->indexes.append(idx);
            continue;
        }
        QueryResult sql;
        if (!run(c,
                 QStringLiteral("SELECT sql FROM %1.sqlite_schema WHERE type = 'index' AND name = %2").arg(db, c->quoteLiteral(name)),
                 &sql,
                 error)) {
            return false;
        }
        const SqliteCreateIndex parsedIndex = parseSqliteCreateIndex(sql.rows.isEmpty() ? QString() : sql.rows.first().value(0).toString());
        idx.name = idx.originalName = name;
        idx.columns = parsedIndex.columns;
        idx.where = parsedIndex.where;
        d->indexes.append(idx);
    }
    // Ordine stabile: per nome (i vincoli UNIQUE in fondo, senza nome).
    std::stable_sort(d->indexes.begin(), d->indexes.end(), [](const DesignIndex &a, const DesignIndex &b) {
        return a.constraint != b.constraint ? !a.constraint : a.originalName < b.originalName;
    });

    if (!run(c, QStringLiteral("PRAGMA %1.foreign_key_list(%2)").arg(db, c->quoteIdentifier(d->name)), &r, error)) {
        return false;
    }
    QMap<int, DesignForeignKey> fks;
    for (const auto &row : std::as_const(r.rows)) {
        // id, seq, table, from, to, on_update, on_delete, match
        const int id = row.value(0).toInt();
        DesignForeignKey &fk = fks[id];
        fk.originalName = QStringLiteral("#%1").arg(id); // SQLite non riporta i nomi
        fk.refTable = row.value(2).toString();
        fk.columns.append(row.value(3).toString());
        if (!row.value(4).isNull()) {
            fk.refColumns.append(row.value(4).toString());
        }
        fk.onUpdate = normalizeAction(row.value(5).toString());
        fk.onDelete = normalizeAction(row.value(6).toString());
    }
    // PRAGMA elenca le chiavi in ordine inverso rispetto al CREATE TABLE.
    const QList<DesignForeignKey> fkList = fks.values();
    for (auto it = fkList.crbegin(); it != fkList.crend(); ++it) {
        d->foreignKeys.append(*it);
    }
    // Nomi dei vincoli dal testo, nello stesso ordine (se presenti).
    for (int i = 0; i < d->foreignKeys.size() && i < parsed.foreignKeyNames.size(); ++i) {
        d->foreignKeys[i].name = parsed.foreignKeyNames.at(i);
    }

    if (!run(c,
             QStringLiteral("SELECT name, sql FROM %1.sqlite_schema WHERE type = 'trigger' AND tbl_name = %2 ORDER BY name").arg(db, c->quoteLiteral(d->name)),
             &r,
             error)) {
        return false;
    }
    for (const auto &row : std::as_const(r.rows)) {
        DesignTrigger t;
        t.name = t.originalName = row.value(0).toString();
        t.definition = row.value(1).toString();
        d->triggers.append(t);
    }
    return true;
}

} // namespace

bool supportsCheckConstraints(Connection *connection)
{
    if (!connection) {
        return false;
    }
    const Engine e = connection->engine();
    if (e != Engine::MySQL && e != Engine::MariaDB) {
        return true;
    }
    return hasInfoColumn(connection, QStringLiteral("CHECK_CONSTRAINTS"), QStringLiteral("CHECK_CLAUSE"));
}

bool loadTableDesign(Connection *connection, const QString &database, const QString &schema, const QString &table, TableDesign *design, DbError *error)
{
    if (!connection || !design) {
        return false;
    }
    TableDesign d;
    d.engine = connection->engine();
    d.database = database;
    d.schema = schema;
    d.name = d.originalName = table;
    bool ok = false;
    switch (d.engine) {
    case Engine::MySQL:
    case Engine::MariaDB:
        ok = loadMySql(connection, &d, error);
        break;
    case Engine::PostgreSQL:
        ok = loadPostgres(connection, &d, error);
        break;
    case Engine::SQLite:
        ok = loadSqlite(connection, &d, error);
        break;
    }
    if (ok) {
        *design = d;
    }
    return ok;
}

} // namespace SQLNav::Core
