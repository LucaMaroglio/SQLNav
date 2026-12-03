// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

// Modalità chiara/scura: impostazione salvata, palette applicata, varianti
// scure delle icone incorporate e del logo.

#include "ui/appearance.h"
#include "ui/icons.h"

#include <QApplication>
#include <QStandardPaths>
#include <QTest>

using namespace SQLNav::Ui;

class AppearanceTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        registerIcons();
    }

    void savedMode()
    {
        setColorMode(ColorMode::Dark);
        QCOMPARE(colorMode(), ColorMode::Dark);
        setColorMode(ColorMode::Light);
        QCOMPARE(colorMode(), ColorMode::Light);
        setColorMode(ColorMode::System);
        QCOMPARE(colorMode(), ColorMode::System);
    }

    void paletteFollowsMode()
    {
        applyColorMode(ColorMode::Dark);
        QVERIFY(isDarkPalette());
        applyColorMode(ColorMode::Light);
        QVERIFY(!isDarkPalette());
    }

    void semanticColorsReadable()
    {
        // Il colore degli errori deve staccarsi dallo sfondo in entrambe le modalità.
        for (const ColorMode mode : {ColorMode::Light, ColorMode::Dark}) {
            applyColorMode(mode);
            const int bg = QApplication::palette().color(QPalette::Base).lightness();
            const int fg = semanticColor(SemanticColor::Negative).lightness();
            QVERIFY2(qAbs(bg - fg) > 60, qPrintable(QStringLiteral("sfondo %1, errore %2").arg(bg).arg(fg)));
        }
    }

    void bundledIconsHaveDarkVariant()
    {
        applyColorMode(ColorMode::Light);
        const QImage light = icon(QStringLiteral("sqlnav-snippet")).pixmap(QSize(32, 32), 1.0).toImage();
        applyColorMode(ColorMode::Dark);
        // La stessa QIcon si ridisegna con la variante della palette corrente.
        const QImage dark = icon(QStringLiteral("sqlnav-snippet")).pixmap(QSize(32, 32), 1.0).toImage();
        QVERIFY(!light.isNull());
        QVERIFY(!dark.isNull());
        QVERIFY(light != dark);
        // Il corpo del foglio: bianco nella chiara, scuro nella scura.
        QVERIFY(light.pixelColor(10, 6).lightness() > 200);
        QVERIFY(dark.pixelColor(10, 6).lightness() < 100);
    }

    void logoTextReadableInDark()
    {
        applyColorMode(ColorMode::Light);
        const QImage light = appLogo();
        applyColorMode(ColorMode::Dark);
        const QImage dark = appLogo();
        QVERIFY(!light.isNull());
        QCOMPARE(dark.size(), light.size());
        // Un punto della "S" di "SQL": blu notte nella chiara, chiaro nella scura.
        const QPoint s(150, 900);
        QVERIFY(light.pixelColor(s).lightness() < 80);
        QVERIFY(dark.pixelColor(s).lightness() > 180);
        // Il riquadro dell'icona resta invariato.
        QCOMPARE(dark.pixelColor(520, 400), light.pixelColor(520, 400));
    }
};

QTEST_MAIN(AppearanceTest)
#include "appearancetest.moc"
