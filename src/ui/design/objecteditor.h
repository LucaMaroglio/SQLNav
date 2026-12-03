// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "core/driver/engine.h"
#include "ui/design/editortab.h"

class KMessageWidget;
class QAction;

namespace KTextEditor
{
class Document;
class View;
}

namespace SQLNav::Ui
{

class ConnectionManager;

/// Scheda di modifica di una vista o routine: l'istruzione CREATE completa in
/// un editor; il salvataggio la applica nel modo adatto al motore
/// (Core::objectSaveScript).
class ObjectEditor : public EditorTab
{
    Q_OBJECT

public:
    /// object.name vuoto = oggetto nuovo del tipo object.kind.
    ObjectEditor(ConnectionManager *manager, const QUuid &connection, const Core::ObjectRef &object, QWidget *parent = nullptr);

    QUuid connectionId() const override;
    const Core::ObjectRef &object() const override;
    QString title() const override;
    QString statusText() const override;
    bool hasChanges() const override;
    bool confirmDiscard() override;

    void reload();
    void save();
    KTextEditor::Document *document() const;

private:
    void updateActions();
    void showMessage(int type, const QString &text);

    ConnectionManager *m_manager;
    QUuid m_connection;
    Core::ObjectRef m_object;
    Core::Engine m_engine;
    QString m_originalSql;
    bool m_busy = false;
    bool m_loaded = false;

    KTextEditor::Document *m_doc;
    KTextEditor::View *m_view;
    QAction *m_saveAction;
    QAction *m_reloadAction;
    KMessageWidget *m_message;
};

} // namespace SQLNav::Ui
