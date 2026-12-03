// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QColor>
#include <QString>

namespace SQLNav::Ui
{

/// Modalità dei colori dell'interfaccia.
enum class ColorMode {
    System, // schema di colori del sistema (predefinito)
    Light, // Breeze Chiaro
    Dark, // Breeze Scuro
};

/// Modalità salvata nelle impostazioni ([General] ColorMode).
ColorMode colorMode();
void setColorMode(ColorMode mode);
/// Applica la modalità salvata. Da chiamare dopo QApplication, prima delle finestre.
void applyColorMode();
/// Applica una modalità (senza salvarla).
void applyColorMode(ColorMode mode);

/// true se la palette corrente dell'applicazione è scura.
bool isDarkPalette();

/// Colori semantici della palette corrente (KColorScheme), per testo e HTML.
enum class SemanticColor {
    Negative, // errori
    Positive, // esito positivo
    Neutral, // avvisi
    Inactive, // etichette, testo secondario
};
QColor semanticColor(SemanticColor color);
/// Nome "#rrggbb" del colore, per l'HTML.
QString semanticColorName(SemanticColor color);

} // namespace SQLNav::Ui
