// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only
//
// Finestra "Sincronizzazione struttura" su due file SQLite temporanei:
// scelta di origine e destinazione, confronto, gruppi con le caselle di
// spunta, confronto del DDL, script di distribuzione, esecuzione con il
// registro e nuovo confronto senza differenze. Configurazione in modalità test.

#include "core/connection/connectionstore.h"
#include "core/connection/secretstore.h"
#include "core/driver/connection.h"
#include "ui/connection/connectionmanager.h"
#include "ui/design/structuresyncdialog.h"

#include <KLocalizedString>

#include <QComboBox>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QTreeWidget>

using namespace SQLNav;
using namespace SQLNav::Core;
using Ui::ConnectionManager;
using Ui::StructureSyncDialog;

class StructureSyncDialogTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir m_dir;
    ConnectionManager *m_manager = nullptr;
    QUuid m_source;
    QUuid m_target;
    QString m_targetFile;

    QUuid addSqlite(const QString &name, const QString &file, const QStringList &sql)
    {
        auto c = createConnection(Engine::SQLite);
        ConnectParams p;
        p.engine = Engine::SQLite;
        p.sqliteFile = file;
        p.sqliteCreate = true;
        DbError e;
        if (!c->open(p, &e)) {
            qWarning("%s", qPrintable(e.message));
        }
        for (const QString &s : sql) {
            if (!c->execute(s, nullptr, &e)) {
                qWarning("%s: %s", qPrintable(s), qPrintable(e.message));
            }
        }
        ConnectionProfile profile;
        profile.name = name;
        profile.engine = Engine::SQLite;
        profile.sqliteFile = file;
        QString error;
        if (!m_manager->saveProfile(profile, {}, &error)) {
            qWarning("%s", qPrintable(error));
        }
        return profile.id;
    }

    int indexOf(StructureSyncDialog &d, const QString &name)
    {
        for (int i = 0; i < d.items().size(); ++i) {
            if (d.items().at(i).name == name) {
                return i;
            }
        }
        return -1;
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
        m_source = addSqlite(QStringLiteral("origine"),
                             m_dir.filePath(QStringLiteral("a.sqlite")),
                             {QStringLiteral("CREATE TABLE clienti (id INTEGER PRIMARY KEY, nome TEXT NOT NULL, citta TEXT)"),
                              QStringLiteral("CREATE TABLE ordini (id INTEGER PRIMARY KEY, cliente INTEGER REFERENCES clienti (id))"),
                              QStringLiteral("CREATE TABLE uguale (id INTEGER PRIMARY KEY)"),
                              QStringLiteral("CREATE VIEW v_clienti AS SELECT id, nome FROM clienti")});
        m_targetFile = m_dir.filePath(QStringLiteral("b.sqlite"));
        m_target = addSqlite(QStringLiteral("destinazione"),
                             m_targetFile,
                             {QStringLiteral("CREATE TABLE clienti (id INTEGER PRIMARY KEY, nome TEXT)"),
                              QStringLiteral("CREATE TABLE uguale (id INTEGER PRIMARY KEY)"),
                              QStringLiteral("CREATE TABLE vecchia (id INTEGER PRIMARY KEY)"),
                              QStringLiteral("INSERT INTO clienti VALUES (1, 'Rossi')")});
        for (const QUuid &id : {m_source, m_target}) {
            m_manager->open(id, nullptr);
            QTRY_COMPARE_WITH_TIMEOUT(m_manager->info(id).state, ConnectionManager::State::Open, 5000);
        }
    }

    void synchronize()
    {
        StructureSyncDialog dialog(m_manager);
        dialog.show();
        QCOMPARE(dialog.page(), StructureSyncDialog::SetupPage);
        QVERIFY(!dialog.canCompare()); // nessuna connessione scelta
        dialog.setSource(m_source, QStringLiteral("main"));
        dialog.setTarget(m_source, QStringLiteral("main"));
        QVERIFY(!dialog.canCompare()); // origine = destinazione
        dialog.setTarget(m_target, QStringLiteral("main"));
        QVERIFY(dialog.canCompare());
        // Scambio e ritorno.
        dialog.swapSides();
        QCOMPARE(dialog.findChild<QComboBox *>(QStringLiteral("source_connection"))->currentData().toUuid(), m_target);
        dialog.swapSides();
        QCOMPARE(dialog.findChild<QComboBox *>(QStringLiteral("source_connection"))->currentData().toUuid(), m_source);

        QSignalSpy compared(&dialog, &StructureSyncDialog::compared);
        dialog.compare();
        QVERIFY(compared.wait(10000));
        QVERIFY2(dialog.lastError().isEmpty(), qPrintable(dialog.lastError()));
        QCOMPARE(dialog.page(), StructureSyncDialog::ComparePage);
        QCOMPARE(dialog.groupText(SyncOperation::Modify), QStringLiteral("Objects to be modified (1 of 1 selected)"));
        QCOMPARE(dialog.groupText(SyncOperation::Create), QStringLiteral("Objects to be created (2 of 2 selected)"));
        QCOMPARE(dialog.groupText(SyncOperation::Drop), QStringLiteral("Objects to be deleted (0 of 1 selected)"));
        QCOMPARE(dialog.groupText(SyncOperation::None), QStringLiteral("No operation (1 object)"));
        QCOMPARE(dialog.tree()->topLevelItemCount(), 4);
        QCOMPARE(dialog.tree()->topLevelItem(0)->text(0), dialog.groupText(SyncOperation::Modify));

        // Confronto del DDL di clienti: le righe sono diverse nei due lati.
        const int clienti = indexOf(dialog, QStringLiteral("clienti"));
        QVERIFY(clienti >= 0);
        dialog.showItem(clienti);
        QVERIFY(dialog.sourceDdlText().contains(QStringLiteral("citta")));
        QVERIFY(!dialog.targetDdlText().contains(QStringLiteral("citta")));

        // Spunta: anche "vecchia" da eliminare; il gruppo si aggiorna.
        const int vecchia = indexOf(dialog, QStringLiteral("vecchia"));
        dialog.setItemChecked(vecchia, true);
        QVERIFY(dialog.items().at(vecchia).selected);
        QCOMPARE(dialog.groupText(SyncOperation::Drop), QStringLiteral("Objects to be deleted (1 of 1 selected)"));
        // Raggruppamento per tipo: stessi elementi, gruppi Tables e Views.
        dialog.setGrouping(StructureSyncDialog::Grouping::ObjectType);
        QCOMPARE(dialog.tree()->topLevelItemCount(), 2);
        QVERIFY(dialog.tree()->topLevelItem(0)->text(0).startsWith(QStringLiteral("Tables (3 of 4 selected)")));
        dialog.setGrouping(StructureSyncDialog::Grouping::Operation);
        QVERIFY(dialog.items().at(vecchia).selected);

        dialog.deploy();
        QCOMPARE(dialog.page(), StructureSyncDialog::DeployPage);
        const QString script = dialog.scriptText();
        QVERIFY2(script.contains(QStringLiteral("DROP TABLE \"main\".\"vecchia\"")), qPrintable(script));
        QVERIFY2(script.indexOf(QStringLiteral("\"clienti\"")) < script.indexOf(QStringLiteral("\"ordini\"")), qPrintable(script));
        QVERIFY2(script.indexOf(QStringLiteral("\"ordini\"")) < script.indexOf(QStringLiteral("v_clienti")), qPrintable(script));

        QSignalSpy executed(&dialog, &StructureSyncDialog::executed);
        dialog.execute();
        QVERIFY(executed.wait(10000));
        QVERIFY2(executed.first().first().toBool(), qPrintable(dialog.logText()));
        QCOMPARE(dialog.failedStatements(), 0);
        QVERIFY(dialog.executedStatements() > 3);
        QVERIFY(dialog.logText().contains(QStringLiteral("Result: OK")));
        QVERIFY(dialog.logText().trimmed().endsWith(QStringLiteral("--End--")));
        // I dati di clienti restano (SQLite ricostruisce la tabella).
        {
            auto c = createConnection(Engine::SQLite);
            ConnectParams p;
            p.engine = Engine::SQLite;
            p.sqliteFile = m_targetFile;
            DbError e;
            QueryResult r;
            QVERIFY(c->open(p, &e));
            QVERIFY(c->execute(QStringLiteral("SELECT nome FROM clienti WHERE id = 1"), &r, &e));
            QCOMPARE(r.rows.first().value(0).toString(), QStringLiteral("Rossi"));
        }

        // Nuovo confronto: nessuna differenza.
        compared.clear();
        dialog.compare();
        QVERIFY(compared.wait(10000));
        for (const SyncItem &i : dialog.items()) {
            QVERIFY2(i.operation == SyncOperation::None, qPrintable(i.name));
        }
        QCOMPARE(dialog.groupText(SyncOperation::None), QStringLiteral("No operation (4 objects)"));
    }

    void stopsAtFirstError()
    {
        StructureSyncDialog dialog(m_manager);
        dialog.setSource(m_source, QStringLiteral("main"));
        dialog.setTarget(m_target, QStringLiteral("main"));
        QSignalSpy compared(&dialog, &StructureSyncDialog::compared);
        dialog.compare();
        QVERIFY(compared.wait(10000));
        // Nessuna differenza: si prova lo script modificato a mano.
        for (const SyncItem &i : dialog.items()) {
            QVERIFY2(i.operation == SyncOperation::None, qPrintable(i.name + QLatin1Char(' ') + i.script.text()));
        }
        dialog.deploy(); // vuoto: resta sulla pagina del confronto
        QCOMPARE(dialog.page(), StructureSyncDialog::ComparePage);

        const int clienti = indexOf(dialog, QStringLiteral("clienti"));
        Q_UNUSED(clienti)
        QSignalSpy executed(&dialog, &StructureSyncDialog::executed);
        // Pagina di distribuzione con uno script inventato.
        dialog.setScriptText(QStringLiteral("CREATE TABLE t_ok (id INTEGER);\nCREATE TABLE errore (;\nCREATE TABLE t_dopo (id INTEGER);"));
        QMetaObject::invokeMethod(&dialog, [&dialog] {
            dialog.execute();
        });
        QVERIFY(executed.wait(10000));
        QVERIFY(!executed.first().first().toBool());
        QCOMPARE(dialog.executedStatements(), 1);
        QCOMPARE(dialog.failedStatements(), 1); // t_dopo non eseguita
    }
};

QTEST_MAIN(StructureSyncDialogTest)
#include "structuresyncdialogtest.moc"
