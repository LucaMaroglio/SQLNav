// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "core/driver/connection.h"
#include "core/driver/engine.h"

#include <QList>
#include <QString>
#include <QStringList>

namespace SQLNav::Core
{

// Modello di una tabella per il designer. Gli elementi letti dal database
// ricordano il nome originale (originalName): così il confronto distingue un
// elemento rinominato da uno nuovo. originalName vuoto = elemento nuovo.

struct DesignColumn {
    QString originalName;
    QString name;
    QString type; // testo completo del tipo: "varchar(100)", "int unsigned", "numeric(10,2)"
    bool notNull = false;
    QString defaultValue; // espressione SQL ('testo', 0, CURRENT_TIMESTAMP…); vuoto = nessuno
    bool autoIncrement = false; // MySQL AUTO_INCREMENT, PostgreSQL identità, SQLite AUTOINCREMENT
    bool identityAlways = false; // PostgreSQL: GENERATED ALWAYS (altrimenti BY DEFAULT)
    QString generated; // espressione delle colonne calcolate; vuoto = colonna normale
    bool generatedStored = false;
    QString collation;
    QString onUpdate; // MySQL: ON UPDATE (es. current_timestamp())
    QString comment; // MySQL, PostgreSQL

    bool operator==(const DesignColumn &) const = default;
};

struct DesignIndex {
    QString originalName;
    QString name;
    QStringList columns; // nomi di colonna (o espressioni, PostgreSQL)
    bool unique = false;
    QString method; // MySQL: BTREE/HASH/FULLTEXT/SPATIAL; PostgreSQL: btree, gin…
    QString where; // PostgreSQL, SQLite: indice parziale
    bool constraint = false; // PostgreSQL: vincolo UNIQUE (si elimina con DROP CONSTRAINT)

    bool operator==(const DesignIndex &) const = default;
};

struct DesignForeignKey {
    QString originalName;
    QString name;
    QStringList columns;
    QString refSchema; // PostgreSQL (vuoto = stesso schema)
    QString refTable;
    QStringList refColumns;
    QString onDelete; // vuoto = NO ACTION
    QString onUpdate;

    bool operator==(const DesignForeignKey &) const = default;
};

struct DesignCheck {
    QString originalName;
    QString name;
    QString expression; // senza CHECK ( )

    bool operator==(const DesignCheck &) const = default;
};

struct DesignTrigger {
    QString originalName;
    QString name;
    QString definition; // istruzione CREATE TRIGGER completa

    bool operator==(const DesignTrigger &) const = default;
};

struct TableDesign {
    Engine engine = Engine::SQLite;
    QString database; // MySQL, SQLite ("main")
    QString schema; // PostgreSQL
    QString originalName; // vuoto = tabella nuova
    QString name;
    QList<DesignColumn> columns;
    QString primaryKeyName; // PostgreSQL (nome del vincolo)
    QStringList primaryKey; // colonne, in ordine
    QList<DesignIndex> indexes;
    QList<DesignForeignKey> foreignKeys;
    QList<DesignCheck> checks;
    QList<DesignTrigger> triggers;
    QString comment; // MySQL, PostgreSQL
    // MySQL
    QString mysqlEngine;
    QString collation;
    QString autoIncrementValue; // prossimo valore; vuoto = invariato
    // SQLite
    bool withoutRowid = false;
    bool strict = false;

    bool isNew() const
    {
        return originalName.isEmpty();
    }
    bool operator==(const TableDesign &) const = default;
};

/// Istruzioni che applicano un progetto. pre e post stanno fuori dalla
/// transazione (SQLite: PRAGMA foreign_keys); body è in transazione se il
/// motore ha il DDL transazionale (PostgreSQL, SQLite).
struct DesignScript {
    QStringList pre;
    QStringList body;
    QStringList post;
    /// Senza transazione: istruzioni che ripristinano lo stato precedente se
    /// body fallisce (errori ignorati).
    QStringList undo;
    bool transactional = false;
    /// Avvisi da confermare (perdita di dati, conversioni).
    QStringList warnings;
    /// Note informative (come verrà applicata la modifica).
    QStringList notes;

    bool isEmpty() const
    {
        return body.isEmpty();
    }
    /// Testo per l'anteprima (istruzioni terminate da ";", con BEGIN/COMMIT).
    QString text() const;
};

/// Legge il progetto di una tabella esistente. Bloccante.
bool loadTableDesign(Connection *connection, const QString &database, const QString &schema, const QString &table, TableDesign *design, DbError *error);

/// Progetto vuoto per una tabella nuova (una colonna "id" chiave primaria).
TableDesign newTableDesign(Engine engine, const QString &database, const QString &schema);

/// false se il server accetta CHECK ma lo ignora (MySQL < 8.0.16, MariaDB
/// vecchie): information_schema.CHECK_CONSTRAINTS manca.
bool supportsCheckConstraints(Connection *connection);

/// Problemi che impediscono di generare l'SQL (nome mancante, colonne doppie…);
/// vuoto se il progetto è valido.
QStringList validateDesign(const TableDesign &design);

/// SQL che porta la tabella da `original` a `design` (CREATE se nuova).
/// original va ignorato per le tabelle nuove.
DesignScript designScript(const TableDesign &original, const TableDesign &design);

/// Esegue lo script: pre, body (in transazione se previsto; ROLLBACK al primo
/// errore), post. Bloccante. failedStatement: l'istruzione fallita.
bool runDesignScript(Connection *connection, const DesignScript &script, DbError *error, QString *failedStatement = nullptr);

/// Tipi proposti nel designer per il motore (testo, in minuscolo).
QStringList commonTypes(Engine engine);

} // namespace SQLNav::Core
