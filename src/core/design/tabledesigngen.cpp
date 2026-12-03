// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

// Generazione dell'SQL del designer: CREATE TABLE per le tabelle nuove, ALTER
// per le modifiche (MySQL, PostgreSQL) o ricostruzione della tabella (SQLite,
// che con ALTER TABLE sa solo rinominare e aggiungere colonne).

#include "core/design/tabledesign.h"

#include "core/driver/sqldialect.h"

#include <KLocalizedString>

namespace SQLNav::Core
{

namespace
{

bool isMySql(Engine e)
{
    return e == Engine::MySQL || e == Engine::MariaDB;
}

template<typename T>
T withoutOriginal(T item)
{
    item.originalName.clear();
    return item;
}

template<typename T>
bool same(const T &a, const T &b)
{
    return withoutOriginal(a) == withoutOriginal(b);
}

/// Elemento dell'originale con quel nome (nullptr se non c'è).
template<typename T>
const T *findOriginal(const QList<T> &list, const QString &originalName)
{
    if (originalName.isEmpty()) {
        return nullptr;
    }
    for (const T &item : list) {
        if (item.originalName == originalName) {
            return &item;
        }
    }
    return nullptr;
}

/// true se nel progetto c'è ancora un elemento che viene da `original`.
template<typename T>
bool kept(const QList<T> &list, const QString &originalName)
{
    for (const T &item : list) {
        if (item.originalName == originalName) {
            return true;
        }
    }
    return false;
}

class Generator
{
public:
    Generator(const TableDesign &original, const TableDesign &design)
        : o(original)
        , d(design)
        , e(design.engine)
        , q(design.engine)
    {
    }

    DesignScript run()
    {
        if (d.isNew()) {
            createTable();
        } else if (isMySql(e)) {
            alterMySql();
        } else if (e == Engine::PostgreSQL) {
            alterPostgres();
        } else {
            alterSqlite();
        }
        return s;
    }

private:
    const TableDesign &o;
    const TableDesign &d;
    const Engine e;
    const SqlDialect q;
    DesignScript s;

    QString id(const QString &name) const
    {
        return q.identifier(name);
    }
    QString idList(const QStringList &names) const
    {
        QStringList out;
        for (const QString &n : names) {
            out.append(id(n));
        }
        return out.join(QStringLiteral(", "));
    }
    /// Colonne di un indice: i nomi di campo si quotano, le espressioni no.
    QString indexColumns(const DesignIndex &idx) const
    {
        QStringList out;
        for (const QString &c : idx.columns) {
            bool isColumn = false;
            for (const DesignColumn &col : d.columns) {
                if (col.name == c) {
                    isColumn = true;
                    break;
                }
            }
            out.append(isColumn ? id(c) : c);
        }
        return out.join(QStringLiteral(", "));
    }
    QString table(const QString &name) const
    {
        switch (e) {
        case Engine::PostgreSQL:
            return id(d.schema) + QLatin1Char('.') + id(name);
        case Engine::SQLite:
            return id(d.database.isEmpty() ? QStringLiteral("main") : d.database) + QLatin1Char('.') + id(name);
        default:
            return d.database.isEmpty() ? id(name) : id(d.database) + QLatin1Char('.') + id(name);
        }
    }
    QString constraintPrefix(const QString &name) const
    {
        return name.trimmed().isEmpty() ? QString() : QStringLiteral("CONSTRAINT %1 ").arg(id(name));
    }

