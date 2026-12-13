// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "ui/objects/erdiagramview.h"

#include "platform/uiplatform.h"
#include "ui/connection/connectionmanager.h"
#include "ui/icons.h"

#include <KConfigGroup>
#include <KLocalizedString>
#include <KSharedConfig>

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QContextMenuEvent>
#include <QFileDialog>
#include <QGraphicsItem>
#include <QGraphicsScene>
#include <QGraphicsSceneMouseEvent>
#include <QGraphicsView>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QMessageBox>
#include <QPainter>
#include <QPainterPathStroker>
#include <QScrollBar>
#include <QSlider>
#include <QStackedWidget>
#include <QStyleOptionGraphicsItem>
#include <QToolBar>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

namespace SQLNav::Ui
{

using namespace SQLNav::Core;

namespace
{
constexpr qreal kRadius = 7;
constexpr qreal kPadding = 10;
constexpr qreal kIconSize = 14;
constexpr qreal kSnap = 10;
constexpr qreal kMinorGrid = 20;
constexpr int kMajorEvery = 5;
constexpr qreal kMaxWidth = 340;
constexpr int kMinZoom = 10; // %
constexpr int kMaxZoom = 300;
const char kConfigGroup[] = "ErDiagram";

QColor mix(const QColor &a, const QColor &b, qreal t)
{
    return QColor::fromRgbF(a.redF() * (1 - t) + b.redF() * t, a.greenF() * (1 - t) + b.greenF() * t, a.blueF() * (1 - t) + b.blueF() * t);
}
} // namespace

// --- Riquadro di una tabella ---------------------------------------------------

class ErTableItem : public QGraphicsItem
{
public:
    ErTableItem(ErDiagramView *view, const ErTable &table, const QFont &font)
        : m_view(view)
        , m_table(table)
        , m_font(font)
        , m_bold(font)
    {
        m_bold.setBold(true);
        setFlags(ItemIsMovable | ItemIsSelectable | ItemSendsGeometryChanges);
        setAcceptHoverEvents(true);
        setCacheMode(DeviceCoordinateCache);
        const QFontMetricsF fm(m_font);
        const QFontMetricsF bm(m_bold);
        m_header = bm.height() + 10;
        m_row = fm.height() + 6;
        qreal width = bm.horizontalAdvance(table.name) + 2 * kPadding + 10;
        for (const ErColumn &c : table.columns) {
            width = std::max(width, kPadding + kIconSize + 6 + fm.horizontalAdvance(c.name + QStringLiteral(": ") + c.type) + kPadding);
        }
        if (!table.error.isEmpty()) {
            width = std::max(width, 200.0);
        }
        width = std::min(std::ceil(width), kMaxWidth);
        const int rows = table.error.isEmpty() ? std::max(int(table.columns.size()), 1) : 1;
        m_rect = QRectF(0, 0, width, std::ceil(m_header + rows * m_row + 8));
        QString tip = QStringLiteral("<b>%1</b>").arg(table.name.toHtmlEscaped());
        if (!table.error.isEmpty()) {
            tip += QStringLiteral("<br>") + table.error.toHtmlEscaped();
        } else {
            tip += QStringLiteral("<br>") + i18ncp("ER diagram tooltip", "%1 column", "%1 columns", table.columns.size());
        }
        setToolTip(tip);
    }

    QString name() const
    {
        return m_table.name;
    }
    QSizeF size() const
    {
        return m_rect.size();
    }
    QRectF boundingRect() const override
    {
        return m_rect.adjusted(-3, -3, 3, 3);
    }
    QPainterPath shape() const override
    {
        QPainterPath p;
        p.addRoundedRect(m_rect, kRadius, kRadius);
        return p;
    }
    /// y (coordinate dell'elemento) del centro della riga della colonna; il
    /// centro dell'intestazione se la colonna manca.
    qreal rowY(const QString &column) const
    {
        for (int i = 0; i < m_table.columns.size(); ++i) {
            if (m_table.columns.at(i).name == column) {
                return m_header + 4 + i * m_row + m_row / 2;
            }
        }
        return m_header / 2;
    }
    void setDimmed(bool dimmed)
    {
        if (dimmed != m_dimmed) {
            m_dimmed = dimmed;
            setOpacity(dimmed ? 0.25 : 1.0);
        }
    }
    bool isDimmed() const
    {
        return m_dimmed;
    }

    QList<ErRelationItem *> relations;

