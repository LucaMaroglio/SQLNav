// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "ui/appearance.h"

#include <KColorScheme>
#include <KColorSchemeManager>
#include <KConfigGroup>
#include <KSharedConfig>

#include <QAbstractItemModel>
#include <QApplication>
#include <QPalette>
#include <QStyleHints>

namespace SQLNav::Ui
{

namespace
{
KConfigGroup generalConfig()
{
    return KSharedConfig::openConfig()->group(QStringLiteral("General"));
}
} // namespace

ColorMode colorMode()
{
    const QString value = generalConfig().readEntry("ColorMode", QStringLiteral("system"));
    if (value == QLatin1String("light")) {
        return ColorMode::Light;
    }
    if (value == QLatin1String("dark")) {
        return ColorMode::Dark;
    }
    return ColorMode::System;
}

void setColorMode(ColorMode mode)
{
    auto group = generalConfig();
    switch (mode) {
    case ColorMode::System:
        group.writeEntry("ColorMode", QStringLiteral("system"));
        break;
    case ColorMode::Light:
        group.writeEntry("ColorMode", QStringLiteral("light"));
        break;
    case ColorMode::Dark:
        group.writeEntry("ColorMode", QStringLiteral("dark"));
        break;
    }
    group.sync();
}

void applyColorMode()
{
    applyColorMode(colorMode());
}

void applyColorMode(ColorMode mode)
{
#ifdef Q_OS_MACOS
    // Lo stile nativo disegna i controlli con l'aspetto della finestra, non con
    // la palette: senza questa scelta resterebbero scuri in modalità chiara.
    switch (mode) {
    case ColorMode::System:
        QGuiApplication::styleHints()->unsetColorScheme();
        break;
    case ColorMode::Light:
        QGuiApplication::styleHints()->setColorScheme(Qt::ColorScheme::Light);
        break;
    case ColorMode::Dark:
        QGuiApplication::styleHints()->setColorScheme(Qt::ColorScheme::Dark);
        break;
    }
#endif
    KColorSchemeManager *manager = KColorSchemeManager::instance();
    // La scelta è salvata da SQLNav ([General] ColorMode), non dal gestore.
    manager->setAutosaveChanges(false);
    switch (mode) {
    case ColorMode::System:
        // Indice non valido = schema del sistema; segue i cambi fatti in Plasma.
        manager->activateScheme(QModelIndex());
        break;
    case ColorMode::Light:
        manager->activateSchemeId(QStringLiteral("BreezeLight"));
        break;
    case ColorMode::Dark:
        manager->activateSchemeId(QStringLiteral("BreezeDark"));
        break;
    }
}

bool isDarkPalette()
{
    return QApplication::palette().color(QPalette::Window).lightness() < 128;
}

QColor semanticColor(SemanticColor color)
{
    const KColorScheme scheme(QPalette::Active, KColorScheme::View);
    switch (color) {
    case SemanticColor::Negative:
        return scheme.foreground(KColorScheme::NegativeText).color();
    case SemanticColor::Positive:
        return scheme.foreground(KColorScheme::PositiveText).color();
    case SemanticColor::Neutral:
        return scheme.foreground(KColorScheme::NeutralText).color();
    case SemanticColor::Inactive:
        return scheme.foreground(KColorScheme::InactiveText).color();
    }
    return {};
}

QString semanticColorName(SemanticColor color)
{
    return semanticColor(color).name();
}

} // namespace SQLNav::Ui
