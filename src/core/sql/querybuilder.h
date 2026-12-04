// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

// Modello del generatore visuale di query (Query builder): tabelle con le
// colonne scelte, join fra colonne, condizioni e ordinamento. Produce una
// SELECT per il motore della connessione.

#include "core/driver/engine.h"

#include <QList>
#include <QString>
#include <QStringList>

namespace SQLNav::Core
{

struct QbTable {
    QString database; // MySQL, SQLite (vuoto o "main" = principale)
    QString schema; // PostgreSQL
    QString name;
    QString alias; // vuoto = nessuno (assegnato se la tabella compare più volte)
    QStringList columns; // tutte, nell'ordine della tabella
};

/// Campo del SELECT: colonna (o "*") di una tabella del progetto.
struct QbField {
    int table = 0; // indice in QueryDesign::tables
    QString column; // "*" = tutte le colonne della tabella
    QString alias;

    bool operator==(const QbField &) const = default;
};

enum class QbJoinType {
    Inner, // solo le righe corrispondenti
    LeftPreserved, // tutte le righe di left, solo le corrispondenti di right
    RightPreserved, // tutte le righe di right, solo le corrispondenti di left
};

/// Collegamento fra due colonne (left.leftColumn = right.rightColumn).
struct QbJoin {
    int left = 0;
    QString leftColumn;
    int right = 0;
    QString rightColumn;
    QbJoinType type = QbJoinType::Inner;
};

struct QbOrder {
    QString field; // espressione (di solito un campo qualificato)
    bool descending = false;
};

struct QueryDesign {
    QList<QbTable> tables;
    QList<QbField> fields;
    QList<QbJoin> joins;
    QString where;
    QString groupBy;
    QString having;
    QList<QbOrder> orderBy;

    /// Toglie la tabella `index` con i suoi campi e join (gli indici delle
    /// tabelle successive scalano).
    void removeTable(int index);
    /// Alias automatici (nome_2, nome_3…) per le tabelle ripetute.
    void assignAliases();
};

/// Riferimento alla tabella nel FROM (es. `db`.tabella, schema.tabella).
QString qbTableReference(Engine engine, const QbTable &table);
/// Prefisso delle colonne della tabella (alias o riferimento).
QString qbTablePrefix(Engine engine, const QbTable &table);
/// Campo qualificato (prefisso.colonna, o prefisso.* ).
QString qbFieldName(Engine engine, const QueryDesign &design, int table, const QString &column);
/// Identificatore fra virgolette solo se serve (caratteri speciali, parola
/// riservata, PostgreSQL: maiuscole).
QString qbIdentifier(Engine engine, const QString &name);

/// Testo della SELECT. Senza campi: SELECT * (o prefisso.* con più tabelle).
/// Le tabelle collegate da join seguono la prima con JOIN … ON; quelle
/// scollegate sono separate da virgole.
QString buildQuery(Engine engine, const QueryDesign &design);

} // namespace SQLNav::Core
