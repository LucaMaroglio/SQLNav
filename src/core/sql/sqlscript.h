// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "core/driver/engine.h"

#include <QList>
#include <QString>

namespace SQLNav::Core
{

/// Elemento lessicale di uno script SQL.
struct SqlToken {
    enum class Type {
        Whitespace,
        Comment, // -- … , # … (MySQL), /* … */
        String, // '…', "…" (stringa in MySQL), $tag$…$tag$ (PostgreSQL)
        QuotedIdentifier, // `…`, "…" (PostgreSQL, SQLite), […] (SQLite)
        Number,
        Word, // parola chiave o identificatore
        Punctuation, // operatori e segni (anche di più caratteri: <=, ::, ||)
    };
    Type type = Type::Whitespace;
    int start = 0;
    int length = 0;
};

/// Scompone uno script nei suoi elementi secondo le regole del dialetto.
/// Stringhe e commenti non chiusi arrivano fino alla fine del testo.
QList<SqlToken> tokenizeSql(const QString &script, Engine engine);

/// Istruzione individuata in uno script.
struct SqlStatement {
    QString text; // senza delimitatore finale e senza spazi esterni
    int start = 0; // posizione del primo carattere di text nello script
    int end = 0; // posizione dopo l'ultimo carattere di text
    int delimiterEnd = 0; // posizione dopo il delimitatore (= end se manca)
    int line = 0; // riga (da 0) del primo carattere
};

/// Divide uno script in istruzioni.
///
/// - Il delimitatore è ";" fuori da stringhe, identificatori quotati e commenti.
/// - PostgreSQL: i corpi $tag$…$tag$ restano interi.
/// - MySQL/MariaDB: la riga `DELIMITER xx` cambia il delimitatore (come il client
///   mysql) e non è un'istruzione. Senza DELIMITER, i corpi BEGIN…END di
///   CREATE PROCEDURE/FUNCTION/TRIGGER/EVENT restano interi.
/// - SQLite: i corpi BEGIN…END di CREATE TRIGGER restano interi.
/// - Le istruzioni fatte solo di commenti vengono scartate.
QList<SqlStatement> splitSql(const QString &script, Engine engine);

/// Indice dell'istruzione che contiene la posizione (o la precedente più vicina);
/// -1 se non ce ne sono.
int statementIndexAt(const QList<SqlStatement> &statements, int position);

/// Formattazione leggibile: parole chiave maiuscole, una clausola per riga,
/// elenchi della SELECT e condizioni AND/OR rientrati. Commenti e stringhe
/// restano invariati.
QString formatSql(const QString &script, Engine engine);

/// Versione compatta: commenti rimossi (tranne /*! … */ di MySQL) e spazi ridotti.
QString minifySql(const QString &script, Engine engine);

/// Parole chiave SQL comuni ai tre dialetti più quelle specifiche (per
/// formattazione e completamento), in maiuscolo.
const QStringList &sqlKeywords(Engine engine);
/// Funzioni predefinite comuni (COUNT, COALESCE…), in maiuscolo.
const QStringList &sqlFunctions(Engine engine);

} // namespace SQLNav::Core
