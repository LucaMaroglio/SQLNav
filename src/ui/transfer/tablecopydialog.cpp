// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "ui/transfer/tablecopydialog.h"

#include "core/connection/connectionstore.h"
#include "ui/connection/connectionmanager.h"
#include "ui/transfer/dumpdialog.h"

#include <KLocalizedString>
#include <KMessageBox>

#include <QApplication>
#include <QCloseEvent>
#include <QDialogButtonBox>
#include <QFileInfo>
#include <QFontDatabase>
#include <QFormLayout>
#include <QLabel>
#include <QLocale>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QTime>
#include <QVBoxLayout>

using namespace SQLNav::Core;

namespace SQLNav::Ui
{

namespace
{
QLabel *valueLabel(const QString &text = QString())
{
    auto *l = new QLabel(text);
    l->setTextInteractionFlags(Qt::TextSelectableByMouse);
    l->setWordWrap(true);
    return l;
}

/// "database › schema (connessione)".
QString place(ConnectionManager *manager, const QUuid &id, const QString &database, const QString &schema)
{
    QString where = database;
    if (!schema.isEmpty()) {
        where += QStringLiteral(" › ") + schema;
    }
    if (const ConnectionProfile *p = manager->store()->find(id)) {
        where += QStringLiteral(" (%1, %2)").arg(p->name, engineDisplayName(p->engine));
    }
    return where;
}
} // namespace

TableCopyDialog::TableCopyDialog(ConnectionManager *manager, const QUuid &source, const QUuid &target, const TableCopyOptions &options, QWidget *parent)
    : QDialog(parent)
    , m_manager(manager)
    , m_source(source)
    , m_target(target)
    , m_options(options)
    , m_key(QStringLiteral("copy-") + QUuid::createUuid().toString(QUuid::WithoutBraces))
    , m_stop(std::make_shared<std::atomic_bool>(false))
{
    setWindowTitle(i18n("Copy Tables"));
    setWindowIcon(QIcon::fromTheme(QStringLiteral("edit-copy")));
    setAttribute(Qt::WA_DeleteOnClose);

    QString from;
    if (!options.tables.isEmpty()) {
        const ObjectRef &first = options.tables.first();
        from = place(manager, source, first.database, first.schema);
    }
    QStringList names;
    for (const ObjectRef &t : options.tables) {
        names.append(t.name);
    }

    auto *form = new QFormLayout;
    form->addRow(i18n("Source:"), valueLabel(from));
    form->addRow(i18n("Target:"), valueLabel(place(manager, target, options.targetDatabase, options.targetSchema)));
    form->addRow(i18n("Content:"), valueLabel(options.data ? i18n("Structure and data") : i18n("Structure only")));
    form->addRow(i18n("Tables:"), valueLabel(names.join(QStringLiteral(", "))));
    m_tables = valueLabel(QStringLiteral("0 / %1").arg(options.tables.size()));
    m_records = valueLabel(QStringLiteral("0"));
    m_errors = valueLabel(QStringLiteral("0"));
    m_warnings = valueLabel(QStringLiteral("0"));
    m_time = valueLabel(formatDuration(0));
    m_current = valueLabel();
    form->addRow(i18n("Copied:"), m_tables);
    form->addRow(i18n("Records:"), m_records);
    form->addRow(i18n("Errors:"), m_errors);
    form->addRow(i18n("Not copied:"), m_warnings);
    form->addRow(i18n("Time:"), m_time);
    form->addRow(i18n("Current table:"), m_current);

    m_progress = new QProgressBar;
    m_progress->setRange(0, 0);

    m_log = new QPlainTextEdit;
    m_log->setObjectName(QStringLiteral("log"));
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
            m_manager->cancelDedicated(m_source, m_key);
            m_manager->cancelDedicated(m_target, targetKey());
        }
    });
    connect(m_buttons, &QDialogButtonBox::rejected, this, &QDialog::close);

    auto *layout = new QVBoxLayout(this);
    layout->addLayout(form);
    layout->addWidget(m_progress);
    layout->addWidget(m_log, 1);
    layout->addWidget(m_buttons);
    resize(640, 560);
}

