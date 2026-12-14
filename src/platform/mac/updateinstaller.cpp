// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "core/update/updateinstaller.h"

#include "core/update/release.h"

#include <KLocalizedString>

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QSettings>
#include <QSysInfo>
#include <QTemporaryDir>

#include <cerrno>
#include <cstdio>
#include <cstring>

// macOS: immagine disco .dmg. La nuova app si copia accanto a quella in uso e la
// sostituisce solo alla chiusura: un'app in esecuzione carica ancora plugin,
// icone e traduzioni dal proprio bundle, che fino ad allora non deve cambiare.
namespace SQLNav::Platform
{

namespace
{
const QString kBundleId = QStringLiteral("it.lucamaroglio.sqlnav");
const QString kAppName = QStringLiteral("SQLNav.app");

QString infoValue(const QString &app, const QString &key)
{
    return QSettings(app + QStringLiteral("/Contents/Info.plist"), QSettings::NativeFormat).value(key).toString();
}

bool move(const QString &from, const QString &to, QString *error)
{
    if (std::rename(QFile::encodeName(from).constData(), QFile::encodeName(to).constData()) == 0) {
        return true;
    }
    const int code = errno;
    *error = i18n("Cannot replace %1: %2", from, QString::fromLocal8Bit(std::strerror(code)));
    if (code == EPERM) {
        *error += QLatin1Char('\n') + i18n("Allow SQLNav in System Settings ▸ Privacy & Security ▸ App Management, then try again.");
    }
    return false;
}

class MacInstaller : public Core::UpdateInstaller
{
public:
    MacInstaller()
        : m_app(QDir::cleanPath(QCoreApplication::applicationDirPath() + QStringLiteral("/../..")))
        , m_staging(QFileInfo(m_app).absolutePath() + QStringLiteral("/.SQLNav-update"))
    {
    }

    QString packageName(const QString &version) const override
    {
        // L'architettura di questa build: con Rosetta resta quella Intel.
        return QStringLiteral("SQLNav-%1-%2.dmg").arg(version, QSysInfo::buildCpuArchitecture());
    }

    bool canInstall() const override
    {
        // Solo il pacchetto distribuito ha le librerie al suo interno. La cartella
        // non è scrivibile se l'app parte dal .dmg o da una copia in sola lettura.
        return m_app.endsWith(QStringLiteral(".app")) && QFileInfo::exists(m_app + QStringLiteral("/Contents/Frameworks"))
            && QFileInfo(QFileInfo(m_app).absolutePath()).isWritable() && QFileInfo(m_app).isWritable();
    }

    bool prepare(const QString &package, const QString &version, const std::atomic_bool &stop, QString *error) override
    {
        QTemporaryDir mount;
        if (!mount.isValid()) {
            *error = mount.errorString();
            return false;
        }
        const QString hdiutil = QStringLiteral("/usr/bin/hdiutil");
        if (!Core::runUpdateCommand(hdiutil,
                                    {QStringLiteral("attach"), QStringLiteral("-nobrowse"), QStringLiteral("-readonly"), QStringLiteral("-noautoopen"),
                                     QStringLiteral("-mountpoint"), mount.path(), package},
                                    stop,
                                    error)) {
            return false;
        }
        const bool ok = stage(mount.filePath(kAppName), version, stop, error);
        const std::atomic_bool always = false; // lo smontaggio si fa comunque
        QString ignored;
        if (!Core::runUpdateCommand(hdiutil, {QStringLiteral("detach"), QStringLiteral("-force"), mount.path()}, always, &ignored)) {
            mount.setAutoRemove(false); // ancora montata: non si tocca
        }
        if (ok) {
            QFile::remove(package);
        } else {
            QDir(m_staging).removeRecursively();
        }
        return ok;
    }

    bool finish(bool restart, QString *error) override
    {
        const QString fresh = m_staging + QLatin1Char('/') + kAppName;
        const QString old = m_staging + QStringLiteral("/old.app");
        if (!move(m_app, old, error)) {
            return false;
        }
        if (!move(fresh, m_app, error)) {
            QString ignored;
            move(old, m_app, &ignored);
            return false;
        }
        QDir(m_staging).removeRecursively();
        if (restart && !QProcess::startDetached(QStringLiteral("/usr/bin/open"), {QStringLiteral("-n"), m_app})) {
            *error = i18n("SQLNav was updated but could not be restarted.");
            return false;
        }
        return true;
    }

private:
    /// Controlla l'app nell'immagine e la copia accanto a quella in uso.
    bool stage(const QString &source, const QString &version, const std::atomic_bool &stop, QString *error)
    {
        if (infoValue(source, QStringLiteral("CFBundleIdentifier")) != kBundleId
            || infoValue(source, QStringLiteral("CFBundleShortVersionString")) != version) {
            *error = i18n("The package does not contain SQLNav %1.", version);
            return false;
        }
        const QString required = infoValue(source, QStringLiteral("LSMinimumSystemVersion"));
        if (Core::parseVersion(QSysInfo::productVersion()) < Core::parseVersion(required)) {
            *error = i18n("SQLNav %1 requires macOS %2 or later.", version, required);
            return false;
        }
        QDir(m_staging).removeRecursively(); // resti di un aggiornamento interrotto
        const QString target = m_staging + QLatin1Char('/') + kAppName;
        if (!QDir().mkpath(m_staging)) {
            *error = i18n("Cannot create the folder %1.", m_staging);
            return false;
        }
        return Core::runUpdateCommand(QStringLiteral("/usr/bin/ditto"), {source, target}, stop, error)
            && Core::runUpdateCommand(QStringLiteral("/usr/bin/codesign"),
                                      {QStringLiteral("--verify"), QStringLiteral("--deep"), QStringLiteral("--strict"), target},
                                      stop,
                                      error);
    }

    const QString m_app;
    const QString m_staging; // nella stessa cartella: lo scambio è un cambio di nome
};
} // namespace

std::unique_ptr<Core::UpdateInstaller> createUpdateInstaller()
{
    return std::make_unique<MacInstaller>();
}

} // namespace SQLNav::Platform