    void paint(QPainter *painter, const QStyleOptionGraphicsItem *, QWidget *widget) override
    {
        const QPalette pal = widget ? widget->palette() : QApplication::palette();
        const QColor accent = pal.color(QPalette::Highlight);
        const QColor header = mix(accent, pal.color(QPalette::Text), 0.25);
        const QColor headerText = pal.color(QPalette::HighlightedText);
        painter->setRenderHint(QPainter::Antialiasing);
        QPainterPath outline;
        outline.addRoundedRect(m_rect, kRadius, kRadius);
        painter->fillPath(outline, pal.color(QPalette::Base));
        QPainterPath top;
        top.addRect(QRectF(m_rect.topLeft(), QSizeF(m_rect.width(), m_header)));
        painter->fillPath(outline.intersected(top), header);
        painter->setPen(QPen(isSelected() ? accent : header, isSelected() ? 2.5 : 1.2));
        painter->drawPath(outline);

        painter->setFont(m_bold);
        painter->setPen(headerText);
        const QRectF title(m_rect.left() + kPadding, 0, m_rect.width() - 2 * kPadding, m_header);
        painter->drawText(title, Qt::AlignCenter, QFontMetricsF(m_bold).elidedText(m_table.name, Qt::ElideRight, title.width()));

        painter->setFont(m_font);
        const QFontMetricsF fm(m_font);
        const QColor typeColor = mix(pal.color(QPalette::Text), pal.color(QPalette::Base), 0.45);
        if (!m_table.error.isEmpty()) {
            QFont italic = m_font;
            italic.setItalic(true);
            painter->setFont(italic);
            painter->setPen(typeColor);
            const QRectF r(kPadding, m_header + 4, m_rect.width() - 2 * kPadding, m_row);
            painter->drawText(r, Qt::AlignVCenter | Qt::AlignLeft, fm.elidedText(m_table.error, Qt::ElideRight, r.width()));
            return;
        }
        static const QIcon pk = icon(QStringLiteral("sqlnav-primary-key"));
        static const QIcon fk = icon(QStringLiteral("sqlnav-foreign-key"));
        for (int i = 0; i < m_table.columns.size(); ++i) {
            const ErColumn &c = m_table.columns.at(i);
            const qreal y = m_header + 4 + i * m_row;
            if (c.primaryKey || c.foreignKey) {
                const QRectF ir(kPadding, y + (m_row - kIconSize) / 2, kIconSize, kIconSize);
                (c.primaryKey ? pk : fk).paint(painter, ir.toRect());
            }
            const qreal x = kPadding + kIconSize + 6;
            const qreal available = m_rect.width() - x - kPadding;
            const QString name = c.name + QStringLiteral(": ");
            const qreal nameWidth = std::min(fm.horizontalAdvance(name), available);
            painter->setPen(pal.color(QPalette::Text));
            painter->drawText(QRectF(x, y, nameWidth, m_row), Qt::AlignVCenter | Qt::AlignLeft, fm.elidedText(name, Qt::ElideRight, nameWidth));
            if (available - nameWidth > 8) {
                painter->setPen(typeColor);
                const QRectF tr(x + nameWidth, y, available - nameWidth, m_row);
                painter->drawText(tr, Qt::AlignVCenter | Qt::AlignLeft, fm.elidedText(c.type, Qt::ElideRight, tr.width()));
            }
        }
    }

protected:
    QVariant itemChange(GraphicsItemChange change, const QVariant &value) override
    {
        if (change == ItemPositionChange) {
            // Allineato alla griglia.
            const QPointF p = value.toPointF();
            return QPointF(std::round(p.x() / kSnap) * kSnap, std::round(p.y() / kSnap) * kSnap);
        }
        if (change == ItemPositionHasChanged) {
            m_view->tableMoved(this);
        } else if (change == ItemSelectedHasChanged) {
            update();
        }
        return QGraphicsItem::itemChange(change, value);
    }
    void mousePressEvent(QGraphicsSceneMouseEvent *event) override
    {
        m_pressPos = pos();
        QGraphicsItem::mousePressEvent(event);
        if (isSelected() && m_view->m_current != m_table.name) {
            m_view->m_current = m_table.name;
            Q_EMIT m_view->currentTableChanged();
        }
    }
    void mouseReleaseEvent(QGraphicsSceneMouseEvent *event) override
    {
        QGraphicsItem::mouseReleaseEvent(event);
        if (pos() != m_pressPos) {
            m_view->savePositions();
        }
    }
    void mouseDoubleClickEvent(QGraphicsSceneMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton) {
            Q_EMIT m_view->tableActivated(m_table.name);
        }
    }

private:
    ErDiagramView *m_view;
    ErTable m_table;
    QFont m_font;
    QFont m_bold;
    QRectF m_rect;
    qreal m_header = 0;
    qreal m_row = 0;
    bool m_dimmed = false;
    QPointF m_pressPos;
};

// --- Linea di una chiave esterna -------------------------------------------------

/// Dalla tabella figlia (lato "molti", zampa di gallina) alla tabella
/// riferita (lato "uno", trattino), all'altezza delle colonne collegate.
class ErRelationItem : public QGraphicsItem
{
public:
    ErRelationItem(ErTableItem *child, ErTableItem *parent, const ErRelation &relation)
        : m_child(child)
        , m_parent(parent)
        , m_relation(relation)
    {
        setZValue(-1);
        setAcceptHoverEvents(true);
        setToolTip(QStringLiteral("%1 (%2) → %3 (%4)%5")
                       .arg(relation.table, relation.columns.join(QStringLiteral(", ")), relation.refTable, relation.refColumns.join(QStringLiteral(", ")),
                            relation.name.isEmpty() ? QString() : QStringLiteral("\n") + relation.name));
        updatePath();
    }

