// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only
//
// Query builder su un file SQLite temporaneo: albero delle tabelle, riquadri
// con le colonne, caselle (anche col mouse), join trascinando una colonna,
// tipo di join, clausole, anteprima, rimozione di una tabella, esecuzione del
// risultato e inserimento nell'editor della scheda Query.

#include "core/connection/connectionstore.h"
#include "core/connection/secretstore.h"
#include "core/driver/connection.h"
#include "ui/connection/connectionmanager.h"
#include "ui/query/querybuilderdialog.h"
#include "ui/query/queryview.h"

#include <KLocalizedString>
#include <KTextEditor/Document>
#include <KTextEditor/View>

#include <QGraphicsView>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QTreeWidget>

using namespace SQLNav;
using namespace SQLNav::Core;
using Ui::ConnectionManager;
using Ui::QueryBuilderDialog;

class QueryBuilderDialogTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir m_dir;
    ConnectionManager *m_manager = nullptr;
    QUuid m_id;
    QString m_file;

    static QTreeWidgetItem *findItem(QTreeWidget *tree, const QString &text)
    {
        const auto found = tree->findItems(text, Qt::MatchExactly | Qt::MatchRecursive);
        return found.isEmpty() ? nullptr : found.first();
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
        m_file = m_dir.filePath(QStringLiteral("qb.sqlite"));
        auto c = createConnection(Engine::SQLite);
        ConnectParams p;
        p.engine = Engine::SQLite;
        p.sqliteFile = m_file;
        p.sqliteCreate = true;
        DbError e;
        QVERIFY(c->open(p, &e));
        for (const char *sql : {"CREATE TABLE clienti (id INTEGER PRIMARY KEY, nome TEXT)",
                                "CREATE TABLE ordini (id INTEGER PRIMARY KEY, cliente INTEGER, totale REAL)",
                                "CREATE VIEW v_ordini AS SELECT * FROM ordini",
                                "INSERT INTO clienti VALUES (1, 'Rossi'), (2, 'Bianchi')",
                                "INSERT INTO ordini VALUES (10, 1, 5.0), (11, 1, 7.5)"}) {
            QVERIFY2(c->execute(QString::fromLatin1(sql), nullptr, &e), qPrintable(e.message));
        }
        c.reset();
        ConnectionProfile profile;
        profile.name = QStringLiteral("qb");
        profile.engine = Engine::SQLite;
        profile.sqliteFile = m_file;
        QString error;
        QVERIFY2(m_manager->saveProfile(profile, {}, &error), qPrintable(error));
        m_id = profile.id;
        m_manager->open(m_id, nullptr);
        QTRY_COMPARE_WITH_TIMEOUT(m_manager->info(m_id).state, ConnectionManager::State::Open, 5000);
    }

    void build()
    {
        QueryBuilderDialog d(m_manager, m_id, QStringLiteral("main"));
        d.resize(1000, 700);
        d.show();
        QVERIFY(QTest::qWaitForWindowExposed(&d));
        // Albero: main con tabelle e viste.
        QTRY_VERIFY_WITH_TIMEOUT(findItem(d.tree(), QStringLiteral("ordini")), 5000);
        QVERIFY(findItem(d.tree(), QStringLiteral("v_ordini")));
        QCOMPARE(d.sql(), QString());

        QSignalSpy loaded(&d, &QueryBuilderDialog::columnsLoaded);
        const int ordini = d.addTable(QStringLiteral("main"), QString(), QStringLiteral("ordini"));
        const int clienti = d.addTable(QStringLiteral("main"), QString(), QStringLiteral("clienti"));
        QTRY_COMPARE_WITH_TIMEOUT(loaded.count(), 2, 5000);
        QCOMPARE(d.design().tables.at(ordini).columns, QStringList({QStringLiteral("id"), QStringLiteral("cliente"), QStringLiteral("totale")}));
        QCOMPARE(d.sql(), QStringLiteral("SELECT *\nFROM ordini,\n     clienti"));
        QCOMPARE(d.allFields().size(), 5);

        // Caselle col mouse: "nome" di clienti (riga 3 del riquadro: *, id, nome).
        QGraphicsView *view = d.canvas();
        auto rowPoint = [&](int table, int row, qreal x) {
            QString dummy;
            Q_UNUSED(dummy)
            // Riquadri in fila: posizione nota (20 + n * 240, 20).
            const QPointF scene(20 + table * 240 + x, 20 + 22 + row * 20 + 10);
            return view->mapFromScene(scene);
        };
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, rowPoint(clienti, 2, 10));
        QVERIFY(d.isFieldChecked(clienti, QStringLiteral("nome")));
        d.setFieldChecked(ordini, QStringLiteral("totale"), true);
        d.setFieldChecked(ordini, QStringLiteral("totale"), true); // nessun doppione
        QCOMPARE(d.design().fields.size(), 2);

        // Join trascinando ordini.cliente (riga 2) su clienti.id (riga 1).
        QTest::mousePress(view->viewport(), Qt::LeftButton, {}, rowPoint(ordini, 2, 80));
        QTest::mouseMove(view->viewport(), rowPoint(clienti, 1, 60));
        QTest::mouseRelease(view->viewport(), Qt::LeftButton, {}, rowPoint(clienti, 1, 80));
        QCOMPARE(d.design().joins.size(), 1);
        QCOMPARE(d.design().joins.first().leftColumn, QStringLiteral("cliente"));
        QCOMPARE(d.design().joins.first().rightColumn, QStringLiteral("id"));
        d.addJoin(clienti, QStringLiteral("id"), ordini, QStringLiteral("cliente")); // stesso join al contrario
        QCOMPARE(d.design().joins.size(), 1);

        // Tutti i clienti (preservata la tabella di destra del join).
        d.setJoinType(0, QbJoinType::RightPreserved);
        d.setFieldAlias(1, QStringLiteral("cliente"));
        d.setWhere(QStringLiteral("clienti.id > 0"));
        d.addOrder(QStringLiteral("clienti.nome"), true);
        const QString sql = d.sql();
        QCOMPARE(sql,
                 QStringLiteral("SELECT clienti.nome,\n       ordini.totale AS cliente\nFROM ordini\nRIGHT JOIN clienti ON ordini.cliente = clienti.id\n"
                                "WHERE clienti.id > 0\nORDER BY clienti.nome DESC"));
        QCOMPARE(d.previewText(), sql);

        // Il risultato si esegue.
        {
            auto c = createConnection(Engine::SQLite);
            ConnectParams p;
            p.engine = Engine::SQLite;
            p.sqliteFile = m_file;
            DbError e;
            QueryResult r;
            QVERIFY(c->open(p, &e));
            QVERIFY2(c->execute(sql, &r, &e), qPrintable(e.message));
            QCOMPARE(r.rows.size(), 3); // Rossi ×2, Bianchi senza ordini
            QCOMPARE(r.rows.first().value(0).toString(), QStringLiteral("Rossi"));
        }

        // Togliendo ordini restano clienti e il suo campo; il join sparisce.
        d.removeTable(ordini);
        QCOMPARE(d.design().tables.size(), 1);
        QCOMPARE(d.design().fields.size(), 1);
        QVERIFY(d.design().joins.isEmpty());
        QVERIFY(d.sql().startsWith(QStringLiteral("SELECT clienti.nome\nFROM clienti")));

        // Stessa tabella due volte: alias.
        d.addTable(QStringLiteral("main"), QString(), QStringLiteral("clienti"));
        QCOMPARE(d.design().tables.at(1).alias, QStringLiteral("clienti_2"));
    }

    void insertIntoEditor()
    {
        Ui::QueryView view(m_manager, m_id, QStringLiteral("main"));
        view.setText(QStringLiteral("-- prima\nSELECT 1;"));
        view.insertBuiltQuery(QStringLiteral("SELECT * FROM clienti"));
        QCOMPARE(view.editor()->document()->text(), QStringLiteral("SELECT * FROM clienti"));
        // Con una selezione: sostituisce solo quella.
        view.setText(QStringLiteral("A;\nB;"));
        view.editor()->setSelection(KTextEditor::Range(1, 0, 1, 1));
        view.insertBuiltQuery(QStringLiteral("SELECT 2"));
        QCOMPARE(view.editor()->document()->text(), QStringLiteral("A;\nSELECT 2;"));
    }
};

QTEST_MAIN(QueryBuilderDialogTest)
#include "querybuilderdialogtest.moc"
