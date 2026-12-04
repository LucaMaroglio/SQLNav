// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "ui/query/querybuilderdialog.h"

#include "core/catalog/catalog.h"
#include "ui/catalog/catalogui.h"
#include "ui/connection/connectionmanager.h"
#include "ui/icons.h"

#include <KConfigGroup>
#include <KLocalizedString>
#include <KSharedConfig>

#include <QActionGroup>
#include <QApplication>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDragEnterEvent>
#include <QFontDatabase>
#include <QGraphicsItem>
#include <QGraphicsLineItem>
#include <QGraphicsScene>
#include <QGraphicsSceneMouseEvent>
#include <QGraphicsView>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMimeData>
#include <QPainter>
#include <QPainterPathStroker>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSplitter>
#include <QStackedWidget>
#include <QStyleOptionButton>
#include <QTabBar>
#include <QTableWidget>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <memory>

namespace SQLNav::Ui
{

using namespace SQLNav::Core;

namespace
{
const char kMimeType[] = "application/x-sqlnav-query-builder-table";
constexpr int KindRole = Qt::UserRole + 1; // 0 database, 1 schema, 2 tabella/vista, 3 segnaposto
constexpr int DatabaseRole = Qt::UserRole + 2;
constexpr int SchemaRole = Qt::UserRole + 3;
constexpr int NameRole = Qt::UserRole + 4;
constexpr qreal kBoxWidth = 190;
constexpr qreal kHeader = 22;
constexpr qreal kRow = 20;
constexpr qreal kCheck = 20; // colonna della casella di spunta
const char kConfigGroup[] = "QueryBuilder";

QString star()
{
    return QStringLiteral("*");
}

/// Albero delle tabelle: si trascinano sul diagramma.
class QbTree : public QTreeWidget
{
public:
    using QTreeWidget::QTreeWidget;

protected:
    QStringList mimeTypes() const override
    {
        return {QString::fromLatin1(kMimeType)};
    }
    QMimeData *mimeData(const QList<QTreeWidgetItem *> &items) const override
    {
        if (items.isEmpty() || items.first()->data(0, KindRole).toInt() != 2) {
            return nullptr;
        }
        const QTreeWidgetItem *i = items.first();
        auto *data = new QMimeData;
        const QStringList parts{i->data(0, DatabaseRole).toString(), i->data(0, SchemaRole).toString(), i->data(0, NameRole).toString()};
        data->setData(QString::fromLatin1(kMimeType), parts.join(QChar(0x1f)).toUtf8());
        return data;
    }
};
} // namespace

// --- Riquadro di una tabella ------------------------------------------------------

class QbTableBox : public QGraphicsItem
{
public:
    QbTableBox(QueryBuilderDialog *dialog, const QString &title, int serial)
        : m_dialog(dialog)
        , m_title(title)
        , m_serial(serial)
    {
        setFlags(ItemIsMovable | ItemSendsGeometryChanges);
        setAcceptHoverEvents(true);
    }

    int index = 0;
    int serial() const
    {
        return m_serial;
    }
    void setTitle(const QString &title)
    {
        m_title = title;
        update();
    }
    void setColumns(const QStringList &columns, const QString &error)
    {
        prepareGeometryChange();
        m_columns = columns;
        m_error = error;
        m_loading = false;
        setToolTip(error);
    }
    /// Righe: "*" e poi le colonne.
    int rowCount() const
    {
        return m_loading || !m_error.isEmpty() ? 1 : int(m_columns.size()) + 1;
    }
    QString rowColumn(int row) const
    {
        if (m_loading || !m_error.isEmpty() || row < 0 || row > m_columns.size()) {
            return {};
        }
        return row == 0 ? star() : m_columns.at(row - 1);
    }
    /// Riga della colonna (-1 se manca); y del suo centro in coordinate dell'elemento.
    qreal rowCentre(const QString &column) const
    {
        const int row = column == star() ? 0 : int(m_columns.indexOf(column)) + 1;
        return kHeader + std::max(row, 0) * kRow + kRow / 2;
    }
    int rowAt(const QPointF &local) const
    {
        if (local.y() < kHeader || local.x() < 0 || local.x() > kBoxWidth) {
            return -1;
        }
        const int row = int((local.y() - kHeader) / kRow);
        return row < rowCount() ? row : -1;
    }
    QRectF boundingRect() const override
    {
        return QRectF(-2, -2, kBoxWidth + 4, kHeader + rowCount() * kRow + 8);
    }

