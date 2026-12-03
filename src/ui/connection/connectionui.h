// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "core/connection/connectionprofile.h"

#include <QColor>
#include <QIcon>
#include <QString>

namespace SQLNav::Ui
{

/// Icona del motore; se `open` è false si usa la versione grigia (connessione chiusa).
QIcon engineIcon(Core::Engine engine, bool open = true);

QString environmentName(Core::Environment env);
/// Colore dell'etichetta di ambiente (non valido per Environment::None).
QColor environmentColor(Core::Environment env);

} // namespace SQLNav::Ui
