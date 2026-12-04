// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "ui/transfer/transferwizard.h"

#include "core/driver/connection.h"
#include "ui/connection/connectionmanager.h"

#include <KLocalizedString>
#include <KMessageBox>

#include <QApplication>
#include <QCloseEvent>
#include <QComboBox>
#include <QStringConverter>
#include <QFontDatabase>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QStackedWidget>
#include <QTime>
#include <QVBoxLayout>

using namespace SQLNav::Core;

namespace SQLNav::Ui
{

void fillEncodings(QComboBox *combo, const QString &current)
{
    combo->clear();
    const QStringList available = QStringConverter::availableCodecs();
    QStringList names;
    for (const char *n : {"UTF-8", "UTF-16LE", "UTF-16BE", "ISO-8859-1", "ISO-8859-15", "windows-1252"}) {
        const QString name = QString::fromLatin1(n);
        if (available.contains(name, Qt::CaseInsensitive) || name.startsWith(QLatin1String("UTF")) || name == QLatin1String("ISO-8859-1")) {
            names.append(name);
        }
    }
    const int common = names.size();
    QStringList rest;
    for (const QString &name : available) {
        if (!names.contains(name, Qt::CaseInsensitive) && !rest.contains(name, Qt::CaseInsensitive)) {
            rest.append(name);
        }
    }
    rest.sort(Qt::CaseInsensitive);
    combo->addItems(names);
    if (!rest.isEmpty()) {
        combo->insertSeparator(common);
        combo->addItems(rest);
    }
    int index = combo->findText(current, Qt::MatchFixedString);
    combo->setCurrentIndex(index >= 0 ? index : 0);
}

void fillDelimiters(QComboBox *combo, QChar current)
{
    combo->clear();
    combo->addItem(i18nc("@item field delimiter", "Tab"), QString(QLatin1Char('\t')));
    combo->addItem(i18nc("@item field delimiter", "Comma (,)"), QStringLiteral(","));
    combo->addItem(i18nc("@item field delimiter", "Semicolon (;)"), QStringLiteral(";"));
    combo->addItem(i18nc("@item field delimiter", "Pipe (|)"), QStringLiteral("|"));
    combo->addItem(i18nc("@item field delimiter", "Space"), QStringLiteral(" "));
    setComboChar(combo, current);
}

void fillQuotes(QComboBox *combo, QChar current)
{
    combo->clear();
    combo->addItem(QStringLiteral("\""), QStringLiteral("\""));
    combo->addItem(QStringLiteral("'"), QStringLiteral("'"));
    setComboChar(combo, current);
}

QChar comboChar(const QComboBox *combo)
{
    const QString v = combo->currentData().toString();
    return v.isEmpty() ? QChar() : v.front();
}

void setComboChar(QComboBox *combo, QChar ch)
{
    const int index = combo->findData(QString(ch));
    combo->setCurrentIndex(index >= 0 ? index : 0);
}

TransferWizard::TransferWizard(ConnectionManager *manager, const QUuid &connection, const QString &title, QWidget *parent)
    : QDialog(parent)
    , m_manager(manager)
    , m_connection(connection)
    , m_key(QStringLiteral("transfer-") + QUuid::createUuid().toString(QUuid::WithoutBraces))
    , m_title(title)
    , m_stop(std::make_shared<std::atomic_bool>(false))
{
    setWindowTitle(title);
    setAttribute(Qt::WA_DeleteOnClose);

    m_heading = new QLabel;
    QFont bold = m_heading->font();
    bold.setBold(true);
    bold.setPointSizeF(bold.pointSizeF() * 1.1);
    m_heading->setFont(bold);
    m_description = new QLabel;
    m_description->setWordWrap(true);
    m_stack = new QStackedWidget;

    m_back = new QPushButton(QIcon::fromTheme(QStringLiteral("go-previous")), i18n("Go Back"));
    m_next = new QPushButton(QIcon::fromTheme(QStringLiteral("go-next")), i18n("Continue"));
    m_start = new QPushButton(QIcon::fromTheme(QStringLiteral("media-playback-start")), i18n("Start"));
    m_close = new QPushButton(QIcon::fromTheme(QStringLiteral("dialog-close")), i18n("Close"));
    m_back->setObjectName(QStringLiteral("wizard_back"));
    m_next->setObjectName(QStringLiteral("wizard_next"));
    m_start->setObjectName(QStringLiteral("wizard_start"));
    m_close->setObjectName(QStringLiteral("wizard_close"));
    m_next->setDefault(true);
    connect(m_back, &QPushButton::clicked, this, [this] {
        const int page = nextPage(currentPage(), -1);
        if (page >= 0) {
            showPage(page);
        }
    });
    connect(m_next, &QPushButton::clicked, this, [this] {
        goTo(nextPage(currentPage(), 1));
    });
    connect(m_start, &QPushButton::clicked, this, [this] {
        if (currentPage() != pageCount() - 1 && !goTo(pageCount() - 1)) {
            return;
        }
        if (!m_running) {
            startTransfer();
        }
    });
    connect(m_close, &QPushButton::clicked, this, [this] {
        if (m_running) {
            stop();
        } else {
            close();
        }
    });

    auto *buttons = new QHBoxLayout;
    buttons->addStretch();
    buttons->addWidget(m_back);
    buttons->addWidget(m_next);
    buttons->addWidget(m_start);
    buttons->addSpacing(12);
    buttons->addWidget(m_close);

    auto *layout = new QVBoxLayout(this);
    layout->addWidget(m_heading);
    layout->addWidget(m_description);
    layout->addWidget(m_stack, 1);
    layout->addLayout(buttons);
    resize(720, 560);
}

TransferWizard::~TransferWizard()
{
    *m_stop = true;
    if (m_manager) {
        m_manager->releaseDedicated(m_connection, m_key);
    }
}

int TransferWizard::addPage(const QString &title, const QString &description, QWidget *page)
{
    m_titles.append(title);
    m_descriptions.append(description);
    return m_stack->addWidget(page);
}

int TransferWizard::addRunPage(const QString &title, const QStringList &counters)
{
    auto *page = new QWidget;
    auto *form = new QFormLayout;
    for (const QString &label : counters) {
        auto *value = new QLabel(QStringLiteral("0"));
        value->setTextInteractionFlags(Qt::TextSelectableByMouse);
        m_counters.append(value);
        form->addRow(label, value);
    }
    m_log = new QPlainTextEdit;
    m_log->setObjectName(QStringLiteral("wizard_log"));
    m_log->setReadOnly(true);
    m_log->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    m_log->setMaximumBlockCount(10000);
    m_progress = new QProgressBar;
    m_progress->setRange(0, 1);
    m_progress->setValue(0);
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addLayout(form);
    layout->addWidget(m_log, 1);
    layout->addWidget(m_progress);
    return addPage(title,
                   i18n("The wizard has gathered all the information it needs. Click the Start button to begin."),
                   page);
}

void TransferWizard::setCounter(int index, const QString &value)
{
    if (index >= 0 && index < m_counters.size()) {
        m_counters.at(index)->setText(value);
    }
}

int TransferWizard::currentPage() const
{
    return m_stack->currentIndex();
}

int TransferWizard::pageCount() const
{
    return m_stack->count();
}

int TransferWizard::nextPage(int from, int step) const
{
    for (int p = from + step; p >= 0 && p < pageCount(); p += step) {
        if (!isPageSkipped(p)) {
            return p;
        }
    }
    return -1;
}

bool TransferWizard::goTo(int page)
{
    if (page < 0 || page >= pageCount() || m_running) {
        return false;
    }
    // In avanti: si verificano le pagine attraversate.
    for (int p = currentPage(); p < page; p = nextPage(p, 1)) {
        if (p < 0) {
            return false;
        }
        if (!isPageSkipped(p) && (!canContinue(p) || !validatePage(p))) {
            if (p != currentPage()) {
                showPage(p);
            }
            return false;
        }
    }
    showPage(page);
    return true;
}

void TransferWizard::showPage(int page)
{
    m_stack->setCurrentIndex(page);
    m_description->setText(m_descriptions.value(page));
    pageShown(page);
    updateButtons();
}

void TransferWizard::updateButtons()
{
    const int page = currentPage();
    // Numero del passo senza le pagine saltate (cambiano con il formato).
    int number = 0;
    int total = 0;
    for (int p = 0; p < pageCount(); ++p) {
        if (!isPageSkipped(p)) {
            ++total;
            if (p <= page) {
                ++number;
            }
        }
    }
    m_heading->setText(i18nc("@title wizard step: title (n/N)", "%1 (%2/%3)", m_titles.value(page), number, total));
    const bool last = page == pageCount() - 1;
    m_back->setEnabled(!m_running && nextPage(page, -1) >= 0);
    m_next->setEnabled(!m_running && !last && canContinue(page));
    m_start->setEnabled(!m_running && canContinue(page));
    m_next->setDefault(!last);
    m_start->setDefault(last);
    m_close->setText(m_running ? i18n("Stop") : i18n("Close"));
    m_close->setIcon(QIcon::fromTheme(m_running ? QStringLiteral("process-stop") : QStringLiteral("dialog-close")));
}

QString TransferWizard::logText() const
{
    return m_log ? m_log->toPlainText() : QString();
}

void TransferWizard::appendLog(const QString &line)
{
    if (m_log) {
        m_log->appendPlainText(QStringLiteral("[%1] %2").arg(QTime::currentTime().toString(QStringLiteral("HH:mm:ss")), line));
    }
}

void TransferWizard::setProgress(qint64 value, qint64 maximum)
{
    if (!m_progress) {
        return;
    }
    if (maximum <= 0) {
        m_progress->setRange(0, 0);
        return;
    }
    // QProgressBar lavora con int: scala in millesimi.
    m_progress->setRange(0, 1000);
    m_progress->setValue(int(std::min<qint64>(1000, value * 1000 / maximum)));
}

void TransferWizard::runJob(const QString &database, std::function<bool(Connection *, const Post &, const std::atomic_bool *, QString *)> work)
{
    if (m_running || !m_manager) {
        return;
    }
    if (m_started) {
        m_log->clear();
    }
    m_started = true;
    m_running = true;
    *m_stop = false;
    m_succeeded = false;
    updateButtons();
    setProgress(0, 0);

    QPointer<TransferWizard> guard(this);
    const Post post = [guard](std::function<void(TransferWizard *)> fn) {
        QMetaObject::invokeMethod(
            qApp,
            [guard, fn = std::move(fn)]() {
                if (guard) {
                    fn(guard.data());
                }
            },
            Qt::QueuedConnection);
    };
    auto result = std::make_shared<std::pair<bool, QString>>(false, QString());
    const auto stopFlag = m_stop;
    m_manager->runDedicated(
        m_connection,
        m_key,
        database,
        this,
        [=](Connection *connection, DbError *error) {
            Q_UNUSED(error)
            if (!connection) {
                return;
            }
            QString fatal;
            result->first = work(connection, post, stopFlag.get(), &fatal);
            result->second = fatal;
        },
        [this, result](const DbError &error) {
            // Dopo gli aggiornamenti già accodati.
            QMetaObject::invokeMethod(
                this,
                [this, result, error] {
                    const bool ok = result->first && error.isEmpty();
                    const QString fatal = error.isEmpty() ? result->second : error.message;
                    m_running = false;
                    m_succeeded = ok;
                    setProgress(ok ? 1 : 0, 1);
                    jobFinished(ok, fatal);
                    if (!ok && !fatal.isEmpty()) {
                        appendLog(i18n("[ERR] %1", fatal));
                    }
                    appendLog(ok ? i18n("Finished successfully.") : i18n("Finished with errors."));
                    updateButtons();
                    Q_EMIT finished(ok);
                    if (m_closeWhenDone) {
                        close();
                    }
                },
                Qt::QueuedConnection);
        });
}

void TransferWizard::stop()
{
    *m_stop = true;
    m_close->setEnabled(false);
    if (m_manager) {
        m_manager->cancelDedicated(m_connection, m_key);
    }
    connect(this, &TransferWizard::finished, m_close, [this] {
        m_close->setEnabled(true);
    }, Qt::SingleShotConnection);
}

void TransferWizard::begin()
{
    showPage(nextPage(-1, 1));
}

void TransferWizard::askStop()
{
    if (KMessageBox::questionTwoActions(this,
                                        i18n("The operation is still running. Stop it?"),
                                        m_title,
                                        KGuiItem(i18n("Stop"), QStringLiteral("process-stop")),
                                        KStandardGuiItem::cont())
        == KMessageBox::PrimaryAction) {
        m_closeWhenDone = true;
        stop();
    }
}

void TransferWizard::reject()
{
    if (m_running) {
        askStop();
        return;
    }
    QDialog::reject();
}

void TransferWizard::closeEvent(QCloseEvent *event)
{
    if (m_running) {
        askStop();
        event->ignore();
        return;
    }
    QDialog::closeEvent(event);
}

} // namespace SQLNav::Ui
