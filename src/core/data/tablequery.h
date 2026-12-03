// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "core/catalog/catalog.h"
#include "core/driver/sqldialect.h"

#include <QList>
#include <QString>
#include <QStringList>

#include <optional>

namespace SQLNav::Core
{

/// Operatori del filtro visuale.
enum class FilterOperator {
    Equal,
    NotEqual,
    Less,
    LessOrEqual,
    Greater,
    GreaterOrEqual,
    Contains,
    NotContains,
    BeginsWith,
    NotBeginsWith,
    EndsWith,
    NotEndsWith,
    IsNull,
    IsNotNull,
    IsEmpty,
    IsNotEmpty,
    Between,
    NotBetween,
    InList,
    NotInList,
    Custom, // espressione SQL scritta dall'utente, inserita così com'è
};

/// Numero di valori richiesti dall'operatore (0, 1 o 2).
int filterOperandCount(FilterOperator op);
QString filterOperatorId(FilterOperator op);
std::optional<FilterOperator> filterOperatorFromId(const QString &id);

/// Una condizione del filtro.
///
/// I valori sono testo: il server li converte nel tipo della colonna.
/// Per Contains/BeginsWith/EndsWith i caratteri % e _ restano caratteri jolly.
/// Per InList i valori sono separati da virgole.
struct FilterCondition {
    bool enabled = true;
    QString column;
    FilterOperator op = FilterOperator::Equal;
    QString value;
    QString value2; // secondo estremo di Between/NotBetween
    bool operator==(const FilterCondition &) const = default;
};

struct Filter {
    bool matchAll = true; // true: AND tra le condizioni; false: OR
    QList<FilterCondition> conditions;

    /// true se almeno una condizione è attiva.
    bool isActive() const;
    bool operator==(const Filter &) const = default;
};

struct SortKey {
    QString column;
    bool ascending = true;
    bool operator==(const SortKey &) const = default;
};

/// Nome della colonna nascosta con il rowid di SQLite, usata come chiave
/// delle tabelle senza chiave primaria.
inline constexpr char RowidColumn[] = "__sqlnav_rowid";

/// Query sui dati di una tabella o vista, con filtro, ordinamento e pagina.
struct TableQuery {
    ObjectRef object;
    bool withRowid = false; // SQLite: aggiunge rowid AS "__sqlnav_rowid"
    Filter filter;
    QList<SortKey> sort;
    qint64 offset = 0;
    qint64 limit = 1000; // < 0 = tutte le righe

    /// Nome qualificato della tabella per il dialetto.
    static QString tableName(const SqlDialect &dialect, const ObjectRef &object);
    /// Espressione WHERE (senza la parola chiave); vuota se il filtro non è attivo.
    QString whereClause(const SqlDialect &dialect) const;
    QString selectSql(const SqlDialect &dialect) const;
    QString countSql(const SqlDialect &dialect) const;
};

/// Modifica di una riga raccolta dalla griglia.
struct RowEdit {
    enum class Kind {
        Insert,
        Update,
        Delete,
    };
    Kind kind = Kind::Update;
    /// Valori originali delle colonne chiave (Update, Delete), nello stesso
    /// ordine di EditTarget::keyColumns.
    QVariantList key;
    /// Colonne modificate (Update) o impostate (Insert), con i nuovi valori.
    QList<std::pair<QString, QVariant>> values;
};

/// Tabella su cui si applicano le modifiche.
struct EditTarget {
    ObjectRef object;
    /// Colonne che identificano la riga: chiave primaria, o "rowid" per le
    /// tabelle SQLite senza chiave primaria. Vuoto = solo inserimenti.
    QStringList keyColumns;
};

/// Istruzioni SQL per un insieme di modifiche, una per riga, nell'ordine:
/// eliminazioni, aggiornamenti, inserimenti. Ogni istruzione termina con ";".
QStringList buildEditStatements(const SqlDialect &dialect, const EditTarget &target, const QList<RowEdit> &edits);

/// Esito di applyEdits().
struct ApplyResult {
    bool ok = false;
    int failedStatement = -1; // indice dell'istruzione fallita
    DbError error;
};

/// Esegue le istruzioni in un'unica transazione. Ogni UPDATE e DELETE deve
/// toccare esattamente una riga: altrimenti la transazione viene annullata
/// (riga già modificata o eliminata da altri, chiave non univoca).
/// Bloccante: da chiamare in un thread di lavoro con il lock della sessione.
ApplyResult applyEdits(Connection *connection, const QStringList &statements);

} // namespace SQLNav::Core
