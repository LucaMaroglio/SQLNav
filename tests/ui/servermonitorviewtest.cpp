// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only
//
// Scheda del monitor del server sui DB di prova (SQLNAV_TEST_DB=1): elenco
// dei server per famiglia, processi, variabili, stato, filtro, processi
// fissati in cima e terminazione di una connessione aperta dal test.

#include "core/admin/servermonitor.h"
#include "core/connection/connectionstore.h"
#include "core/connection/secretstore.h"
#include "core/connection/session.h"
#include "ui/admin/servermonitorview.h"
#include "ui/connection/connectionmanager.h"
#include "../core/testenv.h"

#include <KConfigGroup>
#include <KLocalizedString>
#include <KSharedConfig>
#include <QAction>
#include <QSignalSpy>
#include <QSortFilterProxyModel>
#include <QStandardPaths>
#include <QTest>
#include <QTreeView>

using namespace SQLNav;
using namespace SQLNav::Core;

class ServerMonitorViewTest : public QObject
{
    Q_OBJECT

    Ui::ConnectionManager *m_manager = nullptr;
    QUuid m_maria;
    QUuid m_pg;

    QUuid addProfile(Engine engine)
    {
        ConnectionProfile p = TestEnv::profile(engine);
        Secrets s;
        s.password = TestEnv::password();
        QString error;
        if (!m_manager->saveProfile(p, s, &error)) {
            qWarning("%s", qPrintable(error));
        }
        return p.id;
    }

    static int rows(Ui::ServerMonitorView *v, Ui::ServerMonitorView::Page page)
    {
        return v->view(page)->model()->rowCount();
    }

    static QString text(Ui::ServerMonitorView *v, int row, int column)
    {
        return v->view(Ui::ServerMonitorView::ProcessPage)->model()->index(row, column).data().toString();
    }

private Q_SLOTS:
    void initTestCase()
    {
        SKIP_WITHOUT_TEST_DB();
        QStandardPaths::setTestModeEnabled(true);
        KLocalizedString::setLanguages({QStringLiteral("en_US")});
        KSharedConfig::openConfig()->deleteGroup(QStringLiteral("ServerMonitor"));
        m_manager = new Ui::ConnectionManager(this, new MemorySecretStore);
        for (const ConnectionProfile &p : m_manager->store()->profiles()) {
            QString error;
            m_manager->removeProfile(p.id, &error);
        }
        m_maria = addProfile(Engine::MariaDB);
        m_pg = addProfile(Engine::PostgreSQL);
    }