    QString columnDef(const DesignColumn &c, bool inlinePk) const
    {
        QString sql = id(c.name);
        if (!c.type.trimmed().isEmpty()) {
            sql += QLatin1Char(' ') + c.type.trimmed();
        }
        switch (e) {
        case Engine::MySQL:
        case Engine::MariaDB:
            if (!c.collation.isEmpty()) {
                sql += QStringLiteral(" COLLATE ") + c.collation.trimmed();
            }
            if (!c.generated.isEmpty()) {
                sql += QStringLiteral(" GENERATED ALWAYS AS (%1) %2").arg(c.generated, c.generatedStored ? QStringLiteral("STORED") : QStringLiteral("VIRTUAL"));
            }
            if (c.notNull) {
                sql += QStringLiteral(" NOT NULL");
            }
            if (!c.defaultValue.isEmpty() && c.generated.isEmpty()) {
                sql += QStringLiteral(" DEFAULT ") + c.defaultValue;
            }
            if (!c.onUpdate.isEmpty()) {
                sql += QStringLiteral(" ON UPDATE ") + c.onUpdate;
            }
            if (c.autoIncrement) {
                sql += QStringLiteral(" AUTO_INCREMENT");
            }
            if (!c.comment.isEmpty()) {
                sql += QStringLiteral(" COMMENT ") + q.stringLiteral(c.comment);
            }
            break;
        case Engine::PostgreSQL:
            if (!c.collation.isEmpty()) {
                sql += QStringLiteral(" COLLATE ") + id(c.collation.trimmed());
            }
            if (!c.generated.isEmpty()) {
                sql += QStringLiteral(" GENERATED ALWAYS AS (%1) %2").arg(c.generated, c.generatedStored ? QStringLiteral("STORED") : QStringLiteral("VIRTUAL"));
            } else if (c.autoIncrement) {
                sql += c.identityAlways ? QStringLiteral(" GENERATED ALWAYS AS IDENTITY") : QStringLiteral(" GENERATED BY DEFAULT AS IDENTITY");
            }
            if (c.notNull) {
                sql += QStringLiteral(" NOT NULL");
            }
            if (!c.defaultValue.isEmpty() && c.generated.isEmpty() && !c.autoIncrement) {
                sql += QStringLiteral(" DEFAULT ") + c.defaultValue;
            }
            break;
        case Engine::SQLite:
            if (inlinePk) {
                sql += QStringLiteral(" PRIMARY KEY");
                if (c.autoIncrement) {
                    sql += QStringLiteral(" AUTOINCREMENT");
                }
            }
            if (c.notNull) {
                sql += QStringLiteral(" NOT NULL");
            }
            if (!c.defaultValue.isEmpty() && c.generated.isEmpty()) {
                sql += QStringLiteral(" DEFAULT ") + c.defaultValue;
            }
            if (!c.collation.isEmpty()) {
                sql += QStringLiteral(" COLLATE ") + id(c.collation.trimmed());
            }
            if (!c.generated.isEmpty()) {
                sql += QStringLiteral(" GENERATED ALWAYS AS (%1) %2").arg(c.generated, c.generatedStored ? QStringLiteral("STORED") : QStringLiteral("VIRTUAL"));
            }
            break;
        }
        return sql;
    }

    QString foreignKeyDef(const DesignForeignKey &fk) const
    {
        QString ref;
        if (e == Engine::PostgreSQL) {
            ref = id(fk.refSchema.isEmpty() ? d.schema : fk.refSchema) + QLatin1Char('.') + id(fk.refTable);
        } else if (isMySql(e) && !fk.refSchema.isEmpty()) {
            ref = id(fk.refSchema) + QLatin1Char('.') + id(fk.refTable);
        } else {
            ref = id(fk.refTable);
        }
        QString sql = constraintPrefix(fk.name) + QStringLiteral("FOREIGN KEY (%1) REFERENCES %2").arg(idList(fk.columns), ref);
        if (!fk.refColumns.isEmpty()) {
            sql += QStringLiteral(" (%1)").arg(idList(fk.refColumns));
        }
        if (!fk.onDelete.isEmpty()) {
            sql += QStringLiteral(" ON DELETE ") + fk.onDelete;
        }
        if (!fk.onUpdate.isEmpty()) {
            sql += QStringLiteral(" ON UPDATE ") + fk.onUpdate;
        }
        return sql;
    }

    QString checkDef(const DesignCheck &c) const
    {
        return constraintPrefix(c.name) + QStringLiteral("CHECK (%1)").arg(c.expression.trimmed());
    }

    /// MySQL: definizione di indice dentro CREATE/ALTER TABLE.
    QString mysqlIndexDef(const DesignIndex &idx) const
    {
        const QString method = idx.method.toUpper();
        QString kind = QStringLiteral("KEY");
        if (method == QLatin1String("FULLTEXT") || method == QLatin1String("SPATIAL")) {
            kind = method + QStringLiteral(" KEY");
        } else if (idx.unique) {
            kind = QStringLiteral("UNIQUE KEY");
        }
        QString sql = QStringLiteral("%1 %2 (%3)").arg(kind, id(idx.name), indexColumns(idx));
        if (method == QLatin1String("HASH") || method == QLatin1String("BTREE")) {
            sql += QStringLiteral(" USING ") + method;
        }
        return sql;
    }