    void updatePath()
    {
        prepareGeometryChange();
        const QRectF c = m_child->sceneBoundingRect().adjusted(3, 3, -3, -3);
        const QRectF p = m_parent->sceneBoundingRect().adjusted(3, 3, -3, -3);
        const qreal cy = m_child->pos().y() + m_child->rowY(m_relation.columns.value(0));
        const qreal py = m_parent->pos().y() + m_parent->rowY(m_relation.refColumns.value(0));
        constexpr qreal stub = 24;
        QPainterPath path;
        if (m_child == m_parent) {
            // Autoriferimento: un'ansa sul lato destro.
            m_start = QPointF(c.right(), cy);
            m_end = QPointF(c.right(), py == cy ? cy + 12 : py);
            m_startDir = 1;
            m_endDir = 1;
            const qreal x = c.right() + 2 * stub;
            path.moveTo(m_start);
            path.cubicTo(QPointF(x, m_start.y()), QPointF(x, m_end.y()), m_end);
        } else {
            if (c.right() + stub < p.left()) {
                m_start = QPointF(c.right(), cy);
                m_end = QPointF(p.left(), py);
                m_startDir = 1;
                m_endDir = -1;
            } else if (p.right() + stub < c.left()) {
                m_start = QPointF(c.left(), cy);
                m_end = QPointF(p.right(), py);
                m_startDir = -1;
                m_endDir = 1;
            } else {
                // Sovrapposti in orizzontale: tutti e due dal lato destro.
                m_start = QPointF(c.right(), cy);
                m_end = QPointF(p.right(), py);
                m_startDir = 1;
                m_endDir = 1;
            }
            const qreal reach = m_startDir == m_endDir ? std::max(c.right(), p.right()) + 3 * stub : 0;
            path.moveTo(m_start);
            if (m_startDir == m_endDir) {
                path.cubicTo(QPointF(reach, m_start.y()), QPointF(reach, m_end.y()), m_end);
            } else {
                const qreal dx = std::max(std::abs(m_end.x() - m_start.x()) / 2, stub * 2);
                path.cubicTo(m_start + QPointF(m_startDir * dx, 0), m_end + QPointF(m_endDir * dx, 0), m_end);
            }
        }
        m_path = path;
        QPainterPathStroker stroker;
        stroker.setWidth(8);
        m_shape = stroker.createStroke(m_path);
        m_bounds = m_path.boundingRect().adjusted(-14, -14, 14, 14);
        update();
    }

    QPainterPath path() const
    {
        return m_path;
    }
    QRectF boundingRect() const override
    {
        return m_bounds;
    }
    QPainterPath shape() const override
    {
        return m_shape;
    }
    void paint(QPainter *painter, const QStyleOptionGraphicsItem *, QWidget *widget) override
    {
        const QPalette pal = widget ? widget->palette() : QApplication::palette();
        const bool strong = m_child->isSelected() || m_parent->isSelected() || m_hover;
        const QColor color = strong ? pal.color(QPalette::Highlight) : mix(pal.color(QPalette::Text), pal.color(QPalette::Base), 0.45);
        painter->setRenderHint(QPainter::Antialiasing);
        QPen pen(color, strong ? 2.0 : 1.3);
        painter->setPen(pen);
        painter->setBrush(Qt::NoBrush);
        if (std::min(m_child->opacity(), m_parent->opacity()) < 1) {
            painter->setOpacity(0.25);
        }
        painter->drawPath(m_path);
        // Lato "molti": zampa di gallina aperta verso la tabella figlia.
        const QPointF foot = m_start + QPointF(m_startDir * 12, 0);
        painter->drawLine(foot, m_start);
        painter->drawLine(foot, m_start + QPointF(0, -6));
        painter->drawLine(foot, m_start + QPointF(0, 6));
        // Lato "uno": trattino verticale vicino alla tabella riferita.
        const QPointF bar = m_end + QPointF(m_endDir * 8, 0);
        painter->drawLine(bar + QPointF(0, -6), bar + QPointF(0, 6));
        painter->drawLine(m_end, m_end + QPointF(m_endDir * 12, 0));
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

private:
    ErTableItem *m_child;
    ErTableItem *m_parent;
    ErRelation m_relation;
    QPainterPath m_path;
    QPainterPath m_shape;
    QRectF m_bounds;
    QPointF m_start;
    QPointF m_end;
    qreal m_startDir = 1;
    qreal m_endDir = -1;
    bool m_hover = false;
};

// --- Area del diagramma ------------------------------------------------------------

class ErCanvas : public QGraphicsView
{
public:
    ErCanvas(ErDiagramView *view, QGraphicsScene *scene)
        : QGraphicsView(scene, view)
        , m_view(view)
    {
        setObjectName(QStringLiteral("er_canvas"));
        setRenderHint(QPainter::Antialiasing);
        setDragMode(RubberBandDrag);
        setTransformationAnchor(AnchorUnderMouse);
        setViewportUpdateMode(SmartViewportUpdate);
        setFrameShape(QFrame::NoFrame);
        setAlignment(Qt::AlignLeft | Qt::AlignTop);
    }

