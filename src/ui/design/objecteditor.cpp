// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "ui/design/objecteditor.h"

#include "platform/uiplatform.h"

#include "core/connection/connectionstore.h"
#include "core/design/objectsource.h"
#include "ui/catalog/catalogui.h"
#include "ui/connection/connectionmanager.h"

#include <KActionCollection>
#include <KLocalizedString>
#include <KMessageBox>
#include <KMessageWidget>
#include <KTextEditor/Document>
#include <KTextEditor/Editor>
#include <KTextEditor/View>

#include <QAction>
#include <QToolBar>
#include <QVBoxLayout>

#include <memory>

using namespace SQLNav::Core;

namespace SQLNav::Ui
{

namespace
{

QString normalizedArguments(QString args)
{
    args = args.toLower();
    args.remove(QLatin1Char(' '));
    return args;
}

} // namespace

ObjectEditor::ObjectEditor(ConnectionManager *manager, const QUuid &connection, const ObjectRef &object, QWidget *parent)
    : EditorTab(parent)
    , m_manager(manager)
    , m_connection(connection)
    , m_object(object)
    , m_engine(manager->engine(connection))
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    auto *toolbar = new QToolBar(this);
    toolbar->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    toolbar->setIconSize(QSize(16, 16));
    m_saveAction = toolbar->addAction(QIcon::fromTheme(QStringLiteral("document-save")), i18n("Save"), this, &ObjectEditor::save);
    m_saveAction->setObjectName(QStringLiteral("save"));
    m_saveAction->setShortcut(QKeySequence::Save);
    m_saveAction->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    addAction(m_saveAction);
    m_reloadAction = toolbar->addAction(QIcon::fromTheme(QStringLiteral("view-refresh")), i18n("Reload"), this, [this] {
        if (hasChanges()
            && KMessageBox::warningContinueCancel(this, i18n("Discard the unsaved changes and read the definition again?"), i18nc("@title:window", "Reload"), KStandardGuiItem::discard())
                != KMessageBox::Continue) {
            return;
        }
        reload();
    });
    m_reloadAction->setObjectName(QStringLiteral("reload"));
    layout->addWidget(toolbar);

    m_message = new KMessageWidget(this);
    m_message->setObjectName(QStringLiteral("message"));
    m_message->setWordWrap(true);
    m_message->setCloseButtonVisible(true);
    m_message->hide();
    layout->addWidget(m_message);

    m_doc = KTextEditor::Editor::instance()->createDocument(this);
    m_view = m_doc->createView(this);
    m_view->setContextMenu(m_view->defaultContextMenu());
    Platform::setupTextEditor(m_view);
    m_view->setConfigValue(QStringLiteral("line-numbers"), true);
    m_view->setConfigValue(QStringLiteral("folding-bar"), true);
    m_view->setConfigValue(QStringLiteral("scrollbar-minimap"), false);
    // Ctrl+S salva l'oggetto nel database, non su file.
    for (const char *name : {"file_save", "file_save_as"}) {
        if (QAction *a = m_view->actionCollection()->action(QLatin1String(name))) {
            a->setShortcuts({});
            a->setEnabled(false);
        }
    }
    QString mode = QStringLiteral("SQL");
    if (m_engine == Engine::MySQL || m_engine == Engine::MariaDB) {
        mode = QStringLiteral("SQL (MySQL)");
    } else if (m_engine == Engine::PostgreSQL) {
        mode = QStringLiteral("SQL (PostgreSQL)");
    }
    m_doc->setHighlightingMode(mode);
    layout->addWidget(m_view, 1);

    connect(m_doc, &KTextEditor::Document::modifiedChanged, this, [this] {
        updateActions();
        Q_EMIT titleChanged();
    });

    if (m_object.name.isEmpty()) {
        m_doc->setText(newObjectSource(m_engine, m_object.kind, m_object.database, m_object.schema));
        m_doc->setModified(false);
        m_loaded = true;
        updateActions();
    } else {
        reload();
    }
}

QUuid ObjectEditor::connectionId() const
{
    return m_connection;
}

const ObjectRef &ObjectEditor::object() const
{
    return m_object;
}

KTextEditor::Document *ObjectEditor::document() const
{
    return m_doc;
}

QString ObjectEditor::title() const
{
    const ConnectionProfile *p = m_manager->store()->find(m_connection);
    QString where = m_object.database;
    if (!m_object.schema.isEmpty()) {
        where += QLatin1Char('.') + m_object.schema;
    }
    const QString name = m_object.name.isEmpty() ? i18nc("new object", "Untitled") : m_object.name;
    QString t = i18nc("tab title: object@database (connection)", "%1@%2 (%3)", name, where, p ? p->name : QString());
    if (hasChanges()) {
        t.prepend(QStringLiteral("* "));
    }
    return t;
}

QString ObjectEditor::statusText() const
{
    if (m_busy) {
        return m_loaded ? i18n("Saving…") : i18n("Loading the definition…");
    }
    return objectKindName(m_object.kind);
}

bool ObjectEditor::hasChanges() const
{
    return m_loaded && m_doc->isModified();
}

bool ObjectEditor::confirmDiscard()
{
    if (!hasChanges()) {
        return true;
    }
    const QString name = m_object.name.isEmpty() ? i18nc("new object", "Untitled") : m_object.name;
    const auto answer = KMessageBox::warningTwoActionsCancel(this,
                                                             i18n("The definition of %1 has unsaved changes. Save them now?", name),
                                                             i18nc("@title:window", "Unsaved Changes"),
                                                             KStandardGuiItem::save(),
                                                             KStandardGuiItem::discard());
    if (answer == KMessageBox::Cancel) {
        return false;
    }
    if (answer == KMessageBox::SecondaryAction) {
        m_doc->setModified(false);
        return true;
    }
    save();
    return false;
}