    /// CREATE INDEX (PostgreSQL, SQLite).
    QString createIndex(const DesignIndex &idx, const QString &tableName) const
    {
        QString sql;
        if (e == Engine::PostgreSQL) {
            sql = QStringLiteral("CREATE %1INDEX %2 ON %3").arg(idx.unique ? QStringLiteral("UNIQUE ") : QString(), id(idx.name), table(tableName));
            if (!idx.method.isEmpty()) {
                sql += QStringLiteral(" USING ") + idx.method;
            }
        } else {
            sql = QStringLiteral("CREATE %1INDEX %2.%3 ON %4")
                      .arg(idx.unique ? QStringLiteral("UNIQUE ") : QString(), id(d.database.isEmpty() ? QStringLiteral("main") : d.database), id(idx.name), id(tableName));
        }
        sql += QStringLiteral(" (%1)").arg(indexColumns(idx));
        if (!idx.where.isEmpty()) {
            sql += QStringLiteral(" WHERE ") + idx.where;
        }
        return sql;
    }

    QString createTableSql(const QString &name) const
    {
        QStringList items;
        const bool sqliteInlinePk = e == Engine::SQLite && d.primaryKey.size() == 1;
        for (const DesignColumn &c : d.columns) {
            items.append(QStringLiteral("    ") + columnDef(c, sqliteInlinePk && d.primaryKey.first() == c.name));
        }
        if (!d.primaryKey.isEmpty() && !sqliteInlinePk) {
            items.append(QStringLiteral("    ") + constraintPrefix(e == Engine::PostgreSQL ? d.primaryKeyName : QString())
                         + QStringLiteral("PRIMARY KEY (%1)").arg(idList(d.primaryKey)));
        }
        for (const DesignIndex &idx : d.indexes) {
            if (isMySql(e)) {
                items.append(QStringLiteral("    ") + mysqlIndexDef(idx));
            } else if (idx.constraint) {
                items.append(QStringLiteral("    ") + constraintPrefix(e == Engine::PostgreSQL ? idx.name : QString()) + QStringLiteral("UNIQUE (%1)").arg(idList(idx.columns)));
            }
        }
        for (const DesignCheck &c : d.checks) {
            items.append(QStringLiteral("    ") + checkDef(c));
        }
        for (const DesignForeignKey &fk : d.foreignKeys) {
            items.append(QStringLiteral("    ") + foreignKeyDef(fk));
        }
        QString sql = QStringLiteral("CREATE TABLE %1 (\n%2\n)").arg(table(name), items.join(QStringLiteral(",\n")));
        if (isMySql(e)) {
            QStringList options;
            if (!d.mysqlEngine.isEmpty()) {
                options.append(QStringLiteral("ENGINE=") + d.mysqlEngine);
            }
            if (!d.collation.isEmpty()) {
                options.append(QStringLiteral("COLLATE=") + d.collation);
            }
            if (!d.comment.isEmpty()) {
                options.append(QStringLiteral("COMMENT=") + q.stringLiteral(d.comment));
            }
            if (!d.autoIncrementValue.isEmpty()) {
                options.append(QStringLiteral("AUTO_INCREMENT=") + d.autoIncrementValue);
            }
            if (!options.isEmpty()) {
                sql += QLatin1Char(' ') + options.join(QLatin1Char(' '));
            }
        } else if (e == Engine::SQLite) {
            QStringList options;
            if (d.withoutRowid) {
                options.append(QStringLiteral("WITHOUT ROWID"));
            }
            if (d.strict) {
                options.append(QStringLiteral("STRICT"));
            }
            if (!options.isEmpty()) {
                sql += QLatin1Char(' ') + options.join(QStringLiteral(", "));
            }
        }
        return sql;
    }

