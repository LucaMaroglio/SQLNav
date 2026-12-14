// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

// Menu Modifica: comandi inoltrati al controllo con il fuoco e voci abilitate
// secondo il suo stato.

#include "core/connection/secretstore.h"
#include "platform/uiplatform.h"
#include "ui/connection/connectionmanager.h"
#include "ui/mainwindow/editmenu.h"
#include "ui/mainwindow/mainwindow.h"

#include <KActionCollection>
#include <KTextEditor/Document>
#include <KTextEditor/Editor>
#include <KTextEditor/View>
#include <KXMLGUIFactory>

#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QLineEdit>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPointer>
#include <QSpinBox>
#include <QStandardItemModel>
#include <QStandardPaths>
#include <QTableView>
#include <QTest>

using namespace SQLNav;
using Ui::EditCommand;

class EditMenuTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QApplication::setQuitOnLastWindowClosed(false);
    }

    void lineEdit()
    {
        QLineEdit edit;
        edit.setText(QStringLiteral("abc"));
        edit.deselect();
        QVERIFY(!Ui::editCommandAvailable(EditCommand::Copy, &edit));
        QVERIFY(!Ui::editCommandAvailable(EditCommand::Cut, &edit));
        QVERIFY(Ui::editCommandAvailable(EditCommand::SelectAll, &edit));

        QVERIFY(Ui::sendEditCommand(EditCommand::SelectAll, &edit));
        QCOMPARE(edit.selectedText(), QStringLiteral("abc"));
        QVERIFY(Ui::editCommandAvailable(EditCommand::Copy, &edit));
        QApplication::clipboard()->clear();
        QVERIFY(Ui::sendEditCommand(EditCommand::Copy, &edit));
        QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("abc"));

        // Incolla: serve testo negli appunti e un campo modificabile.
        edit.setCursorPosition(3);
        QVERIFY(Ui::editCommandAvailable(EditCommand::Paste, &edit));
        QVERIFY(Ui::sendEditCommand(EditCommand::Paste, &edit));
        QCOMPARE(edit.text(), QStringLiteral("abcabc"));
        QVERIFY(Ui::editCommandAvailable(EditCommand::Undo, &edit));
        QVERIFY(Ui::sendEditCommand(EditCommand::Undo, &edit));
        QCOMPARE(edit.text(), QStringLiteral("abc"));
        QVERIFY(Ui::editCommandAvailable(EditCommand::Redo, &edit));

        edit.setReadOnly(true);
        QVERIFY(!Ui::editCommandAvailable(EditCommand::Paste, &edit));
        edit.setReadOnly(false);
        QApplication::clipboard()->clear();
        QVERIFY(!Ui::editCommandAvailable(EditCommand::Paste, &edit));
        QVERIFY(!Ui::editCommandAvailable(EditCommand::Find, &edit));
    }

    /// Le password non si copiano.
    void passwordField()
    {
        QLineEdit edit;
        edit.setEchoMode(QLineEdit::Password);
        edit.setText(QStringLiteral("segreta"));
        edit.selectAll();
        QVERIFY(!Ui::editCommandAvailable(EditCommand::Copy, &edit));
        QVERIFY(!Ui::editCommandAvailable(EditCommand::Cut, &edit));
    }

    void plainTextEdit()
    {
        QPlainTextEdit edit;
        QVERIFY(!Ui::editCommandAvailable(EditCommand::SelectAll, &edit));
        edit.setPlainText(QStringLiteral("riga uno\nriga due"));
        QVERIFY(Ui::editCommandAvailable(EditCommand::SelectAll, &edit));
        QVERIFY(!Ui::editCommandAvailable(EditCommand::Copy, &edit));
        QVERIFY(Ui::sendEditCommand(EditCommand::SelectAll, &edit));
        QVERIFY(Ui::editCommandAvailable(EditCommand::Copy, &edit));
        QVERIFY(Ui::editCommandAvailable(EditCommand::Cut, &edit));
        edit.setReadOnly(true);
        QVERIFY(!Ui::editCommandAvailable(EditCommand::Cut, &edit));
        QVERIFY(Ui::editCommandAvailable(EditCommand::Copy, &edit));
    }

    /// Le caselle numeriche hanno il fuoco, il testo sta nel campo interno.
    void spinBox()
    {
        QSpinBox spin;
        spin.setValue(42);
        QVERIFY(Ui::sendEditCommand(EditCommand::SelectAll, &spin));
        QVERIFY(Ui::editCommandAvailable(EditCommand::Copy, &spin));
        QApplication::clipboard()->clear();
        QVERIFY(Ui::sendEditCommand(EditCommand::Copy, &spin));
        QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("42"));
    }

    /// Un controllo con un'azione dalla stessa scorciatoia (griglie, editor di
    /// Kate) la usa, anche se è un suo contenitore ad averla.
    void widgetAction()
    {
        QWidget window;
        auto *container = new QWidget(&window);
        auto *child = new QWidget(container);
        auto *action = new QAction(container);
        action->setShortcut(QKeySequence::Copy);
        container->addAction(action);
        // Le azioni della finestra (come quelle del menu stesso) non contano.
        auto *windowAction = new QAction(&window);
        windowAction->setShortcut(QKeySequence::Paste);
        window.addAction(windowAction);
        int triggered = 0;
        connect(action, &QAction::triggered, this, [&triggered] {
            ++triggered;
        });
        QVERIFY(Ui::editCommandAvailable(EditCommand::Copy, child));
        QVERIFY(Ui::sendEditCommand(EditCommand::Copy, child));
        QCOMPARE(triggered, 1);

        action->setEnabled(false);
        QVERIFY(!Ui::editCommandAvailable(EditCommand::Copy, child));
        QVERIFY(Ui::sendEditCommand(EditCommand::Copy, child)); // gestito, senza effetto
        QCOMPARE(triggered, 1);

        // Nessun controllo lo gestisce: decide chi chiama (copia della griglia).
        QVERIFY(!Ui::editCommandAvailable(EditCommand::Paste, child));
        QVERIFY(!Ui::sendEditCommand(EditCommand::Paste, child));
    }

    void itemViewSelectAll()
    {
        QStandardItemModel model(3, 2);
        QTableView view;
        view.setModel(&model);
        view.setSelectionMode(QAbstractItemView::SingleSelection);
        QVERIFY(!Ui::editCommandAvailable(EditCommand::SelectAll, &view));
        view.setSelectionMode(QAbstractItemView::ExtendedSelection);
        QVERIFY(Ui::editCommandAvailable(EditCommand::SelectAll, &view));
        QVERIFY(Ui::sendEditCommand(EditCommand::SelectAll, &view));
        QCOMPARE(view.selectionModel()->selectedIndexes().size(), 6);
        QVERIFY(!Ui::editCommandAvailable(EditCommand::Undo, &view));
    }

    /// Editor SQL (Kate): i comandi passano dalle sue azioni.
    void textEditor()
    {
        KTextEditor::Document *doc = KTextEditor::Editor::instance()->createDocument(this);
        QWidget parent;
        KTextEditor::View *view = doc->createView(&parent);
        parent.resize(400, 300);
        parent.show();
        QVERIFY(QTest::qWaitForWindowExposed(&parent));
        QWidget *focus = view->focusProxy() ? view->focusProxy() : view;

        doc->setText(QStringLiteral("SELECT 1"));
        view->setSelection(KTextEditor::Range(0, 0, 0, 6));
        QVERIFY(Ui::editCommandAvailable(EditCommand::Copy, focus));
        QApplication::clipboard()->clear();
        QVERIFY(Ui::sendEditCommand(EditCommand::Copy, focus));
        QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("SELECT"));

        QVERIFY(Ui::editCommandAvailable(EditCommand::Paste, focus));
        view->setCursorPosition(KTextEditor::Cursor(0, 8));
        view->removeSelection();
        QVERIFY(Ui::sendEditCommand(EditCommand::Paste, focus));
        QCOMPARE(doc->text(), QStringLiteral("SELECT 1SELECT"));
        QVERIFY(Ui::editCommandAvailable(EditCommand::Undo, focus));
        QVERIFY(Ui::sendEditCommand(EditCommand::Undo, focus));
        QCOMPARE(doc->text(), QStringLiteral("SELECT 1"));
        QVERIFY(Ui::editCommandAvailable(EditCommand::Find, focus));
        delete view;
    }

    /// Finestra principale: all'apertura del menu le voci seguono il fuoco; le
    /// scorciatoie restano ai controlli.
    void mainWindowMenu()
    {
        auto *manager = new Ui::ConnectionManager(qApp, new Core::MemorySecretStore);
        QPointer<Ui::MainWindow> window = new Ui::MainWindow(manager);
        window->setAttribute(Qt::WA_DeleteOnClose);
        window->show();
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(window));

        KActionCollection *ac = window->actionCollection();
        QAction *copy = ac->action(QStringLiteral("edit_copy"));
        QAction *paste = ac->action(QStringLiteral("edit_paste"));
        QVERIFY(copy && paste);
        QCOMPARE(copy->shortcutContext(), Qt::WidgetShortcut);
        auto *menu = qobject_cast<QMenu *>(window->guiFactory()->container(QStringLiteral("edit"), window));
        QVERIFY(menu);

        QLineEdit *field = nullptr;
        const auto fields = window->findChildren<QLineEdit *>();
        for (QLineEdit *f : fields) {
            if (f->isVisible() && f->isEnabled() && !f->isReadOnly()) {
                field = f;
                break;
            }
        }
        QVERIFY(field);
        field->setFocus();
        QTRY_COMPARE(QApplication::focusWidget(), field);
        field->setText(QStringLiteral("clienti"));
        field->selectAll();
        QApplication::clipboard()->clear();

        Q_EMIT menu->aboutToShow();
        if (Platform::editMenuFollowsFocus()) {
            QVERIFY(copy->isEnabled());
            QVERIFY(paste->isEnabled());
        } else {
            QVERIFY(copy->isEnabled());
            QVERIFY(!paste->isEnabled());
        }
        copy->trigger();
        QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("clienti"));

        field->deselect();
        Q_EMIT menu->aboutToShow();
        QCOMPARE(copy->isEnabled(), Platform::editMenuFollowsFocus());
        QVERIFY(paste->isEnabled());
        field->setCursorPosition(field->text().size());
        paste->trigger();
        QCOMPARE(field->text(), QStringLiteral("clienticlienti"));

        // Ctrl+V va al campo, non alla voce di menu (nessuna ambiguità).
        QTest::keySequence(field, QKeySequence::Paste);
        QCOMPARE(field->text(), QStringLiteral("clienticlienticlienti"));
        field->clear();

        QVERIFY(window->close());
        QTRY_VERIFY(!window);
    }
};

QTEST_MAIN(EditMenuTest)
#include "editmenutest.moc"
