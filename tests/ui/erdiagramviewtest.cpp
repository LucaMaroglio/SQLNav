// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only
//
// Vista ER nella scheda Oggetti, su un file SQLite temporaneo: passaggio
// elenco/diagramma, riquadri e relazioni, selezione condivisa con la lista,
// doppio clic, ricerca, posizioni ricordate, zoom, disposizione automatica.
// Configurazione in modalità test.

#include "core/connection/connectionstore.h"
#include "core/connection/secretstore.h"
#include "core/driver/connection.h"
#include "ui/connection/connectionmanager.h"
#include "ui/objects/erdiagramview.h"
#include "ui/objects/objectlist.h"

#include <KLocalizedString>

#include <QGraphicsItem>
#include <QGraphicsScene>
#include <QGraphicsView>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QToolButton>

using namespace SQLNav;
using namespace SQLNav::Core;
using Ui::ConnectionManager;
using Ui::ErDiagramView;
using Ui::ObjectCategory;
using Ui::ObjectList;

class ErDiagramViewTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir m_dir;
    ConnectionManager *m_manager = nullptr;
    QUuid m_id;

    static bool waitLoaded(ErDiagramView *d)
    {
        QSignalSpy spy(d, &ErDiagramView::loaded);
        return !d->isLoading() || spy.wait(10000);
    }