    void addComments(const QString &tableName, bool onlyChanged)
    {
        if (e != Engine::PostgreSQL) {
            return;
        }
        const QString t = table(tableName);
        if (!onlyChanged ? !d.comment.isEmpty() : d.comment != o.comment) {
            s.body.append(QStringLiteral("COMMENT ON TABLE %1 IS %2").arg(t, d.comment.isEmpty() ? QStringLiteral("NULL") : q.stringLiteral(d.comment)));
        }
        for (const DesignColumn &c : d.columns) {
            const DesignColumn *oc = onlyChanged ? findOriginal(o.columns, c.originalName) : nullptr;
            const QString before = oc ? oc->comment : QString();
            if (c.comment != before) {
                s.body.append(QStringLiteral("COMMENT ON COLUMN %1.%2 IS %3").arg(t, id(c.name), c.comment.isEmpty() ? QStringLiteral("NULL") : q.stringLiteral(c.comment)));
            }
        }
    }

    void createTable()
    {
        s.transactional = !isMySql(e);
        s.body.append(createTableSql(d.name));
        if (!isMySql(e)) {
            for (const DesignIndex &idx : d.indexes) {
                if (!idx.constraint) {
                    s.body.append(createIndex(idx, d.name));
                }
            }
        }
        addComments(d.name, false);
        for (const DesignTrigger &t : d.triggers) {
            s.body.append(t.definition.trimmed());
        }
    }

    void typeWarnings()
    {
        for (const DesignColumn &oc : o.columns) {
            if (!kept(d.columns, oc.name)) {
                s.warnings.append(i18n("The field %1 will be deleted, with its data.", oc.name));
            }
        }
        for (const DesignColumn &c : d.columns) {
            if (const DesignColumn *oc = findOriginal(o.columns, c.originalName); oc && oc->type.compare(c.type, Qt::CaseInsensitive) != 0) {
                s.warnings.append(i18n("The type of %1 changes from %2 to %3: values can be converted or truncated.", c.name, oc->type, c.type));
            }
        }
    }

    void triggerChanges(bool dropFirst)
    {
        for (const DesignTrigger &ot : o.triggers) {
            const DesignTrigger *nt = nullptr;
            for (const DesignTrigger &t : d.triggers) {
                if (t.originalName == ot.originalName) {
                    nt = &t;
                }
            }
            if (dropFirst && (!nt || !same(*nt, ot))) {
                switch (e) {
                case Engine::PostgreSQL:
                    s.body.append(QStringLiteral("DROP TRIGGER %1 ON %2").arg(id(ot.originalName), table(d.name)));
                    break;
                case Engine::SQLite:
                    s.body.append(QStringLiteral("DROP TRIGGER %1.%2").arg(id(d.database.isEmpty() ? QStringLiteral("main") : d.database), id(ot.originalName)));
                    break;
                default:
                    s.body.append(d.database.isEmpty() ? QStringLiteral("DROP TRIGGER %1").arg(id(ot.originalName))
                                                       : QStringLiteral("DROP TRIGGER %1.%2").arg(id(d.database), id(ot.originalName)));
                    break;
                }
            }
        }
        for (const DesignTrigger &t : d.triggers) {
            const DesignTrigger *ot = findOriginal(o.triggers, t.originalName);
            if (!ot || !same(t, *ot)) {
                s.body.append(t.definition.trimmed());
            }
        }
    }

    // --- MySQL ---------------------------------------------------------------