    void paint(QPainter *painter, const QStyleOptionGraphicsItem *, QWidget *widget) override
    {
        const QPalette pal = widget ? widget->palette() : QApplication::palette();
        const QRectF box(0, 0, kBoxWidth, kHeader + rowCount() * kRow + 4);
        painter->setRenderHint(QPainter::Antialiasing);
        QPainterPath outline;
        outline.addRoundedRect(box, 4, 4);
        painter->fillPath(outline, pal.color(QPalette::Base));
        QPainterPath top;
        top.addRect(QRectF(0, 0, kBoxWidth, kHeader));
        painter->fillPath(outline.intersected(top), pal.color(QPalette::Highlight));
        painter->setPen(QPen(pal.color(QPalette::Highlight), 1.5));
        painter->drawPath(outline);
        // Chiusura (×) e titolo.
        painter->setPen(pal.color(QPalette::HighlightedText));
        QFont bold = painter->font();
        bold.setBold(true);
        painter->setFont(bold);
        painter->drawText(QRectF(4, 0, 16, kHeader), Qt::AlignCenter, QStringLiteral("×"));
        const QRectF titleRect(22, 0, kBoxWidth - 28, kHeader);
        painter->drawText(titleRect, Qt::AlignVCenter | Qt::AlignLeft, QFontMetricsF(bold).elidedText(m_title, Qt::ElideMiddle, titleRect.width()));
        QFont normal = bold;
        normal.setBold(false);
        painter->setFont(normal);
        painter->setPen(pal.color(QPalette::Text));
        if (m_loading || !m_error.isEmpty()) {
            painter->setPen(pal.color(QPalette::PlaceholderText));
            painter->drawText(QRectF(8, kHeader, kBoxWidth - 16, kRow),
                              Qt::AlignVCenter,
                              QFontMetricsF(normal).elidedText(m_loading ? i18n("Loading…") : m_error, Qt::ElideRight, kBoxWidth - 16));
            return;
        }
        for (int r = 0; r < rowCount(); ++r) {
            const QString column = rowColumn(r);
            const qreal y = kHeader + r * kRow;
            if (r == m_hoverRow) {
                QColor hover = pal.color(QPalette::Highlight);
                hover.setAlphaF(0.12);
                painter->fillRect(QRectF(1, y, kBoxWidth - 2, kRow), hover);
            }
            // Casella disegnata qui: lo stile la disegna bene solo per un QCheckBox.
            const QRectF cb(5.5, y + 3.5, 13, 13);
            const bool on = m_dialog->isFieldChecked(index, column);
            painter->setPen(QPen(on ? pal.color(QPalette::Highlight) : pal.color(QPalette::Mid), 1));
            painter->setBrush(on ? pal.color(QPalette::Highlight) : pal.color(QPalette::Base));
            painter->drawRoundedRect(cb, 2.5, 2.5);
            if (on) {
                QPainterPath tick;
                tick.moveTo(cb.left() + 3, cb.center().y());
                tick.lineTo(cb.left() + 5.5, cb.bottom() - 3.5);
                tick.lineTo(cb.right() - 2.5, cb.top() + 3.5);
                painter->setPen(QPen(pal.color(QPalette::HighlightedText), 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
                painter->setBrush(Qt::NoBrush);
                painter->drawPath(tick);
            }
            painter->setPen(pal.color(QPalette::Text));
            const QRectF text(kCheck + 6, y, kBoxWidth - kCheck - 10, kRow);
            painter->drawText(text, Qt::AlignVCenter | Qt::AlignLeft, QFontMetricsF(normal).elidedText(column, Qt::ElideRight, text.width()));
        }
    }

protected:
    QVariant itemChange(GraphicsItemChange change, const QVariant &value) override
    {
        if (change == ItemPositionHasChanged && m_dialog) {
            m_dialog->rebuildJoinLines();
        }
        return QGraphicsItem::itemChange(change, value);
    }
    void hoverMoveEvent(QGraphicsSceneHoverEvent *event) override
    {
        const int row = rowAt(event->pos());
        if (row != m_hoverRow) {
            m_hoverRow = row;
            update();
        }
    }
    void hoverLeaveEvent(QGraphicsSceneHoverEvent *) override
    {
        m_hoverRow = -1;
        update();
    }
    void mousePressEvent(QGraphicsSceneMouseEvent *event) override
    {
        const QPointF p = event->pos();
        if (event->button() != Qt::LeftButton) {
            event->ignore();
            return;
        }
        if (p.y() < kHeader) {
            if (p.x() < 22) {
                // Chiusura: fuori dall'evento (l'elemento viene eliminato).
                QTimer::singleShot(0, m_dialog, [dialog = m_dialog, serial = m_serial] {
                    for (int i = 0; i < dialog->m_boxes.size(); ++i) {
                        if (dialog->m_boxes.at(i)->serial() == serial) {
                            dialog->removeTable(i);
                            return;
                        }
                    }
                });
                event->accept();
                return;
            }
            QGraphicsItem::mousePressEvent(event); // spostamento
            return;
        }
        const int row = rowAt(p);
        const QString column = rowColumn(row);
        if (column.isEmpty()) {
            event->accept();
            return;
        }
        if (p.x() < kCheck + 2) {
            m_dialog->setFieldChecked(index, column, !m_dialog->isFieldChecked(index, column));
            event->accept();
            return;
        }
        // Trascinamento verso la colonna di un'altra tabella: join.
        if (column != star()) {
            m_joinColumn = column;
            m_pressPos = event->scenePos();
            m_temp = new QGraphicsLineItem;
            m_temp->setPen(QPen(QApplication::palette().color(QPalette::Highlight), 1.5, Qt::DashLine));
            m_temp->setZValue(10);
            scene()->addItem(m_temp);
            const QPointF from = mapToScene(QPointF(kBoxWidth, rowCentre(column)));
            m_temp->setLine(QLineF(from, from));
        }
        event->accept();
    }
    void mouseMoveEvent(QGraphicsSceneMouseEvent *event) override
    {
        if (m_temp) {
            m_temp->setLine(QLineF(m_temp->line().p1(), event->scenePos()));
            return;
        }
        QGraphicsItem::mouseMoveEvent(event);
    }
    void mouseReleaseEvent(QGraphicsSceneMouseEvent *event) override
    {
        if (m_temp) {
            delete m_temp;
            m_temp = nullptr;
            QString column;
            const int target = m_dialog->boxAt(event->scenePos(), &column);
            if (target >= 0 && target != index && !column.isEmpty() && column != star()) {
                m_dialog->addJoin(index, m_joinColumn, target, column);
            }
            m_joinColumn.clear();
            return;
        }
        QGraphicsItem::mouseReleaseEvent(event);
    }
    void mouseDoubleClickEvent(QGraphicsSceneMouseEvent *event) override
    {
        // Doppio clic sul nome della colonna: come la casella.
        const QString column = rowColumn(rowAt(event->pos()));
        if (!column.isEmpty() && event->pos().x() >= kCheck + 2) {
            m_dialog->setFieldChecked(index, column, !m_dialog->isFieldChecked(index, column));
        }
    }

private:
    QueryBuilderDialog *m_dialog;
    QString m_title;
    int m_serial;
    QStringList m_columns;
    QString m_error;
    bool m_loading = true;
    int m_hoverRow = -1;
    QString m_joinColumn;
    QPointF m_pressPos;
    QGraphicsLineItem *m_temp = nullptr;
};

// --- Linea di un join ------------------------------------------------------------------

class QbJoinLine : public QGraphicsItem
{
public:
    QbJoinLine(QueryBuilderDialog *dialog, int index)
        : m_dialog(dialog)
        , m_index(index)
    {
        setZValue(-1);
        setAcceptHoverEvents(true);
        const QbJoin &j = dialog->m_design.joins.at(index);
        const QbTableBox *a = dialog->m_boxes.at(j.left);
        const QbTableBox *b = dialog->m_boxes.at(j.right);
        QPointF pa = a->mapToScene(QPointF(0, a->rowCentre(j.leftColumn)));
        QPointF pb = b->mapToScene(QPointF(0, b->rowCentre(j.rightColumn)));
        // Lati vicini: destra del riquadro a sinistra, sinistra dell'altro.
        if (a->pos().x() + kBoxWidth / 2 < b->pos().x() + kBoxWidth / 2) {
            pa.rx() += kBoxWidth;
            m_leftDir = 1;
            m_rightDir = -1;
        } else {
            pb.rx() += kBoxWidth;
            m_leftDir = -1;
            m_rightDir = 1;
        }
        m_a = pa;
        m_b = pb;
        m_path.moveTo(pa);
        m_path.lineTo(pa + QPointF(m_leftDir * 12, 0));
        m_path.lineTo(pb + QPointF(m_rightDir * 12, 0));
        m_path.lineTo(pb);
        QPainterPathStroker stroker;
        stroker.setWidth(8);
        m_shape = stroker.createStroke(m_path);
        QString type;
        switch (j.type) {
        case QbJoinType::Inner:
            type = i18n("Only intersection");
            break;
        case QbJoinType::LeftPreserved:
            type = i18n("All rows from %1", dialog->m_design.tables.at(j.left).name);
            break;
        case QbJoinType::RightPreserved:
            type = i18n("All rows from %1", dialog->m_design.tables.at(j.right).name);
            break;
        }
        setToolTip(qbFieldName(dialog->m_engine, dialog->m_design, j.left, j.leftColumn) + QStringLiteral(" = ")
                   + qbFieldName(dialog->m_engine, dialog->m_design, j.right, j.rightColumn) + QLatin1Char('\n') + type);
    }

    QRectF boundingRect() const override
    {
        return m_path.boundingRect().adjusted(-8, -8, 8, 8);
    }
    QPainterPath shape() const override
    {
        return m_shape;
    }
    void paint(QPainter *painter, const QStyleOptionGraphicsItem *, QWidget *widget) override
    {
        const QPalette pal = widget ? widget->palette() : QApplication::palette();
        const QColor color = m_hover ? pal.color(QPalette::Highlight) : pal.color(QPalette::Text);
        painter->setRenderHint(QPainter::Antialiasing);
        painter->setPen(QPen(color, m_hover ? 2.5 : 1.5));
        painter->drawPath(m_path);
        // Lato preservato (tutte le righe): pallino pieno.
        const QbJoinType type = m_dialog->m_design.joins.at(m_index).type;
        painter->setBrush(color);
        if (type == QbJoinType::LeftPreserved) {
            painter->drawEllipse(m_a + QPointF(m_leftDir * 6, 0), 3.5, 3.5);
        } else if (type == QbJoinType::RightPreserved) {
            painter->drawEllipse(m_b + QPointF(m_rightDir * 6, 0), 3.5, 3.5);
        }
    }

protected:
    void hoverEnterEvent(QGraphicsSceneHoverEvent *) override
    {
        m_hover = true;
        update();
    }
    void hoverLeaveEvent(QGraphicsSceneHoverEvent *) override
    {
        m_hover = false;
        update();
    }
    void contextMenuEvent(QGraphicsSceneContextMenuEvent *event) override
    {
        // Fuori dall'evento: dal menu la linea può essere eliminata.
        QTimer::singleShot(0, m_dialog, [dialog = m_dialog, index = m_index, pos = event->screenPos()] {
            dialog->showJoinMenu(index, pos);
        });
        event->accept();
    }

private:
    QueryBuilderDialog *m_dialog;
    int m_index;
    QPainterPath m_path;
    QPainterPath m_shape;
    QPointF m_a;
    QPointF m_b;
    qreal m_leftDir = 1;
    qreal m_rightDir = -1;
    bool m_hover = false;
};

// --- Area del diagramma: accetta le tabelle trascinate dall'albero ----------------

class QbCanvas : public QGraphicsView
{
public:
    QbCanvas(QueryBuilderDialog *dialog, QGraphicsScene *scene)
        : QGraphicsView(scene, dialog)
        , m_dialog(dialog)
    {
        setObjectName(QStringLiteral("qb_canvas"));
        setAcceptDrops(true);
        setAlignment(Qt::AlignLeft | Qt::AlignTop);
        setRenderHint(QPainter::Antialiasing);
    }

protected:
    void dragEnterEvent(QDragEnterEvent *event) override
    {
        if (event->mimeData()->hasFormat(QString::fromLatin1(kMimeType))) {
            event->acceptProposedAction();
        } else {
            QGraphicsView::dragEnterEvent(event);
        }
    }
    void dragMoveEvent(QDragMoveEvent *event) override
    {
        if (event->mimeData()->hasFormat(QString::fromLatin1(kMimeType))) {
            event->acceptProposedAction();
        } else {
            QGraphicsView::dragMoveEvent(event);
        }
    }
    void dropEvent(QDropEvent *event) override
    {
        if (!event->mimeData()->hasFormat(QString::fromLatin1(kMimeType))) {
            QGraphicsView::dropEvent(event);
            return;
        }
        const QStringList parts = QString::fromUtf8(event->mimeData()->data(QString::fromLatin1(kMimeType))).split(QChar(0x1f));
        if (parts.size() == 3) {
            m_dialog->dropTable(parts.at(0), parts.at(1), parts.at(2), mapToScene(event->position().toPoint()));
        }
        event->acceptProposedAction();
    }
    void drawBackground(QPainter *painter, const QRectF &rect) override
    {
        painter->fillRect(rect, palette().color(QPalette::AlternateBase));
    }

private:
    QueryBuilderDialog *m_dialog;
};

// --- Finestra --------------------------------------------------------------------------

QueryBuilderDialog::QueryBuilderDialog(ConnectionManager *manager, const QUuid &connection, const QString &database, QWidget *parent)
    : QDialog(parent)
    , m_manager(manager)
    , m_id(connection)
    , m_database(database)
    , m_engine(manager->engine(connection))
{
    setWindowTitle(i18n("Query Builder"));
    setObjectName(QStringLiteral("query_builder"));

    // Sinistra: database e tabelle.
    auto *left = new QWidget(this);
    auto *leftBox = new QVBoxLayout(left);
    leftBox->setContentsMargins(0, 0, 0, 0);
    m_tree = new QbTree(left);
    m_tree->setObjectName(QStringLiteral("qb_tree"));
    m_tree->setHeaderHidden(true);
    m_tree->setDragEnabled(true);
    m_tree->setDragDropMode(QAbstractItemView::DragOnly);
    m_treeSearch = new QLineEdit(left);
    m_treeSearch->setPlaceholderText(i18n("Search…"));
    m_treeSearch->setClearButtonEnabled(true);
    leftBox->addWidget(m_tree, 1);
    leftBox->addWidget(m_treeSearch);
    connect(m_treeSearch, &QLineEdit::textChanged, this, &QueryBuilderDialog::filterTree);
    connect(m_tree, &QTreeWidget::itemExpanded, this, &QueryBuilderDialog::treeItemExpanded);
    connect(m_tree, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem *item) {
        if (item->data(0, KindRole).toInt() == 2) {
            addTable(item->data(0, DatabaseRole).toString(), item->data(0, SchemaRole).toString(), item->data(0, NameRole).toString());
        }
    });

    // Diagramma.
    m_scene = new QGraphicsScene(this);
    m_canvas = new QbCanvas(this, m_scene);

    // Sotto: clausole.
    auto *bottom = new QWidget(this);
    auto *bottomBox = new QVBoxLayout(bottom);
    bottomBox->setContentsMargins(0, 4, 0, 0);
    m_tabs = new QTabBar(bottom);
    m_tabs->setObjectName(QStringLiteral("qb_tabs"));
    m_tabs->setExpanding(false);
    m_tabs->setDocumentMode(true);
    for (const QString &t : {QStringLiteral("SELECT"),
                             QStringLiteral("WHERE"),
                             QStringLiteral("GROUP BY"),
                             QStringLiteral("HAVING"),
                             QStringLiteral("ORDER BY"),
                             i18n("SQL Preview")}) {
        m_tabs->addTab(t);
    }
    auto *tabRow = new QHBoxLayout;
    tabRow->addStretch();
    tabRow->addWidget(m_tabs);
    tabRow->addStretch();
    bottomBox->addLayout(tabRow);
    m_pages = new QStackedWidget(bottom);
    bottomBox->addWidget(m_pages, 1);
    connect(m_tabs, &QTabBar::currentChanged, m_pages, &QStackedWidget::setCurrentIndex);

    m_fields = new QTableWidget(0, 2, bottom);
    m_fields->setObjectName(QStringLiteral("qb_fields"));
    m_fields->setHorizontalHeaderLabels({i18n("Actual Field Name"), i18n("Field Alias")});
    m_fields->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    m_fields->verticalHeader()->hide();
    m_fields->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_fields->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed | QAbstractItemView::SelectedClicked);
    m_pages->addWidget(m_fields);
    connect(m_fields, &QTableWidget::itemChanged, this, [this](QTableWidgetItem *item) {
        if (!m_updating && item->column() == 1) {
            setFieldAlias(item->row(), item->text().trimmed());
        }
    });