    std::function<void()> viewportChanged;

protected:
    void drawBackground(QPainter *painter, const QRectF &rect) override
    {
        const QPalette pal = palette();
        painter->fillRect(rect, pal.color(QPalette::Base));
        const QColor text = pal.color(QPalette::Text);
        QColor minor = text;
        minor.setAlphaF(0.06);
        QColor major = text;
        major.setAlphaF(0.12);
        const qreal scale = transform().m11();
        const qreal left = std::floor(rect.left() / kMinorGrid) * kMinorGrid;
        const qreal top = std::floor(rect.top() / kMinorGrid) * kMinorGrid;
        painter->setRenderHint(QPainter::Antialiasing, false);
        const bool drawMinor = scale >= 0.5;
        for (qreal x = left; x <= rect.right(); x += kMinorGrid) {
            const bool isMajor = std::lround(x / kMinorGrid) % kMajorEvery == 0;
            if (!isMajor && !drawMinor) {
                continue;
            }
            painter->setPen(QPen(isMajor ? major : minor, 0));
            painter->drawLine(QPointF(x, rect.top()), QPointF(x, rect.bottom()));
        }
        for (qreal y = top; y <= rect.bottom(); y += kMinorGrid) {
            const bool isMajor = std::lround(y / kMinorGrid) % kMajorEvery == 0;
            if (!isMajor && !drawMinor) {
                continue;
            }
            painter->setPen(QPen(isMajor ? major : minor, 0));
            painter->drawLine(QPointF(rect.left(), y), QPointF(rect.right(), y));
        }
    }
    void wheelEvent(QWheelEvent *event) override
    {
        if (event->modifiers() & Qt::ControlModifier) {
            const qreal steps = event->angleDelta().y() / 120.0;
            m_view->setZoom(m_view->zoom() * std::pow(1.15, steps));
            event->accept();
            return;
        }
        QGraphicsView::wheelEvent(event);
    }
    void contextMenuEvent(QContextMenuEvent *event) override
    {
        QGraphicsItem *item = itemAt(event->pos());
        while (item && !dynamic_cast<ErTableItem *>(item)) {
            item = item->parentItem();
        }
        if (auto *table = dynamic_cast<ErTableItem *>(item)) {
            if (!table->isSelected()) {
                scene()->clearSelection();
                table->setSelected(true);
            }
            if (m_view->m_current != table->name()) {
                m_view->m_current = table->name();
                Q_EMIT m_view->currentTableChanged();
            }
        }
        Q_EMIT m_view->contextMenuRequested(event->globalPos());
    }
    void scrollContentsBy(int dx, int dy) override
    {
        QGraphicsView::scrollContentsBy(dx, dy);
        if (viewportChanged) {
            viewportChanged();
        }
    }
    void resizeEvent(QResizeEvent *event) override
    {
        QGraphicsView::resizeEvent(event);
        if (viewportChanged) {
            viewportChanged();
        }
    }

private:
    ErDiagramView *m_view;
};

// --- Panoramica ------------------------------------------------------------------

/// Miniatura di tutto il diagramma con il rettangolo della parte visibile;
/// clic o trascinamento spostano la vista.
class ErOverview : public QGraphicsView
{
public:
    ErOverview(ErCanvas *canvas, QGraphicsScene *scene, QWidget *parent)
        : QGraphicsView(scene, parent)
        , m_canvas(canvas)
    {
        setObjectName(QStringLiteral("er_overview"));
        setInteractive(false);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setFixedSize(180, 120);
        setFrameShape(QFrame::NoFrame);
        setStyleSheet(QStringLiteral("QGraphicsView#er_overview { border: 1px solid palette(mid); border-radius: 3px; }"));
        setCursor(Qt::PointingHandCursor);
        setToolTip(i18n("Overview: click or drag to move the view"));
    }

    void refit()
    {
        if (scene()) {
            const QRectF items = scene()->itemsBoundingRect().adjusted(-20, -20, 20, 20);
            setSceneRect(items);
            fitInView(items, Qt::KeepAspectRatio);
        }
        viewport()->update();
    }

protected:
    void drawBackground(QPainter *painter, const QRectF &rect) override
    {
        painter->fillRect(rect, palette().color(QPalette::AlternateBase));
    }
    void drawForeground(QPainter *painter, const QRectF &) override
    {
        const QRectF visible = m_canvas->mapToScene(m_canvas->viewport()->rect()).boundingRect();
        QColor fill = palette().color(QPalette::Highlight);
        fill.setAlphaF(0.12);
        painter->setPen(QPen(palette().color(QPalette::Highlight), 0));
        painter->setBrush(fill);
        painter->drawRect(visible);
    }
    void mousePressEvent(QMouseEvent *event) override
    {
        m_canvas->centerOn(mapToScene(event->position().toPoint()));
    }
    void mouseMoveEvent(QMouseEvent *event) override
    {
        if (event->buttons() & Qt::LeftButton) {
            m_canvas->centerOn(mapToScene(event->position().toPoint()));
        }
    }
    void wheelEvent(QWheelEvent *event) override
    {
        event->ignore();
    }
    void resizeEvent(QResizeEvent *event) override
    {
        QGraphicsView::resizeEvent(event);
        refit();
    }

private:
    ErCanvas *m_canvas;
};

// --- Vista -----------------------------------------------------------------------

ErDiagramView::ErDiagramView(ConnectionManager *manager, QWidget *parent)
    : QWidget(parent)
    , m_manager(manager)
    , m_cancel(std::make_shared<std::atomic_bool>(false))
    , m_stack(new QStackedWidget(this))
    , m_message(new QLabel(this))
    , m_scene(new QGraphicsScene(this))
    , m_canvas(new ErCanvas(this, m_scene))
    , m_overview(nullptr)
    , m_zoomSlider(new QSlider(Qt::Horizontal, this))
    , m_zoomLabel(new QLabel(this))
{
    m_overview = new ErOverview(m_canvas, m_scene, m_canvas);
    m_message->setAlignment(Qt::AlignCenter);
    m_message->setWordWrap(true);
    m_message->setEnabled(false);
    m_message->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_message, &QLabel::customContextMenuRequested, this, [this](const QPoint &pos) {
        Q_EMIT contextMenuRequested(m_message->mapToGlobal(pos));
    });