    void alterMySql()
    {
        s.transactional = false;
        typeWarnings();
        QString t = table(o.name);
        if (d.name != o.name) {
            s.body.append(QStringLiteral("RENAME TABLE %1 TO %2").arg(t, table(d.name)));
            t = table(d.name);
        }
        QStringList dropFk, clauses, addFk;
        for (const DesignForeignKey &ofk : o.foreignKeys) {
            const DesignForeignKey *nfk = nullptr;
            for (const DesignForeignKey &fk : d.foreignKeys) {
                if (fk.originalName == ofk.originalName) {
                    nfk = &fk;
                }
            }
            if (!nfk || !same(*nfk, ofk)) {
                dropFk.append(QStringLiteral("DROP FOREIGN KEY %1").arg(id(ofk.originalName)));
            }
        }
        for (const DesignForeignKey &fk : d.foreignKeys) {
            const DesignForeignKey *ofk = findOriginal(o.foreignKeys, fk.originalName);
            if (!ofk || !same(fk, *ofk)) {
                addFk.append(QStringLiteral("ADD ") + foreignKeyDef(fk));
            }
        }
        for (const DesignCheck &oc : o.checks) {
            const DesignCheck *nc = nullptr;
            for (const DesignCheck &c : d.checks) {
                if (c.originalName == oc.originalName) {
                    nc = &c;
                }
            }
            if (!nc || !same(*nc, oc)) {
                clauses.append(QStringLiteral("%1 %2").arg(e == Engine::MariaDB ? QStringLiteral("DROP CONSTRAINT") : QStringLiteral("DROP CHECK"), id(oc.originalName)));
            }
        }
        for (const DesignIndex &oi : o.indexes) {
            const DesignIndex *ni = nullptr;
            for (const DesignIndex &i : d.indexes) {
                if (i.originalName == oi.originalName) {
                    ni = &i;
                }
            }
            if (!ni || !same(*ni, oi)) {
                clauses.append(QStringLiteral("DROP INDEX %1").arg(id(oi.originalName)));
            }
        }
        const bool pkChanged = d.primaryKey != o.primaryKey;
        if (pkChanged && !o.primaryKey.isEmpty()) {
            clauses.append(QStringLiteral("DROP PRIMARY KEY"));
        }
        for (const DesignColumn &oc : o.columns) {
            if (!kept(d.columns, oc.name)) {
                clauses.append(QStringLiteral("DROP COLUMN %1").arg(id(oc.name)));
            }
        }
        // Posizione: un campo esistente si sposta se il campo esistente che lo
        // precede non è più lo stesso.
        QStringList originalOrder;
        for (const DesignColumn &oc : o.columns) {
            if (kept(d.columns, oc.name)) {
                originalOrder.append(oc.name);
            }
        }
        QStringList newOrder;
        for (const DesignColumn &c : d.columns) {
            if (findOriginal(o.columns, c.originalName)) {
                newOrder.append(c.originalName);
            }
        }
        for (int i = 0; i < d.columns.size(); ++i) {
            const DesignColumn &c = d.columns.at(i);
            const QString position = i == 0 ? QStringLiteral(" FIRST") : QStringLiteral(" AFTER ") + id(d.columns.at(i - 1).name);
            const DesignColumn *oc = findOriginal(o.columns, c.originalName);
            if (!oc) {
                clauses.append(QStringLiteral("ADD COLUMN ") + columnDef(c, false) + position);
                continue;
            }
            const qsizetype ni = newOrder.indexOf(c.originalName);
            const qsizetype oi = originalOrder.indexOf(c.originalName);
            const QString newPrev = ni > 0 ? newOrder.at(ni - 1) : QString();
            const QString oldPrev = oi > 0 ? originalOrder.at(oi - 1) : QString();
            const bool moved = newPrev != oldPrev;
            if (moved || !same(c, *oc)) {
                clauses.append(QStringLiteral("CHANGE COLUMN %1 %2%3").arg(id(oc->name), columnDef(c, false), moved ? position : QString()));
            }
        }
        if (pkChanged && !d.primaryKey.isEmpty()) {
            clauses.append(QStringLiteral("ADD PRIMARY KEY (%1)").arg(idList(d.primaryKey)));
        }
        for (const DesignIndex &idx : d.indexes) {
            const DesignIndex *oi = findOriginal(o.indexes, idx.originalName);
            if (!oi || !same(idx, *oi)) {
                clauses.append(QStringLiteral("ADD ") + mysqlIndexDef(idx));
            }
        }
        for (const DesignCheck &c : d.checks) {
            const DesignCheck *oc = findOriginal(o.checks, c.originalName);
            if (!oc || !same(c, *oc)) {
                clauses.append(QStringLiteral("ADD ") + checkDef(c));
            }
        }
        if (d.mysqlEngine != o.mysqlEngine && !d.mysqlEngine.isEmpty()) {
            clauses.append(QStringLiteral("ENGINE=") + d.mysqlEngine);
        }
        if (d.collation != o.collation && !d.collation.isEmpty()) {
            clauses.append(QStringLiteral("COLLATE=") + d.collation);
        }
        if (d.comment != o.comment) {
            clauses.append(QStringLiteral("COMMENT=") + q.stringLiteral(d.comment));
        }
        if (d.autoIncrementValue != o.autoIncrementValue && !d.autoIncrementValue.isEmpty()) {
            clauses.append(QStringLiteral("AUTO_INCREMENT=") + d.autoIncrementValue);
        }
        if (!dropFk.isEmpty()) {
            s.body.append(QStringLiteral("ALTER TABLE %1 %2").arg(t, dropFk.join(QStringLiteral(", "))));
        }
        if (!clauses.isEmpty()) {
            s.body.append(QStringLiteral("ALTER TABLE %1\n    %2").arg(t, clauses.join(QStringLiteral(",\n    "))));
        }
        if (!addFk.isEmpty()) {
            s.body.append(QStringLiteral("ALTER TABLE %1\n    %2").arg(t, addFk.join(QStringLiteral(",\n    "))));
        }
        triggerChanges(true);
    }

