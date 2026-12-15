// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only
//
// Test della scheda Query su un file SQLite temporaneo: esecuzione di script,
// risultati multipli, errori, istruzione corrente e selezione, EXPLAIN,
// interruzione, limite di righe, connessione dedicata, formattazione,
// completamento e cronologia. Configurazione e dati in modalità test.

#include "core/connection/secretstore.h"
#include "core/driver/connection.h"
#include "core/sql/queryhistory.h"
#include "core/sql/sqlscript.h"
#include "ui/connection/connectionmanager.h"
#include "ui/data/tabledatamodel.h"
#include "ui/query/queryview.h"
#include "ui/query/sqlcompletionmodel.h"

#include <KConfigGroup>
#include <KLocalizedString>
#include <KSharedConfig>
#include <KTextEditor/Document>
#include <KActionCollection>
#include <KTextEditor/View>

#include <QAction>
#include <QApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QPushButton>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTreeView>
#include <QTest>
#include <QTimer>

using namespace SQLNav;
using namespace SQLNav::Core;
using Ui::ConnectionManager;
using Ui::QueryView;
using Ui::SqlCompletionModel;

class QueryViewTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir m_dir;
    ConnectionManager *m_manager = nullptr;
    QUuid m_id;

    QString dbFile() const
    {
        return m_dir.filePath(QStringLiteral("query.sqlite"));
    }

    std::unique_ptr<QueryView> newView()
    {
        return std::make_unique<QueryView>(m_manager, m_id, QStringLiteral("main"));
    }

    /// Esegue con l'azione indicata e attende la fine.
    static bool runAndWait(QueryView *view, void (QueryView::*run)())
    {
        QSignalSpy finished(view, &QueryView::executionFinished);
        (view->*run)();
        return finished.wait(10000);
    }

    static QAction *action(QueryView *view, const char *name)
    {
        return view->findChild<QAction *>(QString::fromLatin1(name));
    }

