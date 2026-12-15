// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "core/connection/connectionprofile.h"

#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>

namespace SQLNav::Core
{

/// Formati dei file di import/export delle connessioni.
enum class ConnectionFileFormat {
    SQLNav, // .json
    Navicat, // .ncx (XML)
};

/// Un profilo con le sue password, che fuori dai file stanno nel portachiavi.
struct ConnectionEntry {
    ConnectionProfile profile;
    Secrets secrets;
};

struct ConnectionFileContent {
    ConnectionFileFormat format = ConnectionFileFormat::SQLNav;
    QList<ConnectionEntry> entries;
    /// Da riferire all'utente: connessioni escluse e impostazioni non importate.
    QStringList notes;
};

/// Riconosce il formato dal contenuto (non dall'estensione) e legge le connessioni.
bool parseConnections(const QByteArray &data, ConnectionFileContent *out, QString *error = nullptr);
bool readConnectionFile(const QString &path, ConnectionFileContent *out, QString *error = nullptr);

/// Senza `passwords` quelle presenti in `entries` si ignorano.
QByteArray serializeConnections(ConnectionFileFormat format, const QList<ConnectionEntry> &entries, bool passwords);
bool writeConnectionFile(const QString &path,
                         ConnectionFileFormat format,
                         const QList<ConnectionEntry> &entries,
                         bool passwords,
                         QString *error = nullptr);

/// Estensione senza punto.
QString connectionFileSuffix(ConnectionFileFormat format);

} // namespace SQLNav::Core