    auto *bar = new QToolBar(this);
    bar->setObjectName(QStringLiteral("er_toolbar"));
    bar->setIconSize(QSize(16, 16));
    bar->setToolButtonStyle(Qt::ToolButtonIconOnly);
    auto *tools = new QActionGroup(this);
    m_selectTool = bar->addAction(QIcon::fromTheme(QStringLiteral("tool-pointer"), QIcon::fromTheme(QStringLiteral("edit-select"))), i18n("Select"));
    m_selectTool->setObjectName(QStringLiteral("er_select"));
    m_selectTool->setToolTip(i18n("Select and move tables"));
    m_panTool = bar->addAction(QIcon::fromTheme(QStringLiteral("transform-browse")), i18n("Pan"));
    m_panTool->setObjectName(QStringLiteral("er_pan"));
    m_panTool->setToolTip(i18n("Move the view by dragging"));
    for (QAction *a : {m_selectTool, m_panTool}) {
        a->setCheckable(true);
        tools->addAction(a);
    }
    m_selectTool->setChecked(true);
    connect(tools, &QActionGroup::triggered, this, [this](QAction *a) {
        m_canvas->setDragMode(a == m_panTool ? QGraphicsView::ScrollHandDrag : QGraphicsView::RubberBandDrag);
        m_canvas->setInteractive(a != m_panTool);
    });
    bar->addSeparator();
    QAction *layout = bar->addAction(QIcon::fromTheme(QStringLiteral("distribute-graph-directed"), QIcon::fromTheme(QStringLiteral("view-grid"))), i18n("Auto Layout"));
    layout->setObjectName(QStringLiteral("er_auto_layout"));
    layout->setToolTip(i18n("Arrange the tables automatically"));
    connect(layout, &QAction::triggered, this, &ErDiagramView::autoLayout);
    QAction *fit = bar->addAction(QIcon::fromTheme(QStringLiteral("zoom-fit-best")), i18n("Fit to Window"));
    fit->setObjectName(QStringLiteral("er_fit"));
    connect(fit, &QAction::triggered, this, &ErDiagramView::zoomToFit);
    m_overviewAction = bar->addAction(QIcon::fromTheme(QStringLiteral("view-preview")), i18n("Overview"));
    m_overviewAction->setObjectName(QStringLiteral("er_overview_toggle"));
    m_overviewAction->setCheckable(true);
    m_overviewAction->setChecked(KConfigGroup(KSharedConfig::openConfig(), QLatin1String(kConfigGroup)).readEntry("Overview", true));
    connect(m_overviewAction, &QAction::toggled, this, [this](bool on) {
        m_overview->setVisible(on && !m_tables.isEmpty());
        KConfigGroup g(KSharedConfig::openConfig(), QLatin1String(kConfigGroup));
        g.writeEntry("Overview", on);
    });
    bar->addSeparator();
    QAction *exportAction = bar->addAction(QIcon::fromTheme(QStringLiteral("document-export")), i18n("Export as Image…"));
    exportAction->setObjectName(QStringLiteral("er_export"));
    connect(exportAction, &QAction::triggered, this, &ErDiagramView::exportImage);

    auto *spacer = new QWidget(bar);
    spacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    bar->addWidget(spacer);
    QAction *zoomOut = bar->addAction(QIcon::fromTheme(QStringLiteral("zoom-out")), i18n("Zoom Out"));
    connect(zoomOut, &QAction::triggered, this, [this] {
        setZoom(zoom() / 1.25);
    });
    m_zoomSlider->setObjectName(QStringLiteral("er_zoom"));
    m_zoomSlider->setRange(kMinZoom, kMaxZoom);
    m_zoomSlider->setValue(100);
    m_zoomSlider->setFixedWidth(120);
    m_zoomSlider->setToolTip(i18nc("@info:tooltip %1 is the Ctrl key (⌘ on macOS)", "Zoom (%1+wheel)", Platform::commandKeyName()));
    bar->addWidget(m_zoomSlider);
    connect(m_zoomSlider, &QSlider::valueChanged, this, [this](int value) {
        if (!m_settingZoom) {
            setZoom(value / 100.0);
        }
    });
    QAction *zoomIn = bar->addAction(QIcon::fromTheme(QStringLiteral("zoom-in")), i18n("Zoom In"));
    connect(zoomIn, &QAction::triggered, this, [this] {
        setZoom(zoom() * 1.25);
    });
    m_zoomLabel->setMinimumWidth(QFontMetrics(m_zoomLabel->font()).horizontalAdvance(QStringLiteral("300 %")) + 8);
    m_zoomLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    bar->addWidget(m_zoomLabel);

