// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "ui/transfer/dumpdialog.h"

#include "core/connection/connectionstore.h"
#include "core/transfer/sqlfile.h"
#include "ui/connection/connectionmanager.h"
#include "ui/icons.h"

#include <KConfigGroup>
#include <KLocalizedString>
#include <KMessageBox>
#include <KSharedConfig>

#include <QApplication>
#include <QCloseEvent>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontDatabase>
#include <QFormLayout>
#include <QLabel>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QVBoxLayout>

using namespace SQLNav::Core;

namespace SQLNav::Ui
{

namespace
{
KConfigGroup dumpConfig()
{
    return KSharedConfig::openConfig()->group(QStringLiteral("Dump"));
}

QLabel *valueLabel(const QString &text = QString())
{
    auto *l = new QLabel(text);
    l->setTextInteractionFlags(Qt::TextSelectableByMouse);
    return l;
}
} // namespace

QString formatDuration(qint64 ms)
{
    const qint64 s = ms / 1000;
    if (s >= 3600) {
        return QStringLiteral("%1:%2:%3").arg(s / 3600).arg((s / 60) % 60, 2, 10, QLatin1Char('0')).arg(s % 60, 2, 10, QLatin1Char('0'));
    }
    return QStringLiteral("%1:%2").arg(s / 60, 2, 10, QLatin1Char('0')).arg(s % 60, 2, 10, QLatin1Char('0'));
}

DumpDialog::DumpDialog(ConnectionManager *manager, const QUuid &connection, const SqlDumpOptions &options, const QString &path, QWidget *parent)
    : QDialog(parent)
    , m_manager(manager)
    , m_connection(connection)
    , m_options(options)
    , m_path(path)
    , m_key(QStringLiteral("dump-") + QUuid::createUuid().toString(QUuid::WithoutBraces))
    , m_stop(std::make_shared<std::atomic_bool>(false))
{
    setWindowTitle(i18n("Dump SQL File"));
    setWindowIcon(icon(QStringLiteral("sqlnav-dump-sql")));
    setAttribute(Qt::WA_DeleteOnClose);

    QString server;
    if (const ConnectionProfile *p = manager->store()->find(connection)) {
        server = QStringLiteral("%1 (%2)").arg(p->name, engineDisplayName(p->engine));
    }
    QString database = options.database;
    if (!options.schemas.isEmpty()) {
        database += QStringLiteral(" › ") + options.schemas.join(QStringLiteral(", "));
    }
    QString content;
    if (options.structure && options.data) {
        content = i18n("Structure and data");
    } else if (options.structure) {
        content = i18n("Structure only");
    } else {
        content = i18n("Data only");
    }
    if (!options.tables.isEmpty()) {
        content += QStringLiteral(" — ") + options.tables.join(QStringLiteral(", "));
    }

    auto *form = new QFormLayout;
    form->addRow(i18n("Server:"), valueLabel(server));
    form->addRow(i18n("Database:"), valueLabel(database));
    form->addRow(i18n("Content:"), valueLabel(content));
    // Percorso lungo accorciato al centro; completo nel suggerimento.
    const QString nativePath = QDir::toNativeSeparators(path);
    auto *fileLabel = new QLabel(fontMetrics().elidedText(nativePath, Qt::ElideMiddle, 480));
    fileLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    fileLabel->setToolTip(nativePath);
    form->addRow(i18n("File:"), fileLabel);
    m_objects = valueLabel(QStringLiteral("0"));
    m_records = valueLabel(QStringLiteral("0"));
    m_errors = valueLabel(QStringLiteral("0"));
    m_time = valueLabel(formatDuration(0));
    m_current = valueLabel();
    form->addRow(i18n("Objects:"), m_objects);
    form->addRow(i18n("Records:"), m_records);
    form->addRow(i18n("Errors:"), m_errors);
    form->addRow(i18n("Time:"), m_time);
    form->addRow(i18n("Current object:"), m_current);

    m_progress = new QProgressBar;
    m_progress->setRange(0, 0);

    m_log = new QPlainTextEdit;
    m_log->setReadOnly(true);
    m_log->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    m_log->setMaximumBlockCount(10000);

    m_buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    m_stopButton = m_buttons->addButton(i18n("Stop"), QDialogButtonBox::ActionRole);
    m_stopButton->setIcon(QIcon::fromTheme(QStringLiteral("process-stop")));
    connect(m_stopButton, &QPushButton::clicked, this, [this] {
        *m_stop = true;
        m_stopButton->setEnabled(false);
        if (m_manager) {
            m_manager->cancelDedicated(m_connection, m_key);
        }
    });
    connect(m_buttons, &QDialogButtonBox::rejected, this, &QDialog::close);

    auto *layout = new QVBoxLayout(this);
    layout->addLayout(form);
    layout->addWidget(m_progress);
    layout->addWidget(m_log, 1);
    layout->addWidget(m_buttons);
    resize(640, 520);
}

DumpDialog::~DumpDialog()
{
    *m_stop = true;
    if (m_manager) {
        m_manager->releaseDedicated(m_connection, m_key);
    }
}

QString DumpDialog::logText() const
{
    return m_log->toPlainText();
}

void DumpDialog::appendLog(const QString &line)
{
    m_log->appendPlainText(QStringLiteral("[%1] %2").arg(QTime::currentTime().toString(QStringLiteral("HH:mm:ss")), line));
}

void DumpDialog::updateStatus(const SqlDumpStatus &status)
{
    m_status = status;
    m_objects->setText(QStringLiteral("%1 / %2").arg(status.objectsDone).arg(status.objectsTotal));
    m_records->setText(QLocale().toString(status.rows));
    m_errors->setText(QLocale().toString(status.errors));
    m_time->setText(formatDuration(status.elapsedMs));
    m_current->setText(status.currentObject);
    if (status.objectsTotal > 0) {
        m_progress->setRange(0, status.objectsTotal);
        m_progress->setValue(status.objectsDone);
    }
}

void DumpDialog::start()
{
    if (m_running || !m_manager) {
        return;
    }
    m_running = true;
    m_stopButton->setEnabled(true);
    m_buttons->button(QDialogButtonBox::Close)->setEnabled(false);
    appendLog(i18n("Dump started."));

    QPointer<DumpDialog> guard(this);
    const auto post = [guard](std::function<void(DumpDialog *)> fn) {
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
    const SqlDumpOptions options = m_options;
    const QString path = m_path;
    const auto stop = m_stop;
    m_manager->runDedicated(
        m_connection,
        m_key,
        options.database,
        this,
        [=](Connection *connection, DbError *error) {
            Q_UNUSED(error)
            if (!connection) {
                return;
            }
            SqlDumper dumper;
            dumper.onProgress = [post](const SqlDumpStatus &s) {
                post([s](DumpDialog *d) {
                    d->updateStatus(s);
                });
            };
            dumper.onLog = [post](const QString &line) {
                post([line](DumpDialog *d) {
                    d->appendLog(line);
                });
            };
            SqlDumpStatus status;
            QString fatal;
            result->first = dumper.run(connection, options, path, stop.get(), &status, &fatal);
            result->second = fatal;
            post([status](DumpDialog *d) {
                d->updateStatus(status);
            });
        },
        [this, result](const DbError &error) {
            // Eseguito nel thread dell'interfaccia, dopo gli aggiornamenti accodati.
            QMetaObject::invokeMethod(
                this,
                [this, result, error] {
                    done(result->first, error.isEmpty() ? result->second : error.message);
                },
                Qt::QueuedConnection);
        });
}

void DumpDialog::done(bool ok, const QString &fatal)
{
    m_running = false;
    m_succeeded = ok;
    m_stopButton->setEnabled(false);
    m_buttons->button(QDialogButtonBox::Close)->setEnabled(true);
    m_progress->setRange(0, 1);
    m_progress->setValue(ok ? 1 : 0);
    if (ok) {
        appendLog(i18n("File written: %1 (%2).", QDir::toNativeSeparators(m_path), QLocale().formattedDataSize(QFileInfo(m_path).size())));
    } else {
        appendLog(i18n("Dump failed: %1", fatal));
        appendLog(i18n("No file was written."));
    }
    Q_EMIT finished(ok);
    if (m_closeWhenDone) {
        close();
    }
}

void DumpDialog::closeEvent(QCloseEvent *event)
{
    if (m_running) {
        // Si ferma il dump e si chiude alla fine (il file parziale si elimina).
        if (KMessageBox::questionTwoActions(this,
                                            i18n("The dump is still running. Stop it?"),
                                            i18n("Dump SQL File"),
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

void DumpDialog::dump(QWidget *parent,
                      ConnectionManager *manager,
                      const QUuid &connection,
                      const QString &database,
                      const QStringList &schemas,
                      const QStringList &tables,
                      bool structureOnly)
{
    KConfigGroup config = dumpConfig();
    const QString sqlFilter = i18n("SQL files (*.sql)");
    const QString gzFilter = i18n("Compressed SQL files (*.sql.gz)");
    QString selected = config.readEntry("Compress", false) ? gzFilter : sqlFilter;
    QString name = database;
    if (schemas.size() == 1 && tables.isEmpty()) {
        name += QLatin1Char('.') + schemas.first();
    }
    const QString suggested = SqlDumper::suggestedFileName(name, tables, selected == gzFilter);
    const QString dir = config.readEntry("LastDirectory", QDir::homePath());
    QString path = QFileDialog::getSaveFileName(parent, i18n("Dump SQL File"), QDir(dir).filePath(suggested), sqlFilter + QStringLiteral(";;") + gzFilter, &selected);
    if (path.isEmpty()) {
        return;
    }
    // Estensione secondo il filtro, senza doppioni (.sql.sql).
    const bool gzip = selected == gzFilter || isGzipPath(path);
    if (gzip && !isGzipPath(path)) {
        path += path.endsWith(QLatin1String(".sql"), Qt::CaseInsensitive) ? QStringLiteral(".gz") : QStringLiteral(".sql.gz");
    } else if (!gzip && !path.endsWith(QLatin1String(".sql"), Qt::CaseInsensitive)) {
        path += QStringLiteral(".sql");
    }
    config.writeEntry("LastDirectory", QFileInfo(path).absolutePath());
    config.writeEntry("Compress", gzip);

    SqlDumpOptions options;
    options.database = database;
    options.schemas = schemas;
    options.tables = tables;
    options.structure = true;
    options.data = !structureOnly;
    options.dropObjects = config.readEntry("DropObjects", true);
    options.rowsPerInsert = qBound(1, config.readEntry("RowsPerInsert", 500), 100000);

    auto *dialog = new DumpDialog(manager, connection, options, path, parent);
    dialog->show();
    dialog->start();
}

} // namespace SQLNav::Ui
