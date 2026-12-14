// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "core/update/updateinstaller.h"

#include <KLocalizedString>

#include <QCoreApplication>
#include <QFileInfo>
#include <QProcess>
#include <QSysInfo>

// Windows: programma di installazione .exe. I file di un programma in uso sono
// bloccati, quindi l'installazione parte alla chiusura. SQLNav per Windows non
// esiste ancora: questo file fissa ciò che il suo installatore deve rispettare.
//   - nome: SQLNav-<versione>-<architettura>.exe;
//   - crea uninstall.exe accanto a sqlnav.exe (manca nelle copie portatili);
//   - /S installa senza domande (NSIS) e attende la chiusura di sqlnav.exe;
//   - /RELAUNCH avvia SQLNav al termine.
namespace SQLNav::Platform
{

namespace
{
class SetupInstaller : public Core::UpdateInstaller
{
public:
    QString packageName(const QString &version) const override
    {
        return QStringLiteral("SQLNav-%1-%2.exe").arg(version, QSysInfo::buildCpuArchitecture());
    }

    bool canInstall() const override
    {
        return QFileInfo::exists(QCoreApplication::applicationDirPath() + QStringLiteral("/uninstall.exe"));
    }

    bool prepare(const QString &package, const QString &, const std::atomic_bool &, QString *) override
    {
        m_package = package;
        return true;
    }

    bool finish(bool restart, QString *error) override
    {
        QStringList arguments{QStringLiteral("/S")};
        if (restart) {
            arguments << QStringLiteral("/RELAUNCH");
        }
        // Se servono i permessi di amministratore Qt li chiede a Windows.
        if (!QProcess::startDetached(m_package, arguments)) {
            *error = i18n("Cannot start the installation program %1.", m_package);
            return false;
        }
        return true;
    }

private:
    QString m_package;
};
} // namespace

std::unique_ptr<Core::UpdateInstaller> createUpdateInstaller()
{
    return std::make_unique<SetupInstaller>();
}

} // namespace SQLNav::Platform