private Q_SLOTS:
    void initTestCase()
    {
        QVERIFY(m_dir.isValid());
        QStandardPaths::setTestModeEnabled(true);
        KLocalizedString::setLanguages({QStringLiteral("en_US")});
        KConfigGroup query = KSharedConfig::openConfig()->group(QStringLiteral("Query"));
        query.writeEntry("MaxRows", 100000);
        query.writeEntry("ContinueOnError", false);
        QueryHistory(QueryHistory::defaultPath()).clear();

        auto c = createConnection(Engine::SQLite);
        ConnectParams p;
        p.engine = Engine::SQLite;
        p.sqliteFile = dbFile();
        p.sqliteCreate = true;
        DbError e;
        QVERIFY2(c->open(p, &e), qPrintable(e.message));
        QVERIFY2(c->execute(QStringLiteral("CREATE TABLE clienti (id INTEGER PRIMARY KEY, nome TEXT NOT NULL, citta TEXT);"
                                           "WITH RECURSIVE n(x) AS (SELECT 1 UNION ALL SELECT x + 1 FROM n WHERE x < 1234) "
                                           "INSERT INTO clienti SELECT x, 'cliente ' || x, NULL FROM n;"),
                            nullptr,
                            &e),
                 qPrintable(e.message));
        c->close();

        ConnectionProfile profile;
        profile.name = QStringLiteral("query");
        profile.engine = Engine::SQLite;
        profile.sqliteFile = dbFile();
        m_id = profile.id;
        m_manager = new ConnectionManager(this, new MemorySecretStore);
        QString error;
        QVERIFY2(m_manager->saveProfile(profile, {}, &error), qPrintable(error));
        m_manager->open(m_id, nullptr);
        QTRY_COMPARE_WITH_TIMEOUT(m_manager->info(m_id).state, ConnectionManager::State::Open, 5000);
    }

    void scriptWithResultsAndMessages()
    {
        auto view = newView();
        view->setText(QStringLiteral("CREATE TABLE q (id INTEGER PRIMARY KEY, v TEXT);\n"
                                     "INSERT INTO q VALUES (1, 'a'), (2, 'b'), (3, 'c');\n"
                                     "SELECT * FROM q ORDER BY id;\n"
                                     "UPDATE q SET v = 'z' WHERE id <= 2;\n"
                                     "SELECT count(*) AS n FROM q WHERE v = 'z';\n"
                                     "DROP TABLE q;"));
        QVERIFY(view->isModified());
        QVERIFY(view->title().contains(QLatin1Char('*')));
        QVERIFY(runAndWait(view.get(), &QueryView::runAll));
        QCOMPARE(view->resultCount(), 2);
        QCOMPARE(view->resultModel(0)->rowCount(), 3);
        QCOMPARE(view->resultModel(0)->columns().at(1).name, QStringLiteral("v"));
        QCOMPARE(view->resultModel(1)->value(0, 0).toLongLong(), 2);
        const QString messages = view->messagesText();
        QVERIFY2(messages.contains(QLatin1String("Affected rows: 3")), qPrintable(messages));
        QVERIFY2(messages.contains(QLatin1String("Affected rows: 2")), qPrintable(messages));
        QVERIFY(messages.contains(QLatin1String("OK, 3 records")));
        QVERIFY(view->statusText().contains(QLatin1String("6 statements")));
        // Le istruzioni finiscono nella cronologia.
        const auto history = QueryHistory(QueryHistory::defaultPath()).load();
        QVERIFY(history.size() >= 6);
        QCOMPARE(history.first().sql, QStringLiteral("DROP TABLE q"));
        QCOMPARE(history.first().connection, QStringLiteral("query"));
    }

    void errorStopsUnlessContinue()
    {
        auto view = newView();
        view->setText(QStringLiteral("SELECT 1; SELECT * FROM non_esiste; SELECT 2;"));
        QVERIFY(runAndWait(view.get(), &QueryView::runAll));
        QCOMPARE(view->resultCount(), 1);
        QVERIFY(view->messagesText().contains(QLatin1String("no such table")));
        QVERIFY(view->statusText().contains(QLatin1String("with errors")));

        action(view.get(), "continue_on_error")->setChecked(true);
        QVERIFY(runAndWait(view.get(), &QueryView::runAll));
        QCOMPARE(view->resultCount(), 2);
        action(view.get(), "continue_on_error")->setChecked(false);
    }

    void currentStatementAndSelection()
    {
        auto view = newView();
        view->setText(QStringLiteral("SELECT 1 AS a;\nSELECT 2 AS b;\nSELECT 3 AS c;"));
        view->editor()->setCursorPosition(KTextEditor::Cursor(1, 3));
        QVERIFY(runAndWait(view.get(), &QueryView::runCurrent));
        QCOMPARE(view->resultCount(), 1);
        QCOMPARE(view->resultModel(0)->columns().at(0).name, QStringLiteral("b"));

        QVERIFY(!action(view.get(), "run_selected")->isEnabled());
        view->editor()->setSelection(KTextEditor::Range(1, 0, 2, 14));
        QVERIFY(action(view.get(), "run_selected")->isEnabled());
        QVERIFY(runAndWait(view.get(), &QueryView::runSelected));
        QCOMPARE(view->resultCount(), 2);
        QCOMPARE(view->resultModel(1)->columns().at(0).name, QStringLiteral("c"));
    }

    void explainPlan()
    {
        auto view = newView();
        view->setText(QStringLiteral("SELECT * FROM clienti WHERE id = 5"));
        QVERIFY(runAndWait(view.get(), &QueryView::explain));
        QCOMPARE(view->resultCount(), 1);
        QVERIFY(view->resultModel(0)->rowCount() >= 1);
        QVERIFY(view->messagesText().startsWith(QLatin1String("EXPLAIN QUERY PLAN")));
    }

    void stopLongQuery()
    {
        auto view = newView();
        view->setText(QStringLiteral("WITH RECURSIVE n(x) AS (SELECT 1 UNION ALL SELECT x + 1 FROM n) SELECT count(*) FROM n;"));
        QSignalSpy finished(view.get(), &QueryView::executionFinished);
        view->runAll();
        QVERIFY(view->isRunning());
        QVERIFY(action(view.get(), "stop")->isEnabled());
        QTest::qWait(300);
        view->stop();
        QVERIFY(finished.wait(5000));
        QVERIFY(!view->isRunning());
        QVERIFY2(view->messagesText().contains(QLatin1String("interrupt")), qPrintable(view->messagesText()));
    }

    void rowLimit()
    {
        KConfigGroup query = KSharedConfig::openConfig()->group(QStringLiteral("Query"));
        query.writeEntry("MaxRows", 100);
        auto view = newView();
        view->setText(QStringLiteral("SELECT * FROM clienti"));
        QVERIFY(runAndWait(view.get(), &QueryView::runAll));
        QCOMPARE(view->resultModel(0)->rowCount(), 100);
        QVERIFY(view->messagesText().contains(QLatin1String("Only the first 100 records")));
        query.writeEntry("MaxRows", 100000);
    }

    void dedicatedConnectionPerTab()
    {
        auto a = newView();
        auto b = newView();
        a->setText(QStringLiteral("CREATE TEMP TABLE solo_a (x INTEGER); INSERT INTO solo_a VALUES (7);"));
        QVERIFY(runAndWait(a.get(), &QueryView::runAll));
        // La stessa scheda ritrova la tabella temporanea (connessione persistente)…
        a->setText(QStringLiteral("SELECT x FROM solo_a"));
        QVERIFY(runAndWait(a.get(), &QueryView::runAll));
        QCOMPARE(a->resultModel(0)->value(0, 0).toLongLong(), 7);
        // …un'altra scheda no.
        b->setText(QStringLiteral("SELECT x FROM solo_a"));
        QVERIFY(runAndWait(b.get(), &QueryView::runAll));
        QCOMPARE(b->resultCount(), 0);
        QVERIFY(b->messagesText().contains(QLatin1String("no such table")));
    }

    void formatAndMinify()
    {
        auto view = newView();
        const QString sql = QStringLiteral("select id, nome from clienti where id > 1 and nome like 'c%' order by id");
        view->setText(sql);
        view->formatSql();
        QCOMPARE(view->document()->text(), Core::formatSql(sql, Engine::SQLite));
        QVERIFY(view->document()->text().contains(QLatin1String("\nWHERE id > 1\n    AND")));
        view->minifySql();
        QCOMPARE(view->document()->text().toLower(), Core::minifySql(sql, Engine::SQLite) + QLatin1Char(';'));
        // Una sola annullabile per operazione.
        view->editor()->actionCollection()->action(QStringLiteral("edit_undo"))->trigger();
        QCOMPARE(view->document()->text(), Core::formatSql(sql, Engine::SQLite));
    }

    void completion()
    {
        auto view = newView();
        SqlCompletionModel *model = view->completionModel();
        // Gli oggetti arrivano dal catalogo della connessione.
        QTRY_VERIFY_WITH_TIMEOUT(
            [&] {
                const auto items = model->itemsFor(QStringLiteral("SELECT * FROM "), QString());
                return std::any_of(items.cbegin(), items.cend(), [](const SqlCompletionModel::Item &i) {
                    return i.name == QLatin1String("clienti") && i.kind == SqlCompletionModel::Item::Kind::Table;
                });
            }(),
            5000);
        const QString stmt = QStringLiteral("SELECT c. FROM clienti AS c JOIN altro x ON 1");
        const auto tables = model->referencedTables(stmt);
        QCOMPARE(tables.value(QStringLiteral("c")), QStringLiteral("clienti"));
        QVERIFY(!tables.contains(QStringLiteral("x"))); // "altro" non è un oggetto noto

        // Dopo "c." solo le colonne della tabella (lette in background).
        view->setText(stmt);
        view->editor()->setCursorPosition(KTextEditor::Cursor(0, 9));
        QSignalSpy needed(model, &SqlCompletionModel::columnsNeeded);
        model->completionInvoked(view->editor(), KTextEditor::Range(0, 9, 0, 9), KTextEditor::CodeCompletionModel::UserInvocation);
        QCOMPARE(needed.size(), 1);
        QCOMPARE(needed.first().first().toStringList(), QStringList{QStringLiteral("clienti")});
        QCOMPARE(model->rowCount(), 0); // colonne non ancora lette
        QTRY_VERIFY_WITH_TIMEOUT(model->hasColumns(QStringLiteral("clienti")), 5000);
        const auto items = model->itemsFor(QStringLiteral("SELECT c."), stmt);
        QStringList names;
        for (const auto &i : items) {
            QCOMPARE(i.kind, SqlCompletionModel::Item::Kind::Column);
            names << i.name;
        }
        QCOMPARE(names, (QStringList{QStringLiteral("id"), QStringLiteral("nome"), QStringLiteral("citta")}));
        model->completionInvoked(view->editor(), KTextEditor::Range(0, 9, 0, 9), KTextEditor::CodeCompletionModel::UserInvocation);
        QCOMPARE(model->rowCount(), 3);
        QCOMPARE(model->data(model->index(0, KTextEditor::CodeCompletionModel::Name), Qt::DisplayRole).toString(), QStringLiteral("id"));
        // Popup reale dell'editor: mostra le tre colonne.
        view->show();
        view->activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(view.get()));
        view->editor()->setFocus();
        QApplication::processEvents();
        view->editor()->startCompletion(KTextEditor::Range(0, 9, 0, 9), model);
        QTRY_VERIFY(view->editor()->isCompletionActive());
        QTreeView *popup = nullptr;
        // Il popup è la vista ad albero dentro il widget di completamento di Kate.
        for (QWidget *w : QApplication::allWidgets()) {
            auto *tree = qobject_cast<QTreeView *>(w);
            if (tree && tree->isVisible() && tree->parentWidget()
                && QString::fromLatin1(tree->parentWidget()->metaObject()->className()).contains(QLatin1String("Completion"))) {
                popup = tree;
            }
        }
        QVERIFY(popup);
        int rows = 0;
        for (int g = 0; g < popup->model()->rowCount(); ++g) {
            const QModelIndex group = popup->model()->index(g, 0);
            rows += popup->model()->hasChildren(group) ? popup->model()->rowCount(group) : 1;
        }
        QCOMPARE(rows, 3);
        // Il riquadro del popup mostra davvero le righe (non solo la prima).
        QTRY_VERIFY(popup->parentWidget()->height() >= 3 * popup->visualRect(popup->model()->index(0, 0)).height());
        view->editor()->abortCompletion();
        view->document()->setModified(false);
        // Senza qualificatore: colonne delle tabelle citate, tabelle, funzioni, parole chiave.
        const auto all = model->itemsFor(QStringLiteral("SELECT "), QStringLiteral("SELECT FROM clienti"));
        QVERIFY(all.first().kind == SqlCompletionModel::Item::Kind::Column);
        QVERIFY(std::any_of(all.cbegin(), all.cend(), [](const auto &i) {
            return i.name == QLatin1String("COALESCE");
        }));
    }

    /// macOS: ⌘⌫ cancella fino a inizio riga; altrove l'azione non esiste.
    void deleteToLineStart()
    {
        auto view = newView();
        auto *erase = view->editor()->findChild<QAction *>(QStringLiteral("delete_to_line_start"));
#ifdef Q_OS_MACOS
        QVERIFY(erase);
        view->show();
        view->activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(view.get()));
        view->editor()->setFocus();
        QTRY_VERIFY(QApplication::focusWidget());
        const auto press = [] {
            QTest::keyClick(QApplication::focusWidget(), Qt::Key_Backspace, Qt::ControlModifier);
        };

        view->setText(QStringLiteral("SELECT 1;\nSELECT 2;"));
        view->editor()->setCursorPosition(KTextEditor::Cursor(1, 7));
        press();
        QCOMPARE(view->document()->text(), QStringLiteral("SELECT 1;\n2;"));
        press(); // a inizio riga: unisce alla precedente
        QCOMPARE(view->document()->text(), QStringLiteral("SELECT 1;2;"));
        auto *undo = view->editor()->actionCollection()->action(QStringLiteral("edit_undo"));
        QVERIFY(undo);
        undo->trigger();
        QCOMPARE(view->document()->text(), QStringLiteral("SELECT 1;\n2;"));

        // Con una selezione toglie solo quella; a inizio documento non fa nulla.
        view->setText(QStringLiteral("SELECT abc"));
        view->editor()->setSelection(KTextEditor::Range(0, 7, 0, 9));
        press();
        QCOMPARE(view->document()->text(), QStringLiteral("SELECT c"));
        view->editor()->setCursorPosition(KTextEditor::Cursor(0, 0));
        press();
        QCOMPARE(view->document()->text(), QStringLiteral("SELECT c"));
        view->document()->setModified(false);