    auto clause = [this, bottom](const QString &name, QString *target) {
        auto *edit = new QPlainTextEdit(bottom);
        edit->setObjectName(name);
        edit->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
        m_pages->addWidget(edit);
        connect(edit, &QPlainTextEdit::textChanged, this, [this, edit, target] {
            if (!m_updating) {
                *target = edit->toPlainText();
                updatePreview();
            }
        });
        return edit;
    };
    m_where = clause(QStringLiteral("qb_where"), &m_design.where);
    m_groupBy = clause(QStringLiteral("qb_group_by"), &m_design.groupBy);
    m_having = clause(QStringLiteral("qb_having"), &m_design.having);

    auto *orderPage = new QWidget(bottom);
    auto *orderBox = new QVBoxLayout(orderPage);
    orderBox->setContentsMargins(0, 0, 0, 0);
    m_order = new QTableWidget(0, 2, orderPage);
    m_order->setObjectName(QStringLiteral("qb_order"));
    m_order->setHorizontalHeaderLabels({i18n("Target Field Name"), i18n("Sort Order")});
    m_order->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_order->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_order->verticalHeader()->hide();
    m_order->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_order->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed);
    connect(m_order, &QTableWidget::itemChanged, this, [this](QTableWidgetItem *item) {
        if (!m_updating && item->column() == 0 && item->row() < m_design.orderBy.size()) {
            m_design.orderBy[item->row()].field = item->text();
            updatePreview();
        }
    });
    auto *orderButtons = new QHBoxLayout;
    m_addOrder = new QPushButton(QIcon::fromTheme(QStringLiteral("list-add")), i18n("Add Field"), orderPage);
    m_addOrder->setObjectName(QStringLiteral("qb_add_order"));
    auto *addMenu = new QMenu(m_addOrder);
    m_addOrder->setMenu(addMenu);
    connect(addMenu, &QMenu::aboutToShow, this, [this, addMenu] {
        addMenu->clear();
        for (const QString &f : allFields()) {
            addMenu->addAction(f, this, [this, f] {
                addOrder(f);
            });
        }
        if (addMenu->isEmpty()) {
            addMenu->addAction(i18n("No tables"))->setEnabled(false);
        }
    });
    auto *removeOrder = new QPushButton(QIcon::fromTheme(QStringLiteral("list-remove")), i18n("Remove"), orderPage);
    connect(removeOrder, &QPushButton::clicked, this, [this] {
        const int row = m_order->currentRow();
        if (row >= 0 && row < m_design.orderBy.size()) {
            m_design.orderBy.removeAt(row);
            refreshOrderTable();
            updatePreview();
        }
    });
    orderButtons->addWidget(m_addOrder);
    orderButtons->addWidget(removeOrder);
    orderButtons->addStretch();
    orderBox->addWidget(m_order, 1);
    orderBox->addLayout(orderButtons);
    m_pages->addWidget(orderPage);

