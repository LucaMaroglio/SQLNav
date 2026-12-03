// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "ui/transfer/executesqlfiledialog.h"

#include "core/connection/connectionstore.h"
#include "ui/connection/connectionmanager.h"
#include "ui/icons.h"
#include "ui/transfer/dumpdialog.h"

#include <KConfigGroup>
#include <KLocalizedString>
#include <KMessageBox>
#include <KSharedConfig>

#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontDatabase>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QSplitter>
#include <QTabWidget>
#include <QTreeWidget>
#include <QVBoxLayout>

using namespace SQLNav::Core;

namespace SQLNav::Ui
{

namespace
{
KConfigGroup executeConfig()
{
    return KSharedConfig::openConfig()->group(QStringLiteral("ExecuteSqlFile"));
}

constexpr int kProgressSteps = 1000;
} // namespace

ExecuteSqlFileDialog::ExecuteSqlFileDialog(ConnectionManager *manager, const QUuid &connection, const QString &database, QWidget *parent)
    : QDialog(parent)
    , m_manager(manager)
    , m_connection(connection)
    , m_database(database)
    , m_key(QStringLiteral("sqlfile-") + QUuid::createUuid().toString(QUuid::WithoutBraces))
    , m_stop(std::make_shared<std::atomic_bool>(false))
{
    setWindowTitle(i18n("Execute SQL File"));
    setWindowIcon(icon(QStringLiteral("sqlnav-execute-sql-file")));
    setAttribute(Qt::WA_DeleteOnClose);
    const KConfigGroup config = executeConfig();

    QString server;
    if (const ConnectionProfile *p = manager->store()->find(connection)) {
        server = QStringLiteral("%1 (%2)").arg(p->name, engineDisplayName(p->engine));
    }

    // --- Generale -----------------------------------------------------------
    auto *general = new QWidget;
    auto *form = new QFormLayout(general);
    auto *serverLabel = new QLabel(server);
    serverLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    form->addRow(i18n("Server:"), serverLabel);
    auto *databaseLabel = new QLabel(database.isEmpty() ? i18n("(default of the connection)") : database);
    databaseLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    form->addRow(i18n("Database:"), databaseLabel);

    m_file = new QLineEdit;
    m_file->setPlaceholderText(i18n(".sql or .sql.gz file"));
    auto *browseButton = new QPushButton(QIcon::fromTheme(QStringLiteral("document-open")), QString());
    browseButton->setToolTip(i18n("Choose File…"));
    connect(browseButton, &QPushButton::clicked, this, &ExecuteSqlFileDialog::browse);
    connect(m_file, &QLineEdit::textChanged, this, &ExecuteSqlFileDialog::updateButtons);
    auto *fileRow = new QHBoxLayout;
    fileRow->addWidget(m_file, 1);
    fileRow->addWidget(browseButton);
    form->addRow(i18n("File:"), fileRow);

    m_encoding = new QComboBox;
    m_encoding->setEditable(true);
    m_encoding->addItems({QStringLiteral("UTF-8"), QStringLiteral("ISO-8859-1"), QStringLiteral("ISO-8859-15"), QStringLiteral("Windows-1252"), QStringLiteral("UTF-16")});
    m_encoding->setCurrentText(config.readEntry("Encoding", QStringLiteral("UTF-8")));
    form->addRow(i18n("Encoding:"), m_encoding);

    m_continueOnError = new QCheckBox(i18n("Continue on error"));
    m_continueOnError->setChecked(config.readEntry("ContinueOnError", false));
    m_singleTransaction = new QCheckBox(i18n("Run in a single transaction (no autocommit)"));
    m_singleTransaction->setChecked(config.readEntry("SingleTransaction", false));
    m_singleTransaction->setToolTip(
        i18n("On error or stop everything is rolled back. MySQL and MariaDB commit implicitly on CREATE, DROP and ALTER, which cannot be rolled back."));
    form->addRow(QString(), m_continueOnError);
    form->addRow(QString(), m_singleTransaction);

    m_progress = new QProgressBar;
    m_progress->setRange(0, kProgressSteps);
    m_progress->setValue(0);
    form->addRow(i18n("Progress:"), m_progress);
    m_statements = new QLabel(QStringLiteral("0"));
    m_errors = new QLabel(QStringLiteral("0"));
    m_time = new QLabel(formatDuration(0));
    form->addRow(i18n("Statements:"), m_statements);
    form->addRow(i18n("Errors:"), m_errors);
    form->addRow(i18n("Time:"), m_time);

    // --- Registro -----------------------------------------------------------
    m_log = new QPlainTextEdit;
    m_log->setReadOnly(true);
    m_log->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    m_log->setMaximumBlockCount(10000);
    m_errorList = new QTreeWidget;
    m_errorList->setObjectName(QStringLiteral("errors"));
    m_errorList->setHeaderLabels({i18n("Line"), i18n("Error"), i18n("Statement")});
    m_errorList->setRootIsDecorated(false);
    m_errorList->setUniformRowHeights(true);
    m_errorList->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_errorList->setColumnWidth(1, 260);
    // Clic su un errore: istruzione completa nel registro.
    connect(m_errorList, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem *item) {
        m_log->appendPlainText(QStringLiteral("\n") + i18n("Line %1: %2", item->text(0), item->text(1)) + QLatin1Char('\n') + item->data(2, Qt::UserRole).toString()
                               + QLatin1Char('\n'));
    });
    auto *logSplit = new QSplitter(Qt::Vertical);
    logSplit->addWidget(m_log);
    logSplit->addWidget(m_errorList);

