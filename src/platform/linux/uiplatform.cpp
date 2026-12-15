// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "platform/uiplatform.h"

#include <KLocalizedString>

#include <QFile>
#include <QFileInfo>

#include <pwd.h>
#include <unistd.h>

// Plasma provvede già a tema, icone, cataloghi e menu.
namespace SQLNav::Platform
{

namespace
{
/// Shell predefinita dell'utente.
QString userShell()
{
    const passwd *user = ::getpwuid(::getuid());
    const QString shell = user && user->pw_shell ? QFile::decodeName(user->pw_shell) : QString();
    return QFileInfo(shell).isExecutable() ? shell : QStringLiteral("/bin/sh");
}
} // namespace

void beforeApplication()
{
}

void setupApplication()
{
}

QStringList frameworkLocaleDirs()
{
    return {};
}

void installSystemTexts()
{
}

void setNativeColorScheme(Qt::ColorScheme)
{
}

void setupMainWindow(KXmlGuiWindow *)
{
}

void setupPageDialog(KPageDialog *)
{
}

void setupSidebar(QAbstractItemView *)
{
}

bool editMenuFollowsFocus()
{
    return false;
}

void onFileOpened(QObject *, const std::function<void(const QString &)> &)
{
}

QString commandKeyName()
{
    return QStringLiteral("Ctrl");
}

QList<QKeySequence> deleteObjectShortcuts()
{
    return {QKeySequence(Qt::Key_Delete)};
}

QList<QKeySequence> addRecordShortcuts()
{
    return {QKeySequence(Qt::CTRL | Qt::Key_Insert)};
}

QList<QKeySequence> deleteRecordShortcuts()
{
    return {QKeySequence(Qt::CTRL | Qt::Key_Delete)};
}

QList<QKeySequence> reservedShortcuts()
{
    return {};
}

TerminalCommand terminalCommand()
{
    QFile info(QStringLiteral("/.flatpak-info"));
    if (!info.open(QIODevice::ReadOnly)) {
        return {userShell(), {}, true, {}};
    }
    if (!info.readAll().contains("\norg.freedesktop.Flatpak=talk")) {
        return {QStringLiteral("/bin/sh"), {}, true, i18n("This shell runs inside the Flatpak sandbox: the programs of the system are not available.")};
    }
    // Nella sandbox non ci sono i programmi dell'utente: la shell si apre sul
    // sistema, dove Flatpak le assegna il terminale (stesso permesso degli
    // aggiornamenti). Con --watch-bus si chiude insieme a SQLNav.
    return {QStringLiteral("flatpak-spawn"),
            {QStringLiteral("--host"),
             QStringLiteral("--watch-bus"),
             QStringLiteral("--env=TERM=xterm-256color"),
             QStringLiteral("--env=COLORTERM=truecolor"),
             QStringLiteral("sh"),
             QStringLiteral("-c"),
             QStringLiteral("s=$(getent passwd \"$(id -u)\" | cut -d: -f7); exec \"${s:-sh}\"")},
            false,
            {}};
}

TerminalKeys terminalKeys()
{
    return {Qt::ControlModifier, Qt::ControlModifier | Qt::ShiftModifier, false};
}

void setupTextEditor(KTextEditor::View *)
{
}

} // namespace SQLNav::Platform
