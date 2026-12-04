// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

// Modello della vista ER (sola lettura) di un database o schema: tabelle con
// le colonne, chiave primaria e chiavi esterne fra le tabelle mostrate.
// Disposizione automatica dei riquadri, senza sovrapposizioni.

#include "core/driver/connection.h"

#include <QList>
#include <QPair>
#include <QPointF>
#include <QSizeF>
#include <QString>
#include <QStringList>

#include <functional>

namespace SQLNav::Core
{

struct ErColumn {
    QString name;
    QString type;
    bool primaryKey = false;
    bool foreignKey = false;
    bool notNull = false;
};

struct ErTable {
    QString name;
    QList<ErColumn> columns;
    QString error; // lettura non riuscita: il riquadro resta senza colonne
};

/// Chiave esterna: table(columns) → refTable(refColumns).
struct ErRelation {
    QString name;
    QString table;
    QStringList columns;
    QString refTable;
    QStringList refColumns;
};

struct ErModel {
    QList<ErTable> tables;
    QList<ErRelation> relations; // solo fra tabelle del modello

    int indexOf(const QString &table) const;
};

/// Legge le tabelle `tables` di database/schema. Bloccante. Un errore su una
/// tabella finisce in ErTable::error; false solo se manca la connessione o se
/// `cancelled` restituisce true (il modello resta parziale).
bool loadErModel(Connection *connection,
                 const QString &database,
                 const QString &schema,
                 const QStringList &tables,
                 ErModel *model,
                 DbError *error,
                 const std::function<bool()> &cancelled = {});

/// Posizioni (angolo in alto a sinistra) dei riquadri di dimensioni `sizes`:
/// le tabelle collegate (archi `edges`, indici in sizes) stanno vicine, i
/// gruppi più grandi per primi, a righe di larghezza proporzionata all'area.
/// Nessuna sovrapposizione; distanza minima `spacing`.
QList<QPointF> layoutErDiagram(const QList<QSizeF> &sizes, const QList<QPair<int, int>> &edges, qreal spacing = 60);

} // namespace SQLNav::Core
