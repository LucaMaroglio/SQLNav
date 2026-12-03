// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QIcon>
#include <QString>
#include <QStringList>

namespace SQLNav::Ui
{

/// Registra le icone proprie (risorse ":/sqlnav-icons") come percorso di
/// riserva di QIcon::fromTheme. Da chiamare una volta, dopo QApplication.
void registerIcons();

/// Icona per nome: prima il tema corrente (Breeze), poi le icone SQLNav.
QIcon icon(const QString &name);

/// Nomi di tutte le icone SQLNav incorporate (senza estensione), ordinati.
QStringList bundledIconNames();

} // namespace SQLNav::Ui