    m_preview = new QPlainTextEdit(bottom);
    m_preview->setObjectName(QStringLiteral("qb_preview"));
    m_preview->setReadOnly(true);
    m_preview->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    m_pages->addWidget(m_preview);

    auto *vertical = new QSplitter(Qt::Vertical, this);
    vertical->addWidget(m_canvas);
    vertical->addWidget(bottom);
    vertical->setStretchFactor(0, 3);
    vertical->setStretchFactor(1, 2);
    auto *horizontal = new QSplitter(Qt::Horizontal, this);
    horizontal->addWidget(left);
    horizontal->addWidget(vertical);
    horizontal->setStretchFactor(0, 1);
    horizontal->setStretchFactor(1, 4);
    horizontal->setSizes({230, 770});
    vertical->setSizes({420, 230});

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    auto *layout = new QVBoxLayout(this);
    layout->addWidget(horizontal, 1);
    layout->addWidget(buttons);

    const KConfigGroup g(KSharedConfig::openConfig(), QLatin1String(kConfigGroup));
    resize(g.readEntry("Size", QSize(1000, 720)));

    connect(m_manager, &ConnectionManager::objectsChanged, this, [this](const QUuid &id, const QString &db, const QString &) {
        if (id != m_id) {
            return;
        }
        for (int i = 0; i < m_tree->topLevelItemCount(); ++i) {
            QTreeWidgetItem *item = m_tree->topLevelItem(i);
            if (item->data(0, DatabaseRole).toString() == db && item->isExpanded()) {
                fillDatabase(item);
            }
        }
    });
    connect(m_manager, &ConnectionManager::schemasChanged, this, [this](const QUuid &id, const QString &db) {
        if (id != m_id) {
            return;
        }
        for (int i = 0; i < m_tree->topLevelItemCount(); ++i) {
            QTreeWidgetItem *item = m_tree->topLevelItem(i);
            if (item->data(0, DatabaseRole).toString() == db && item->isExpanded()) {
                fillDatabase(item);
            }
        }
    });
    fillTree();
    updatePreview();
}

