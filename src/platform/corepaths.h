// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QString>

/// Percorsi che dipendono dal sistema, usati dai driver (senza interfaccia).
namespace SQLNav::Platform
{

/// CA pubbliche da usare quando la connessione verifica il server e non indica
/// un file CA. Vuoto = lascia decidere alla libreria (OpenSSL su Linux).
QString systemCaFile();

/// Plugin di autenticazione di libmariadb inclusi nell'app. Vuoto = cartella
/// predefinita della libreria.
QString mysqlPluginDir();

} // namespace SQLNav::Platform
