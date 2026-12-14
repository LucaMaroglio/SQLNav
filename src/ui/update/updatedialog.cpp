// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "ui/update/updatedialog.h"

#include "core/update/updater.h"

#include <KBusyIndicatorWidget>
#include <KLocalizedString>

#include <QApplication>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QLocale>
#include <QProgressBar>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>

namespace SQLNav::Ui
{

using State = Core::Updater::State;

namespace
{
constexpr int kProgressSteps = 1000;
constexpr int kIconSize = 48;
constexpr int kTextWidth = 380;
} // namespace

UpdateDialog::UpdateDialog(Core::Updater *updater, QWidget *parent)
    : QDialog(parent)
    , m_updater(updater)
{
    setWindowTitle(i18n("Software Update"));

    auto *appIcon = new QLabel;
    appIcon->setPixmap(QApplication::windowIcon().pixmap(kIconSize));

    m_title = new QLabel;
    m_title->setObjectName(QStringLiteral("title"));
    QFont bold = m_title->font();
    bold.setBold(true);
    m_title->setFont(bold);
    m_text = new QLabel;
    m_text->setObjectName(QStringLiteral("text"));
    m_text->setWordWrap(true);
    m_text->setFixedWidth(kTextWidth);
    m_text->setTextFormat(Qt::PlainText);
    m_text->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_notes = new QLabel;
    m_notes->setOpenExternalLinks(true);

    m_progress = new QProgressBar;
    m_progress->setTextVisible(false);
    m_amount = new QLabel;
    // In un widget: un layout con tutti gli elementi nascosti restringerebbe la colonna.
    m_activity = new QWidget;
    auto *progressRow = new QHBoxLayout(m_activity);
    progressRow->setContentsMargins(0, 0, 0, 0);
    progressRow->addWidget(new KBusyIndicatorWidget);
    progressRow->addWidget(m_progress, 1);

    auto *content = new QVBoxLayout;
    content->addWidget(m_title);
    content->addWidget(m_text);
    content->addWidget(m_notes);
    content->addWidget(m_activity);
    content->addWidget(m_amount);
    content->addStretch(1);
    auto *top = new QHBoxLayout;
    top->addWidget(appIcon, 0, Qt::AlignTop);
    top->addSpacing(8);
    top->addLayout(content, 1);

    auto *buttons = new QDialogButtonBox;
    m_updateButton = buttons->addButton(i18n("Download and Update"), QDialogButtonBox::AcceptRole);
    m_updateButton->setObjectName(QStringLiteral("update"));
    m_updateButton->setIcon(QIcon::fromTheme(QStringLiteral("download")));
    m_restartButton = buttons->addButton(i18n("Restart Now"), QDialogButtonBox::AcceptRole);
    m_restartButton->setObjectName(QStringLiteral("restart"));
    m_restartButton->setIcon(QIcon::fromTheme(QStringLiteral("system-reboot")));
    m_pageButton = buttons->addButton(i18n("Open Download Page"), QDialogButtonBox::ActionRole);
    m_pageButton->setObjectName(QStringLiteral("page"));
    m_pageButton->setIcon(QIcon::fromTheme(QStringLiteral("internet-services")));
    m_stopButton = buttons->addButton(i18n("Stop"), QDialogButtonBox::ActionRole);
    m_stopButton->setObjectName(QStringLiteral("stop"));
    m_stopButton->setIcon(QIcon::fromTheme(QStringLiteral("process-stop")));
    m_closeButton = buttons->addButton(QDialogButtonBox::Close);
    m_closeButton->setObjectName(QStringLiteral("close"));

    auto *layout = new QVBoxLayout(this);
    layout->addLayout(top, 1);
    layout->addWidget(buttons);
    layout->setSizeConstraint(QLayout::SetFixedSize); // la finestra segue il testo

    connect(m_updateButton, &QPushButton::clicked, m_updater, &Core::Updater::update);
    connect(m_stopButton, &QPushButton::clicked, m_updater, &Core::Updater::cancelDownload);
    connect(m_restartButton, &QPushButton::clicked, this, &UpdateDialog::restartRequested);
    connect(m_pageButton, &QPushButton::clicked, this, [this] {
        QDesktopServices::openUrl(m_updater->releasePage());
    });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject); // nasconde, non interrompe
    connect(m_updater, &Core::Updater::stateChanged, this, &UpdateDialog::updateState);
    connect(m_updater, &Core::Updater::downloadProgress, this, &UpdateDialog::updateProgress);
    updateState();
}

