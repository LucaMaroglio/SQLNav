// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "core/design/erdiagram.h"

#include <QHash>
#include <QUuid>
#include <QWidget>

#include <atomic>
#include <memory>
#include <optional>

class QAction;
class QGraphicsScene;
class QGraphicsView;
class QLabel;
class QSlider;
class QStackedWidget;

namespace SQLNav::Ui
{

class ConnectionManager;
class ErTableItem;
class ErRelationItem;
class ErCanvas;
class ErOverview;

/// Vista ER (sola lettura) delle tabelle di un database/schema: riquadri con
/// le colonne (chiave primaria ed esterne marcate), linee delle chiavi
/// esterne, griglia, zoom, panoramica. I riquadri si spostano e la loro
/// posizione si ricorda (configurazione locale): il database non cambia.
class ErDiagramView : public QWidget
{
    Q_OBJECT

public:
    explicit ErDiagramView(ConnectionManager *manager, QWidget *parent = nullptr);
    ~ErDiagramView() override;

    /// Tabelle da mostrare; rilegge sempre la struttura (le posizioni restano).
    void setTables(const QUuid &id, const QString &database, const QString &schema, const QStringList &tables);
    /// Testo della ricerca: le tabelle che non lo contengono si attenuano.
    void setFilter(const QString &text);

    std::optional<QString> currentTable() const;
    QStringList selectedTables() const;
    void selectTable(const QString &name);

    // Uso dai test.
    bool isLoading() const
    {
        return m_loading;
    }
    const Core::ErModel &model() const
    {
        return m_model;
    }
    QGraphicsScene *scene() const;
    QGraphicsView *view() const;
    int relationCount() const
    {
        return int(m_relations.size());
    }
    QPointF tablePosition(const QString &name) const;
    /// Sposta il riquadro come col mouse (e salva le posizioni).
    void moveTable(const QString &name, const QPointF &pos);
    bool isDimmed(const QString &name) const;
    /// Percorso della linea della relazione `index` (in coordinate della scena).
    QPainterPath relationPath(int index) const;
    qreal zoom() const;
    void setZoom(qreal factor);
    void zoomToFit();
    void autoLayout();
    QString message() const;

    /// Chiave della configurazione per le posizioni.
    static QString layoutKey(const QUuid &id, const QString &database, const QString &schema);

Q_SIGNALS:
    void loaded();
    void currentTableChanged();
    void selectionChanged();
    void tableActivated(const QString &name);
    void contextMenuRequested(const QPoint &globalPos);

private:
    friend class ErTableItem;
    friend class ErCanvas;

    void load();
    void build();
    void clearScene();
    void savePositions();
    void tableMoved(ErTableItem *item);
    void sceneSelectionChanged();
    void updateZoomControls();
    void showMessage(const QString &text);
    void exportImage();

    ConnectionManager *m_manager;
    QUuid m_id;
    QString m_database;
    QString m_schema;
    QStringList m_tableNames;
    QString m_filter;
    Core::ErModel m_model;
    bool m_loading = false;
    quint64 m_generation = 0;
    std::shared_ptr<std::atomic_bool> m_cancel;

    QStackedWidget *m_stack;
    QLabel *m_message;
    QGraphicsScene *m_scene;
    ErCanvas *m_canvas;
    ErOverview *m_overview;
    QSlider *m_zoomSlider;
    QLabel *m_zoomLabel;
    QAction *m_selectTool;
    QAction *m_panTool;
    QAction *m_overviewAction;
    QHash<QString, ErTableItem *> m_tables;
    QList<ErRelationItem *> m_relations;
    QString m_current;
    bool m_settingZoom = false;
};

} // namespace SQLNav::Ui