QueryBuilderDialog::~QueryBuilderDialog()
{
    KConfigGroup g(KSharedConfig::openConfig(), QLatin1String(kConfigGroup));
    g.writeEntry("Size", size());
    // Gli elementi chiamano la finestra: via prima dei membri.
    m_lines.clear();
    m_boxes.clear();
    m_scene->clear();
}

// --- Albero ------------------------------------------------------------------------

void QueryBuilderDialog::fillTree()
{
    m_tree->clear();
    QStringList databases = m_manager->info(m_id).databases;
    if (m_engine == Engine::PostgreSQL || databases.isEmpty()) {
        databases = {m_database}; // PostgreSQL: una connessione per database
    }
    for (const QString &db : std::as_const(databases)) {
        auto *item = new QTreeWidgetItem(m_tree, {db});
        item->setIcon(0, icon(QStringLiteral("sqlnav-database")));
        item->setData(0, KindRole, 0);
        item->setData(0, DatabaseRole, db);
        item->setFlags(item->flags() & ~Qt::ItemIsDragEnabled);
        auto *placeholder = new QTreeWidgetItem(item, {i18n("Loading…")});
        placeholder->setData(0, KindRole, 3);
        placeholder->setFlags(Qt::NoItemFlags);
        if (db == m_database) {
            item->setExpanded(true);
        }
    }
}

