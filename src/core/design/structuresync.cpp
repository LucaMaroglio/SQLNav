// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "core/design/structuresync.h"

#include "core/design/objectsource.h"
#include "core/sql/sqlscript.h"

#include <KLocalizedString>

#include <QHash>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>

namespace SQLNav::Core
{

namespace
{

int kindOrder(ObjectKind kind)
{
    switch (kind) {
    case ObjectKind::Table:
        return 0;
    case ObjectKind::View:
        return 1;
    case ObjectKind::MaterializedView:
        return 2;
    case ObjectKind::Function:
        return 3;
    case ObjectKind::Procedure:
        return 4;
    default:
        return 9;
    }
}

bool isRoutine(ObjectKind kind)
{
    return kind == ObjectKind::Function || kind == ObjectKind::Procedure;
}

bool isView(ObjectKind kind)
{
    return kind == ObjectKind::View || kind == ObjectKind::MaterializedView;
}

QString objectKey(const ObjectRef &r)
{
    return objectKindId(r.kind) + QLatin1Char('\x1f') + r.name + QLatin1Char('\x1f') + r.arguments;
}

/// Testo per il confronto: spazi ridotti, senza ";" finale.
QString normalizedText(const QString &sql)
{
    QString s = sql.simplified();
    while (s.endsWith(QLatin1Char(';'))) {
        s.chop(1);
        s = s.trimmed();
    }
    return s;
}

/// Nomi di `names` che compaiono nel testo SQL come identificatori (PostgreSQL:
/// senza virgolette in minuscolo).
QStringList namesIn(Engine engine, const QString &sql, const QSet<QString> &names)
{
    QStringList found;
    for (const SqlToken &t : tokenizeSql(sql, engine)) {
        QString text = sql.mid(t.start, t.length);
        if (t.type == SqlToken::Type::QuotedIdentifier && text.size() >= 2) {
            text = text.mid(1, text.size() - 2);
        } else if (t.type == SqlToken::Type::Word) {
            if (engine == Engine::PostgreSQL) {
                text = text.toLower();
            }
        } else {
            continue;
        }
        if (names.contains(text) && !found.contains(text)) {
            found.append(text);
        }
    }
    return found;
}

/// Ordina gli elementi in modo che ognuno venga dopo quelli (della lista) da
/// cui dipende; un ciclo resta nell'ordine originale.
QList<const SyncItem *> orderByDependencies(const QList<const SyncItem *> &list, const QHash<QString, QStringList> &deps)
{
    QSet<QString> inList;
    for (const SyncItem *i : list) {
        inList.insert(i->name);
    }
    QList<const SyncItem *> ordered;
    QSet<QString> placed;
    while (ordered.size() < list.size()) {
        bool progress = false;
        for (const SyncItem *i : list) {
            if (placed.contains(i->name)) {
                continue;
            }
            bool ready = true;
            for (const QString &d : deps.value(i->name)) {
                if (d != i->name && inList.contains(d) && !placed.contains(d)) {
                    ready = false;
                    break;
                }
            }
            if (ready) {
                ordered.append(i);
                placed.insert(i->name);
                progress = true;
            }
        }
        if (!progress) {
            for (const SyncItem *i : list) {
                if (!placed.contains(i->name)) {
                    ordered.append(i);
                    placed.insert(i->name);
                }
            }
        }
    }
    return ordered;
}

/// Indice dell'elemento con lo stesso nome (prima esatto, poi senza
/// distinzione fra maiuscole e minuscole); -1 se manca.
template<typename T>
int findByName(const QList<T> &list, const QString &name)
{
    for (int i = 0; i < list.size(); ++i) {
        if (list.at(i).name == name) {
            return i;
        }
    }
    for (int i = 0; i < list.size(); ++i) {
        if (list.at(i).name.compare(name, Qt::CaseInsensitive) == 0) {
            return i;
        }
    }
    return -1;
}

/// Elementi d'origine abbinati per nome a quelli della destinazione: chi c'è
/// in entrambe diventa una modifica, gli altri aggiunte; quelli solo nella
/// destinazione (non elencati) vengono eliminati da designScript.
template<typename T>
void adopt(QList<T> *after, const QList<T> &target)
{
    for (T &item : *after) {
        const int i = findByName(target, item.name);
        item.originalName = i >= 0 ? target.at(i).originalName : QString();
        if (i >= 0) {
            item.name = target.at(i).name;
        }
    }
}

template<typename T>
void clearOriginals(QList<T> *list)
{
    for (T &item : *list) {
        item.originalName.clear();
    }
}

/// Progetto d'origine portato sulla destinazione (database, schema, testo
/// dei trigger e riferimenti delle chiavi esterne).
TableDesign retarget(const TableDesign &source, Engine targetEngine, const SyncSide &from, const SyncSide &to)
{
    TableDesign d = source;
    d.engine = targetEngine;
    d.database = to.database;
    d.schema = to.schema;
    const bool pg = targetEngine == Engine::PostgreSQL;
    const QString fromSpace = pg ? from.schema : from.database;
    const QString toSpace = pg ? to.schema : to.database;
    for (DesignForeignKey &fk : d.foreignKeys) {
        if (!fk.refSchema.isEmpty() && fk.refSchema == fromSpace) {
            fk.refSchema.clear(); // stesso database/schema della tabella
        }
    }
    for (DesignTrigger &t : d.triggers) {
        t.definition = remapQualifier(targetEngine, t.definition, fromSpace, toSpace);
    }
    return d;
}

QString ddlOf(Catalog *catalog, Connection *c, const ObjectRef &ref)
{
    DbError e;
    const QString ddl = catalog->ddl(c, ref, &e);
    return ddl.isEmpty() && !e.message.isEmpty() ? QStringLiteral("-- ") + e.message : ddl;
}

/// Tabelle a cui fa riferimento il progetto (stesso database/schema).
QStringList referencedTables(const TableDesign &d)
{
    QStringList out;
    for (const DesignForeignKey &fk : d.foreignKeys) {
        if (fk.refSchema.isEmpty() && fk.refTable != d.name && !out.contains(fk.refTable)) {
            out.append(fk.refTable);
        }
    }
    return out;
}

} // namespace

QString SyncItem::displayName() const
{
    return arguments.isEmpty() && !isRoutine(kind) ? name : name + QLatin1Char('(') + arguments + QLatin1Char(')');
}

bool canSynchronize(Engine source, Engine target)
{
    return source == target || (isMySqlFamily(source) && isMySqlFamily(target));
}

QString remapQualifier(Engine engine, const QString &sql, const QString &from, const QString &to)
{
    if (from.isEmpty() || to.isEmpty() || from == to) {
        return sql;
    }
    const QList<SqlToken> tokens = tokenizeSql(sql, engine);
    const SqlDialect q(engine);
    QString out;
    out.reserve(sql.size());
    int pos = 0;
    for (int i = 0; i < tokens.size(); ++i) {
        const SqlToken &t = tokens.at(i);
        const QString text = sql.mid(t.start, t.length);
        bool replace = false;
        if (i + 1 < tokens.size() && tokens.at(i + 1).type == SqlToken::Type::Punctuation && sql.mid(tokens.at(i + 1).start, tokens.at(i + 1).length) == QLatin1String(".")) {
            // Non il secondo pezzo di un nome qualificato (a.b.c).
            const bool afterDot = i > 0 && tokens.at(i - 1).type == SqlToken::Type::Punctuation && sql.mid(tokens.at(i - 1).start, tokens.at(i - 1).length) == QLatin1String(".");
            if (!afterDot) {
                if (t.type == SqlToken::Type::QuotedIdentifier && text.size() >= 2) {
                    QString inner = text.mid(1, text.size() - 2);
                    const QChar quote = text.at(0);
                    if (quote != QLatin1Char('[')) {
                        inner.replace(QString(2, quote), QString(quote));
                    }
                    replace = inner == from;
                } else if (t.type == SqlToken::Type::Word) {
                    // PostgreSQL: i nomi senza virgolette sono in minuscolo.
                    replace = engine == Engine::PostgreSQL ? text.toLower() == from : text == from;
                }
            }
        }
        out += sql.mid(pos, t.start - pos);
        if (!replace && engine == Engine::PostgreSQL && t.type == SqlToken::Type::String && text.startsWith(QLatin1Char('$'))) {
            // Corpo $tag$…$tag$ (funzioni): i riferimenti si portano anche lì.
            const int tagEnd = text.indexOf(QLatin1Char('$'), 1);
            const int tagLength = tagEnd + 1;
            if (tagEnd > 0 && text.size() >= 2 * tagLength && text.endsWith(text.left(tagLength))) {
                const QString tag = text.left(tagLength);
                out += tag + remapQualifier(engine, text.mid(tagLength, text.size() - 2 * tagLength), from, to) + tag;
            } else {
                out += text;
            }
        } else if (!replace) {
            out += text;
        } else if (t.type == SqlToken::Type::QuotedIdentifier) {
            // Stessa forma: stesse virgolette.
            const QChar open = text.at(0);
            const QChar close = text.at(text.size() - 1);
            QString inner = to;
            if (open != QLatin1Char('[')) {
                inner.replace(QString(open), QString(2, open));
            }
            out += open + inner + close;
        } else {
            // Senza virgolette se il nome lo permette (PostgreSQL: in minuscolo).
            static const QRegularExpression plain(QStringLiteral("^[A-Za-z_][A-Za-z0-9_$]*$"));
            const bool bare = plain.match(to).hasMatch() && (engine != Engine::PostgreSQL || to == to.toLower());
            out += bare ? to : q.identifier(to);
        }
        pos = t.start + t.length;
    }
    out += sql.mid(pos);
    return out;
}

bool compareStructure(Connection *source,
                      const SyncSide &sourceSide,
                      Connection *target,
                      const SyncSide &targetSide,
                      const SyncOptions &options,
                      QList<SyncItem> *items,
                      DbError *error)
{
    items->clear();
    const Engine se = source->engine();
    const Engine te = target->engine();
    if (!canSynchronize(se, te)) {
        error->message = i18n("The structure can be synchronized only between databases of the same type.");
        return false;
    }
    const bool pg = te == Engine::PostgreSQL;
    const QString fromSpace = pg ? sourceSide.schema : sourceSide.database;
    const QString toSpace = pg ? targetSide.schema : targetSide.database;
    auto sourceCatalog = Catalog::create(se);
    auto targetCatalog = Catalog::create(te);
    const QList<ObjectInfo> sourceObjects = sourceCatalog->objects(source, sourceSide.database, sourceSide.schema, error);
    if (!error->message.isEmpty()) {
        return false;
    }
    const QList<ObjectInfo> targetObjects = targetCatalog->objects(target, targetSide.database, targetSide.schema, error);
    if (!error->message.isEmpty()) {
        return false;
    }

    auto wanted = [&options](ObjectKind kind) {
        return (kind == ObjectKind::Table && options.tables) || (isView(kind) && options.views) || (isRoutine(kind) && options.routines);
    };
    QHash<QString, ObjectRef> targetByKey;
    for (const ObjectInfo &o : targetObjects) {
        if (wanted(o.ref.kind)) {
            targetByKey.insert(objectKey(o.ref), o.ref);
        }
    }
    QSet<QString> matched;
    // Tabelle e viste dei due lati: per le dipendenze delle viste (PostgreSQL).
    QSet<QString> relationNames;
    for (const QList<ObjectInfo> *list : {&sourceObjects, &targetObjects}) {
        for (const ObjectInfo &o : *list) {
            if (o.ref.kind == ObjectKind::Table || isView(o.ref.kind)) {
                relationNames.insert(o.ref.name);
            }
        }
    }

    auto tableItem = [&](const ObjectRef &src, const ObjectRef *tgt) {
        SyncItem item;
        item.kind = ObjectKind::Table;
        item.name = src.name;
        item.sourceDdl = ddlOf(sourceCatalog.get(), source, src);
        TableDesign s;
        DbError e;
        if (!loadTableDesign(source, sourceSide.database, sourceSide.schema, src.name, &s, &e)) {
            item.error = e.message;
            item.operation = tgt ? SyncOperation::Modify : SyncOperation::Create;
            return item;
        }
        TableDesign after = retarget(s, te, sourceSide, targetSide);
        if (!tgt) {
            item.operation = SyncOperation::Create;
            after.originalName.clear();
            clearOriginals(&after.columns);
            clearOriginals(&after.indexes);
            clearOriginals(&after.foreignKeys);
            clearOriginals(&after.checks);
            clearOriginals(&after.triggers);
            if (!options.autoIncrement) {
                after.autoIncrementValue.clear();
            }
            item.script = designScript(TableDesign{}, after);
            item.references = referencedTables(after);
            item.selected = true;
            return item;
        }
        item.targetDdl = ddlOf(targetCatalog.get(), target, *tgt);
        TableDesign t;
        if (!loadTableDesign(target, targetSide.database, targetSide.schema, tgt->name, &t, &e)) {
            item.operation = SyncOperation::Modify;
            item.error = e.message;
            return item;
        }
        after.originalName = t.originalName;
        after.name = t.name;
        adopt(&after.columns, t.columns);
        adopt(&after.indexes, t.indexes);
        adopt(&after.foreignKeys, t.foreignKeys);
        adopt(&after.checks, t.checks);
        adopt(&after.triggers, t.triggers);
        // Quello che non si confronta resta come nella destinazione.
        if (!options.indexes) {
            after.indexes = t.indexes;
        }
        if (!options.foreignKeys) {
            after.foreignKeys = t.foreignKeys;
        }
        if (!options.checks) {
            after.checks = t.checks;
        }
        if (!options.triggers) {
            after.triggers = t.triggers;
        }
        if (!options.autoIncrement) {
            after.autoIncrementValue = t.autoIncrementValue;
        }
        if (!options.tableOptions) {
            after.mysqlEngine = t.mysqlEngine;
            after.withoutRowid = t.withoutRowid;
            after.strict = t.strict;
        }
        for (DesignColumn &col : after.columns) {
            const int i = findByName(t.columns, col.name);
            if (i < 0) {
                continue;
            }
            if (!options.comments) {
                col.comment = t.columns.at(i).comment;
            }
            if (!options.collations) {
                col.collation = t.columns.at(i).collation;
            }
        }
        if (!options.comments) {
            after.comment = t.comment;
        }
        if (!options.collations) {
            after.collation = t.collation;
        }
        // PostgreSQL: il nome del vincolo di chiave primaria segue la destinazione
        // se le colonne sono le stesse.
        if (after.primaryKey == t.primaryKey) {
            after.primaryKeyName = t.primaryKeyName;
        }
        item.script = designScript(t, after);
        item.operation = item.script.isEmpty() ? SyncOperation::None : SyncOperation::Modify;
        item.selected = item.operation == SyncOperation::Modify;
        return item;
    };

    auto textItem = [&](const ObjectRef &src, const ObjectRef *tgt) {
        SyncItem item;
        item.kind = src.kind;
        item.name = src.name;
        item.arguments = src.arguments;
        QString sql;
        DbError e;
        if (!loadObjectSource(source, src, &sql, &e)) {
            item.error = e.message;
            item.operation = tgt ? SyncOperation::Modify : SyncOperation::Create;
            return item;
        }
        sql = remapQualifier(te, sql, fromSpace, toSpace);
        item.sourceDdl = sql;
        ObjectRef place;
        place.database = targetSide.database;
        place.schema = targetSide.schema;
        place.kind = src.kind;
        if (!tgt) {
            item.operation = SyncOperation::Create;
            if (pg && isView(src.kind)) {
                item.dependsOn = namesIn(te, sql, relationNames);
                item.dependsOn.removeAll(src.name);
            }
            item.script = objectSaveScript(te, place, QString(), sql);
            item.selected = !item.script.isEmpty();
            return item;
        }
        QString targetSql;
        if (!loadObjectSource(target, *tgt, &targetSql, &e)) {
            item.operation = SyncOperation::Modify;
            item.error = e.message;
            return item;
        }
        item.targetDdl = targetSql;
        const bool same = normalizedText(sql) == normalizedText(targetSql);
        if (pg && isView(src.kind)) {
            // Da ricreare se serve: con la definizione che resterà.
            const QString kept = same ? targetSql : sql;
            item.dependsOn = namesIn(te, kept, relationNames);
            item.dependsOn.removeAll(src.name);
            item.dropSql = dropObjectSql(te, *tgt);
            item.createScript = objectSaveScript(te, place, QString(), kept);
        }
        if (same) {
            item.operation = SyncOperation::None;
            return item;
        }
        item.operation = SyncOperation::Modify;
        item.script = objectSaveScript(te, *tgt, targetSql, sql);
        item.selected = !item.script.isEmpty();
        return item;
    };

    for (const ObjectInfo &o : sourceObjects) {
        if (!wanted(o.ref.kind)) {
            continue;
        }
        const QString key = objectKey(o.ref);
        const auto it = targetByKey.constFind(key);
        const ObjectRef *tgt = it != targetByKey.cend() ? &*it : nullptr;
        if (tgt) {
            matched.insert(key);
        }
        items->append(o.ref.kind == ObjectKind::Table ? tableItem(o.ref, tgt) : textItem(o.ref, tgt));
    }
    for (const ObjectInfo &o : targetObjects) {
        if (!wanted(o.ref.kind) || matched.contains(objectKey(o.ref))) {
            continue;
        }
        SyncItem item;
        item.operation = SyncOperation::Drop;
        item.kind = o.ref.kind;
        item.name = o.ref.name;
        item.arguments = o.ref.arguments;
        if (o.ref.kind == ObjectKind::Table) {
            item.targetDdl = ddlOf(targetCatalog.get(), target, o.ref);
        } else {
            QString sql;
            DbError e;
            item.targetDdl = loadObjectSource(target, o.ref, &sql, &e) ? sql : ddlOf(targetCatalog.get(), target, o.ref);
        }
        const QString drop = dropObjectSql(te, o.ref);
        if (!drop.isEmpty()) {
            item.script.body.append(drop);
        }
        items->append(item);
    }
    std::stable_sort(items->begin(), items->end(), [](const SyncItem &a, const SyncItem &b) {
        if (kindOrder(a.kind) != kindOrder(b.kind)) {
            return kindOrder(a.kind) < kindOrder(b.kind);
        }
        return a.displayName().compare(b.displayName(), Qt::CaseInsensitive) < 0;
    });
    return true;
}

QString deploymentScript(Engine targetEngine, const QList<SyncItem> &items)
{
    QList<const SyncItem *> drops;
    QList<const SyncItem *> routines;
    QList<const SyncItem *> tables;
    QList<const SyncItem *> views;
    for (const SyncItem &item : items) {
        if (!item.selected || item.script.isEmpty() || !item.error.isEmpty() || item.operation == SyncOperation::None) {
            continue;
        }
        if (item.operation == SyncOperation::Drop) {
            drops.append(&item);
        } else if (isRoutine(item.kind)) {
            routines.append(&item);
        } else if (item.kind == ObjectKind::Table) {
            tables.append(&item);
        } else {
            views.append(&item);
        }
    }
    // Eliminazioni: prima le viste (dipendono dalle tabelle), poi tabelle e routine.
    std::stable_sort(drops.begin(), drops.end(), [](const SyncItem *a, const SyncItem *b) {
        auto rank = [](const SyncItem *i) {
            return isView(i->kind) ? 0 : i->kind == ObjectKind::Table ? 1 : 2;
        };
        return rank(a) < rank(b);
    });
    // Tabelle nuove dopo quelle che riferiscono (fra quelle create insieme):
    // le chiavi esterne si creano con la tabella. Un ciclo resta nell'ordine
    // alfabetico (MySQL lo accetta con FOREIGN_KEY_CHECKS=0).
    QHash<QString, QStringList> deps;
    QSet<QString> created;
    for (const SyncItem *t : std::as_const(tables)) {
        if (t->operation == SyncOperation::Create) {
            created.insert(t->name);
        }
    }
    for (const SyncItem *t : std::as_const(tables)) {
        QStringList list;
        for (const QString &name : t->references) {
            if (created.contains(name)) {
                list.append(name);
            }
        }
        deps.insert(t->name, list);
    }
    const QList<const SyncItem *> ordered = orderByDependencies(tables, deps);

    // PostgreSQL: viste da eliminare prima delle tabelle e da ricreare dopo.
    // Le modificate selezionate, poi (fino a stabilità) quelle che nominano una
    // tabella modificata o una vista già nell'elenco.
    const bool pg = targetEngine == Engine::PostgreSQL;
    QList<const SyncItem *> rebuilt;
    if (pg) {
        QSet<QString> changed;
        for (const SyncItem *t : std::as_const(tables)) {
            if (t->operation == SyncOperation::Modify) {
                changed.insert(t->name);
            }
        }
        QSet<QString> rebuiltNames;
        bool grew = true;
        while (grew) {
            grew = false;
            for (const SyncItem &item : items) {
                if (!isView(item.kind) || item.dropSql.isEmpty() || item.createScript.isEmpty() || !item.error.isEmpty()
                    || rebuiltNames.contains(item.name)) {
                    continue;
                }
                bool need = item.operation == SyncOperation::Modify && item.selected;
                for (const QString &d : item.dependsOn) {
                    need = need || changed.contains(d) || rebuiltNames.contains(d);
                }
                if (need) {
                    rebuilt.append(&item);
                    rebuiltNames.insert(item.name);
                    grew = true;
                }
            }
        }
        views.erase(std::remove_if(views.begin(), views.end(), [&rebuiltNames](const SyncItem *v) {
                        return rebuiltNames.contains(v->name);
                    }),
                    views.end());
    }
    // Viste da creare (nuove e ricreate): dopo quelle che nominano.
    QHash<QString, QStringList> viewDeps;
    QList<const SyncItem *> allViews = views;
    allViews.append(rebuilt);
    for (const SyncItem *v : std::as_const(allViews)) {
        viewDeps.insert(v->name, v->dependsOn);
    }
    const QList<const SyncItem *> viewOrder = orderByDependencies(allViews, viewDeps);
    QSet<const SyncItem *> rebuiltSet(rebuilt.cbegin(), rebuilt.cend());

    QStringList parts;
    const bool mysql = isMySqlFamily(targetEngine);
    if (mysql) {
        parts.append(QStringLiteral("SET FOREIGN_KEY_CHECKS=0;\n"));
    }
    if (pg) {
        // Come pg_dump: i corpi delle funzioni SQL non si controllano alla
        // creazione (le tabelle a cui si riferiscono arrivano dopo).
        parts.append(QStringLiteral("SET check_function_bodies = false;\n"));
    }
    for (const SyncItem *item : std::as_const(drops)) {
        parts.append(item->script.text());
    }
    for (auto it = viewOrder.crbegin(); it != viewOrder.crend(); ++it) {
        if (rebuiltSet.contains(*it)) {
            parts.append((*it)->dropSql + QStringLiteral(";\n"));
        }
    }
    for (const QList<const SyncItem *> *group : {&std::as_const(routines), &ordered}) {
        for (const SyncItem *item : *group) {
            parts.append(item->script.text());
        }
    }
    for (const SyncItem *item : viewOrder) {
        parts.append(rebuiltSet.contains(item) ? item->createScript.text() : item->script.text());
    }
    if (mysql) {
        parts.append(QStringLiteral("SET FOREIGN_KEY_CHECKS=1;\n"));
    }
    if (parts.size() == (mysql ? 2 : pg ? 1 : 0)) {
        return {};
    }
    return parts.join(QLatin1Char('\n'));
}

} // namespace SQLNav::Core