#else
        QVERIFY(!erase);
#endif
    }

    /// Transazione aperta: chiudere chiede conferma, con Annulla predefinito.
    void openTransactionAsksBeforeClosing()
    {
        auto view = newView();
        int asked = 0;
        bool cancelIsDefault = false;
        const auto answer = [&](bool accept) {
            QTimer::singleShot(200, qApp, [&, accept] {
                auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
                if (!dialog) {
                    return;
                }
                ++asked;
                auto *box = dialog->findChild<QDialogButtonBox *>();
                for (auto *button : box ? box->findChildren<QPushButton *>() : QList<QPushButton *>()) {
                    if (button->isDefault()) {
                        // KMessageBox mostra Annulla con il ruolo "No".
                        cancelIsDefault = box->buttonRole(button) == QDialogButtonBox::NoRole;
                    }
                }
                dialog->done(accept ? int(QDialogButtonBox::Yes) : int(QDialogButtonBox::No));
            });
        };
        view->setText(QStringLiteral("BEGIN; SELECT 1;"));
        QVERIFY(!view->hasOpenTransaction());
        QVERIFY(runAndWait(view.get(), &QueryView::runAll));
        QVERIFY(view->hasOpenTransaction());
        answer(false);
        QVERIFY(!view->confirmClose());
        QCOMPARE(asked, 1);
        QVERIFY(cancelIsDefault);
        QVERIFY(view->isModified()); // il testo resta da salvare
        answer(true);
        QVERIFY(view->confirmTransactionLoss());
        QCOMPARE(asked, 2);

        view->setText(QStringLiteral("ROLLBACK;"));
        QVERIFY(runAndWait(view.get(), &QueryView::runAll));
        QVERIFY(!view->hasOpenTransaction());
        view->document()->setModified(false);
        QVERIFY(view->confirmClose());
        QCOMPARE(asked, 2);

        // Chiusa la connessione non c'è più nulla da perdere.
        view->setText(QStringLiteral("BEGIN;"));
        QVERIFY(runAndWait(view.get(), &QueryView::runAll));
        QVERIFY(view->hasOpenTransaction());
        m_manager->close(m_id);
        QVERIFY(!view->hasOpenTransaction());
        view->document()->setModified(false);
        m_manager->open(m_id, nullptr);
        QTRY_COMPARE_WITH_TIMEOUT(m_manager->info(m_id).state, ConnectionManager::State::Open, 5000);
    }

    void closedConnection()
    {
        auto view = newView();
        view->setText(QStringLiteral("SELECT 1"));
        m_manager->close(m_id);
        QTRY_VERIFY(!action(view.get(), "run")->isEnabled());
        view->runAll(); // non parte: nessuna attesa
        QVERIFY(!view->isRunning());
        m_manager->open(m_id, nullptr);
        QTRY_COMPARE_WITH_TIMEOUT(m_manager->info(m_id).state, ConnectionManager::State::Open, 5000);
        QTRY_VERIFY(action(view.get(), "run")->isEnabled());
        QVERIFY(runAndWait(view.get(), &QueryView::runAll));
        QCOMPARE(view->resultCount(), 1);
        view->document()->setModified(false);
    }
};

QTEST_MAIN(QueryViewTest)
#include "queryviewtest.moc"
