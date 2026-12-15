// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "ui/terminal/shellprocess.h"

#include "platform/uiplatform.h"

#include <QDir>
#include <QLocale>
#include <QProcess>
#include <QSocketNotifier>

#include <cerrno>
#include <cstdlib>
#include <cstring>

#include <fcntl.h>
#include <locale.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>

namespace SQLNav::Ui
{

namespace
{
/// Dati letti al massimo per volta: un comando con molto output non blocca l'interfaccia.
constexpr qsizetype kMaxRead = 256 * 1024;

winsize windowSize(const QSize &size)
{
    winsize w{};
    w.ws_col = static_cast<unsigned short>(size.width());
    w.ws_row = static_cast<unsigned short>(size.height());
    return w;
}

bool localeExists(const QString &name)
{
    const locale_t locale = ::newlocale(LC_CTYPE_MASK, name.toLatin1().constData(), locale_t(0));
    if (locale) {
        ::freelocale(locale);
    }
    return locale != locale_t(0);
}

QProcessEnvironment terminalEnvironment()
{
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("TERM"), QStringLiteral("xterm-256color"));
    env.insert(QStringLiteral("COLORTERM"), QStringLiteral("truecolor"));
    env.insert(QStringLiteral("TERM_PROGRAM"), QStringLiteral("SQLNav"));
    // macOS: le app avviate dal Finder non hanno una lingua, e la shell
    // tratterebbe le lettere accentate come byte separati.
    if (!env.contains(QStringLiteral("LANG")) && !env.contains(QStringLiteral("LC_ALL")) && !env.contains(QStringLiteral("LC_CTYPE"))) {
        // Lingua e paese di macOS si scelgono a parte: "en_IT", per esempio, non
        // esiste come locale e la shell ripiegherebbe su ASCII.
        const QString system = QLocale::system().name() + QStringLiteral(".UTF-8");
        if (localeExists(system)) {
            env.insert(QStringLiteral("LANG"), system);
        } else {
            for (const char *name : {"C.UTF-8", "UTF-8"}) {
                if (localeExists(QString::fromLatin1(name))) {
                    env.insert(QStringLiteral("LC_CTYPE"), QString::fromLatin1(name));
                    break;
                }
            }
        }
    }
    return env;
}
} // namespace

ShellProcess::ShellProcess(QObject *parent)
    : QObject(parent)
{
}

ShellProcess::~ShellProcess()
{
    m_finished = true; // nessun segnale durante la chiusura
    closeMaster();
    if (m_process && m_process->state() != QProcess::NotRunning && !m_process->waitForFinished(500)) {
        m_process->kill();
        m_process->waitForFinished(1000);
    }
}

