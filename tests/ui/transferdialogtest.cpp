// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only
//
// Finestre "Dump SQL" ed "Esegui file SQL" su file SQLite temporanei:
// dump → esecuzione in un altro database → stessi dati; errori elencati con
// la riga; interruzione. Configurazione in modalità test.

#include "core/connection/secretstore.h"
#include "core/driver/connection.h"
#include "ui/connection/connectionmanager.h"
#include "ui/transfer/dumpdialog.h"
#include "ui/transfer/executesqlfiledialog.h"

#include <KLocalizedString>

#include <QFile>
#include <QPointer>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QTreeWidget>

using namespace SQLNav;
using namespace SQLNav::Core;
using Ui::ConnectionManager;

class TransferDialogTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir m_dir;
    ConnectionManager *m_manager = nullptr;
    QUuid m_source;
    QUuid m_target;

    QUuid addSqlite(const QString &name, const QString &file)
    {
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

    QVariant scalar(const QString &file, const QString &sql)
    {
        auto c = createConnection(Engine::SQLite);
        ConnectParams p;
        p.engine = Engine::SQLite;
        p.sqliteFile = file;
        DbError e;
        QueryResult r;
        if (!c->open(p, &e) || !c->execute(sql, &r, &e) || r.rows.isEmpty()) {
            qWarning("%s: %s", qPrintable(sql), qPrintable(e.message));
            return {};
        }
        return r.rows.first().value(0);
    }

private Q_SLOTS:
    void initTestCase()
    {
        QVERIFY(m_dir.isValid());
        QStandardPaths::setTestModeEnabled(true);
        KLocalizedString::setLanguages({QStringLiteral("en_US")});
        const QString source = m_dir.filePath(QStringLiteral("sorgente.sqlite"));
        QVERIFY(QFile::copy(QStringLiteral(SQLNAV_SOURCE_DIR "/dev/data/sqlnav_test.sqlite"), source));
        QFile::setPermissions(source, QFile::ReadOwner | QFile::WriteOwner);
        // Destinazione: file vuoto.
        const QString target = m_dir.filePath(QStringLiteral("destinazione.sqlite"));
        {
            auto c = createConnection(Engine::SQLite);
            ConnectParams p;
            p.engine = Engine::SQLite;
            p.sqliteFile = target;
            p.sqliteCreate = true;
            DbError e;
            QVERIFY(c->open(p, &e));
        }
        m_manager = new ConnectionManager(this, new MemorySecretStore);
        m_source = addSqlite(QStringLiteral("sorgente"), source);
        m_target = addSqlite(QStringLiteral("destinazione"), target);
        for (const QUuid &id : {m_source, m_target}) {
            m_manager->open(id, nullptr);
            QTRY_COMPARE_WITH_TIMEOUT(m_manager->info(id).state, ConnectionManager::State::Open, 5000);
        }
    }

    void dumpThenExecute()
    {
        const QString path = m_dir.filePath(QStringLiteral("dump.sql.gz"));
        SqlDumpOptions options;
        options.database = QStringLiteral("main");
        QPointer<Ui::DumpDialog> dump = new Ui::DumpDialog(m_manager, m_source, options, path);
        QSignalSpy dumped(dump.data(), &Ui::DumpDialog::finished);
        dump->show();
        dump->start();
        QVERIFY(dump->isRunning());
        QVERIFY(dumped.wait(30000));
        QVERIFY2(dump->succeeded(), qPrintable(dump->logText()));
        QCOMPARE(dump->status().errors, 0);
        QVERIFY(dump->status().rows > 1000);
        QVERIFY(dump->logText().contains(QStringLiteral("Finished successfully")));
        QVERIFY(QFile::exists(path));
        dump->close();
        QTRY_VERIFY(dump.isNull()); // WA_DeleteOnClose

        QPointer<Ui::ExecuteSqlFileDialog> exec = new Ui::ExecuteSqlFileDialog(m_manager, m_target, QStringLiteral("main"));
        QSignalSpy executed(exec.data(), &Ui::ExecuteSqlFileDialog::executed);
        exec->setFile(path);
        exec->setContinueOnError(false);
        exec->setSingleTransaction(false);
        exec->show();
        exec->start();
        QVERIFY(executed.wait(30000));
        QVERIFY2(exec->succeeded(), qPrintable(exec->logText()));
        QCOMPARE(exec->errorCount(), 0);
        QVERIFY(exec->status().statements > 20);
        exec->close();
        QTRY_VERIFY(exec.isNull());

        const QString sql = QStringLiteral("SELECT (SELECT count(*) FROM ordini) || '/' || (SELECT count(*) FROM righe_ordine) || '/' || (SELECT sum(prezzo) FROM prodotti)");
        QCOMPARE(scalar(m_dir.filePath(QStringLiteral("destinazione.sqlite")), sql), scalar(m_dir.filePath(QStringLiteral("sorgente.sqlite")), sql));
    }

    void errorsAreListed()
    {
        const QString path = m_dir.filePath(QStringLiteral("errori.sql"));
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("CREATE TABLE IF NOT EXISTS prova (x INTEGER);\n"
                "-- commento\n"
                "INSERT INTO manca VALUES (1);\n"
                "INSERT INTO prova VALUES (1);\n"
                "SELEC 1;\n");
        f.close();
        QPointer<Ui::ExecuteSqlFileDialog> exec = new Ui::ExecuteSqlFileDialog(m_manager, m_target, QStringLiteral("main"));
        QSignalSpy executed(exec.data(), &Ui::ExecuteSqlFileDialog::executed);
        exec->setFile(path);
        exec->setContinueOnError(true);
        exec->start();
        QVERIFY(executed.wait(10000));
        QVERIFY(exec->succeeded());
        QCOMPARE(exec->errorCount(), 2);
        auto *list = exec->findChild<QTreeWidget *>(QStringLiteral("errors"));
        QVERIFY(list);
        QCOMPARE(list->topLevelItem(0)->text(0), QStringLiteral("3"));
        QCOMPARE(list->topLevelItem(1)->text(0), QStringLiteral("5"));
        QCOMPARE(exec->status().statements, 4);

        // Senza "continua": si ferma al primo errore.
        exec->setContinueOnError(false);
        exec->start();
        QVERIFY(executed.wait(10000));
        QVERIFY(!exec->succeeded());
        QCOMPARE(exec->errorCount(), 1);
        exec->close();
        QTRY_VERIFY(exec.isNull());
    }
};

QTEST_MAIN(TransferDialogTest)
#include "transferdialogtest.moc"
