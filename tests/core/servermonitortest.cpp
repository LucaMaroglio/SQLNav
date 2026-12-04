// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only
//
// Monitor del server: processi, variabili, stato e terminazione di un
// processo, sui server di prova (SQLNAV_TEST_DB=1). Il processo terminato è
// una seconda connessione aperta dal test.

#include "core/admin/servermonitor.h"
#include "core/connection/session.h"
#include "testenv.h"

#include <QTest>

using namespace SQLNav::Core;

Q_DECLARE_METATYPE(SQLNav::Core::Engine)

namespace
{

std::unique_ptr<Connection> connectTo(Engine engine)
{
    ConnectionProfile p = TestEnv::profile(engine);
    Secrets secrets;
    secrets.password = TestEnv::password();
    auto c = createConnection(engine);
    DbError e;
    if (!c->open(Session::makeParams(p, secrets), &e)) {
        qWarning("connessione %s: %s", qPrintable(engineId(engine)), qPrintable(e.message));
        return nullptr;
    }
    return c;
}

QString value(const QList<ServerVariable> &list, const QString &name)
{
    for (const ServerVariable &v : list) {
        if (v.name.compare(name, Qt::CaseInsensitive) == 0) {
            return v.value;
        }
    }
    return QStringLiteral("<assente>");
}

} // namespace

class ServerMonitorTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void monitor_data()
    {
        QTest::addColumn<Engine>("engine");
        QTest::newRow("mariadb") << Engine::MariaDB;
        QTest::newRow("mysql") << Engine::MySQL;
        QTest::newRow("postgresql") << Engine::PostgreSQL;
    }

    void monitor()
    {
        QFETCH(Engine, engine);
        SKIP_WITHOUT_TEST_DB();
        QVERIFY(ServerMonitor::supports(engine));
        QVERIFY(!ServerMonitor::supports(Engine::SQLite));
        auto monitor = connectTo(engine);
        auto victim = connectTo(engine);
        QVERIFY(monitor && victim);
        DbError e;
        const qlonglong own = ServerMonitor::ownProcessId(monitor.get(), &e);
        const qlonglong target = ServerMonitor::ownProcessId(victim.get(), &e);
        QVERIFY2(own > 0 && target > 0 && own != target, qPrintable(e.message));

        // Processi: le due connessioni, con utente, database e host.
        QList<ServerProcess> list;
        QVERIFY2(ServerMonitor::processes(monitor.get(), &list, &e), qPrintable(e.message));
        const auto find = [&list](qlonglong id) {
            return std::find_if(list.cbegin(), list.cend(), [id](const ServerProcess &p) {
                return p.id == id;
            });
        };
        QVERIFY(find(own) != list.cend());
        const auto it = find(target);
        QVERIFY(it != list.cend());
        QCOMPARE(it->user, QStringLiteral("sqlnav"));
        QCOMPARE(it->database, QStringLiteral("sqlnav_test"));
        QVERIFY2(!it->host.isEmpty(), qPrintable(it->host));
        QVERIFY(it->seconds >= 0);
        QVERIFY(!it->command.isEmpty());
        // La connessione che legge l'elenco mostra la propria istruzione.
        QVERIFY(find(own)->info.contains(engine == Engine::PostgreSQL ? QStringLiteral("pg_stat_activity") : QStringLiteral("PROCESSLIST"), Qt::CaseInsensitive));

        // Variabili e stato.
        QList<ServerVariable> vars;
        QVERIFY2(ServerMonitor::variables(monitor.get(), &vars, &e), qPrintable(e.message));
        QVERIFY(vars.size() > 100);
        QList<ServerVariable> status;
        QVERIFY2(ServerMonitor::status(monitor.get(), &status, &e), qPrintable(e.message));
        if (engine == Engine::PostgreSQL) {
            QCOMPARE(value(vars, QStringLiteral("server_version")), value(status, QStringLiteral("server_version")));
            QVERIFY(value(status, QStringLiteral("xact_commit")).toLongLong() > 0);
            QVERIFY(value(status, QStringLiteral("connections")).toInt() >= 2);
            QVERIFY(!value(status, QStringLiteral("uptime")).isEmpty());
        } else {
            QVERIFY(!value(vars, QStringLiteral("version")).isEmpty());
            QVERIFY(value(status, QStringLiteral("Uptime")).toLongLong() > 0);
            QVERIFY(value(status, QStringLiteral("Threads_connected")).toInt() >= 2);
        }

        // Terminazione: la seconda connessione non funziona più.
        QVERIFY2(ServerMonitor::endProcess(monitor.get(), target, &e), qPrintable(e.message));
        QTRY_VERIFY_WITH_TIMEOUT([&] {
            QList<ServerProcess> now;
            DbError ignored;
            ServerMonitor::processes(monitor.get(), &now, &ignored);
            return std::none_of(now.cbegin(), now.cend(), [target](const ServerProcess &p) {
                return p.id == target;
            });
        }(), 5000);
        QueryResult r;
        QVERIFY(!victim->execute(QStringLiteral("SELECT 1"), &r, &e));
        // Processo inesistente: errore.
        e = DbError();
        QVERIFY(!ServerMonitor::endProcess(monitor.get(), 2000000000, &e));
        QVERIFY(!e.message.isEmpty());
    }
};

QTEST_GUILESS_MAIN(ServerMonitorTest)

#include "servermonitortest.moc"
