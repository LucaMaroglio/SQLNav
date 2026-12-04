// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

// Confronto e sincronizzazione della struttura di due database (o schemi
// PostgreSQL) dello stesso tipo: la destinazione diventa come l'origine.
//
// - Tabelle: si leggono i progetti del designer (loadTableDesign) dei due
//   lati; quello d'origine, con i nomi della destinazione, diventa il
//   progetto "dopo" e designScript() produce CREATE o ALTER. Colonne, indici,
//   chiavi esterne, check e trigger si abbinano per nome.
// - Viste e routine: testo CREATE (loadObjectSource), con i riferimenti al
//   database/schema d'origine portati su quello di destinazione.
// - Oggetti solo nella destinazione: DROP (non selezionati in partenza).
//
// Lo script di distribuzione è un testo: si può modificare prima di
// eseguirlo, istruzione per istruzione (splitSql).

#include "core/catalog/catalog.h"
#include "core/design/tabledesign.h"

#include <QList>
#include <QString>

namespace SQLNav::Core
{

enum class SyncOperation {
    Modify,
    Create,
    Drop,
    None,
};

struct SyncOptions {
    bool tables = true;
    bool views = true;
    bool routines = true; // funzioni e procedure
    bool indexes = true;
    bool foreignKeys = true;
    bool checks = true;
    bool triggers = true;
    bool comments = true;
    bool collations = true; // collation di tabella e colonne (MySQL)
    bool autoIncrement = false; // MySQL: prossimo valore AUTO_INCREMENT
    bool tableOptions = true; // MySQL: ENGINE; SQLite: WITHOUT ROWID, STRICT
};

/// Lato del confronto: database (MySQL, SQLite: "main") e schema (PostgreSQL).
struct SyncSide {
    QString database;
    QString schema;
};

struct SyncItem {
    SyncOperation operation = SyncOperation::None;
    ObjectKind kind = ObjectKind::Table;
    QString name;
    QString arguments; // funzioni PostgreSQL
    QString sourceDdl; // per il confronto affiancato (vuoto se l'oggetto manca)
    QString targetDdl;
    DesignScript script; // vuoto per None
    bool selected = false; // Modify e Create sì, Drop no
    QString error; // lettura non riuscita: l'oggetto non si sincronizza
    QStringList references; // tabelle nuove: tabelle riferite dalle chiavi esterne
    // PostgreSQL, viste presenti nella destinazione: una vista blocca le
    // modifiche alle colonne che usa, quindi si elimina e si ricrea quando
    // cambia lei o una tabella/vista che nomina (dependsOn).
    QStringList dependsOn;
    QString dropSql;
    DesignScript createScript;

    QString displayName() const;
};

/// true se si possono confrontare (stesso motore; MySQL e MariaDB fra loro).
bool canSynchronize(Engine source, Engine target);

/// Confronta origine e destinazione. Bloccante; le due connessioni devono
/// essere aperte sui rispettivi database. Gli elementi sono ordinati per
/// tipo e nome; un errore di lettura di un oggetto finisce in item.error.
bool compareStructure(Connection *source,
                      const SyncSide &sourceSide,
                      Connection *target,
                      const SyncSide &targetSide,
                      const SyncOptions &options,
                      QList<SyncItem> *items,
                      DbError *error);

/// Script degli elementi selezionati, nell'ordine di esecuzione: eliminazioni
/// (viste, tabelle, routine), routine, tabelle (le nuove dopo quelle a cui
/// fanno riferimento), viste. MySQL: fra SET FOREIGN_KEY_CHECKS=0 e =1.
/// PostgreSQL: SET check_function_bodies = false all'inizio; le viste da
/// modificare, e quelle che dipendono da tabelle o viste modificate, si
/// eliminano prima delle tabelle e si ricreano alla fine.
QString deploymentScript(Engine targetEngine, const QList<SyncItem> &items);

/// Porta i riferimenti qualificati (`db`.x, "schema".x, schema.x) da un
/// database/schema all'altro in un testo SQL. Stringhe e commenti restano.
QString remapQualifier(Engine engine, const QString &sql, const QString &from, const QString &to);

} // namespace SQLNav::Core