    m_tabs = new QTabWidget;
    m_tabs->addTab(general, i18n("General"));
    m_tabs->addTab(logSplit, i18n("Message Log"));

    m_buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    m_startButton = m_buttons->addButton(i18n("Start"), QDialogButtonBox::ActionRole);
    m_startButton->setIcon(icon(QStringLiteral("sqlnav-run")));
    m_stopButton = m_buttons->addButton(i18n("Stop"), QDialogButtonBox::ActionRole);
    m_stopButton->setIcon(QIcon::fromTheme(QStringLiteral("process-stop")));
    connect(m_startButton, &QPushButton::clicked, this, &ExecuteSqlFileDialog::start);
    connect(m_stopButton, &QPushButton::clicked, this, [this] {
        *m_stop = true;
        m_stopButton->setEnabled(false);
        if (m_manager) {
            m_manager->cancelDedicated(m_connection, m_key);
        }
    });
    connect(m_buttons, &QDialogButtonBox::rejected, this, &QDialog::close);

    auto *layout = new QVBoxLayout(this);
    layout->addWidget(m_tabs, 1);
    layout->addWidget(m_buttons);
    resize(620, 480);
    updateButtons();
}

ExecuteSqlFileDialog::~ExecuteSqlFileDialog()
{
    *m_stop = true;
    if (m_manager) {
        m_manager->releaseDedicated(m_connection, m_key);
    }
}

void ExecuteSqlFileDialog::setFile(const QString &path)
{
    m_file->setText(path);
}

void ExecuteSqlFileDialog::setContinueOnError(bool on)
{
    m_continueOnError->setChecked(on);
}

void ExecuteSqlFileDialog::setSingleTransaction(bool on)
{
    m_singleTransaction->setChecked(on);
}

int ExecuteSqlFileDialog::errorCount() const
{
    return m_errorList->topLevelItemCount();
}

QString ExecuteSqlFileDialog::logText() const
{
    return m_log->toPlainText();
}

void ExecuteSqlFileDialog::browse()
{
    KConfigGroup config = executeConfig();
    const QString dir = config.readEntry("LastDirectory", QDir::homePath());
    const QString path = QFileDialog::getOpenFileName(this,
                                                      i18n("Execute SQL File"),
                                                      m_file->text().isEmpty() ? dir : m_file->text(),
                                                      i18n("SQL files (*.sql *.sql.gz)") + QStringLiteral(";;") + i18n("All files (*)"));
    if (!path.isEmpty()) {
        m_file->setText(path);
        config.writeEntry("LastDirectory", QFileInfo(path).absolutePath());
    }
}

void ExecuteSqlFileDialog::updateButtons()
{
    m_startButton->setEnabled(!m_running && !m_file->text().trimmed().isEmpty());
    m_stopButton->setEnabled(m_running && !*m_stop);
    m_buttons->button(QDialogButtonBox::Close)->setEnabled(!m_running);
    for (QWidget *w : {static_cast<QWidget *>(m_file), static_cast<QWidget *>(m_encoding), static_cast<QWidget *>(m_continueOnError),
                       static_cast<QWidget *>(m_singleTransaction)}) {
        w->setEnabled(!m_running);
    }
}

void ExecuteSqlFileDialog::appendLog(const QString &line)
{
    m_log->appendPlainText(QStringLiteral("[%1] %2").arg(QTime::currentTime().toString(QStringLiteral("HH:mm:ss")), line));
}

