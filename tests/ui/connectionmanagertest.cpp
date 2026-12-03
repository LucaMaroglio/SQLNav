// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only
//
// Test del gestore delle connessioni: errori di apertura e annullamento.
// Configurazione temporanea e password in memoria: non tocca KWallet.

#include "core/connection/secretstore.h"
#include "ui/connection/connectionmanager.h"

#include <QSignalSpy>
#include <QStandardPaths>
#include <QTest>

using namespace SQLNav;
using namespace SQLNav::Core;
using Ui::ConnectionManager;

class ConnectionManagerTest : public QObject
{
    Q_OBJECT

private:
    /// Profilo MariaDB verso un indirizzo non instradabile (RFC 5737).
    static ConnectionProfile unreachable()
    {
        ConnectionProfile p;
        p.name = QStringLiteral("irraggiungibile");
        p.engine = Engine::MariaDB;
        p.host = QStringLiteral("192.0.2.1");
        p.user = QStringLiteral("sqlnav");
        p.connectTimeoutSeconds = 2;
        return p;
    }

    static ConnectionManager *makeManager(const ConnectionProfile &p, QObject *parent)
    {
        auto *m = new ConnectionManager(parent, new MemorySecretStore);
        QString error;
        if (!m->saveProfile(p, {QStringLiteral("x"), {}}, &error)) {
            qWarning("%s", qPrintable(error));
        }
        return m;
    }

private Q_SLOTS:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
    }

    /// Host errato: lo stato torna Chiuso e arriva un errore, entro il timeout.
    void openFailureReportsError()
    {
        const ConnectionProfile p = unreachable();
        auto *m = makeManager(p, this);
        QSignalSpy failed(m, &ConnectionManager::openFailed);
        m->open(p.id, nullptr);
        QTRY_COMPARE_WITH_TIMEOUT(m->info(p.id).state, ConnectionManager::State::Opening, 1000);
        QVERIFY(failed.wait(6000));
        QCOMPARE(m->info(p.id).state, ConnectionManager::State::Closed);
        QVERIFY(!failed.first().at(1).toString().isEmpty());
        QVERIFY(!m->info(p.id).lastError.isEmpty());
        delete m;
    }

    /// Annullamento durante l'apertura: subito Chiuso, nessun errore dopo,
    /// e la connessione si può riaprire.
    void cancelWhileOpening()
    {
        const ConnectionProfile p = unreachable();
        auto *m = makeManager(p, this);
        QSignalSpy failed(m, &ConnectionManager::openFailed);
        m->open(p.id, nullptr);
        QTRY_COMPARE_WITH_TIMEOUT(m->info(p.id).state, ConnectionManager::State::Opening, 1000);
        QTest::qWait(200); // il lavoro è partito
        m->close(p.id);
        QCOMPARE(m->info(p.id).state, ConnectionManager::State::Closed);

        // Il tentativo annullato termina in background senza effetti.
        QTest::qWait(3500);
        QCOMPARE(failed.count(), 0);
        QCOMPARE(m->info(p.id).state, ConnectionManager::State::Closed);

        // Nuovo tentativo: riparte e questa volta riporta l'errore.
        m->open(p.id, nullptr);
        QCOMPARE(m->info(p.id).state, ConnectionManager::State::Opening);
        QVERIFY(failed.wait(6000));
        QCOMPARE(m->info(p.id).state, ConnectionManager::State::Closed);
        delete m;
    }
};

QTEST_MAIN(ConnectionManagerTest)
#include "connectionmanagertest.moc"