    m_stack->addWidget(m_message);
    m_stack->addWidget(m_canvas);
    auto *box = new QVBoxLayout(this);
    box->setContentsMargins(0, 0, 0, 0);
    box->setSpacing(0);
    box->addWidget(bar);
    box->addWidget(m_stack, 1);

    m_canvas->viewportChanged = [this] {
        const QSize s = m_overview->size();
        m_overview->move(m_canvas->viewport()->width() - s.width() - 12, m_canvas->viewport()->height() - s.height() - 12);
        m_overview->viewport()->update();
    };
    connect(m_scene, &QGraphicsScene::selectionChanged, this, &ErDiagramView::sceneSelectionChanged);
    m_overview->hide();
    updateZoomControls();
    showMessage(QString());
}

ErDiagramView::~ErDiagramView()
{
    m_cancel->store(true);
    // Gli elementi si riferiscono alla vista: via prima della scena, senza
    // segnali (chi li riceve può essere già in distruzione).
    blockSignals(true);
    disconnect(m_scene, nullptr, this, nullptr);
    clearScene();
}

QGraphicsScene *ErDiagramView::scene() const
{
    return m_scene;
}

QGraphicsView *ErDiagramView::view() const
{
    return m_canvas;
}

QString ErDiagramView::layoutKey(const QUuid &id, const QString &database, const QString &schema)
{
    return id.toString(QUuid::WithoutBraces) + QLatin1Char('/') + database + QLatin1Char('/') + schema;
}

void ErDiagramView::setTables(const QUuid &id, const QString &database, const QString &schema, const QStringList &tables)
{
    const bool sameContainer = id == m_id && database == m_database && schema == m_schema;
    if (!sameContainer) {
        clearScene();
        m_current.clear();
    }
    m_id = id;
    m_database = database;
    m_schema = schema;
    m_tableNames = tables;
    load();
}

void ErDiagramView::load()
{
    m_cancel->store(true);
    m_cancel = std::make_shared<std::atomic_bool>(false);
    const quint64 generation = ++m_generation;
    if (m_id.isNull() || m_tableNames.isEmpty()) {
        m_loading = false;
        clearScene();
        showMessage(QString());
        return;
    }
    m_loading = true;
    if (m_tables.isEmpty()) {
        showMessage(i18n("Loading…"));
    }
    auto model = std::make_shared<ErModel>();
    auto cancel = m_cancel;
    m_manager->run(
        m_id,
        m_database,
        this,
        [model, cancel, database = m_database, schema = m_schema, tables = m_tableNames](Connection *c, DbError *e) {
            if (c) {
                loadErModel(c, database, schema, tables, model.get(), e, [cancel] {
                    return cancel->load();
                });
            }
        },
        [this, generation, model](const DbError &e) {
            if (generation != m_generation) {
                return;
            }
            m_loading = false;
            if (!e.message.isEmpty()) {
                clearScene();
                showMessage(e.message);
            } else {
                m_model = std::move(*model);
                build();
            }
            Q_EMIT loaded();
        });
}

void ErDiagramView::clearScene()
{
    // Le posizioni correnti restano per il prossimo build() (stesso contenitore).
    m_relations.clear();
    m_tables.clear();
    m_scene->clear();
    if (m_overview) {
        m_overview->hide();
    }
}

