// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "core/connection/connectionfile.h"

#include <QByteArray>
#include <QString>

#include <optional>

namespace SQLNav::Core::Navicat
{

/// Password codificate come da Navicat 12 in poi: AES-128-CBC con chiave fissa,
/// in esadecimale. È una codifica e non una protezione: chiunque abbia il file
/// può risalire alle password.
QString encodePassword(const QString &password);
/// Nessun valore se la codifica non è riconosciuta (es. Navicat 11 e precedenti).
std::optional<QString> decodePassword(const QString &encoded);

/// File .ncx (XML, elemento radice "Connections").
bool parse(const QByteArray &data, ConnectionFileContent *out, QString *error);
/// Le password si scrivono se presenti in `entries`.
QByteArray serialize(const QList<ConnectionEntry> &entries);

} // namespace SQLNav::Core::Navicat