void QueryBuilderDialog::treeItemExpanded(QTreeWidgetItem *item)
{
    const int kind = item->data(0, KindRole).toInt();
    const QString db = item->data(0, DatabaseRole).toString();
    if (kind == 0) {
        if (m_manager->hasSchemas(m_id)) {
            m_manager->loadSchemas(m_id, db);
        } else {
            m_manager->loadObjects(m_id, db, QString());
        }
        fillDatabase(item);
    } else if (kind == 1) {
        m_manager->loadObjects(m_id, db, item->data(0, SchemaRole).toString());
        fillDatabase(item->parent());
    }
}

void QueryBuilderDialog::fillDatabase(QTreeWidgetItem *item)
{
    if (!item) {
        return;
    }
    const QString db = item->data(0, DatabaseRole).toString();
    auto addObjects = [this, db](QTreeWidgetItem *parent, const QString &schema) {
        if (m_manager->objectsState(m_id, db, schema) != ConnectionManager::LoadState::Loaded) {
            return false;
        }
        qDeleteAll(parent->takeChildren());
        QList<ObjectInfo> objects;
        for (const ObjectInfo &o : m_manager->objects(m_id, db, schema)) {
            if (o.ref.kind == ObjectKind::Table || o.ref.kind == ObjectKind::View || o.ref.kind == ObjectKind::MaterializedView) {
                objects.append(o);
            }
        }
        std::sort(objects.begin(), objects.end(), [](const ObjectInfo &a, const ObjectInfo &b) {
            if ((a.ref.kind == ObjectKind::Table) != (b.ref.kind == ObjectKind::Table)) {
                return a.ref.kind == ObjectKind::Table;
            }
            return a.ref.name.compare(b.ref.name, Qt::CaseInsensitive) < 0;
        });
        for (const ObjectInfo &o : std::as_const(objects)) {
            auto *leaf = new QTreeWidgetItem(parent, {o.ref.name});
            leaf->setIcon(0, objectKindIcon(o.ref.kind));
            leaf->setData(0, KindRole, 2);
            leaf->setData(0, DatabaseRole, db);
            leaf->setData(0, SchemaRole, schema);
            leaf->setData(0, NameRole, o.ref.name);
            leaf->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsDragEnabled);
        }
        return true;
    };
    if (m_manager->hasSchemas(m_id)) {
        if (m_manager->schemasState(m_id, db) != ConnectionManager::LoadState::Loaded) {
            return;
        }
        // Schemi: si mantengono quelli già presenti (e la loro espansione).
        QHash<QString, QTreeWidgetItem *> existing;
        for (int i = 0; i < item->childCount(); ++i) {
            if (item->child(i)->data(0, KindRole).toInt() == 1) {
                existing.insert(item->child(i)->data(0, SchemaRole).toString(), item->child(i));
            }
        }
        if (existing.isEmpty()) {
            qDeleteAll(item->takeChildren());
            for (const QString &schema : m_manager->schemas(m_id, db)) {
                auto *s = new QTreeWidgetItem(item, {schema});
                s->setIcon(0, icon(QStringLiteral("sqlnav-schema")));
                s->setData(0, KindRole, 1);
                s->setData(0, DatabaseRole, db);
                s->setData(0, SchemaRole, schema);
                s->setFlags(Qt::ItemIsEnabled);
                auto *placeholder = new QTreeWidgetItem(s, {i18n("Loading…")});
                placeholder->setData(0, KindRole, 3);
                placeholder->setFlags(Qt::NoItemFlags);
                existing.insert(schema, s);
            }
            if (QTreeWidgetItem *pub = existing.value(QStringLiteral("public"))) {
                pub->setExpanded(true);
            }
        }
        for (QTreeWidgetItem *s : std::as_const(existing)) {
            if (s->isExpanded()) {
                addObjects(s, s->data(0, SchemaRole).toString());
            }
        }
    } else {
        addObjects(item, QString());
    }
    filterTree(m_treeSearch->text());
}

void QueryBuilderDialog::filterTree(const QString &text)
{
    for (QTreeWidgetItemIterator it(m_tree); *it; ++it) {
        if ((*it)->data(0, KindRole).toInt() == 2) {
            (*it)->setHidden(!text.isEmpty() && !(*it)->text(0).contains(text, Qt::CaseInsensitive));
        }
    }
}

