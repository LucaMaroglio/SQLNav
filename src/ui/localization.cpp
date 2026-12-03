// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "localization.h"

#include <KLocalizedString>

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>

namespace SQLNav::Ui
{

void initLocalization()
{
    KLocalizedString::setApplicationDomain("sqlnav");

    const QString buildDir = QDir::cleanPath(QStringLiteral(SQLNAV_BUILD_DIR));
    const QString appDir = QDir::cleanPath(QCoreApplication::applicationDirPath());
    const QString localeDir = buildDir + QStringLiteral("/locale");
    if (appDir.startsWith(buildDir + QLatin1Char('/')) && QFileInfo(localeDir).isDir()) {
        KLocalizedString::addDomainLocaleDir("sqlnav", localeDir);
    }
}

} // namespace SQLNav::Ui
