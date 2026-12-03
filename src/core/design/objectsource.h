// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "core/catalog/catalog.h"
#include "core/design/tabledesign.h"

#include <optional>

namespace SQLNav::Core
{

// Viste e routine si modificano come testo: l'istruzione CREATE completa.
// Il salvataggio dipende dal motore:
//   - PostgreSQL: CREATE OR REPLACE in transazione (si conservano i permessi e
//     gli oggetti che dipendono dalla routine, come i trigger); le viste
//     materializzate si eliminano e ricreano.
//   - MySQL/MariaDB: viste con CREATE OR REPLACE; routine eliminate e ricreate,
//     con il ripristino della vecchia definizione se la nuova non si crea.
//   - SQLite: DROP VIEW + CREATE VIEW in transazione.
// Un nome diverso nel testo crea un oggetto nuovo ed elimina il vecchio.

/// Testo modificabile di una vista o routine (senza DEFINER né ";" finale).
/// Bloccante.
bool loadObjectSource(Connection *connection, const ObjectRef &object, QString *sql, DbError *error);

/// Modello di testo per un oggetto nuovo.
QString newObjectSource(Engine engine, ObjectKind kind, const QString &database, const QString &schema);

/// Tipo e nome dell'oggetto definito da un testo CREATE (schema vuoto se non
/// indicato; PostgreSQL: nomi senza virgolette in minuscolo). nullopt se il
/// testo non è un CREATE di vista o routine. arguments: testo tra le parentesi
/// (routine).
std::optional<ObjectRef> parseObjectHeader(Engine engine, const QString &sql);

/// SQL che sostituisce `original` (nome vuoto = oggetto nuovo) con la
/// definizione `sql`. originalSql: testo letto all'apertura (per il ripristino).
DesignScript objectSaveScript(Engine engine, const ObjectRef &original, const QString &originalSql, const QString &sql);

} // namespace SQLNav::Core
