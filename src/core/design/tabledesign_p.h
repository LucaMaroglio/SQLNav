// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

// Parti interne del designer di tabelle (analisi dei CREATE di SQLite).

#pragma once

#include "core/design/tabledesign.h"

#include <QHash>

namespace SQLNav::Core
{

struct SqliteColumnDef {
    QString collation;
    bool autoIncrement = false;
    QString generated;
    bool generatedStored = false;
};

struct SqliteCreateTable {
    QHash<QString, SqliteColumnDef> columns; // chiave: nome in minuscolo
    QList<DesignCheck> checks; // di tabella e di colonna
    QStringList foreignKeyNames; // nomi (anche vuoti) dei vincoli FOREIGN KEY e REFERENCES, in ordine
    bool withoutRowid = false;
    bool strict = false;
};

struct SqliteCreateIndex {
    QStringList columns;
    QString where;
};

SqliteCreateTable parseSqliteCreateTable(const QString &sql);
SqliteCreateIndex parseSqliteCreateIndex(const QString &sql);

/// Nome senza virgolette ("x", `x`, [x]) se è quotato.
QString unquoteIdentifier(const QString &text);

} // namespace SQLNav::Core
