// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "ui/mainwindow/editmenu.h"

#include "platform/uiplatform.h"

#include <KActionCollection>
#include <KXMLGUIFactory>
#include <KXmlGuiWindow>

#include <QAbstractItemView>
#include <QAbstractSpinBox>
#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QKeySequence>
#include <QLineEdit>
#include <QMenu>
#include <QMetaMethod>
#include <QMimeData>
#include <QPlainTextEdit>
#include <QPointer>
#include <QTextDocument>
#include <QTextEdit>

namespace SQLNav::Ui
{

namespace
{

struct CommandInfo {
    EditCommand command;
    const char *action; // nome nella KActionCollection
    QKeySequence::StandardKey key;
    const char *slot; // slot dei controlli che sanno eseguirlo (nullptr: solo azioni)
};

constexpr CommandInfo kCommands[] = {
    {EditCommand::Undo, "edit_undo", QKeySequence::Undo, "undo()"},
    {EditCommand::Redo, "edit_redo", QKeySequence::Redo, "redo()"},
    {EditCommand::Cut, "edit_cut", QKeySequence::Cut, "cut()"},
    {EditCommand::Copy, "edit_copy", QKeySequence::Copy, "copy()"},
    {EditCommand::Paste, "edit_paste", QKeySequence::Paste, "paste()"},
    {EditCommand::SelectAll, "edit_select_all", QKeySequence::SelectAll, "selectAll()"},
    {EditCommand::Find, "edit_find", QKeySequence::Find, nullptr},
};

const CommandInfo &info(EditCommand command)
{
    for (const CommandInfo &c : kCommands) {
        if (c.command == command) {
            return c;
        }
    }
    Q_UNREACHABLE();
}

enum class State {
    NotHandled, // nessun controllo lungo la catena gestisce il comando
    Unavailable, // il controllo lo gestisce, ma ora non ha effetto
    Available,
};

bool clipboardHasText()
{
    const QMimeData *data = QApplication::clipboard()->mimeData();
    return data && data->hasText();
}

/// Campo di testo vero e proprio: le caselle numeriche e le combo modificabili
/// hanno il fuoco, ma il testo sta nel loro QLineEdit interno.
QWidget *textField(QWidget *w)
{
    if (qobject_cast<QLineEdit *>(w) || qobject_cast<QTextEdit *>(w) || qobject_cast<QPlainTextEdit *>(w)) {
        return w;
    }
    if (auto *combo = qobject_cast<QComboBox *>(w)) {
        return combo->lineEdit();
    }
    if (qobject_cast<QAbstractSpinBox *>(w)) {
        return w->findChild<QLineEdit *>(QString(), Qt::FindDirectChildrenOnly);
    }
    return nullptr;
}

bool textFieldAllows(EditCommand command, QWidget *field)
{
    if (auto *line = qobject_cast<QLineEdit *>(field)) {
        const bool secret = line->echoMode() != QLineEdit::Normal;
        switch (command) {
        case EditCommand::Undo:
            return line->isUndoAvailable();
        case EditCommand::Redo:
            return line->isRedoAvailable();
        case EditCommand::Cut:
            return line->hasSelectedText() && !line->isReadOnly() && !secret;
        case EditCommand::Copy:
            return line->hasSelectedText() && !secret;
        case EditCommand::Paste:
            return !line->isReadOnly() && clipboardHasText();
        case EditCommand::SelectAll:
            return !line->text().isEmpty();
        case EditCommand::Find:
            return false;
        }
    }
    bool readOnly = false;
    bool selection = false;
    bool canPaste = false;
    const QTextDocument *document = nullptr;
    if (auto *edit = qobject_cast<QTextEdit *>(field)) {
        readOnly = edit->isReadOnly();
        selection = edit->textCursor().hasSelection();
        canPaste = edit->canPaste();
        document = edit->document();
    } else if (auto *plain = qobject_cast<QPlainTextEdit *>(field)) {
        readOnly = plain->isReadOnly();
        selection = plain->textCursor().hasSelection();
        canPaste = plain->canPaste();
        document = plain->document();
    }
    if (!document) {
        return false;
    }
    switch (command) {
    case EditCommand::Undo:
        return !readOnly && document->isUndoAvailable();
    case EditCommand::Redo:
        return !readOnly && document->isRedoAvailable();
    case EditCommand::Cut:
        return !readOnly && selection;
    case EditCommand::Copy:
        return selection;
    case EditCommand::Paste:
        return canPaste;
    case EditCommand::SelectAll:
        return !document->isEmpty();
    case EditCommand::Find:
        return false;
    }
    return false;
}

/// Azione del controllo (editor di Kate, griglie) con la scorciatoia del comando.
QAction *matchingAction(QWidget *w, const QList<QKeySequence> &keys, const QAction *exclude)
{
    const auto actions = w->actions();
    for (QAction *action : actions) {
        if (action == exclude) {
            continue;
        }
        const auto shortcuts = action->shortcuts();
        for (const QKeySequence &shortcut : shortcuts) {
            if (keys.contains(shortcut)) {
                return action;
            }
        }
    }
    return nullptr;
}

bool slotAllows(EditCommand command, QWidget *w)
{
    // "Seleziona tutto" in un elenco ha senso solo con la selezione multipla.
    if (auto *view = qobject_cast<QAbstractItemView *>(w); view && command == EditCommand::SelectAll) {
        const auto mode = view->selectionMode();
        const bool multiple = mode == QAbstractItemView::ExtendedSelection || mode == QAbstractItemView::MultiSelection
            || mode == QAbstractItemView::ContiguousSelection;
        return multiple && view->model() && view->model()->rowCount(view->rootIndex()) > 0;
    }
    return true;
}

/// Risale dal controllo con il fuoco fino alla finestra che lo contiene, esclusa: il primo che
/// gestisce il comando (campo di testo, azione, slot) decide. Se run è vero lo esegue.
State resolve(EditCommand command, QWidget *focus, bool run, const QAction *exclude = nullptr)
{
    const CommandInfo &c = info(command);
    const QList<QKeySequence> keys = QKeySequence::keyBindings(c.key);
    for (QWidget *w = focus; w && (w == focus || !w->isWindow()); w = w->parentWidget()) {
        if (QWidget *field = textField(w); field && c.slot) {
            if (!textFieldAllows(command, field)) {
                return State::Unavailable;
            }
            if (run) {
                const int index = field->metaObject()->indexOfMethod(c.slot);
                if (index >= 0) {
                    field->metaObject()->method(index).invoke(field, Qt::DirectConnection);
                }
            }
            return State::Available;
        }
        if (QAction *action = matchingAction(w, keys, exclude)) {
            if (!action->isEnabled()) {
                return State::Unavailable;
            }
            if (run) {
                action->trigger();
            }
            return State::Available;
        }
        const int index = c.slot ? w->metaObject()->indexOfMethod(c.slot) : -1;
        if (index >= 0) {
            if (!slotAllows(command, w)) {
                return State::Unavailable;
            }
            if (run) {
                w->metaObject()->method(index).invoke(w, Qt::DirectConnection);
            }
            return State::Available;
        }
    }
    return State::NotHandled;
}

} // namespace

bool editCommandAvailable(EditCommand command, QWidget *focus)
{
    return resolve(command, focus, false) == State::Available;
}

bool sendEditCommand(EditCommand command, QWidget *focus)
{
    return resolve(command, focus, true) != State::NotHandled;
}

void setupEditMenu(KXmlGuiWindow *window, const std::function<void()> &copyFallback, const std::function<bool()> &canCopyFallback)
{
    KActionCollection *ac = window->actionCollection();
    for (const CommandInfo &c : kCommands) {
        QAction *action = ac->action(QString::fromLatin1(c.action));
        if (!action) {
            continue;
        }
        QObject::disconnect(action, &QAction::triggered, nullptr, nullptr);
        // Le scorciatoie le gestiscono i controlli: se la voce le usasse anche lei,
        // Qt le considererebbe ambigue (editor di Kate, griglie) e non le eseguirebbe.
        action->setShortcutContext(Qt::WidgetShortcut);
        const EditCommand command = c.command;
        QObject::connect(action, &QAction::triggered, action, [action, command, copyFallback] {
            const State state = resolve(command, QApplication::focusWidget(), true, action);
            if (state == State::NotHandled && command == EditCommand::Copy) {
                copyFallback();
            }
        });
        // macOS: una voce disattivata bloccherebbe la scorciatoia anche nei campi.
        action->setEnabled(Platform::editMenuFollowsFocus());
    }
    if (Platform::editMenuFollowsFocus()) {
        return;
    }

    // Altrove le voci si abilitano secondo il controllo con il fuoco, all'apertura del menu.
    const auto update = [ac, canCopyFallback] {
        QWidget *focus = QApplication::focusWidget();
        for (const CommandInfo &c : kCommands) {
            if (QAction *action = ac->action(QString::fromLatin1(c.action))) {
                const State state = resolve(c.command, focus, false, action);
                const bool fallback = state == State::NotHandled && c.command == EditCommand::Copy && canCopyFallback();
                action->setEnabled(state == State::Available || fallback);
            }
        }
    };
    // KXmlGui ricrea i menu quando cambiano barre o scorciatoie: si ricollega ogni volta.
    auto hooked = std::make_shared<QPointer<QMenu>>();
    const auto hook = [window, update, hooked] {
        auto *menu = window->guiFactory() ? qobject_cast<QMenu *>(window->guiFactory()->container(QStringLiteral("edit"), window)) : nullptr;
        if (menu && menu != *hooked) {
            *hooked = menu;
            QObject::connect(menu, &QMenu::aboutToShow, menu, update);
        }
    };
    hook();
    if (window->guiFactory()) {
        QObject::connect(window->guiFactory(), &KXMLGUIFactory::makingChanges, window, [hook](bool changing) {
            if (!changing) {
                hook();
            }
        });
    }
}

} // namespace SQLNav::Ui