void ExecuteSqlFileDialog::updateStatus(const SqlImportStatus &status)
{
    m_status = status;
    if (status.fileSize > 0) {
        m_progress->setValue(int(double(status.filePosition) / double(status.fileSize) * kProgressSteps));
    }
    m_statements->setText(QLocale().toString(status.statements));
    m_errors->setText(QLocale().toString(status.errors));
    m_time->setText(formatDuration(status.elapsedMs));
}

void ExecuteSqlFileDialog::addError(const SqlImportError &error)
{
    QString sql = error.sql.simplified();
    if (sql.size() > 200) {
        sql = sql.left(200) + QStringLiteral("…");
    }
    auto *item = new QTreeWidgetItem({QString::number(error.line), error.error.message, sql});
    item->setData(2, Qt::UserRole, error.sql);
    item->setToolTip(1, error.error.message);
    item->setToolTip(2, error.sql);
    m_errorList->addTopLevelItem(item);
    appendLog(i18n("Error at line %1: %2", error.line, error.error.message));
}

void ExecuteSqlFileDialog::start()
{
    const QString path = m_file->text().trimmed();
    if (m_running || !m_manager || path.isEmpty()) {
        return;
    }
    if (!QFileInfo::exists(path)) {
        KMessageBox::error(this, i18n("The file %1 does not exist.", path));
        return;
    }
    KConfigGroup config = executeConfig();
    config.writeEntry("Encoding", m_encoding->currentText());
    config.writeEntry("ContinueOnError", m_continueOnError->isChecked());
    config.writeEntry("SingleTransaction", m_singleTransaction->isChecked());

    *m_stop = false;
    m_running = true;
    m_succeeded = false;
    m_errorList->clear();
    m_progress->setValue(0);
    updateButtons();
    appendLog(i18n("Executing %1…", QDir::toNativeSeparators(path)));

    SqlImportOptions options;
    options.continueOnError = m_continueOnError->isChecked();
    options.singleTransaction = m_singleTransaction->isChecked();
    options.encoding = m_encoding->currentText().trimmed();

    QPointer<ExecuteSqlFileDialog> guard(this);
    const auto post = [guard](std::function<void(ExecuteSqlFileDialog *)> fn) {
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
    const auto stop = m_stop;
    m_manager->runDedicated(
        m_connection,
        m_key,
        m_database,
        this,
        [=](Connection *connection, DbError *error) {
            Q_UNUSED(error)
            if (!connection) {
                return;
            }
            SqlImporter importer;
            importer.onProgress = [post](const SqlImportStatus &s) {
                post([s](ExecuteSqlFileDialog *d) {
                    d->updateStatus(s);
                });
            };
            importer.onError = [post](const SqlImportError &e) {
                post([e](ExecuteSqlFileDialog *d) {
                    d->addError(e);
                });
            };
            SqlImportStatus status;
            QString fatal;
            result->first = importer.run(connection, path, options, stop.get(), &status, &fatal);
            result->second = fatal;
            post([status](ExecuteSqlFileDialog *d) {
                d->updateStatus(status);
            });
        },
        [this, result](const DbError &error) {
            QMetaObject::invokeMethod(
                this,
                [this, result, error] {
                    done(result->first, error.isEmpty() ? result->second : error.message);
                },
                Qt::QueuedConnection);
        });
}

void ExecuteSqlFileDialog::done(bool ok, const QString &fatal)
{
    m_running = false;
    m_succeeded = ok;
    updateButtons();
    if (ok) {
        m_progress->setValue(kProgressSteps);
        appendLog(m_status.errors == 0 ? i18np("Finished: %1 statement executed.", "Finished: %1 statements executed.", m_status.statements)
                                       : i18n("Finished: %1 statements executed, %2 with errors.", m_status.statements, m_status.errors));
    } else {
        appendLog(i18n("Stopped: %1", fatal));
        if (m_singleTransaction->isChecked()) {
            appendLog(i18n("The transaction was rolled back."));
        }
    }
    if (m_status.errors > 0 || !ok) {
        m_tabs->setCurrentIndex(1);
    }
    Q_EMIT executed(m_connection, m_database);
    if (m_closeWhenDone) {
        close();
    }
}

void ExecuteSqlFileDialog::closeEvent(QCloseEvent *event)
{
    if (m_running) {
        if (KMessageBox::questionTwoActions(this,
                                            i18n("The file is still being executed. Stop it?"),
                                            i18n("Execute SQL File"),
                                            KGuiItem(i18n("Stop"), QStringLiteral("process-stop")),
                                            KStandardGuiItem::cont())
            == KMessageBox::PrimaryAction) {
            m_closeWhenDone = true;
            m_stopButton->click();
        }
        event->ignore();
        return;
    }
    QDialog::closeEvent(event);
}

} // namespace SQLNav::Ui
