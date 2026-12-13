// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "platform/corepaths.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>

namespace SQLNav::Platform
{

QString systemCaFile()
{
    // OpenSSL cerca le CA nella cartella in cui è stato compilato, che qui non
    // esiste. Questo file è di macOS e si aggiorna con il sistema; non contiene
    // le CA aggiunte a mano nel Portachiavi (per quelle si indica il file).
    const QString path = QStringLiteral("/etc/ssl/cert.pem");
    return QFileInfo::exists(path) ? path : QString();
}

QString mysqlPluginDir()
{
    const QString path = QDir::cleanPath(QCoreApplication::applicationDirPath() + QStringLiteral("/../PlugIns/mariadb"));
    return QFileInfo(path).isDir() ? path : QString();
}

} // namespace SQLNav::Platform