TableCopyDialog::~TableCopyDialog()
{
    *m_stop = true;
    if (m_manager) {
        m_manager->releaseDedicated(m_source, m_key);
        m_manager->releaseDedicated(m_target, targetKey());
    }
}

QString TableCopyDialog::targetKey() const
{
    // Vedi ConnectionManager::runDedicatedPair.
    return m_source == m_target ? m_key + QStringLiteral("-target") : m_key;
}

QString TableCopyDialog::logText() const
{
    return m_log->toPlainText();
}

void TableCopyDialog::appendLog(const QString &line)
{
    m_log->appendPlainText(QStringLiteral("[%1] %2").arg(QTime::currentTime().toString(QStringLiteral("HH:mm:ss")), line));
}

void TableCopyDialog::updateStatus(const TableCopyStatus &status)
{
    m_status = status;
    m_tables->setText(QStringLiteral("%1 / %2").arg(status.tablesDone).arg(status.tablesTotal));
    m_records->setText(QLocale().toString(status.rows));
    m_errors->setText(QLocale().toString(status.errors));
    m_warnings->setText(QLocale().toString(status.warnings));
    m_time->setText(formatDuration(status.elapsedMs));
    m_current->setText(status.currentTable);
    if (status.tablesTotal > 0) {
        m_progress->setRange(0, status.tablesTotal);
        m_progress->setValue(status.tablesDone);
    }
}

