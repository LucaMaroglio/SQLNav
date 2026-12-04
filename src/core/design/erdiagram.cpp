// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "core/design/erdiagram.h"

#include "core/design/tabledesign.h"

#include <KLocalizedString>

#include <QHash>
#include <QSet>

#include <algorithm>
#include <cmath>

namespace SQLNav::Core
{

int ErModel::indexOf(const QString &table) const
{
    for (int i = 0; i < tables.size(); ++i) {
        if (tables.at(i).name == table) {
            return i;
        }
    }
    return -1;
}

bool loadErModel(Connection *connection,
                 const QString &database,
                 const QString &schema,
                 const QStringList &tables,
                 ErModel *model,
                 DbError *error,
                 const std::function<bool()> &cancelled)
{
    model->tables.clear();
    model->relations.clear();
    if (!connection) {
        if (error->message.isEmpty()) {
            error->message = i18n("The connection is not available.");
        }
        return false;
    }
    const QSet<QString> wanted(tables.cbegin(), tables.cend());
    for (const QString &name : tables) {
        if (cancelled && cancelled()) {
            return false;
        }
        ErTable t;
        t.name = name;
        TableDesign d;
        DbError e;
        if (!loadTableDesign(connection, database, schema, name, &d, &e)) {
            t.error = e.message.isEmpty() ? i18n("Cannot read the table structure.") : e.message;
            model->tables.append(t);
            continue;
        }
        QSet<QString> fkColumns;
        for (const DesignForeignKey &fk : std::as_const(d.foreignKeys)) {
            for (const QString &c : fk.columns) {
                fkColumns.insert(c);
            }
            // Solo relazioni fra tabelle mostrate dello stesso database/schema.
            if ((!fk.refSchema.isEmpty() && fk.refSchema != schema) || !wanted.contains(fk.refTable)) {
                continue;
            }
            ErRelation r;
            r.name = fk.name;
            r.table = name;
            r.columns = fk.columns;
            r.refTable = fk.refTable;
            r.refColumns = fk.refColumns;
            model->relations.append(r);
        }
        for (const DesignColumn &c : std::as_const(d.columns)) {
            ErColumn col;
            col.name = c.name;
            col.type = c.type;
            col.primaryKey = d.primaryKey.contains(c.name);
            col.foreignKey = fkColumns.contains(c.name);
            col.notNull = c.notNull;
            t.columns.append(col);
        }
        model->tables.append(t);
    }
    return true;
}

QList<QPointF> layoutErDiagram(const QList<QSizeF> &sizes, const QList<QPair<int, int>> &edges, qreal spacing)
{
    const int n = int(sizes.size());
    QList<QPointF> positions(n);
    if (n == 0) {
        return positions;
    }
    // Vicini (senza duplicati e senza autoriferimenti).
    QList<QList<int>> neighbours(n);
    for (const auto &[a, b] : edges) {
        if (a < 0 || b < 0 || a >= n || b >= n || a == b) {
            continue;
        }
        if (!neighbours[a].contains(b)) {
            neighbours[a].append(b);
            neighbours[b].append(a);
        }
    }
    auto degree = [&neighbours](int i) {
        return int(neighbours.at(i).size());
    };
    // Gruppi collegati, ognuno in ordine di visita in ampiezza dal nodo con più
    // collegamenti; i vicini dal più collegato.
    QList<bool> seen(n, false);
    QList<QList<int>> groups;
    QList<int> starts(n);
    for (int i = 0; i < n; ++i) {
        starts[i] = i;
    }
    std::stable_sort(starts.begin(), starts.end(), [&degree](int a, int b) {
        return degree(a) > degree(b);
    });
    for (const int start : std::as_const(starts)) {
        if (seen.at(start)) {
            continue;
        }
        QList<int> group{start};
        seen[start] = true;
        for (int k = 0; k < group.size(); ++k) {
            QList<int> next = neighbours.at(group.at(k));
            std::stable_sort(next.begin(), next.end(), [&degree](int a, int b) {
                return degree(a) > degree(b);
            });
            for (const int m : std::as_const(next)) {
                if (!seen.at(m)) {
                    seen[m] = true;
                    group.append(m);
                }
            }
        }
        groups.append(group);
    }
    // Gruppi più grandi prima; le tabelle isolate in fondo, nell'ordine dato.
    std::stable_sort(groups.begin(), groups.end(), [](const QList<int> &a, const QList<int> &b) {
        return a.size() > b.size();
    });
    QList<int> order;
    for (const QList<int> &g : std::as_const(groups)) {
        order.append(g);
    }

    // A righe: larghezza circa 1,6 volte il lato del quadrato di pari area.
    qreal area = 0;
    qreal widest = 0;
    for (const QSizeF &s : sizes) {
        area += (s.width() + spacing) * (s.height() + spacing);
        widest = std::max(widest, s.width());
    }
    const qreal rowWidth = std::max(widest, std::sqrt(area * 1.6));
    qreal x = 0;
    qreal y = 0;
    qreal rowHeight = 0;
    for (const int i : std::as_const(order)) {
        const QSizeF s = sizes.at(i);
        if (x > 0 && x + s.width() > rowWidth) {
            x = 0;
            y += rowHeight + spacing;
            rowHeight = 0;
        }
        positions[i] = QPointF(x, y);
        x += s.width() + spacing;
        rowHeight = std::max(rowHeight, s.height());
    }
    return positions;
}

} // namespace SQLNav::Core
