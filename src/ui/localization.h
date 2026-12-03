// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

namespace SQLNav::Ui
{

/// Imposta il dominio di traduzione "sqlnav". Da chiamare subito dopo QApplication.
///
/// Se l'eseguibile gira dalla cartella di build (non installato), usa i
/// cataloghi compilati in <build>/locale, così le traduzioni sono visibili
/// senza "cmake --install".
void initLocalization();

} // namespace SQLNav::Ui