void ErDiagramView::build()
{
    // Posizioni: quelle attuali, poi quelle salvate.
    QHash<QString, QPointF> known;
    for (auto it = m_tables.cbegin(); it != m_tables.cend(); ++it) {
        known.insert(it.key(), it.value()->pos());
    }
    {
        const KConfigGroup g(KSharedConfig::openStateConfig(), QLatin1String(kConfigGroup));
        const QJsonObject saved = QJsonDocument::fromJson(g.readEntry(layoutKey(m_id, m_database, m_schema), QString()).toUtf8()).object();
        for (auto it = saved.constBegin(); it != saved.constEnd(); ++it) {
            const QJsonArray xy = it.value().toArray();
            if (xy.size() == 2 && !known.contains(it.key())) {
                known.insert(it.key(), QPointF(xy.at(0).toDouble(), xy.at(1).toDouble()));
            }
        }
    }
    const bool hadSelection = !m_current.isEmpty();
    const QString current = m_current;
    const QSignalBlocker blocker(m_scene);
    clearScene();

    const QFont font = m_canvas->font();
    QList<ErTableItem *> items;
    for (const ErTable &t : std::as_const(m_model.tables)) {
        auto *item = new ErTableItem(this, t, font);
        items.append(item);
        m_tables.insert(t.name, item);
    }
    // Posizioni mancanti: disposizione automatica di quelle tabelle, sotto le
    // altre (o di tutte, la prima volta).
    QList<int> missing;
    QRectF placed;
    for (int i = 0; i < items.size(); ++i) {
        const auto it = known.constFind(items.at(i)->name());
        if (it == known.cend()) {
            missing.append(i);
        } else {
            items.at(i)->setFlag(QGraphicsItem::ItemSendsGeometryChanges, false);
            items.at(i)->setPos(*it);
            items.at(i)->setFlag(QGraphicsItem::ItemSendsGeometryChanges, true);
            placed |= QRectF(*it, items.at(i)->size());
        }
    }
    if (!missing.isEmpty()) {
        QHash<int, int> local;
        QList<QSizeF> sizes;
        for (const int i : std::as_const(missing)) {
            local.insert(i, int(sizes.size()));
            sizes.append(items.at(i)->size());
        }
        QList<QPair<int, int>> edges;
        for (const ErRelation &r : std::as_const(m_model.relations)) {
            const int a = m_model.indexOf(r.table);
            const int b = m_model.indexOf(r.refTable);
            if (local.contains(a) && local.contains(b)) {
                edges.append({local.value(a), local.value(b)});
            }
        }
        const QList<QPointF> pos = layoutErDiagram(sizes, edges);
        const QPointF origin = placed.isNull() ? QPointF(40, 40) : QPointF(placed.left(), placed.bottom() + 80);
        for (int k = 0; k < missing.size(); ++k) {
            ErTableItem *item = items.at(missing.at(k));
            item->setFlag(QGraphicsItem::ItemSendsGeometryChanges, false);
            item->setPos(origin + pos.at(k));
            item->setFlag(QGraphicsItem::ItemSendsGeometryChanges, true);
        }
    }
    for (ErTableItem *item : std::as_const(items)) {
        m_scene->addItem(item);
    }
    for (const ErRelation &r : std::as_const(m_model.relations)) {
        ErTableItem *child = m_tables.value(r.table);
        ErTableItem *parent = m_tables.value(r.refTable);
        if (!child || !parent) {
            continue;
        }
        auto *line = new ErRelationItem(child, parent, r);
        m_scene->addItem(line);
        m_relations.append(line);
        child->relations.append(line);
        if (parent != child) {
            parent->relations.append(line);
        }
    }
    m_scene->setSceneRect(m_scene->itemsBoundingRect().adjusted(-200, -200, 400, 400) | QRectF(0, 0, 1, 1));
    m_stack->setCurrentWidget(m_canvas);
    setFilter(m_filter);
    if (hadSelection) {
        if (ErTableItem *item = m_tables.value(current)) {
            item->setSelected(true);
        } else {
            m_current.clear();
        }
    }
    m_overview->setVisible(m_overviewAction->isChecked() && !m_tables.isEmpty());
    m_overview->refit();
    m_canvas->viewportChanged();
    if (!missing.isEmpty()) {
        savePositions();
    }
}

void ErDiagramView::showMessage(const QString &text)
{
    m_message->setText(text);
    m_stack->setCurrentWidget(m_message);
}

QString ErDiagramView::message() const
{
    return m_stack->currentWidget() == m_message ? m_message->text() : QString();
}

void ErDiagramView::savePositions()
{
    if (m_id.isNull()) {
        return;
    }
    KConfigGroup g(KSharedConfig::openStateConfig(), QLatin1String(kConfigGroup));
    const QString key = layoutKey(m_id, m_database, m_schema);
    QJsonObject saved = QJsonDocument::fromJson(g.readEntry(key, QString()).toUtf8()).object();
    for (auto it = m_tables.cbegin(); it != m_tables.cend(); ++it) {
        saved.insert(it.key(), QJsonArray{it.value()->pos().x(), it.value()->pos().y()});
    }
    g.writeEntry(key, QString::fromUtf8(QJsonDocument(saved).toJson(QJsonDocument::Compact)));
    g.sync();
    // L'area cresce con i riquadri spostati.
    m_scene->setSceneRect(m_scene->sceneRect() | m_scene->itemsBoundingRect().adjusted(-200, -200, 400, 400));
    m_overview->refit();
}

void ErDiagramView::tableMoved(ErTableItem *item)
{
    for (ErRelationItem *r : std::as_const(item->relations)) {
        r->updatePath();
    }
    m_overview->viewport()->update();
}

void ErDiagramView::sceneSelectionChanged()
{
    const QStringList selected = selectedTables();
    if (!m_current.isEmpty() && !selected.contains(m_current)) {
        m_current = selected.value(0);
        Q_EMIT currentTableChanged();
    } else if (m_current.isEmpty() && !selected.isEmpty()) {
        m_current = selected.first();
        Q_EMIT currentTableChanged();
    }
    for (ErRelationItem *r : std::as_const(m_relations)) {
        r->update();
    }
    Q_EMIT selectionChanged();
}

std::optional<QString> ErDiagramView::currentTable() const
{
    if (m_current.isEmpty() || !m_tables.contains(m_current)) {
        return std::nullopt;
    }
    return m_current;
}

QStringList ErDiagramView::selectedTables() const
{
    QStringList names;
    for (QGraphicsItem *i : m_scene->selectedItems()) {
        if (auto *t = dynamic_cast<ErTableItem *>(i)) {
            names.append(t->name());
        }
    }
    names.sort(Qt::CaseInsensitive);
    if (const qsizetype i = names.indexOf(m_current); i > 0) {
        names.move(i, 0);
    }
    return names;
}

void ErDiagramView::selectTable(const QString &name)
{
    ErTableItem *item = m_tables.value(name);
    if (!item) {
        return;
    }
    {
        const QSignalBlocker blocker(m_scene);
        m_scene->clearSelection();
        item->setSelected(true);
    }
    const bool changed = m_current != name;
    m_current = name;
    m_canvas->ensureVisible(item, 40, 40);
    for (ErRelationItem *r : std::as_const(m_relations)) {
        r->update();
    }
    if (changed) {
        Q_EMIT currentTableChanged();
    }
    Q_EMIT selectionChanged();
}

