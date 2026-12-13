// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "localization.h"

#include "platform/uiplatform.h"

#include <KLocalizedString>

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QLibraryInfo>
#include <QTranslator>

#include <algorithm>

namespace SQLNav::Ui
{

namespace
{
/// Testi di Qt e KDE Frameworks da una cartella che le librerie non cercano da sé.
void loadFrameworkCatalogs(const QString &localeDir)
{
    const auto install = [](const QString &file) {
        auto *translator = new QTranslator(QCoreApplication::instance());
        if (translator->load(file)) {
            QCoreApplication::installTranslator(translator);
        } else {
            delete translator;
        }
    };
    QStringList languages = KLocalizedString::languages();
    std::reverse(languages.begin(), languages.end()); // l'ultimo traduttore installato ha la precedenza
    for (const QString &language : std::as_const(languages)) {
        const QDir messages(localeDir + QLatin1Char('/') + language + QStringLiteral("/LC_MESSAGES"));
        const auto catalogs = messages.entryList({QStringLiteral("*.mo")}, QDir::Files);
        for (const QString &file : catalogs) {
            KLocalizedString::addDomainLocaleDir(file.chopped(3).toUtf8(), localeDir);
        }
        const auto qtCatalogs = messages.entryList({QStringLiteral("*_qt.qm")}, QDir::Files);
        for (const QString &file : qtCatalogs) {
            install(messages.filePath(file));
        }
        const QString qtBase = QLibraryInfo::path(QLibraryInfo::TranslationsPath) + QStringLiteral("/qtbase_") + language + QStringLiteral(".qm");
        if (QFileInfo::exists(qtBase)) {
            install(qtBase);
        }
    }
}
} // namespace

void initLocalization()
{
    KLocalizedString::setApplicationDomain("sqlnav");

    const QString buildDir = QDir::cleanPath(QStringLiteral(SQLNAV_BUILD_DIR));
    const QString appDir = QDir::cleanPath(QCoreApplication::applicationDirPath());
    const QString localeDir = buildDir + QStringLiteral("/locale");
    if (appDir.startsWith(buildDir + QLatin1Char('/')) && QFileInfo(localeDir).isDir()) {
        KLocalizedString::addDomainLocaleDir("sqlnav", localeDir);
    }
    for (const QString &dir : Platform::frameworkLocaleDirs()) {
        loadFrameworkCatalogs(dir);
    }
    Platform::installSystemTexts();
}

} // namespace SQLNav::Ui