// --- Tabelle ---------------------------------------------------------------------------

QPointF QueryBuilderDialog::nextBoxPosition() const
{
    const int n = int(m_boxes.size());
    return QPointF(20 + (n % 4) * (kBoxWidth + 50), 20 + (n / 4) * 260);
}

void QueryBuilderDialog::dropTable(const QString &database, const QString &schema, const QString &name, const QPointF &scenePos)
{
    const int i = addTable(database, schema, name);
    m_boxes.at(i)->setPos(scenePos - QPointF(kBoxWidth / 2, kHeader / 2));
}

int QueryBuilderDialog::addTable(const QString &database, const QString &schema, const QString &name)
{
    static int serial = 0;
    QbTable t;
    t.database = database;
    t.schema = schema;
    t.name = name;
    m_design.tables.append(t);
    m_design.assignAliases();
    const int index = int(m_design.tables.size()) - 1;
    auto *box = new QbTableBox(this, QString(), ++serial);
    box->index = index;
    box->setPos(nextBoxPosition());
    m_boxes.append(box);
    m_scene->addItem(box);
    designChanged();
    loadColumns(index);
    return index;
}

void QueryBuilderDialog::loadColumns(int table)
{
    const QbTable t = m_design.tables.at(table);
    const int serial = m_boxes.at(table)->serial();
    auto columns = std::make_shared<QStringList>();
    const Engine engine = m_engine;
    m_manager->run(
        m_id,
        t.database,
        this,
        [columns, t, engine](Connection *c, DbError *e) {
            if (!c) {
                return;
            }
            ObjectRef ref;
            ref.database = t.database;
            ref.schema = t.schema;
            ref.name = t.name;
            ref.kind = ObjectKind::Table;
            for (const ColumnInfo &col : Catalog::create(engine)->columns(c, ref, e)) {
                columns->append(col.name);
            }
        },
        [this, serial, columns](const DbError &e) {
            for (int i = 0; i < m_boxes.size(); ++i) {
                if (m_boxes.at(i)->serial() == serial) {
                    const QString error = e.message.isEmpty() && columns->isEmpty() ? i18n("No columns") : e.message;
                    m_design.tables[i].columns = *columns;
                    m_boxes.at(i)->setColumns(*columns, error);
                    rebuildJoinLines();
                    Q_EMIT columnsLoaded(i);
                    return;
                }
            }
        });
}

void QueryBuilderDialog::removeTable(int index)
{
    if (index < 0 || index >= m_boxes.size()) {
        return;
    }
    // Le clausole ORDER BY che nominano la tabella restano (testo libero).
    m_design.removeTable(index);
    m_design.assignAliases();
    delete m_boxes.takeAt(index);
    for (int i = 0; i < m_boxes.size(); ++i) {
        m_boxes.at(i)->index = i;
    }
    designChanged();
}

int QueryBuilderDialog::boxAt(const QPointF &scenePos, QString *column) const
{
    for (int i = int(m_boxes.size()) - 1; i >= 0; --i) {
        const QbTableBox *b = m_boxes.at(i);
        const QPointF local = b->mapFromScene(scenePos);
        if (b->boundingRect().contains(local)) {
            if (column) {
                *column = b->rowColumn(b->rowAt(local));
            }
            return i;
        }
    }
    return -1;
}

void QueryBuilderDialog::setFieldChecked(int table, const QString &column, bool checked)
{
    if (table < 0 || table >= m_design.tables.size() || column.isEmpty()) {
        return;
    }
    const auto it = std::find_if(m_design.fields.begin(), m_design.fields.end(), [&](const QbField &f) {
        return f.table == table && f.column == column;
    });
    if (checked && it == m_design.fields.end()) {
        m_design.fields.append(QbField{table, column, QString()});
    } else if (!checked && it != m_design.fields.end()) {
        m_design.fields.erase(it);
    } else {
        return;
    }
    designChanged();
}

bool QueryBuilderDialog::isFieldChecked(int table, const QString &column) const
{
    return std::any_of(m_design.fields.cbegin(), m_design.fields.cend(), [&](const QbField &f) {
        return f.table == table && f.column == column;
    });
}

void QueryBuilderDialog::addJoin(int left, const QString &leftColumn, int right, const QString &rightColumn)
{
    if (left == right || left < 0 || right < 0 || left >= m_design.tables.size() || right >= m_design.tables.size()) {
        return;
    }
    for (const QbJoin &j : std::as_const(m_design.joins)) {
        if ((j.left == left && j.leftColumn == leftColumn && j.right == right && j.rightColumn == rightColumn)
            || (j.left == right && j.leftColumn == rightColumn && j.right == left && j.rightColumn == leftColumn)) {
            return; // già presente
        }
    }
    m_design.joins.append(QbJoin{left, leftColumn, right, rightColumn, QbJoinType::Inner});
    designChanged();
}

void QueryBuilderDialog::setJoinType(int index, QbJoinType type)
{
    if (index >= 0 && index < m_design.joins.size()) {
        m_design.joins[index].type = type;
        designChanged();
    }
}

void QueryBuilderDialog::removeJoin(int index)
{
    if (index >= 0 && index < m_design.joins.size()) {
        m_design.joins.removeAt(index);
        designChanged();
    }
}