void UpdateDialog::checkNow()
{
    m_requested = true;
    switch (m_updater->state()) {
    case State::Idle:
    case State::UpToDate:
    case State::CheckFailed:
        m_updater->check();
        break;
    default:
        break; // c'è già qualcosa da mostrare
    }
    show();
    raise();
    activateWindow();
}

void UpdateDialog::notify()
{
    if (isVisible()) {
        return;
    }
    if (QApplication::activeModalWidget()) {
        QTimer::singleShot(500, this, &UpdateDialog::notify);
        return;
    }
    setAttribute(Qt::WA_ShowWithoutActivating, true);
    show();
    raise();
    setAttribute(Qt::WA_ShowWithoutActivating, false);
}

void UpdateDialog::updateState()
{
    const State state = m_updater->state();
    const QString version = m_updater->newVersion();
    const bool canUpdate = m_updater->canUpdate();
    const bool running = state == State::Downloading || state == State::Installing;

    QString title;
    QString text;
    switch (state) {
    case State::Idle:
    case State::Checking:
        title = i18n("Checking for updates…");
        break;
    case State::UpToDate:
        title = i18n("SQLNav is up to date.");
        text = i18n("Version %1 is the latest one available.", m_updater->currentVersion());
        break;
    case State::CheckFailed:
        title = i18n("Cannot check for updates.");
        text = m_updater->errorMessage();
        break;
    case State::Available:
        title = i18n("SQLNav %1 is available.", version);
        text = canUpdate ? i18n("You are using version %1.\nConnections and settings are kept.", m_updater->currentVersion())
                         : i18n("You are using version %1. This copy of SQLNav cannot update itself: the new version can be downloaded from its web page.",
                                m_updater->currentVersion());
        break;
    case State::Downloading:
        title = i18n("Downloading SQLNav %1…", version);
        text = i18n("You can keep working in the meantime.");
        break;
    case State::Installing:
        title = i18n("Installing SQLNav %1…", version);
        text = i18n("You can keep working in the meantime.");
        break;
    case State::Ready:
        title = i18n("SQLNav %1 is ready.", version);
        text = i18n("SQLNav must be restarted to use the new version. You can do it now or keep working: the new version will start the next time you open SQLNav.");
        break;
    case State::UpdateFailed:
        title = i18n("The update to SQLNav %1 failed.", version);
        text = m_updater->errorMessage();
        break;
    }
    m_title->setText(title);
    m_text->setText(text);
    m_text->setVisible(!text.isEmpty());
    m_notes->setVisible(state == State::Available);
    if (state == State::Available) {
        m_notes->setText(QStringLiteral("<a href=\"%1\">%2</a>").arg(m_updater->releasePage().toString(QUrl::FullyEncoded).toHtmlEscaped(), i18n("What's new").toHtmlEscaped()));
    }

    m_activity->setVisible(running || state == State::Checking);
    m_progress->setVisible(running);
    m_amount->setVisible(state == State::Downloading);
    // Durante l'installazione la durata non è nota: barra animata senza percentuale.
    m_progress->setRange(0, state == State::Installing ? 0 : kProgressSteps);
    m_progress->setValue(0);

    m_updateButton->setVisible(canUpdate && (state == State::Available || state == State::UpdateFailed));
    m_updateButton->setText(state == State::UpdateFailed ? i18n("Try Again") : i18n("Download and Update"));
    m_pageButton->setVisible(state == State::UpdateFailed || (state == State::Available && !canUpdate));
    m_stopButton->setVisible(state == State::Downloading);
    m_restartButton->setVisible(state == State::Ready);
    m_closeButton->setText(running                                                ? i18n("Continue in Background")
                               : state == State::Available || state == State::Ready ? i18n("Later")
                                                                                    : i18n("Close"));
    if (state == State::Ready) {
        m_restartButton->setDefault(true);
    } else if (m_updateButton->isVisibleTo(this)) {
        m_updateButton->setDefault(true);
    } else {
        m_closeButton->setDefault(true);
    }

    switch (state) {
    case State::Available:
    case State::Ready:
    case State::UpdateFailed:
        notify();
        break;
    case State::UpToDate:
    case State::CheckFailed:
        if (m_requested) {
            notify();
        }
        break;
    default:
        break;
    }
    if (state != State::Checking) {
        m_requested = false;
    }
}

void UpdateDialog::updateProgress(qint64 received, qint64 total)
{
    m_progress->setValue(int(double(received) / double(total) * kProgressSteps));
    const QLocale locale;
    m_amount->setText(i18nc("downloaded amount, total size", "%1 of %2", locale.formattedDataSize(received), locale.formattedDataSize(total)));
}

} // namespace SQLNav::Ui