bool ShellProcess::start(const Platform::TerminalCommand &command, const QSize &size, QString *error)
{
    const auto fail = [this, error](const QString &text) {
        if (error) {
            *error = text;
        }
        closeMaster();
        return false;
    };
    m_master = ::posix_openpt(O_RDWR | O_NOCTTY);
    if (m_master < 0 || ::grantpt(m_master) != 0 || ::unlockpt(m_master) != 0) {
        return fail(QString::fromLocal8Bit(std::strerror(errno)));
    }
    const char *name = ::ptsname(m_master);
    const int slave = name ? ::open(name, O_RDWR | O_NOCTTY | O_CLOEXEC) : -1;
    if (slave < 0) {
        return fail(QString::fromLocal8Bit(std::strerror(errno)));
    }
    ::fcntl(m_master, F_SETFD, FD_CLOEXEC);
    ::fcntl(m_master, F_SETFL, ::fcntl(m_master, F_GETFL) | O_NONBLOCK);
    const winsize w = windowSize(size);
    ::ioctl(slave, TIOCSWINSZ, &w);

    m_process = new QProcess(this);
    QProcessEnvironment environment = terminalEnvironment();
    if (command.controllingTerminal) { // nel Flatpak la shell ha l'ambiente del sistema
        environment.insert(QStringLiteral("SHELL"), command.program);
    }
    m_process->setProcessEnvironment(environment);
    m_process->setWorkingDirectory(QDir::homePath());
    m_process->setProcessChannelMode(QProcess::ForwardedChannels);
    m_process->setInputChannelMode(QProcess::ForwardedInputChannel);
    QProcess::UnixProcessParameters parameters;
    parameters.flags = QProcess::UnixProcessFlag::ResetSignalHandlers | QProcess::UnixProcessFlag::CloseFileDescriptors;
    m_process->setUnixProcessParameters(parameters);
    // Nel processo figlio, prima di exec: solo chiamate ammesse dopo fork().
    m_process->setChildProcessModifier([slave, controlling = command.controllingTerminal] {
        ::setsid();
        if (controlling) {
            ::ioctl(slave, TIOCSCTTY, 0);
        }
        ::dup2(slave, STDIN_FILENO);
        ::dup2(slave, STDOUT_FILENO);
        ::dup2(slave, STDERR_FILENO);
    });
    connect(m_process, &QProcess::finished, this, [this] {
        readMaster(); // le ultime righe
        finish();
    });
    m_process->start(command.program, command.arguments);
    const bool started = m_process->waitForStarted(5000);
    ::close(slave);
    if (!started) {
        return fail(m_process->errorString());
    }

    m_readNotifier = new QSocketNotifier(m_master, QSocketNotifier::Read, this);
    connect(m_readNotifier, &QSocketNotifier::activated, this, &ShellProcess::readMaster);
    m_writeNotifier = new QSocketNotifier(m_master, QSocketNotifier::Write, this);
    m_writeNotifier->setEnabled(false);
    connect(m_writeNotifier, &QSocketNotifier::activated, this, &ShellProcess::flush);
    return true;
}

void ShellProcess::write(const QByteArray &data)
{
    if (m_master >= 0 && !data.isEmpty()) {
        m_pending += data;
        flush();
    }
}

void ShellProcess::flush()
{
    while (m_master >= 0 && !m_pending.isEmpty()) {
        const ssize_t n = ::write(m_master, m_pending.constData(), static_cast<size_t>(m_pending.size()));
        if (n > 0) {
            m_pending.remove(0, n);
        } else if (n < 0 && errno == EINTR) {
            continue;
        } else if (n < 0 && errno != EAGAIN) {
            m_pending.clear();
        } else {
            break;
        }
    }
    if (m_writeNotifier) {
        m_writeNotifier->setEnabled(!m_pending.isEmpty());
    }
}

void ShellProcess::resize(const QSize &size)
{
    if (m_master >= 0) {
        const winsize w = windowSize(size);
        ::ioctl(m_master, TIOCSWINSZ, &w);
    }
}

bool ShellProcess::isBusy() const
{
    if (m_master < 0 || !m_process || m_process->state() != QProcess::Running) {
        return false;
    }
    const pid_t group = ::tcgetpgrp(m_master);
    return group > 0 && group != m_process->processId();
}

void ShellProcess::readMaster()
{
    QByteArray data;
    bool closed = false;
    while (m_master >= 0 && data.size() < kMaxRead) {
        char buffer[16384];
        const ssize_t n = ::read(m_master, buffer, sizeof(buffer));
        if (n > 0) {
            data.append(buffer, n);
        } else if (n < 0 && errno == EINTR) {
            continue;
        } else {
            // Linux: EIO quando nessuno usa più il terminale; macOS: fine del file.
            closed = n == 0 || errno != EAGAIN;
            break;
        }
    }
    if (closed && m_readNotifier) {
        m_readNotifier->setEnabled(false); // la fine la segnala il processo
    }
    if (!data.isEmpty()) {
        Q_EMIT received(data);
    }
}

void ShellProcess::finish()
{
    if (!m_finished) {
        m_finished = true;
        closeMaster();
        Q_EMIT finished();
    }
}

void ShellProcess::closeMaster()
{
    delete m_readNotifier;
    m_readNotifier = nullptr;
    delete m_writeNotifier;
    m_writeNotifier = nullptr;
    if (m_master >= 0) {
        ::close(m_master);
        m_master = -1;
    }
}

} // namespace SQLNav::Ui
