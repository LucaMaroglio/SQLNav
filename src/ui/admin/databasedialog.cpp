// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "ui/admin/databasedialog.h"

#include "ui/appearance.h"
#include "ui/connection/connectionmanager.h"
#include "ui/icons.h"

#include <KLocalizedString>

#include <QComboBox>
#include <QCompleter>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTabWidget>
#include <QVBoxLayout>

#include <memory>

using namespace SQLNav::Core;

namespace SQLNav::Ui
{

DatabaseDialog::DatabaseDialog(ConnectionManager *manager, const QUuid &connection, const QString &database, QWidget *parent)
    : QDialog(parent)
    , m_manager(manager)
    , m_connection(connection)
    , m_database(database)
    , m_isNew(database.isEmpty())
    , m_postgres(manager->engine(connection) == Engine::PostgreSQL)
{
    const ConnectionProfile *p = manager->store()->find(connection);
    const QString connectionName = p ? p->name : QString();
    setWindowTitle(m_isNew ? i18nc("@title:window new database on connection", "New Database — %1", connectionName)
                           : i18nc("@title:window edit database on connection", "Edit Database — %1", connectionName));
    setWindowIcon(icon(QStringLiteral("sqlnav-database")));

    auto *page = new QWidget;
    auto *form = new QFormLayout(page);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    m_name = new QLineEdit(page);
    m_name->setObjectName(QStringLiteral("database_name"));
    m_name->setMaxLength(m_postgres ? 63 : 64);
    m_name->setText(database);
    form->addRow(i18n("Database name:"), m_name);
    if (m_postgres) {
        m_owner = addCombo(form, i18n("Owner:"), QStringLiteral("database_owner"));
        m_charset = addCombo(form, i18n("Encoding:"), QStringLiteral("database_charset"));
    } else {
        m_charset = addCombo(form, i18n("Character set:"), QStringLiteral("database_charset"));
    }
    m_collation = addCombo(form, i18n("Collation:"), QStringLiteral("database_collation"));
    if (m_postgres) {
        m_ctype = addCombo(form, i18n("Character type:"), QStringLiteral("database_ctype"));
    }
    if (!m_isNew) {
        auto *note = new QLabel(m_postgres ? i18n("Encoding, collation and character type are set when the database is created. "
                                                  "Renaming closes the SQLNav sessions on this database, including open transactions.")
                                           : i18n("The name cannot be changed. Character set and collation apply to new tables: existing ones keep their own."),
                                page);
        note->setWordWrap(true);
        note->setEnabled(false);
        form->addRow(note);
    }

    auto *tabs = new QTabWidget(this);
    tabs->addTab(page, i18n("General"));

    m_status = new QLabel(this);
    m_status->setObjectName(QStringLiteral("status"));
    m_status->setTextFormat(Qt::PlainText);
    m_status->setWordWrap(true);
    m_status->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_status->setMinimumHeight(fontMetrics().height() * 2);
    m_status->setAlignment(Qt::AlignLeft | Qt::AlignTop);

    m_buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(m_buttons, &QDialogButtonBox::accepted, this, &DatabaseDialog::accept);
    connect(m_buttons, &QDialogButtonBox::rejected, this, &DatabaseDialog::reject);

    auto *layout = new QVBoxLayout(this);
    layout->addWidget(tabs, 1);
    layout->addWidget(m_status);
    layout->addWidget(m_buttons);
    resize(500, sizeHint().height());

    connect(m_name, &QLineEdit::textChanged, this, &DatabaseDialog::updateState);
    if (!m_postgres) {
        connect(m_charset, &QComboBox::currentTextChanged, this, &DatabaseDialog::updateCollations);
    }
    load();
}

QComboBox *DatabaseDialog::addCombo(QFormLayout *form, const QString &label, const QString &objectName)
{
    // Modificabile per cercare digitando: gli elenchi hanno centinaia di voci.
    auto *combo = new QComboBox;
    combo->setObjectName(objectName);
    combo->setEditable(true);
    combo->setInsertPolicy(QComboBox::NoInsert);
    combo->completer()->setCompletionMode(QCompleter::PopupCompletion);
    combo->completer()->setFilterMode(Qt::MatchContains);
    combo->lineEdit()->setPlaceholderText(i18n("Server default"));
    form->addRow(label, combo);
    return combo;
}

void DatabaseDialog::setBeforeRename(std::function<bool()> check)
{
    m_beforeRename = std::move(check);
}

DatabaseProperties DatabaseDialog::properties() const
{
    DatabaseProperties p;
    p.name = m_name->text().trimmed();
    p.charset = m_charset->currentText().trimmed();
    p.collation = m_collation->currentText().trimmed();
    if (m_postgres) {
        p.ctype = m_ctype->currentText().trimmed();
        p.owner = m_owner->currentText().trimmed();
    }
    return p;
}

void DatabaseDialog::load()
{
    struct Loaded {
        DatabaseOptions options;
        DatabaseProperties current;
    };
    setStatus(i18n("Loading…"));
    updateState();
    auto loaded = std::make_shared<Loaded>();
    m_manager->run(
        m_connection,
        QString(),
        this,
        [loaded, database = m_database](Connection *c, DbError *error) {
            if (c && DatabaseAdmin::options(c, &loaded->options, error) && !database.isEmpty()) {
                DatabaseAdmin::load(c, database, &loaded->current, error);
            }
        },
        [this, loaded](const DbError &error) {
            if (!error.isEmpty()) {
                setStatus(error.message, true);
                return;
            }
            fill(loaded->options, loaded->current);
        });
}

void DatabaseDialog::fill(const DatabaseOptions &options, const DatabaseProperties &current)
{
    m_options = options;
    m_original = current;
    // La voce vuota vale "predefinito del server": solo per un database nuovo.
    const QStringList first = m_isNew ? QStringList{QString()} : QStringList();
    {
        const QSignalBlocker blocker(m_charset);
        m_charset->addItems(first + options.charsets);
        m_charset->setCurrentText(current.charset);
    }
    if (m_postgres) {
        const QStringList locales = first + options.collationsFor(QString());
        m_collation->addItems(locales);
        m_ctype->addItems(locales);
        m_ctype->setCurrentText(current.ctype);
        m_owner->addItems(first + options.owners);
        m_owner->setCurrentText(current.owner);
    } else {
        updateCollations();
    }
    m_collation->setCurrentText(current.collation);
    m_loaded = true;
    setStatus(QString());
    updateState();
    if (m_name->isEnabled()) {
        m_name->setFocus();
    }
}

void DatabaseDialog::updateCollations()
{
    // Si tiene la collation scelta solo se vale per il nuovo set di caratteri;
    // altrimenti resta vuota e il server usa quella predefinita del set.
    const QString current = m_collation->currentText();
    const QStringList names = m_options.collationsFor(m_charset->currentText().trimmed());
    m_collation->clear();
    m_collation->addItem(QString());
    m_collation->addItems(names);
    m_collation->setCurrentText(names.contains(current) ? current : QString());
}

void DatabaseDialog::updateState()
{
    const bool usable = m_loaded && !m_running;
    // Il database a cui è collegata la connessione principale non si rinomina.
    const bool renamable = m_postgres && m_manager && !m_manager->isConnectedDatabase(m_connection, m_database);
    m_name->setEnabled(usable && (m_isNew || renamable));
    m_charset->setEnabled(usable && (m_isNew || !m_postgres));
    m_collation->setEnabled(m_charset->isEnabled());
    if (m_postgres) {
        m_ctype->setEnabled(usable && m_isNew);
        m_owner->setEnabled(usable);
        m_name->setToolTip(m_isNew || renamable ? QString() : i18n("The connection uses this database: to rename it, connect to another one."));
    }
    m_buttons->button(QDialogButtonBox::Ok)->setEnabled(usable && !m_name->text().trimmed().isEmpty());
    m_buttons->button(QDialogButtonBox::Cancel)->setEnabled(!m_running);
}

void DatabaseDialog::setStatus(const QString &text, bool error)
{
    QPalette palette;
    if (error) {
        palette.setColor(QPalette::WindowText, semanticColor(SemanticColor::Negative));
    }
    m_status->setPalette(palette);
    m_status->setText(text);
}

void DatabaseDialog::accept()
{
    const DatabaseProperties wanted = properties();
    if (!m_loaded || m_running || !m_manager || wanted.name.isEmpty()) {
        return;
    }
    if (!m_isNew) {
        if (wanted == m_original) {
            QDialog::accept();
            return;
        }
        if (wanted.name != m_original.name && m_beforeRename && !m_beforeRename()) {
            return;
        }
    }
    m_running = true;
    setStatus(m_isNew ? i18n("Creating the database…") : i18n("Saving…"));
    updateState();
    if (m_isNew) {
        m_manager->createDatabase(m_connection, wanted, this, [this](const DbError &error, const QString &name) {
            if (error.isEmpty()) {
                m_name->setText(name);
            }
            finished(error.message);
        });
    } else {
        m_manager->alterDatabase(m_connection, m_original, wanted, this, [this](const DbError &error) {
            finished(error.message);
        });
    }
}

void DatabaseDialog::finished(const QString &error)
{
    m_running = false;
    if (error.isEmpty()) {
        QDialog::accept();
        return;
    }
    setStatus(error, true);
    updateState();
}

void DatabaseDialog::reject()
{
    // Durante l'esecuzione si attende la risposta del server.
    if (!m_running) {
        QDialog::reject();
    }
}

} // namespace SQLNav::Ui