void ObjectEditor::updateActions()
{
    m_saveAction->setEnabled(m_loaded && !m_busy && (hasChanges() || m_object.name.isEmpty()));
    m_reloadAction->setEnabled(!m_busy && !m_object.name.isEmpty());
    m_doc->setReadWrite(!m_busy);
}

void ObjectEditor::showMessage(int type, const QString &text)
{
    m_message->setMessageType(KMessageWidget::MessageType(type));
    m_message->setText(text);
    m_message->animatedShow();
}

void ObjectEditor::reload()
{
    if (m_object.name.isEmpty() || m_busy) {
        return;
    }
    m_busy = true;
    m_message->animatedHide();
    updateActions();
    Q_EMIT statusChanged();
    auto sql = std::make_shared<QString>();
    const ObjectRef object = m_object;
    m_manager->run(
        m_connection,
        m_object.database,
        this,
        [object, sql](Connection *connection, DbError *error) {
            if (connection) {
                loadObjectSource(connection, object, sql.get(), error);
            }
        },
        [this, sql](const DbError &error) {
            m_busy = false;
            m_doc->setReadWrite(true); // setText() non agisce sui documenti in sola lettura
            if (!error.isEmpty()) {
                showMessage(KMessageWidget::Error, i18n("Cannot read the definition of %1: %2", m_object.displayName(), error.message));
            } else {
                m_originalSql = *sql;
                m_doc->setText(*sql);
                m_doc->setModified(false);
                m_loaded = true;
            }
            updateActions();
            Q_EMIT titleChanged();
            Q_EMIT statusChanged();
        });
}

void ObjectEditor::save()
{
    if (m_busy || !m_loaded) {
        return;
    }
    const QString text = m_doc->text();
    const auto header = parseObjectHeader(m_engine, text);
    if (!header) {
        showMessage(KMessageWidget::Error, i18n("The text must be a CREATE VIEW, CREATE FUNCTION or CREATE PROCEDURE statement."));
        return;
    }
    const DesignScript script = objectSaveScript(m_engine, m_object, m_originalSql, text);
    if (script.isEmpty()) {
        return;
    }
    QStringList effects = script.warnings;
    if (!effects.isEmpty()
        && KMessageBox::warningContinueCancelList(this,
                                                  i18n("Saving %1 has these effects:", header->name),
                                                  effects,
                                                  i18nc("@title:window", "Save"),
                                                  KStandardGuiItem::save())
            != KMessageBox::Continue) {
        return;
    }
    m_busy = true;
    m_message->animatedHide();
    updateActions();
    Q_EMIT statusChanged();

    // Oggetto salvato: database/schema dell'originale, salvo indicazione nel testo.
    ObjectRef target = m_object;
    target.kind = header->kind;
    target.name = header->name;
    if (m_engine == Engine::PostgreSQL && !header->schema.isEmpty()) {
        target.schema = header->schema;
    } else if (m_engine != Engine::PostgreSQL && !header->database.isEmpty()) {
        target.database = header->database;
    }
    const QString wantedArgs = header->arguments;
    auto saved = std::make_shared<ObjectRef>(target);
    auto sql = std::make_shared<QString>();
    auto failed = std::make_shared<QString>();
    const Engine engine = m_engine;
    m_manager->run(
        m_connection,
        m_object.database,
        this,
        [script, saved, sql, failed, engine, wantedArgs](Connection *connection, DbError *error) {
            if (!connection || !runDesignScript(connection, script, error, failed.get())) {
                return;
            }
            // PostgreSQL: gli argomenti come li riporta il catalogo (servono
            // per rileggere ed eliminare la routine).
            if (engine == Engine::PostgreSQL && (saved->kind == ObjectKind::Function || saved->kind == ObjectKind::Procedure)) {
                DbError e;
                const auto objects = Catalog::create(engine)->objects(connection, saved->database, saved->schema, &e);
                QList<ObjectRef> candidates;
                for (const ObjectInfo &o : objects) {
                    if (o.ref.kind == saved->kind && o.ref.name == saved->name) {
                        candidates.append(o.ref);
                    }
                }
                for (const ObjectRef &r : std::as_const(candidates)) {
                    if (normalizedArguments(r.arguments) == normalizedArguments(wantedArgs)) {
                        *saved = r;
                    }
                }
                if (saved->arguments.isEmpty() && candidates.size() == 1) {
                    *saved = candidates.first();
                }
            }
            DbError e;
            loadObjectSource(connection, *saved, sql.get(), &e);
        },
        [this, saved, sql, failed](const DbError &error) {
            m_busy = false;
            m_doc->setReadWrite(true); // setText() non agisce sui documenti in sola lettura
            if (!error.isEmpty()) {
                QString text = i18n("Not saved: %1", error.message);
                if (m_engine == Engine::MySQL || m_engine == Engine::MariaDB) {
                    text += QStringLiteral("\n") + i18n("The previous definition is still in place.");
                }
                showMessage(KMessageWidget::Error, text);
                updateActions();
                Q_EMIT statusChanged();
                return;
            }
            const ObjectRef previous = m_object;
            m_object = *saved;
            if (!sql->isEmpty()) {
                m_originalSql = *sql;
                m_doc->setText(*sql);
            } else {
                m_originalSql = m_doc->text();
            }
            m_doc->setModified(false);
            showMessage(KMessageWidget::Positive, i18n("%1 saved.", m_object.displayName()));
            updateActions();
            Q_EMIT titleChanged();
            Q_EMIT statusChanged();
            Q_EMIT this->saved(m_connection, m_object, previous);
        });
}

} // namespace SQLNav::Ui
