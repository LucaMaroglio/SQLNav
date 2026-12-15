// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "ui/terminal/consolepanel.h"

#include "ui/terminal/terminalwidget.h"

#include <KLocalizedString>
#include <KMessageBox>
#include <KStandardGuiItem>

#include <QHBoxLayout>
#include <QLabel>
#include <QToolButton>
#include <QVBoxLayout>

namespace SQLNav::Ui
{

ConsolePanel::ConsolePanel(QWidget *parent)
    : QWidget(parent)
{
    auto *header = new QHBoxLayout;
    header->setContentsMargins(6, 2, 2, 2);
    header->addWidget(new QLabel(i18n("Console")), 1);
    auto *close = new QToolButton;
    close->setAutoRaise(true);
    close->setIcon(QIcon::fromTheme(QStringLiteral("window-close")));
    close->setToolTip(i18n("Hide the console"));
    close->setAccessibleName(close->toolTip());
    connect(close, &QToolButton::clicked, this, &ConsolePanel::closeRequested);
    header->addWidget(close);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addLayout(header);
    setMinimumHeight(100);
}

TerminalWidget *ConsolePanel::terminal() const
{
    return m_terminal;
}

void ConsolePanel::setCommand(const Platform::TerminalCommand &command)
{
    m_command = command;
}

void ConsolePanel::activate()
{
    if (!m_terminal) {
        m_terminal = new TerminalWidget(this);
        layout()->addWidget(m_terminal);
        m_terminal->show();
        layout()->activate();
        TerminalWidget *terminal = m_terminal;
        connect(terminal, &TerminalWidget::finished, this, [this, terminal] {
            if (m_terminal == terminal) {
                m_terminal = nullptr;
                Q_EMIT closeRequested();
            }
            terminal->hide();
            terminal->deleteLater();
        });
        m_terminal->start(m_command);
    }
    if (m_terminal) {
        m_terminal->setFocus();
    }
}

bool ConsolePanel::confirmClose()
{
    return !m_terminal || !m_terminal->isBusy()
        || KMessageBox::warningContinueCancel(this,
                                              i18n("A command is still running in the console. Closing SQLNav will stop it."),
                                              i18n("Command Running"),
                                              KGuiItem(i18n("Stop and Close"), QStringLiteral("process-stop")),
                                              KStandardGuiItem::cancel(),
                                              QString(),
                                              KMessageBox::Dangerous)
        == KMessageBox::Continue;
}

} // namespace SQLNav::Ui