    void mysqlFamily()
    {
        // La connessione MariaDB è chiusa: spuntarla la apre.
        Ui::ServerMonitorView view(m_manager, Engine::MySQL);
        view.show();
        QCOMPARE(view.servers(), QList<QUuid>{m_maria});
        QCOMPARE(view.title(), QStringLiteral("Server Monitor - MySQL"));
        QVERIFY(!view.refreshAction()->isEnabled());
        view.setServerChecked(m_maria, true);
        QTRY_VERIFY_WITH_TIMEOUT(m_manager->isOpen(m_maria), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(!view.isBusy() && rows(&view, Ui::ServerMonitorView::ProcessPage) > 0, 10000);
        QVERIFY2(view.serverError(m_maria).isEmpty(), qPrintable(view.serverError(m_maria)));
        QVERIFY(view.statusText().startsWith(QStringLiteral("1 server selected, ")));
        QVERIFY(view.statusText().contains(QStringLiteral("no auto refresh")));

        // Una connessione aperta dal test compare dopo l'aggiornamento.
        ConnectionProfile p = TestEnv::profile(Engine::MariaDB);
        Secrets s;
        s.password = TestEnv::password();
        auto victim = createConnection(Engine::MariaDB);
        DbError e;
        QVERIFY2(victim->open(Session::makeParams(p, s), &e), qPrintable(e.message));
        const qlonglong target = ServerMonitor::ownProcessId(victim.get(), &e);
        QVERIFY(target > 0);
        QSignalSpy refreshed(&view, &Ui::ServerMonitorView::serverRefreshed);
        view.refresh();
        QVERIFY(refreshed.wait(10000));
        const int row = view.processRow(m_maria, target);
        QVERIFY(row >= 0);
        QCOMPARE(text(&view, row, Ui::ServerMonitorView::ServerColumn), p.name);
        QCOMPARE(text(&view, row, Ui::ServerMonitorView::UserColumn), QStringLiteral("sqlnav"));
        QCOMPARE(text(&view, row, Ui::ServerMonitorView::DatabaseColumn), QStringLiteral("sqlnav_test"));

        // Fissato in cima, in entrambi i versi dell'ordinamento.
        view.setPinned(m_maria, target, true);
        QCOMPARE(view.processRow(m_maria, target), 0);
        view.view(Ui::ServerMonitorView::ProcessPage)->sortByColumn(Ui::ServerMonitorView::IdColumn, Qt::DescendingOrder);
        QCOMPARE(view.processRow(m_maria, target), 0);
        view.clearPinned();
        QVERIFY(!view.isPinned(m_maria, target));

        // La connessione del monitor non si termina; quella del test sì.
        for (int r = 0; r < rows(&view, Ui::ServerMonitorView::ProcessPage); ++r) {
            if (text(&view, r, Ui::ServerMonitorView::InfoColumn).contains(QStringLiteral("PROCESSLIST"))) {
                view.view(Ui::ServerMonitorView::ProcessPage)->selectionModel()->select(view.view(Ui::ServerMonitorView::ProcessPage)->model()->index(r, 0), QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
                QVERIFY(!view.endProcessAction()->isEnabled());
            }
        }
        view.selectProcess(m_maria, target);
        QVERIFY(view.endProcessAction()->isEnabled());
        view.endSelectedProcess(false);
        QTRY_VERIFY_WITH_TIMEOUT(view.processRow(m_maria, target) < 0, 10000);
        QueryResult r;
        QVERIFY(!victim->execute(QStringLiteral("SELECT 1"), &r, &e));

        // Variabili (lette alla prima apertura della pagina) e filtro.
        view.setPage(Ui::ServerMonitorView::VariablePage);
        QTRY_VERIFY_WITH_TIMEOUT(rows(&view, Ui::ServerMonitorView::VariablePage) > 100, 10000);
        view.setFilter(QStringLiteral("max_connections"));
        QTRY_VERIFY(rows(&view, Ui::ServerMonitorView::VariablePage) >= 1);
        QVERIFY(rows(&view, Ui::ServerMonitorView::VariablePage) < 5);
        QVERIFY(view.statusText().contains(QStringLiteral("variable")));
        view.setFilter(QString());
        view.setPage(Ui::ServerMonitorView::StatusPage);
        QTRY_VERIFY_WITH_TIMEOUT(rows(&view, Ui::ServerMonitorView::StatusPage) > 50, 10000);

        // Aggiornamento automatico ricordato.
        view.setAutoRefresh(2);
        QVERIFY(view.statusText().contains(QStringLiteral("auto refresh every 2 seconds")));
        QCOMPARE(KSharedConfig::openConfig()->group(QStringLiteral("ServerMonitor")).readEntry("AutoRefresh", 0), 2);
        view.setPage(Ui::ServerMonitorView::ProcessPage);
        QVERIFY(refreshed.wait(5000));
        view.setAutoRefresh(0);

        // Server tolto: niente righe.
        view.setServerChecked(m_maria, false);
        QCOMPARE(rows(&view, Ui::ServerMonitorView::ProcessPage), 0);
        QCOMPARE(view.statusText(), QStringLiteral("0 servers selected, 0 processes, no auto refresh"));
    }

    void postgresFamily()
    {
        m_manager->open(m_pg, nullptr);
        QTRY_VERIFY_WITH_TIMEOUT(m_manager->isOpen(m_pg), 10000);
        Ui::ServerMonitorView view(m_manager, Engine::PostgreSQL, m_pg);
        QCOMPARE(view.servers(), QList<QUuid>{m_pg});
        QCOMPARE(view.checkedServers(), QList<QUuid>{m_pg});
        QTRY_VERIFY_WITH_TIMEOUT(!view.isBusy() && rows(&view, Ui::ServerMonitorView::ProcessPage) > 0, 10000);
        bool own = false;
        for (int r = 0; r < rows(&view, Ui::ServerMonitorView::ProcessPage); ++r) {
            own = own || text(&view, r, Ui::ServerMonitorView::InfoColumn).contains(QStringLiteral("pg_stat_activity"));
        }
        QVERIFY(own);
        view.setPage(Ui::ServerMonitorView::StatusPage);
        QTRY_VERIFY_WITH_TIMEOUT(rows(&view, Ui::ServerMonitorView::StatusPage) > 10, 10000);
        // Chiusura della connessione: i dati spariscono e si segnala l'errore.
        m_manager->close(m_pg);
        QTRY_COMPARE(rows(&view, Ui::ServerMonitorView::ProcessPage), 0);
        QVERIFY(!view.serverError(m_pg).isEmpty());
    }

    void cleanupTestCase()
    {
        if (m_manager) {
            m_manager->closeAll();
        }
    }
};

QTEST_MAIN(ServerMonitorViewTest)

#include "servermonitorviewtest.moc"