void ErDiagramView::setFilter(const QString &text)
{
    m_filter = text.trimmed();
    ErTableItem *first = nullptr;
    QList<QString> names = m_tables.keys();
    names.sort(Qt::CaseInsensitive);
    for (const QString &name : std::as_const(names)) {
        ErTableItem *item = m_tables.value(name);
        const bool match = m_filter.isEmpty() || name.contains(m_filter, Qt::CaseInsensitive);
        item->setDimmed(!match);
        if (match && !first && !m_filter.isEmpty()) {
            first = item;
        }
    }
    for (ErRelationItem *r : std::as_const(m_relations)) {
        r->update();
    }
    if (first) {
        m_canvas->ensureVisible(first, 40, 40);
    }
}

bool ErDiagramView::isDimmed(const QString &name) const
{
    const ErTableItem *item = m_tables.value(name);
    return item && item->isDimmed();
}

QPointF ErDiagramView::tablePosition(const QString &name) const
{
    const ErTableItem *item = m_tables.value(name);
    return item ? item->pos() : QPointF();
}

void ErDiagramView::moveTable(const QString &name, const QPointF &pos)
{
    if (ErTableItem *item = m_tables.value(name)) {
        item->setPos(pos);
        savePositions();
    }
}

QPainterPath ErDiagramView::relationPath(int index) const
{
    return m_relations.value(index) ? m_relations.at(index)->path() : QPainterPath();
}

qreal ErDiagramView::zoom() const
{
    return m_canvas->transform().m11();
}

void ErDiagramView::setZoom(qreal factor)
{
    factor = std::clamp(factor, kMinZoom / 100.0, kMaxZoom / 100.0);
    m_canvas->setTransform(QTransform::fromScale(factor, factor));
    updateZoomControls();
    m_canvas->viewportChanged();
}

void ErDiagramView::updateZoomControls()
{
    m_settingZoom = true;
    m_zoomSlider->setValue(int(std::lround(zoom() * 100)));
    m_settingZoom = false;
    m_zoomLabel->setText(i18nc("zoom percentage", "%1 %", std::lround(zoom() * 100)));
}

void ErDiagramView::zoomToFit()
{
    if (m_tables.isEmpty()) {
        return;
    }
    const QRectF bounds = m_scene->itemsBoundingRect().adjusted(-20, -20, 20, 20);
    const QSize vp = m_canvas->viewport()->size();
    const qreal factor = std::min({vp.width() / bounds.width(), vp.height() / bounds.height(), 1.0});
    setZoom(factor);
    m_canvas->centerOn(bounds.center());
}

void ErDiagramView::autoLayout()
{
    if (m_tables.isEmpty()) {
        return;
    }
    QList<QSizeF> sizes;
    QList<ErTableItem *> items;
    for (const ErTable &t : std::as_const(m_model.tables)) {
        if (ErTableItem *item = m_tables.value(t.name)) {
            items.append(item);
            sizes.append(item->size());
        }
    }
    QList<QPair<int, int>> edges;
    for (const ErRelation &r : std::as_const(m_model.relations)) {
        edges.append({m_model.indexOf(r.table), m_model.indexOf(r.refTable)});
    }
    const QList<QPointF> pos = layoutErDiagram(sizes, edges);
    for (int i = 0; i < items.size(); ++i) {
        items.at(i)->setPos(QPointF(40, 40) + pos.at(i));
    }
    m_scene->setSceneRect(m_scene->itemsBoundingRect().adjusted(-200, -200, 400, 400));
    savePositions();
    m_canvas->ensureVisible(QRectF(0, 0, 1, 1));
}

void ErDiagramView::exportImage()
{
    if (m_tables.isEmpty()) {
        return;
    }
    const QString file = QFileDialog::getSaveFileName(this, i18n("Export as Image"), QString(), i18n("PNG image (*.png)"));
    if (file.isEmpty()) {
        return;
    }
    const QRectF bounds = m_scene->itemsBoundingRect().adjusted(-20, -20, 20, 20);
    QImage image((bounds.size() * 2).toSize(), QImage::Format_ARGB32_Premultiplied);
    image.fill(palette().color(QPalette::Base));
    {
        const QList<QGraphicsItem *> selected = m_scene->selectedItems();
        const QSignalBlocker blocker(m_scene);
        m_scene->clearSelection();
        QPainter painter(&image);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setRenderHint(QPainter::TextAntialiasing);
        // Senza griglia: solo gli elementi.
        const QBrush background = m_scene->backgroundBrush();
        m_scene->setBackgroundBrush(Qt::NoBrush);
        m_scene->render(&painter, QRectF(QPointF(0, 0), image.size()), bounds);
        m_scene->setBackgroundBrush(background);
        for (QGraphicsItem *i : selected) {
            i->setSelected(true);
        }
    }
    QString target = file;
    if (!target.endsWith(QLatin1String(".png"), Qt::CaseInsensitive)) {
        target += QLatin1String(".png");
    }
    if (!image.save(target, "PNG")) {
        QMessageBox::warning(this, i18n("Export as Image"), i18n("Cannot write the file %1.", target));
    }
}

} // namespace SQLNav::Ui