    // --- PostgreSQL ----------------------------------------------------------

    void alterPostgres()
    {
        s.transactional = true;
        typeWarnings();
        QString t = table(o.name);
        if (d.name != o.name) {
            s.body.append(QStringLiteral("ALTER TABLE %1 RENAME TO %2").arg(t, id(d.name)));
            t = table(d.name);
        }
        auto alter = [&](const QString &clause) {
            s.body.append(QStringLiteral("ALTER TABLE %1 %2").arg(t, clause));
        };
        // Eliminazioni (prima le chiavi esterne, che dipendono dagli indici).
        for (const DesignForeignKey &ofk : o.foreignKeys) {
            const DesignForeignKey *nfk = nullptr;
            for (const DesignForeignKey &fk : d.foreignKeys) {
                if (fk.originalName == ofk.originalName) {
                    nfk = &fk;
                }
            }
            if (!nfk || !same(*nfk, ofk)) {
                alter(QStringLiteral("DROP CONSTRAINT %1").arg(id(ofk.originalName)));
            }
        }
        for (const DesignCheck &oc : o.checks) {
            const DesignCheck *nc = nullptr;
            for (const DesignCheck &c : d.checks) {
                if (c.originalName == oc.originalName) {
                    nc = &c;
                }
            }
            if (!nc || !same(*nc, oc)) {
                alter(QStringLiteral("DROP CONSTRAINT %1").arg(id(oc.originalName)));
            }
        }
        for (const DesignIndex &oi : o.indexes) {
            const DesignIndex *ni = nullptr;
            for (const DesignIndex &i : d.indexes) {
                if (i.originalName == oi.originalName) {
                    ni = &i;
                }
            }
            if (!ni || !same(*ni, oi)) {
                if (oi.constraint) {
                    alter(QStringLiteral("DROP CONSTRAINT %1").arg(id(oi.originalName)));
                } else {
                    s.body.append(QStringLiteral("DROP INDEX %1.%2").arg(id(d.schema), id(oi.originalName)));
                }
            }
        }
        const bool pkChanged = d.primaryKey != o.primaryKey || d.primaryKeyName != o.primaryKeyName;
        if (pkChanged && !o.primaryKey.isEmpty()) {
            alter(QStringLiteral("DROP CONSTRAINT %1").arg(id(o.primaryKeyName)));
        }
        for (const DesignColumn &oc : o.columns) {
            if (!kept(d.columns, oc.name)) {
                alter(QStringLiteral("DROP COLUMN %1").arg(id(oc.name)));
            }
        }
        // Campi esistenti modificati, poi quelli nuovi.
        bool moved = false;
        int lastExisting = -1;
        for (const DesignColumn &c : d.columns) {
            const DesignColumn *oc = findOriginal(o.columns, c.originalName);
            if (!oc) {
                continue;
            }
            const int pos = int(o.columns.indexOf(*oc));
            moved = moved || pos < lastExisting;
            lastExisting = pos;
            QString name = oc->name;
            if (c.name != oc->name) {
                alter(QStringLiteral("RENAME COLUMN %1 TO %2").arg(id(oc->name), id(c.name)));
                name = c.name;
            }
            const QString col = id(name);
            if (c.type != oc->type || c.collation != oc->collation) {
                QString clause = QStringLiteral("ALTER COLUMN %1 TYPE %2").arg(col, c.type.trimmed());
                if (!c.collation.isEmpty()) {
                    clause += QStringLiteral(" COLLATE ") + id(c.collation.trimmed());
                }
                if (c.type != oc->type) {
                    clause += QStringLiteral(" USING %1::%2").arg(col, c.type.trimmed());
                }
                alter(clause);
            }
            if (c.generated != oc->generated && !c.generated.isEmpty() && !oc->generated.isEmpty()) {
                alter(QStringLiteral("ALTER COLUMN %1 SET EXPRESSION AS (%2)").arg(col, c.generated));
            } else if (c.generated != oc->generated && c.generated.isEmpty()) {
                alter(QStringLiteral("ALTER COLUMN %1 DROP EXPRESSION").arg(col));
            } else if (c.generated != oc->generated) {
                s.warnings.append(i18n("PostgreSQL cannot turn the existing field %1 into a generated field: delete it and add a new one.", c.name));
            }
            // L'identità implica NOT NULL (nel progetto notNull resta false):
            // va impostato prima di aggiungerla e tolto dopo averla eliminata.
            if (c.autoIncrement != oc->autoIncrement) {
                if (c.autoIncrement) {
                    if (!oc->defaultValue.isEmpty()) {
                        alter(QStringLiteral("ALTER COLUMN %1 DROP DEFAULT").arg(col));
                    }
                    if (!oc->notNull) {
                        alter(QStringLiteral("ALTER COLUMN %1 SET NOT NULL").arg(col));
                    }
                    alter(QStringLiteral("ALTER COLUMN %1 ADD GENERATED %2 AS IDENTITY").arg(col, c.identityAlways ? QStringLiteral("ALWAYS") : QStringLiteral("BY DEFAULT")));
                } else {
                    alter(QStringLiteral("ALTER COLUMN %1 DROP IDENTITY").arg(col));
                    if (!c.notNull) {
                        alter(QStringLiteral("ALTER COLUMN %1 DROP NOT NULL").arg(col));
                    }
                }
            } else if (c.autoIncrement && c.identityAlways != oc->identityAlways) {
                alter(QStringLiteral("ALTER COLUMN %1 SET GENERATED %2").arg(col, c.identityAlways ? QStringLiteral("ALWAYS") : QStringLiteral("BY DEFAULT")));
            }
            if (c.defaultValue != oc->defaultValue && c.generated.isEmpty() && !c.autoIncrement) {
                alter(c.defaultValue.isEmpty() ? QStringLiteral("ALTER COLUMN %1 DROP DEFAULT").arg(col) : QStringLiteral("ALTER COLUMN %1 SET DEFAULT %2").arg(col, c.defaultValue));
            }
            if (c.notNull != oc->notNull && c.autoIncrement == oc->autoIncrement) {
                alter(QStringLiteral("ALTER COLUMN %1 %2 NOT NULL").arg(col, c.notNull ? QStringLiteral("SET") : QStringLiteral("DROP")));
            }
        }
        if (moved) {
            s.notes.append(i18n("PostgreSQL cannot change the order of existing fields: the new order is ignored."));
        }
        for (const DesignColumn &c : d.columns) {
            if (!findOriginal(o.columns, c.originalName)) {
                alter(QStringLiteral("ADD COLUMN ") + columnDef(c, false));
            }
        }
        if (pkChanged && !d.primaryKey.isEmpty()) {
            alter(QStringLiteral("ADD %1PRIMARY KEY (%2)").arg(constraintPrefix(d.primaryKeyName), idList(d.primaryKey)));
        }
        for (const DesignIndex &idx : d.indexes) {
            const DesignIndex *oi = findOriginal(o.indexes, idx.originalName);
            if (!oi || !same(idx, *oi)) {
                if (idx.constraint) {
                    alter(QStringLiteral("ADD %1UNIQUE (%2)").arg(constraintPrefix(idx.name), idList(idx.columns)));
                } else {
                    s.body.append(createIndex(idx, d.name));
                }
            }
        }
        for (const DesignCheck &c : d.checks) {
            const DesignCheck *oc = findOriginal(o.checks, c.originalName);
            if (!oc || !same(c, *oc)) {
                alter(QStringLiteral("ADD ") + checkDef(c));
            }
        }
        for (const DesignForeignKey &fk : d.foreignKeys) {
            const DesignForeignKey *ofk = findOriginal(o.foreignKeys, fk.originalName);
            if (!ofk || !same(fk, *ofk)) {
                alter(QStringLiteral("ADD ") + foreignKeyDef(fk));
            }
        }
        addComments(d.name, true);
        triggerChanges(true);
    }