void TableCopyDialog::start()
{
    if (m_running || !m_manager) {
        return;
    }
    m_running = true;
    m_stopButton->setEnabled(true);
    m_buttons->button(QDialogButtonBox::Close)->setEnabled(false);
    appendLog(i18n("Copy started."));

    QPointer<TableCopyDialog> guard(this);
    const auto post = [guard](std::function<void(TableCopyDialog *)> fn) {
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
    const TableCopyOptions options = m_options;
    const auto stop = m_stop;
    const QString sourceDatabase = options.tables.isEmpty() ? QString() : options.tables.first().database;
    m_manager->runDedicatedPair(
        m_source,
        sourceDatabase,
        m_target,
        options.targetDatabase,
        m_key,
        this,
        [=](Connection *source, Connection *target, DbError *error) {
            Q_UNUSED(error)
            if (!source || !target) {
                return;
            }
            TableCopier copier;
            copier.onProgress = [post](const TableCopyStatus &s) {
                post([s](TableCopyDialog *d) {
                    d->updateStatus(s);
                });
            };
            copier.onLog = [post](const QString &line) {
                post([line](TableCopyDialog *d) {
                    d->appendLog(line);
                });
            };
            TableCopyStatus status;
            QString fatal;
            result->first = copier.run(source, target, options, stop.get(), &status, &fatal);
            result->second = fatal;
            post([status](TableCopyDialog *d) {
                d->updateStatus(status);
            });
        },
        [this, result](const DbError &error) {
            // Nel thread dell'interfaccia, dopo gli aggiornamenti accodati.
            QMetaObject::invokeMethod(
                this,
                [this, result, error] {
                    done(result->first && error.isEmpty(), error.isEmpty() ? result->second : error.message);
                },
                Qt::QueuedConnection);
        });
}

void TableCopyDialog::done(bool ok, const QString &fatal)
{
    m_running = false;
    m_succeeded = ok && m_status.errors == 0;
    m_stopButton->setEnabled(false);
    m_buttons->button(QDialogButtonBox::Close)->setEnabled(true);
    m_progress->setRange(0, 1);
    m_progress->setValue(ok ? 1 : 0);
    if (!ok) {
        appendLog(i18n("Copy failed: %1", fatal));
    } else if (m_status.errors > 0) {
        appendLog(i18np("Copy finished with %1 error.", "Copy finished with %1 errors.", m_status.errors));
    } else {
        appendLog(i18n("Copy finished."));
    }
    Q_EMIT finished(ok);
    if (m_closeWhenDone) {
        close();
    }
}

void TableCopyDialog::closeEvent(QCloseEvent *event)
{
    if (m_running) {
        if (KMessageBox::questionTwoActions(this,
                                            i18n("The copy is still running. Stop it?"),
                                            i18n("Copy Tables"),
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

void TableCopyDialog::copy(QWidget *parent,
                           ConnectionManager *manager,
                           const QUuid &source,
                           const QList<ObjectRef> &tables,
                           const QUuid &target,
                           const QString &targetDatabase,
                           const QString &targetSchema,
                           bool data)
{
    if (tables.isEmpty()) {
        return;
    }
    // Tutte dallo stesso database/schema (altrimenti "sostituisci" potrebbe
    // eliminare una delle tabelle da copiare).
    const ObjectRef &first = tables.first();
    for (const ObjectRef &t : tables) {
        if (t.database != first.database || t.schema != first.schema) {
            KMessageBox::error(parent, i18n("Drag tables of a single database at a time."), i18n("Copy Tables"));
            return;
        }
    }
    TableCopyOptions options;
    options.tables = tables;
    options.targetDatabase = targetDatabase;
    options.targetSchema = targetSchema;
    options.data = data;
    // Stesso database anche con due profili che puntano allo stesso server
    // (o allo stesso file): "Sostituisci" eliminerebbe le tabelle d'origine.
    bool sameServer = source == target;
    const ConnectionProfile *a = manager->store()->find(source);
    const ConnectionProfile *b = manager->store()->find(target);
    if (!sameServer && a && b && a->engine == b->engine) {
        sameServer = a->engine == Engine::SQLite ? QFileInfo(a->sqliteFile).canonicalFilePath() == QFileInfo(b->sqliteFile).canonicalFilePath()
                                                 : a->host.compare(b->host, Qt::CaseInsensitive) == 0 && a->port == b->port && !a->ssh.enabled && !b->ssh.enabled;
    }
    options.sameContainer = sameServer && first.database == targetDatabase && first.schema == targetSchema;

    const auto launch = [parent, manager, source, target](const TableCopyOptions &o) {
        auto *dialog = new TableCopyDialog(manager, source, target, o, parent);
        QPointer<ConnectionManager> m(manager);
        connect(dialog, &TableCopyDialog::finished, dialog, [m, target, o] {
            if (m) {
                m->loadObjects(target, o.targetDatabase, o.targetSchema, true);
            }
        });
        dialog->show();
        dialog->start();
    };
    if (options.sameContainer) {
        launch(options);
        return;
    }

    // Tabelle già presenti nella destinazione: sostituire o saltare?
    auto existing = std::make_shared<QStringList>();
    QPointer<QWidget> guard(parent);
    manager->run(
        target,
        targetDatabase,
        parent,
        [existing, targetDatabase, targetSchema](Connection *connection, DbError *error) {
            if (connection) {
                *existing = TableCopier::existingTables(connection, targetDatabase, targetSchema, error);
            }
        },
        [guard, existing, options, launch](const DbError &error) mutable {
            if (!guard) {
                return;
            }
            if (!error.isEmpty()) {
                KMessageBox::error(guard, i18n("Cannot read the tables of the target database: %1", error.message), i18n("Copy Tables"));
                return;
            }
            QStringList present;
            for (const ObjectRef &t : std::as_const(options.tables)) {
                if (existing->contains(t.name, Qt::CaseInsensitive)) {
                    present.append(t.name);
                }
            }
            if (!present.isEmpty()) {
                const auto answer = KMessageBox::warningTwoActionsCancelList(
                    guard,
                    i18np("This table already exists in %2. Replace it? Its current structure and data will be deleted.",
                          "These tables already exist in %2. Replace them? Their current structure and data will be deleted.",
                          present.size(),
                          options.targetSchema.isEmpty() ? options.targetDatabase : options.targetSchema),
                    present,
                    i18n("Copy Tables"),
                    KGuiItem(i18n("Replace"), QStringLiteral("edit-delete")),
                    KGuiItem(i18n("Skip"), QStringLiteral("go-next")));
                if (answer == KMessageBox::Cancel) {
                    return;
                }
                if (answer == KMessageBox::PrimaryAction) {
                    options.replace = present;
                }
            }
            launch(options);
        });
}

} // namespace SQLNav::Ui
