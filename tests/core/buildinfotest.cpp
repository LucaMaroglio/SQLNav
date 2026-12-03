// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "core/buildinfo.h"

#include <QTest>

using namespace SQLNav::Core;

class BuildInfoTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void allLibrariesReportAVersion()
    {
        const auto libs = linkedLibraries();
        QCOMPARE(libs.size(), 6);
        for (const auto &lib : libs) {
            QVERIFY2(!lib.name.isEmpty(), "nome mancante");
            QVERIFY2(!lib.version.isEmpty(), qPrintable(lib.name + QStringLiteral(": versione vuota")));
        }
    }

    void sqliteIsVersion3()
    {
        for (const auto &lib : linkedLibraries()) {
            if (lib.name == QLatin1String("SQLite")) {
                QVERIFY(lib.version.startsWith(QLatin1String("3.")));
                return;
            }
        }
        QFAIL("SQLite non trovato");
    }

    void postgresVersionIsMajorDotMinor()
    {
        for (const auto &lib : linkedLibraries()) {
            if (lib.name == QLatin1String("libpq")) {
                const auto parts = lib.version.split(QLatin1Char('.'));
                QCOMPARE(parts.size(), 2);
                QVERIFY(parts.at(0).toInt() >= 10);
                return;
            }
        }
        QFAIL("libpq non trovato");
    }
};

QTEST_GUILESS_MAIN(BuildInfoTest)
#include "buildinfotest.moc"