    // --- SQLite --------------------------------------------------------------

    void alterSqlite()
    {
        s.transactional = true;
        typeWarnings();
        bool structureSame = d.columns.size() == o.columns.size() && d.primaryKey == o.primaryKey && d.checks.size() == o.checks.size()
            && d.foreignKeys.size() == o.foreignKeys.size() && d.withoutRowid == o.withoutRowid && d.strict == o.strict;
        for (int i = 0; structureSame && i < d.columns.size(); ++i) {
            structureSame = d.columns.at(i) == o.columns.at(i);
        }
        for (int i = 0; structureSame && i < d.checks.size(); ++i) {
            structureSame = same(d.checks.at(i), o.checks.at(i));
        }
        for (int i = 0; structureSame && i < d.foreignKeys.size(); ++i) {
            structureSame = same(d.foreignKeys.at(i), o.foreignKeys.at(i));
        }
        // I vincoli UNIQUE stanno nel CREATE TABLE.
        QList<DesignIndex> oUnique, dUnique;
        for (const DesignIndex &i : o.indexes) {
            if (i.constraint) {
                oUnique.append(withoutOriginal(i));
            }
        }
        for (const DesignIndex &i : d.indexes) {
            if (i.constraint) {
                dUnique.append(withoutOriginal(i));
            }
        }
        structureSame = structureSame && oUnique == dUnique;

        const QString dbName = id(d.database.isEmpty() ? QStringLiteral("main") : d.database);
        if (structureSame) {
            if (d.name != o.name) {
                s.body.append(QStringLiteral("ALTER TABLE %1 RENAME TO %2").arg(table(o.name), id(d.name)));
            }
            for (const DesignIndex &oi : o.indexes) {
                if (oi.constraint) {
                    continue;
                }
                const DesignIndex *ni = nullptr;
                for (const DesignIndex &i : d.indexes) {
                    if (i.originalName == oi.originalName) {
                        ni = &i;
                    }
                }
                if (!ni || !same(*ni, oi)) {
                    s.body.append(QStringLiteral("DROP INDEX %1.%2").arg(dbName, id(oi.originalName)));
                }
            }
            for (const DesignIndex &idx : d.indexes) {
                const DesignIndex *oi = findOriginal(o.indexes, idx.originalName);
                if (!idx.constraint && (!oi || !same(idx, *oi))) {
                    s.body.append(createIndex(idx, d.name));
                }
            }
            triggerChanges(true);
            return;
        }

        // Ricostruzione (procedura della documentazione di SQLite): nuova
        // tabella, copia dei dati, eliminazione della vecchia, nuovo nome,
        // indici e trigger. legacy_alter_table evita che il cambio di nome
        // controlli le viste che usano la tabella (assente per un momento).
        s.pre = {QStringLiteral("PRAGMA foreign_keys = OFF"), QStringLiteral("PRAGMA legacy_alter_table = ON")};
        s.post = {QStringLiteral("PRAGMA legacy_alter_table = OFF"), QStringLiteral("PRAGMA foreign_keys = ON")};
        const QString temp = QStringLiteral("sqlnav_new_") + d.name;
        s.body.append(createTableSql(temp));
        QStringList to, from;
        for (const DesignColumn &c : d.columns) {
            const DesignColumn *oc = findOriginal(o.columns, c.originalName);
            if (oc && c.generated.isEmpty() && oc->generated.isEmpty()) {
                to.append(id(c.name));
                from.append(id(oc->name));
            }
        }
        if (!to.isEmpty()) {
            s.body.append(QStringLiteral("INSERT INTO %1 (%2) SELECT %3 FROM %4").arg(table(temp), to.join(QStringLiteral(", ")), from.join(QStringLiteral(", ")), table(o.name)));
        }
        s.body.append(QStringLiteral("DROP TABLE %1").arg(table(o.name)));
        s.body.append(QStringLiteral("ALTER TABLE %1 RENAME TO %2").arg(table(temp), id(d.name)));
        for (const DesignIndex &idx : d.indexes) {
            if (!idx.constraint) {
                s.body.append(createIndex(idx, d.name));
            }
        }
        for (const DesignTrigger &t : d.triggers) {
            s.body.append(t.definition.trimmed());
        }
        s.notes.append(i18n("SQLite rebuilds the table: a new table is created, the data is copied and the old table is replaced."));
    }
};

} // namespace

DesignScript designScript(const TableDesign &original, const TableDesign &design)
{
    return Generator(original, design).run();
}

} // namespace SQLNav::Core
