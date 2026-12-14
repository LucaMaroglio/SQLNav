// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "core/update/updateinstaller.h"

#include <KLocalizedString>

#include <QDir>
#include <QFile>
#include <QProcess>
#include <QSysInfo>

// Linux: pacchetto Flatpak. Lo installa il comando flatpak del sistema, fuori
// dalla sandbox (permesso org.freedesktop.Flatpak nel manifest). La copia in uso
// resta disponibile finché non si chiude. Le build native non si aggiornano da sé.
namespace SQLNav::Platform
{

namespace
{
constexpr int kRestartRequestMs = 2000;

class FlatpakInstaller : public Core::UpdateInstaller
{
public:
    FlatpakInstaller()
    {
        QFile info(QStringLiteral("/.flatpak-info"));
        if (!info.open(QIODevice::ReadOnly)) {
            return; // build nativa
        }
        QString section;
        while (!info.atEnd()) {
            const QString line = QString::fromUtf8(info.readLine()).trimmed();
            if (line.startsWith(QLatin1Char('['))) {
                section = line;
            } else if (section == QLatin1String("[Instance]") && line.startsWith(QLatin1String("app-path="))) {
                const QString path = line.section(QLatin1Char('='), 1);
                if (path.startsWith(QDir::homePath() + QLatin1Char('/'))) {
                    m_scope = QStringLiteral("--user");
                } else if (path.startsWith(QLatin1String("/var/lib/flatpak/"))) {
                    m_scope = QStringLiteral("--system");
                }
            } else if (section == QLatin1String("[Session Bus Policy]") && line == QLatin1String("org.freedesktop.Flatpak=talk")) {
                m_hostCommands = true;
            }
        }
    }

    QString packageName(const QString &version) const override
    {
        return QStringLiteral("SQLNav-%1.flatpak").arg(version);
    }

    bool canInstall() const override
    {
        // Il pacchetto pubblicato è solo per x86_64.
        return m_hostCommands && !m_scope.isEmpty() && QSysInfo::buildCpuArchitecture() == QLatin1String("x86_64");
    }

    bool prepare(const QString &package, const QString &, const std::atomic_bool &stop, QString *error) override
    {
        // La cartella dei pacchetti è in ~/.var/app/<id>/cache: stesso percorso
        // dentro e fuori dalla sandbox. Con --system è il sistema a chiedere la
        // password, quindi non si usa --noninteractive, che lo impedirebbe.
        const bool ok = Core::runUpdateCommand(QStringLiteral("flatpak-spawn"),
                                               {QStringLiteral("--host"), QStringLiteral("flatpak"), QStringLiteral("install"), m_scope,
                                                QStringLiteral("--reinstall"), QStringLiteral("-y"), package},
                                               stop,
                                               error);
        if (ok) {
            QFile::remove(package);
        }
        return ok;
    }

    bool finish(bool restart, QString *error) override
    {
        if (!restart) {
            return true;
        }
        // Nuova istanza con la versione appena installata, chiesta al portale.
        // flatpak-spawn ne attenderebbe la fine, tenendo aperta questa sandbox: dopo
        // la richiesta si chiude con kill(), l'unico segnale che non le inoltra.
        QProcess spawn;
        spawn.setProcessChannelMode(QProcess::ForwardedChannels);
        spawn.start(QStringLiteral("flatpak-spawn"), {QStringLiteral("--latest-version"), QStringLiteral("sqlnav")});
        const bool started = spawn.waitForStarted();
        if (!started || spawn.waitForFinished(kRestartRequestMs)) {
            *error = i18n("SQLNav was updated but could not be restarted.");
            return false;
        }
        spawn.kill();
        spawn.waitForFinished();
        return true;
    }

private:
    QString m_scope;
    bool m_hostCommands = false;
};
} // namespace

std::unique_ptr<Core::UpdateInstaller> createUpdateInstaller()
{
    return std::make_unique<FlatpakInstaller>();
}

} // namespace SQLNav::Platform
