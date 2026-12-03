// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "ui/icons.h"

#include <QDir>

namespace SQLNav::Ui
{

namespace
{
const QString kIconPath = QStringLiteral(":/sqlnav-icons");
}

void registerIcons()
{
    QStringList paths = QIcon::fallbackSearchPaths();
    if (!paths.contains(kIconPath)) {
        paths.append(kIconPath);
        QIcon::setFallbackSearchPaths(paths);
    }
}

QIcon icon(const QString &name)
{
    QIcon themed = QIcon::fromTheme(name);
    if (!themed.isNull()) {
        return themed;
    }
    return QIcon(kIconPath + QLatin1Char('/') + name + QStringLiteral(".svg"));
}

QStringList bundledIconNames()
{
    QStringList names;
    const auto files = QDir(kIconPath).entryList({QStringLiteral("*.svg")}, QDir::Files, QDir::Name);
    for (const QString &file : files) {
        names.append(file.chopped(4));
    }
    return names;
}

} // namespace SQLNav::Ui
