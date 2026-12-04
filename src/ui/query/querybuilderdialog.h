// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "core/sql/querybuilder.h"

#include <QDialog>
#include <QUuid>

class QGraphicsScene;
class QGraphicsView;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QStackedWidget;
class QTabBar;
class QTableWidget;
class QTreeWidget;
class QTreeWidgetItem;

namespace SQLNav::Ui
{

class ConnectionManager;
class QbTableBox;
class QbJoinLine;

/// Generatore visuale di query (scheda Query ▸ Query Builder): tabelle
/// trascinate dall'albero a sinistra, colonne spuntate, join trascinando una
/// colonna su quella di un'altra tabella (menu della linea: elimina, righe da
/// preservare), poi SELECT (alias), WHERE, GROUP BY, HAVING, ORDER BY e
/// anteprima. Con OK il testo va nell'editor.
class QueryBuilderDialog : public QDialog
{
    Q_OBJECT

public:
    QueryBuilderDialog(ConnectionManager *manager, const QUuid &connection, const QString &database, QWidget *parent = nullptr);
    ~QueryBuilderDialog() override;

    QString sql() const;
    const Core::QueryDesign &design() const
    {
        return m_design;
    }

    // Uso dai test (e dall'interfaccia).
    /// Aggiunge una tabella (o vista); le colonne arrivano in modo asincrono
    /// (segnale columnsLoaded). Restituisce l'indice nel progetto.
    int addTable(const QString &database, const QString &schema, const QString &name);
    void removeTable(int index);
    void setFieldChecked(int table, const QString &column, bool checked);
    bool isFieldChecked(int table, const QString &column) const;
    void addJoin(int left, const QString &leftColumn, int right, const QString &rightColumn);
    void setJoinType(int index, Core::QbJoinType type);
    void removeJoin(int index);
    void setFieldAlias(int field, const QString &alias);
    void setWhere(const QString &text);
    void setGroupBy(const QString &text);
    void setHaving(const QString &text);
    void addOrder(const QString &field, bool descending = false);
    /// Campi qualificati di tutte le tabelle (menu "Aggiungi campo").
    QStringList allFields() const;
    QTreeWidget *tree() const
    {
        return m_tree;
    }
    QGraphicsView *canvas() const
    {
        return m_canvas;
    }
    QString previewText() const;

Q_SIGNALS:
    void columnsLoaded(int table);

private:
    friend class QbTableBox;
    friend class QbJoinLine;
    friend class QbCanvas;

    void fillTree();
    void fillDatabase(QTreeWidgetItem *item);
    void treeItemExpanded(QTreeWidgetItem *item);
    void filterTree(const QString &text);
    void loadColumns(int table);
    void rebuildJoinLines();
    void refreshFieldsTable();
    void refreshOrderTable();
    void updatePreview();
    void designChanged();
    QPointF nextBoxPosition() const;
    void dropTable(const QString &database, const QString &schema, const QString &name, const QPointF &scenePos);
    /// Riquadro e riga (colonna) sotto il punto della scena; -1 se nessuno.
    int boxAt(const QPointF &scenePos, QString *column) const;
    void showJoinMenu(int join, const QPoint &globalPos);

    ConnectionManager *m_manager;
    QUuid m_id;
    QString m_database;
    Core::Engine m_engine;
    Core::QueryDesign m_design;
    QList<QbTableBox *> m_boxes; // parallelo a m_design.tables
    QList<QbJoinLine *> m_lines; // parallelo a m_design.joins
    QTreeWidget *m_tree = nullptr;
    QLineEdit *m_treeSearch = nullptr;
    QGraphicsScene *m_scene = nullptr;
    QGraphicsView *m_canvas = nullptr;
    QTabBar *m_tabs = nullptr;
    QStackedWidget *m_pages = nullptr;
    QTableWidget *m_fields = nullptr;
    QPlainTextEdit *m_where = nullptr;
    QPlainTextEdit *m_groupBy = nullptr;
    QPlainTextEdit *m_having = nullptr;
    QTableWidget *m_order = nullptr;
    QPushButton *m_addOrder = nullptr;
    QPlainTextEdit *m_preview = nullptr;
    bool m_updating = false;
};

} // namespace SQLNav::Ui
