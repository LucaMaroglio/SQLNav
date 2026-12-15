// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "core/buildinfo.h"
#include "core/update/updater.h"
#include "platform/uiplatform.h"
#include "sqlnav-version.h"
#include "ui/appearance.h"
#include "ui/icons.h"
#include "ui/localization.h"
#include "ui/mainwindow/mainwindow.h"

#include <KAboutData>
#include <KLocalizedString>
#include <KMessageBox>

#include <QApplication>
#include <QCommandLineParser>
#include <QIcon>
#include <QStandardPaths>

int main(int argc, char *argv[])
{
    SQLNav::Platform::beforeApplication();
    QApplication app(argc, argv);
    SQLNav::Platform::setupApplication();
    SQLNav::Ui::initLocalization();

    KAboutData about(QStringLiteral("sqlnav"),
                     i18n("SQLNav"),
                     QStringLiteral(SQLNAV_VERSION_STRING),
                     i18n("Database client for MySQL, MariaDB, PostgreSQL and SQLite"),
                     KAboutLicense::GPL_V3,
                     i18n("© 2026 Luca Maroglio"));
    about.setOrganizationDomain("lucamaroglio.it");
    about.addAuthor(i18n("Luca Maroglio"), i18n("Author"), QString(), QStringLiteral("https://github.com/LucaMaroglio"));
    about.setHomepage(QStringLiteral("https://sqlnav.com/"));
    about.setBugAddress("https://github.com/LucaMaroglio/SQLNav/issues");
    about.setDesktopFileName(QStringLiteral("it.lucamaroglio.sqlnav"));

    // Versioni delle librerie collegate, visibili in Aiuto ▸ Informazioni.
    for (const auto &lib : SQLNav::Core::linkedLibraries()) {
        if (lib.name != QLatin1String("Qt")) { // Qt è già elencato da KAboutData
            about.addComponent(lib.name, lib.description, lib.version);
        }
    }
    about.addComponent(QStringLiteral("libvterm"), i18n("Terminal emulation in the console (MIT license)"), QStringLiteral("0.3.3"), QStringLiteral("https://www.leonerd.org.uk/code/libvterm/"));
    KAboutData::setApplicationData(about);
    SQLNav::Ui::registerIcons();
    SQLNav::Ui::applyColorMode();
    QApplication::setWindowIcon(QIcon::fromTheme(QStringLiteral("it.lucamaroglio.sqlnav"), QIcon(QStringLiteral(":/sqlnav-app/icon.svg"))));

    QCommandLineParser parser;
    about.setupCommandLine(&parser);
    parser.process(app);
    about.processCommandLine(&parser);

    SQLNav::Core::Updater updater(QStringLiteral(SQLNAV_VERSION_STRING),
                                  QUrl(QStringLiteral(SQLNAV_UPDATE_URL)),
                                  QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/updates"),
                                  SQLNav::Platform::createUpdateInstaller());

    auto *window = new SQLNav::Ui::MainWindow;
    window->setAttribute(Qt::WA_DeleteOnClose);
    window->setUpdater(&updater);
    window->show();
    SQLNav::Platform::onFileOpened(window, [window](const QString &path) {
        window->openFile(path);
    });

    const int code = app.exec();
    QString error;
    if (!updater.finish(&error)) {
        KMessageBox::error(nullptr, error, i18n("Software Update"));
    }
    return code;
}
