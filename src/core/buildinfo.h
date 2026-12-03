// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only
// SQLNav — informazioni sulle librerie collegate.

#pragma once

#include <QList>
#include <QString>

namespace SQLNav::Core
{

struct LibraryInfo {
    QString name;        // es. "SQLite"
    QString version;     // versione rilevata a runtime
    QString description; // breve descrizione del ruolo
};

/// Versioni delle librerie C e Qt effettivamente collegate, lette a runtime.
QList<LibraryInfo> linkedLibraries();

} // namespace SQLNav::Core