void QueryBuilderDialog::showJoinMenu(int join, const QPoint &globalPos)
{
    if (join < 0 || join >= m_design.joins.size()) {
        return;
    }
    const QbJoin j = m_design.joins.at(join);
    const QString a = qbTablePrefix(m_engine, m_design.tables.at(j.left));
    const QString b = qbTablePrefix(m_engine, m_design.tables.at(j.right));
    QMenu menu(this);
    menu.addAction(QIcon::fromTheme(QStringLiteral("edit-delete")), i18n("Delete"), this, [this, join] {
        removeJoin(join);
    });
    QMenu *preserve = menu.addMenu(i18n("Preserve"));
    auto *group = new QActionGroup(preserve);
    auto option = [&](const QString &text, QbJoinType type) {
        QAction *action = preserve->addAction(text, this, [this, join, type] {
            setJoinType(join, type);
        });
        action->setCheckable(true);
        action->setChecked(j.type == type);
        group->addAction(action);
    };
    option(i18n("Only Intersection"), QbJoinType::Inner);
    option(i18n("All from %1 and only matches from %2", a, b), QbJoinType::LeftPreserved);
    option(i18n("All from %1 and only matches from %2", b, a), QbJoinType::RightPreserved);
    // Asincrono: la linea che ha aperto il menu può sparire nel frattempo.
    menu.exec(globalPos);
}

void QueryBuilderDialog::setFieldAlias(int field, const QString &alias)
{
    if (field >= 0 && field < m_design.fields.size()) {
        m_design.fields[field].alias = alias;
        if (QTableWidgetItem *item = m_fields->item(field, 1); item && item->text() != alias) {
            m_updating = true;
            item->setText(alias);
            m_updating = false;
        }
        updatePreview();
    }
}

void QueryBuilderDialog::setWhere(const QString &text)
{
    m_where->setPlainText(text);
}

void QueryBuilderDialog::setGroupBy(const QString &text)
{
    m_groupBy->setPlainText(text);
}

void QueryBuilderDialog::setHaving(const QString &text)
{
    m_having->setPlainText(text);
}

void QueryBuilderDialog::addOrder(const QString &field, bool descending)
{
    m_design.orderBy.append(QbOrder{field, descending});
    refreshOrderTable();
    updatePreview();
}

QStringList QueryBuilderDialog::allFields() const
{
    QStringList list;
    for (int t = 0; t < m_design.tables.size(); ++t) {
        for (const QString &c : m_design.tables.at(t).columns) {
            list.append(qbFieldName(m_engine, m_design, t, c));
        }
    }
    return list;
}

// --- Aggiornamenti -------------------------------------------------------------------

void QueryBuilderDialog::designChanged()
{
    for (int i = 0; i < m_boxes.size(); ++i) {
        const QbTable &t = m_design.tables.at(i);
        QString title = qbTableReference(m_engine, t);
        if (!t.alias.isEmpty()) {
            title += QStringLiteral(" (") + t.alias + QLatin1Char(')');
        }
        m_boxes.at(i)->setTitle(title);
        m_boxes.at(i)->update();
    }
    rebuildJoinLines();
    refreshFieldsTable();
    updatePreview();
}

void QueryBuilderDialog::rebuildJoinLines()
{
    qDeleteAll(m_lines);
    m_lines.clear();
    for (int i = 0; i < m_design.joins.size(); ++i) {
        auto *line = new QbJoinLine(this, i);
        m_scene->addItem(line);
        m_lines.append(line);
    }
}

void QueryBuilderDialog::refreshFieldsTable()
{
    m_updating = true;
    m_fields->setRowCount(int(m_design.fields.size()));
    for (int r = 0; r < m_design.fields.size(); ++r) {
        const QbField &f = m_design.fields.at(r);
        auto *name = new QTableWidgetItem(qbFieldName(m_engine, m_design, f.table, f.column));
        name->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
        m_fields->setItem(r, 0, name);
        auto *alias = new QTableWidgetItem(f.alias);
        if (f.column == star()) {
            alias->setFlags(Qt::ItemIsSelectable); // nessun alias per "*"
        }
        m_fields->setItem(r, 1, alias);
    }
    m_updating = false;
}

void QueryBuilderDialog::refreshOrderTable()
{
    m_updating = true;
    m_order->setRowCount(int(m_design.orderBy.size()));
    for (int r = 0; r < m_design.orderBy.size(); ++r) {
        m_order->setItem(r, 0, new QTableWidgetItem(m_design.orderBy.at(r).field));
        auto *combo = new QComboBox(m_order);
        combo->addItem(QStringLiteral("ASC"));
        combo->addItem(QStringLiteral("DESC"));
        combo->setCurrentIndex(m_design.orderBy.at(r).descending ? 1 : 0);
        connect(combo, &QComboBox::currentIndexChanged, this, [this, r](int i) {
            if (r < m_design.orderBy.size()) {
                m_design.orderBy[r].descending = i == 1;
                updatePreview();
            }
        });
        m_order->setCellWidget(r, 1, combo);
    }
    m_updating = false;
}

void QueryBuilderDialog::updatePreview()
{
    m_preview->setPlainText(sql());
}

QString QueryBuilderDialog::previewText() const
{
    return m_preview->toPlainText();
}

QString QueryBuilderDialog::sql() const
{
    return buildQuery(m_engine, m_design);
}

} // namespace SQLNav::Ui
