// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

// Pannello Console: emulazione, tastiera, selezione e chiusura della shell.

#include "core/connection/secretstore.h"
#include "platform/uiplatform.h"
#include "ui/connection/connectionmanager.h"
#include "ui/mainwindow/mainwindow.h"
#include "ui/terminal/consolepanel.h"
#include "ui/terminal/terminalwidget.h"

#include <KActionCollection>
#include <KTextEditor/Document>
#include <KTextEditor/Editor>
#include <KTextEditor/View>

#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QDialog>
#include <QFile>
#include <QFileInfo>
#include <QScrollBar>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTest>
#include <QTimer>

#include <pwd.h>
#include <unistd.h>

using namespace SQLNav;
using Ui::TerminalWidget;

class ConsoleTest : public QObject
{
    Q_OBJECT

private:
    static std::unique_ptr<TerminalWidget> newTerminal(const QString &script = QString())
    {
        auto t = std::make_unique<TerminalWidget>();
        t->resize(800, 400);
        t->show();
        QStringList arguments;
        if (!script.isEmpty()) {
            arguments = {QStringLiteral("-c"), script};
        }
        t->start({QStringLiteral("/bin/sh"), arguments, true, {}});
        return t;
    }
    static void type(TerminalWidget *t, const QString &text)
    {
        for (const QChar c : text) {
            QKeyEvent press(QEvent::KeyPress, c == QLatin1Char('\n') ? int(Qt::Key_Return) : 0, Qt::NoModifier, QString(c));
            QApplication::sendEvent(t, &press);
        }
    }

private Q_SLOTS:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QApplication::setQuitOnLastWindowClosed(false);
        qputenv("PS1", "$ ");
        qputenv("HISTFILE", "/dev/null"); // nessuna traccia nella cronologia dell'utente
        // Come un'app avviata dal Finder: la shell deve ricevere comunque UTF-8.
        qunsetenv("LANG");
        qunsetenv("LC_ALL");
        qunsetenv("LC_CTYPE");
    }

    void typeAndRead()
    {
        auto t = newTerminal();
        type(t.get(), QStringLiteral("echo perché $((40+2)); tty >/dev/null && echo tty-ok; stty size\n"));
        QTRY_VERIFY2(t->text().contains(QStringLiteral("perché 42")), qPrintable(t->text()));
        QTRY_VERIFY(t->text().contains(QStringLiteral("tty-ok")));
        const QSize grid = t->gridSize();
        QTRY_VERIFY2(t->text().contains(QStringLiteral("%1 %2").arg(grid.height()).arg(grid.width())), qPrintable(t->text()));
        // Ridimensionata la finestra, la shell vede le nuove misure.
        t->resize(500, 300);
        QTRY_VERIFY(t->gridSize() != grid);
        type(t.get(), QStringLiteral("stty size\n"));
        QTRY_VERIFY(t->text().contains(QStringLiteral("%1 %2").arg(t->gridSize().height()).arg(t->gridSize().width())));
        QVERIFY(!t->grab().isNull());
    }

    /// Il pannello apre la shell dell'utente, e la shell lo sa.
    void userShell()
    {
        const Platform::TerminalCommand command = Platform::terminalCommand();
        QVERIFY(QFileInfo(command.program).isExecutable());
        QCOMPARE(command.program, QFile::decodeName(::getpwuid(::getuid())->pw_shell));
        auto t = newTerminal(QStringLiteral("echo SHELL=$SHELL; sleep 30"));
        QTRY_VERIFY(t->text().contains(QStringLiteral("SHELL=/bin/sh")));
    }

    void utf8()
    {
        auto t = newTerminal(QStringLiteral("locale charmap; locale; sleep 30"));
        QTRY_VERIFY2(t->text().contains(QStringLiteral("UTF-8\n")), qPrintable(t->text()));
    }

    /// Ctrl+C interrompe il comando in corso e non chiude la shell.
    void interrupt()
    {
        auto t = newTerminal();
        type(t.get(), QStringLiteral("echo pronto; sleep 60\n"));
        QTRY_VERIFY(t->text().contains(QStringLiteral("\npronto")));
        QTRY_VERIFY(t->isBusy());
        QKeyEvent override(QEvent::ShortcutOverride, Qt::Key_C, Platform::terminalKeys().control, QStringLiteral("\x03"));
        override.ignore();
        QApplication::sendEvent(t.get(), &override);
        QVERIFY(override.isAccepted());
        QTest::keyClick(t.get(), Qt::Key_C, Platform::terminalKeys().control);
        QTRY_VERIFY(!t->isBusy());
        type(t.get(), QStringLiteral("echo ancora $((1+1))\n"));
        QTRY_VERIFY(t->text().contains(QStringLiteral("ancora 2")));
    }

    void historyAndCopy()
    {
        auto t = newTerminal(QStringLiteral("i=1; while [ $i -le 6000 ]; do echo riga-$i; i=$((i+1)); done; printf '\\033[31mrosso\\033[0m 漢字 fine'; sleep 30"));
        QTRY_VERIFY_WITH_TIMEOUT(t->text().endsWith(QStringLiteral("rosso 漢字 fine")), 20000);
        QVERIFY(t->text().contains(QStringLiteral("riga-5999\nriga-6000")));
        QVERIFY(!t->text().contains(QStringLiteral("riga-10\n"))); // oltre il limite delle righe scorse
        QCOMPARE(t->verticalScrollBar()->value(), t->verticalScrollBar()->maximum());
        QVERIFY(t->verticalScrollBar()->maximum() >= 4000);
        QVERIFY(!t->grab().isNull());

        t->selectAll();
        QVERIFY(t->selectedText().endsWith(QStringLiteral("fine")));
        t->copy();
        QCOMPARE(QApplication::clipboard()->text(), t->selectedText());
        // Senza selezione gli appunti restano com'erano.
        QTest::mouseClick(t->viewport(), Qt::LeftButton);
        QVERIFY(t->selectedText().isEmpty());
        QApplication::clipboard()->setText(QStringLiteral("resta"));
        t->copy();
        QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("resta"));
    }

    /// Il testo incollato non può contenere tasti di controllo nascosti.
    void pasteIsCleaned()
    {
        auto t = newTerminal(QStringLiteral("printf '\\033[?2004h'; echo pronto; cat -v"));
        QTRY_VERIFY(t->text().contains(QStringLiteral("pronto")));
        QApplication::clipboard()->setText(QStringLiteral("uno\x1b[201~due"));
        t->paste();
        type(t.get(), QStringLiteral("\n"));
        QTRY_VERIFY2(t->text().contains(QStringLiteral("^[[200~uno[201~due^[[201~")), qPrintable(t->text()));
    }

    /// La scorciatoia del pannello non è già usata dall'editor SQL.
    void shortcutIsFree()
    {
        Ui::MainWindow window(new Ui::ConnectionManager(qApp, new Core::MemorySecretStore));
        const QKeySequence key = window.actionCollection()->action(QStringLiteral("console"))->shortcut();
        QVERIFY(!key.isEmpty());
        std::unique_ptr<KTextEditor::Document> document(KTextEditor::Editor::instance()->createDocument(nullptr));
        QList<QAction *> actions = document->createView(nullptr)->actionCollection()->actions();
        for (QAction *action : window.actionCollection()->actions()) {
            if (action->objectName() != QLatin1String("console")) {
                actions.append(action);
            }
        }
        for (const QAction *action : std::as_const(actions)) {
            QVERIFY2(!action->shortcuts().contains(key), qPrintable(action->objectName()));
        }
    }

    void startError()
    {
        TerminalWidget t;
        QVERIFY(!t.start({QStringLiteral("/non/esiste"), {}, true, {}}));
        QVERIFY(!t.text().isEmpty());
    }

    /// Voce di menu, uscita dalla shell e chiusura con un comando in corso.
    void mainWindow()
    {
        auto *manager = new Ui::ConnectionManager(qApp, new Core::MemorySecretStore);
        Ui::MainWindow window(manager);
        window.setAttribute(Qt::WA_DeleteOnClose, false);
        window.show();
        auto *console = window.findChild<Ui::ConsolePanel *>();
        QAction *action = window.actionCollection()->action(QStringLiteral("console"));
        QVERIFY(console && action);
        QVERIFY(!window.actionCollection()->action(QStringLiteral("history_log")));
        QVERIFY(!console->isVisible());
        console->setCommand({QStringLiteral("/bin/sh"), {}, true, {}});
        action->trigger();
        QVERIFY(console->isVisible());
        QPointer<TerminalWidget> terminal = console->terminal();
        QVERIFY(terminal);
        QVERIFY(terminal->gridSize().width() > 20);

        // Nascosta, la shell resta la stessa; uscendo si chiude il pannello.
        action->trigger();
        QVERIFY(!console->isVisible());
        action->trigger();
        QCOMPARE(console->terminal(), terminal.data());
        type(terminal, QStringLiteral("exit\n"));
        QTRY_VERIFY_WITH_TIMEOUT(!console->isVisible(), 15000);
        QVERIFY(!action->isChecked());
        QTRY_VERIFY(!terminal);

        // Con un comando in corso la chiusura chiede conferma.
        action->trigger();
        terminal = console->terminal();
        type(terminal, QStringLiteral("echo pron''to; sleep 60\n"));
        QTRY_VERIFY_WITH_TIMEOUT(terminal->text().contains(QStringLiteral("pronto")), 15000);
        QTRY_VERIFY(terminal->isBusy());
        bool asked = false;
        QTimer::singleShot(200, qApp, [&asked] {
            if (auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget())) {
                asked = true;
                dialog->reject();
            }
        });
        QVERIFY(!window.close());
        QVERIFY(asked);
        QTest::keyClick(terminal.data(), Qt::Key_C, Platform::terminalKeys().control);
        QTRY_VERIFY(!terminal->isBusy());
        QVERIFY(window.close());
    }
};

QTEST_MAIN(ConsoleTest)
#include "consoletest.moc"