private Q_SLOTS:
    void initTestCase()
    {
        QVERIFY(m_dir.isValid());
        QStandardPaths::setTestModeEnabled(true);
        KLocalizedString::setLanguages({QStringLiteral("en_US")});
        m_manager = new ConnectionManager(this, new MemorySecretStore);
        const QList<ConnectionProfile> old = m_manager->store()->profiles();
        for (const ConnectionProfile &p : old) {
            QString error;
            m_manager->removeProfile(p.id, &error);
        }
        const QString file = m_dir.filePath(QStringLiteral("er.sqlite"));
        auto c = createConnection(Engine::SQLite);
        ConnectParams p;
        p.engine = Engine::SQLite;
        p.sqliteFile = file;
        p.sqliteCreate = true;
        DbError e;
        QVERIFY(c->open(p, &e));
        for (const char *sql : {"CREATE TABLE clienti (id INTEGER PRIMARY KEY, nome TEXT NOT NULL)",
                                "CREATE TABLE ordini (id INTEGER PRIMARY KEY, cliente INTEGER REFERENCES clienti (id))",
                                "CREATE TABLE righe (ordine INTEGER REFERENCES ordini (id), riga INTEGER, PRIMARY KEY (ordine, riga))",
                                "CREATE TABLE categorie (id INTEGER PRIMARY KEY, padre INTEGER REFERENCES categorie (id))",
                                "CREATE TABLE isolata (x TEXT)",
                                "CREATE VIEW v_clienti AS SELECT * FROM clienti"}) {
            QVERIFY2(c->execute(QString::fromLatin1(sql), nullptr, &e), qPrintable(e.message));
        }
        c.reset();
        ConnectionProfile profile;
        profile.name = QStringLiteral("er");
        profile.engine = Engine::SQLite;
        profile.sqliteFile = file;
        QString error;
        QVERIFY2(m_manager->saveProfile(profile, {}, &error), qPrintable(error));
        m_id = profile.id;
        m_manager->open(m_id, nullptr);
        QTRY_COMPARE_WITH_TIMEOUT(m_manager->info(m_id).state, ConnectionManager::State::Open, 5000);
    }

    void diagram()
    {
        ObjectList list(m_manager);
        list.resize(1000, 700);
        list.show();
        list.setCategory(ObjectCategory::Tables);
        list.setContainer(m_id, QStringLiteral("main"), QString());
        QTRY_VERIFY_WITH_TIMEOUT(list.summary().startsWith(QStringLiteral("5 objects")), 5000);
        QCOMPARE(list.viewMode(), ObjectList::ViewMode::List);
        QVERIFY(!list.isShowingDiagram());

        // Pulsante "Diagramma ER".
        auto *button = list.findChild<QToolButton *>(QStringLiteral("view_diagram"));
        QVERIFY(button && button->isEnabled());
        button->click();
        QVERIFY(list.isShowingDiagram());
        ErDiagramView *d = list.diagram();
        QVERIFY(waitLoaded(d));
        QVERIFY2(d->message().isEmpty(), qPrintable(d->message()));
        QCOMPARE(d->model().tables.size(), 5);
        QCOMPARE(d->relationCount(), 3); // ordini→clienti, righe→ordini, categorie→categorie
        QVERIFY(list.summary().startsWith(QStringLiteral("5 objects")));
        // Nessuna sovrapposizione fra i riquadri.
        QList<QRectF> boxes;
        for (QGraphicsItem *i : d->scene()->items()) {
            if (i->flags() & QGraphicsItem::ItemIsMovable) {
                boxes.append(i->sceneBoundingRect());
            }
        }
        QCOMPARE(boxes.size(), 5);
        for (int i = 0; i < boxes.size(); ++i) {
            for (int j = i + 1; j < boxes.size(); ++j) {
                QVERIFY(!boxes.at(i).intersects(boxes.at(j)));
            }
        }

        // Selezione condivisa con la lista (azioni della finestra principale).
        QSignalSpy current(&list, &ObjectList::currentObjectChanged);
        ObjectRef ordini;
        ordini.database = QStringLiteral("main");
        ordini.name = QStringLiteral("ordini");
        list.selectObject(ordini);
        QVERIFY(current.count() >= 1);
        QVERIFY(list.currentObject());
        QCOMPARE(list.currentObject()->name, QStringLiteral("ordini"));
        QCOMPARE(list.selectedObjects().size(), 1);

        // Doppio clic su un riquadro: apre la tabella.
        QStringList activated;
        connect(&list, &ObjectList::objectActivated, this, [&activated](const QUuid &, const ObjectRef &o) {
            activated.append(o.name);
        });
        const QPointF centre = d->tablePosition(QStringLiteral("clienti")) + QPointF(30, 8);
        const QPoint at = d->view()->mapFromScene(centre);
        QTest::mouseClick(d->view()->viewport(), Qt::LeftButton, {}, at);
        QCOMPARE(list.currentObject()->name, QStringLiteral("clienti"));
        QTest::mouseDClick(d->view()->viewport(), Qt::LeftButton, {}, at);
        QCOMPARE(activated, QStringList{QStringLiteral("clienti")});

        // Ricerca: le altre tabelle si attenuano.
        d->setFilter(QStringLiteral("ORD"));
        QVERIFY(!d->isDimmed(QStringLiteral("ordini")));
        QVERIFY(d->isDimmed(QStringLiteral("clienti")));
        d->setFilter(QString());
        QVERIFY(!d->isDimmed(QStringLiteral("clienti")));

        // La linea segue il riquadro spostato (allineato alla griglia di 10).
        auto paths = [d] {
            QList<QRectF> list;
            for (int i = 0; i < d->relationCount(); ++i) {
                list.append(d->relationPath(i).boundingRect());
            }
            return list;
        };
        const QList<QRectF> before = paths();
        d->moveTable(QStringLiteral("isolata"), QPointF(1203, 1198));
        QCOMPARE(d->tablePosition(QStringLiteral("isolata")), QPointF(1200, 1200));
        d->moveTable(QStringLiteral("clienti"), d->tablePosition(QStringLiteral("clienti")) + QPointF(0, 300));
        d->moveTable(QStringLiteral("ordini"), d->tablePosition(QStringLiteral("ordini")) + QPointF(0, 300));
        const QList<QRectF> after = paths();
        int changed = 0;
        for (int i = 0; i < after.size(); ++i) {
            changed += after.at(i) != before.at(i) ? 1 : 0;
        }
        QCOMPARE(changed, 2); // ordini→clienti e righe→ordini; non l'autoriferimento

        // Zoom.
        d->setZoom(0.5);
        QCOMPARE(d->zoom(), 0.5);
        d->setZoom(10);
        QCOMPARE(d->zoom(), 3.0);
        d->zoomToFit();
        QVERIFY(d->zoom() <= 1.0);

        // Le posizioni restano in un'altra vista dello stesso database.
        {
            ErDiagramView other(m_manager);
            other.setTables(m_id, QStringLiteral("main"), QString(), {QStringLiteral("isolata"), QStringLiteral("clienti")});
            QVERIFY(waitLoaded(&other));
            QCOMPARE(other.tablePosition(QStringLiteral("isolata")), QPointF(1200, 1200));
            QCOMPARE(other.relationCount(), 0); // ordini non c'è
        }

        // Disposizione automatica: di nuovo compatta.
        d->autoLayout();
        QVERIFY(d->tablePosition(QStringLiteral("isolata")).y() < 1000);

        // Altre categorie: elenco; il diagramma torna con le tabelle.
        list.setCategory(ObjectCategory::Views);
        QVERIFY(!list.isShowingDiagram());
        QVERIFY(!button->isEnabled());
        QCOMPARE(list.viewMode(), ObjectList::ViewMode::Diagram);
        list.setCategory(ObjectCategory::Tables);
        QVERIFY(list.isShowingDiagram());
        QVERIFY(waitLoaded(d));
        list.findChild<QToolButton *>(QStringLiteral("view_list"))->click();
        QVERIFY(!list.isShowingDiagram());
        QCOMPARE(list.viewMode(), ObjectList::ViewMode::List);
    }
};

QTEST_MAIN(ErDiagramViewTest)
#include "erdiagramviewtest.moc"
