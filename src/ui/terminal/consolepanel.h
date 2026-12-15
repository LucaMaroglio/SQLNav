// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "platform/uiplatform.h"

#include <QWidget>

namespace SQLNav::Ui
{

class TerminalWidget;

/// Pannello Console sotto le schede: una shell del sistema, avviata alla prima
/// apertura. Nascosto, la shell continua; alla sua uscita il pannello si chiude.
class ConsolePanel : public QWidget
{
    Q_OBJECT

public:
    explicit ConsolePanel(QWidget *parent = nullptr);

    /// Avvia la shell se non c'è e le dà il fuoco.
    void activate();
    TerminalWidget *terminal() const;
    /// Programma al posto della shell dell'utente (per le prove).
    void setCommand(const Platform::TerminalCommand &command);
    /// Se nella shell è in corso un comando chiede se interromperlo; true se si può chiudere.
    bool confirmClose();

Q_SIGNALS:
    void closeRequested();

private:
    Platform::TerminalCommand m_command = Platform::terminalCommand();
    TerminalWidget *m_terminal = nullptr;
};

} // namespace SQLNav::Ui
