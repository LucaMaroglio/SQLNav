// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QIcon>
#include <QImage>
#include <QString>
#include <QStringList>

namespace SQLNav::Ui
{

/// Registra le icone proprie (risorse ":/sqlnav-icons") come percorso di
/// riserva di QIcon::fromTheme. Da chiamare una volta, dopo QApplication.
void registerIcons();

/// Icona per nome. Le icone SQLNav incorporate si disegnano con la variante
/// adatta alla palette (chiara o scura) e seguono i cambi di tema; gli altri
/// nomi vengono dal tema (Breeze). disabled: sempre nello stato disabilitato.
QIcon icon(const QString &name, bool disabled = false);

/// Logo dell'applicazione (icona e scritta "SQLNav"), per le schermate
/// informative. Con la palette scura la parte "SQL" della scritta, blu notte,
/// diventa chiara per restare leggibile.
QImage appLogo();

/// Nomi di tutte le icone SQLNav incorporate (senza estensione), ordinati.
QStringList bundledIconNames();

} // namespace SQLNav::Ui
