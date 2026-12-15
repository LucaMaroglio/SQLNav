// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QByteArray>
#include <QObject>
#include <QSize>

class QProcess;
class QSocketNotifier;

namespace SQLNav::Platform
{
struct TerminalCommand;
}

namespace SQLNav::Ui
{

/// Un programma (la shell) collegato a uno pseudo-terminale.
class ShellProcess : public QObject
{
    Q_OBJECT

public:
    explicit ShellProcess(QObject *parent = nullptr);
    /// Chiude il terminale: la shell e i comandi in corso ricevono SIGHUP.
    ~ShellProcess() override;

    /// size: colonne e righe. false se il programma non parte.
    bool start(const Platform::TerminalCommand &command, const QSize &size, QString *error);
    void write(const QByteArray &data);
    void resize(const QSize &size);
    /// Vero se in primo piano c'è un comando e non la shell che attende.
    /// Nel Flatpak la shell è fuori dalla sandbox e non si può sapere: falso.
    bool isBusy() const;

Q_SIGNALS:
    void received(const QByteArray &data);
    void finished();

private:
    void readMaster();
    void flush();
    void finish();
    void closeMaster();

    int m_master = -1;
    bool m_finished = false;
    QByteArray m_pending; // dati che il terminale non ha ancora accettato
    QProcess *m_process = nullptr;
    QSocketNotifier *m_readNotifier = nullptr;
    QSocketNotifier *m_writeNotifier = nullptr;
};

} // namespace SQLNav::Ui
