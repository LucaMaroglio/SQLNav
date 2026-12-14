// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only
//
// Test della griglia dati: modello delle modifiche e scheda DataView completa
// su un file SQLite temporaneo (caricamento, pagine, filtro, modifiche
// applicate, chiave rowid, viste in sola lettura). Configurazione temporanea.

#include "core/connection/secretstore.h"
#include "core/driver/connection.h"
#include "ui/connection/connectionmanager.h"
#include "ui/data/dataview.h"
#include "ui/data/filterpanel.h"
#include "ui/data/tabledatamodel.h"
#include "ui/mainwindow/editmenu.h"

#include <KConfigGroup>
#include <KMessageWidget>
#include <KSharedConfig>

#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QLineEdit>
#include <QLocale>
#include <QStandardPaths>
#include <QTableView>
#include <QTemporaryDir>
#include <QTest>

using namespace SQLNav;
using namespace SQLNav::Core;
using Ui::ConnectionManager;
using Ui::DataView;
using Ui::GridColumn;
using Ui::TableDataModel;

namespace
{
constexpr int kRows = 1234;

TableDataModel *modelOf(DataView *view)
{
    return qobject_cast<TableDataModel *>(view->findChild<QTableView *>()->model());
}

QAction *action(DataView *view, const char *name)
{
    return view->findChild<QAction *>(QString::fromLatin1(name));
}

int column(TableDataModel *model, const QString &name)
{
    for (int i = 0; i < model->columns().size(); ++i) {
        if (model->columns().at(i).name == name) {
            return i;
        }
    }
    return -1;
}

} // namespace

class DataGridTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir m_dir;
    ConnectionManager *m_manager = nullptr;
    QUuid m_id;

    QString dbFile() const
    {
        return m_dir.filePath(QStringLiteral("griglia.sqlite"));
    }

    static ObjectRef ref(const QString &name, ObjectKind kind = ObjectKind::Table)
    {
        ObjectRef r;
        r.database = QStringLiteral("main");
        r.kind = kind;
        r.name = name;
        return r;
    }

    /// Valore letto direttamente dal file (connessione separata).
    QVariant query(const QString &sql)
    {
        auto c = createConnection(Engine::SQLite);
        ConnectParams p;
        p.engine = Engine::SQLite;
        p.sqliteFile = dbFile();
        DbError e;
        QueryResult r;
        if (!c->open(p, &e) || !c->execute(sql, &r, &e)) {
            qWarning("%s", qPrintable(e.message));
            return {};
        }
        return r.rows.isEmpty() ? QVariant() : r.rows.first().value(0);
    }

    /// Attende la fine del caricamento (Aggiorna di nuovo attivo).
    static bool waitLoaded(DataView *view)
    {
        QAction *refresh = action(view, "refresh");
        QTest::qWait(50);
        return QTest::qWaitFor(
            [refresh] {
                return refresh->isEnabled();
            },
            10000);
    }

private Q_SLOTS:
    void initTestCase()
    {
        QVERIFY(m_dir.isValid());
        QStandardPaths::setTestModeEnabled(true);
        KConfigGroup records = KSharedConfig::openConfig()->group(QStringLiteral("Records"));
        records.writeEntry("PageSize", 1000);
        records.writeEntry("PreviewSql", false);

        auto c = createConnection(Engine::SQLite);
        ConnectParams p;
        p.engine = Engine::SQLite;
        p.sqliteFile = dbFile();
        p.sqliteCreate = true;
        DbError e;
        QVERIFY2(c->open(p, &e), qPrintable(e.message));
        QVERIFY2(c->execute(QStringLiteral("CREATE TABLE t (id INTEGER PRIMARY KEY, nome TEXT NOT NULL, dati BLOB);"
                                           "WITH RECURSIVE n(x) AS (SELECT 1 UNION ALL SELECT x + 1 FROM n WHERE x < %1) "
                                           "INSERT INTO t SELECT x, 'riga ' || x, NULL FROM n;"
                                           "CREATE TABLE nk (a TEXT, b INTEGER); INSERT INTO nk VALUES ('x', 1), ('x', 1);"
                                           "CREATE VIEW v AS SELECT id, nome FROM t;")
                                .arg(kRows),
                            nullptr,
                            &e),
                 qPrintable(e.message));
        c->close();

        ConnectionProfile profile;
        profile.name = QStringLiteral("griglia");
        profile.engine = Engine::SQLite;
        profile.sqliteFile = dbFile();
        m_id = profile.id;
        m_manager = new ConnectionManager(this, new MemorySecretStore);
        QString error;
        QVERIFY2(m_manager->saveProfile(profile, {}, &error), qPrintable(error));
        m_manager->open(m_id, nullptr);
        QTRY_COMPARE_WITH_TIMEOUT(m_manager->info(m_id).state, ConnectionManager::State::Open, 5000);
    }

    // --- Modello -----------------------------------------------------------------

    void modelEdits()
    {
        TableDataModel model;
        GridColumn id{QStringLiteral("id"), QStringLiteral("INTEGER"), false, true, false, true, {}, {}};
        GridColumn nome{QStringLiteral("nome"), QStringLiteral("TEXT"), true, false, false, false, {}, {}};
        GridColumn dati{QStringLiteral("dati"), QStringLiteral("BLOB"), true, false, true, false, {}, {}};
        model.setColumns({id, nome, dati}, false);
        model.setKeyColumns({0});
        model.setEditable(true, true);
        model.appendRows({{qint64(1), QStringLiteral("a"), QVariant()}, {qint64(2), QVariant(), QVariant()}, {qint64(3), QStringLiteral("c"), QVariant()}});
        QCOMPARE(model.rowCount(), 3);
        QVERIFY(!model.hasChanges());

        // EditRole sempre testo (niente spin box limitati a int).
        QCOMPARE(model.data(model.index(0, 0), Qt::EditRole).typeId(), QMetaType::QString);
        // I binari non si modificano in linea.
        QVERIFY(!(model.flags(model.index(0, 2)) & Qt::ItemIsEditable));
        QVERIFY(model.flags(model.index(0, 1)) & Qt::ItemIsEditable);

        // Cella NULL lasciata vuota nell'editor in linea: resta NULL.
        QVERIFY(!model.setData(model.index(1, 1), QString()));
        QCOMPARE(model.rowState(1), TableDataModel::RowState::Clean);

        // Modifica e ritorno al valore originale.
        QVERIFY(model.setData(model.index(0, 1), QStringLiteral("b")));
        QCOMPARE(model.rowState(0), TableDataModel::RowState::Modified);
        QVERIFY(model.setData(model.index(0, 1), QStringLiteral("a")));
        QCOMPARE(model.rowState(0), TableDataModel::RowState::Clean);

        QVERIFY(model.setValue(0, 1, QStringLiteral("b")));
        QVERIFY(model.setValue(0, 2, QByteArray("\x01\x02", 2)));
        model.toggleDelete({2});
        QCOMPARE(model.rowState(2), TableDataModel::RowState::Deleted);
        QVERIFY(!model.isCellEditable(2, 1));
        const int added = model.addRow();
        QCOMPARE(added, 3);
        QVERIFY(model.setValue(added, 1, QStringLiteral("nuova")));
        QCOMPARE(model.changedRowCount(), 3);

        const QList<RowEdit> edits = model.edits();
        QCOMPARE(edits.size(), 3);
        QCOMPARE(edits.at(0).kind, RowEdit::Kind::Update);
        QCOMPARE(edits.at(0).key, QVariantList{qint64(1)});
        QCOMPARE(edits.at(0).values.size(), 2);
        QCOMPARE(edits.at(1).kind, RowEdit::Kind::Delete);
        QCOMPARE(edits.at(1).key, QVariantList{qint64(3)});
        QCOMPARE(edits.at(2).kind, RowEdit::Kind::Insert);
        QCOMPARE(edits.at(2).values.size(), 1); // solo le colonne impostate

        // Nuove righe caricate dopo: restano sopra la riga nuova.
        model.appendRows({{qint64(4), QStringLiteral("d"), QVariant()}});
        QCOMPARE(model.rowState(4), TableDataModel::RowState::Inserted);

        // Ripristino della riga eliminata, rimozione della riga nuova.
        model.toggleDelete({2});
        QCOMPARE(model.rowState(2), TableDataModel::RowState::Clean);
        model.toggleDelete({4});
        QCOMPARE(model.rowCount(), 4);

        model.revertAll();
        QVERIFY(!model.hasChanges());
        QCOMPARE(model.value(0, 1).toString(), QStringLiteral("a"));
        QVERIFY(model.value(0, 2).isNull());

        // Senza chiave: niente modifiche, solo inserimenti.
        model.setEditable(false, true);
        QVERIFY(!model.setValue(0, 1, QStringLiteral("z")));
        QVERIFY(model.addRow() >= 0);
    }

    void displayText()
    {
        QCOMPARE(TableDataModel::displayText(QVariant(), false), QStringLiteral("(NULL)"));
        QCOMPARE(TableDataModel::displayText(QStringLiteral("a\nb"), false), QStringLiteral("a↵b"));
        QCOMPARE(TableDataModel::imageFormat(QByteArray("\x89PNG\r\n\x1a\n", 8)), QStringLiteral("PNG"));
        QVERIFY(TableDataModel::imageFormat(QByteArray("testo")).isEmpty());
        QVERIFY(TableDataModel::displayText(QByteArray("\x89PNG\r\n\x1a\n", 8), true).contains(QLatin1String("PNG")));
    }

    // --- Scheda DataView su SQLite --------------------------------------------------

    void pagingAndFilter()
    {
        DataView view(m_manager, m_id, ref(QStringLiteral("t")));
        view.reload();
        QVERIFY(waitLoaded(&view));
        TableDataModel *model = modelOf(&view);
        QCOMPARE(model->rowCount(), 1000);
        QCOMPARE(model->columnCount(), 3);
        QVERIFY(model->canUpdate());
        QVERIFY(model->columns().at(2).binary);

        action(&view, "next_page")->trigger();
        QVERIFY(waitLoaded(&view));
        QCOMPARE(model->rowCount(), kRows - 1000);
        QCOMPARE(model->value(0, 0).toLongLong(), qint64(1001));
        QVERIFY(!action(&view, "next_page")->isEnabled());
        // Il numero segue la localizzazione (1234 in italiano, 1,234 in inglese).
        QVERIFY(view.statusText().contains(QLocale().toString(kRows)));

        action(&view, "first_page")->trigger();
        QVERIFY(waitLoaded(&view));
        action(&view, "last_page")->trigger();
        QVERIFY(waitLoaded(&view));
        QCOMPARE(model->value(0, 0).toLongLong(), qint64(1001));

        // Filtro: nomi che finiscono per 7 (7, 17, …, 1227).
        auto *panel = view.findChild<Ui::FilterPanel *>();
        Filter filter;
        filter.conditions = {{true, QStringLiteral("nome"), FilterOperator::EndsWith, QStringLiteral("7"), {}}};
        panel->setFilter(filter);
        Q_EMIT panel->applyRequested();
        QVERIFY(waitLoaded(&view));
        QCOMPARE(model->rowCount(), 123);
        QCOMPARE(model->value(0, 1).toString(), QStringLiteral("riga 7"));
        QVERIFY(view.findChild<QLineEdit *>(QStringLiteral("sql"))->text().contains(QLatin1String("LIKE '%7'")));
    }

    void editAndApply()
    {
        DataView view(m_manager, m_id, ref(QStringLiteral("t")));
        view.reload();
        QVERIFY(waitLoaded(&view));
        TableDataModel *model = modelOf(&view);
        const int nome = column(model, QStringLiteral("nome"));
        const int dati = column(model, QStringLiteral("dati"));
        QVERIFY(model->setValue(0, nome, QStringLiteral("cambiata l'apostrofo")));
        QVERIFY(model->setValue(0, dati, QByteArray("\x00\xff", 2)));
        model->toggleDelete({1});
        const int row = model->addRow();
        QVERIFY(model->setValue(row, column(model, QStringLiteral("id")), QStringLiteral("5000")));
        QVERIFY(model->setValue(row, nome, QStringLiteral("nuova")));
        QVERIFY(view.hasChanges());
        QVERIFY(view.title().startsWith(QLatin1String("* ")));

        action(&view, "apply")->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(!view.hasChanges(), 5000);
        QVERIFY(waitLoaded(&view));
        QCOMPARE(query(QStringLiteral("SELECT nome FROM t WHERE id = 1")).toString(), QStringLiteral("cambiata l'apostrofo"));
        QCOMPARE(query(QStringLiteral("SELECT hex(dati) FROM t WHERE id = 1")).toString(), QStringLiteral("00FF"));
        QCOMPARE(query(QStringLiteral("SELECT count(*) FROM t WHERE id = 2")).toInt(), 0);
        QCOMPARE(query(QStringLiteral("SELECT nome FROM t WHERE id = 5000")).toString(), QStringLiteral("nuova"));
        // La pagina riletta mostra i valori salvati.
        QCOMPARE(model->value(0, nome).toString(), QStringLiteral("cambiata l'apostrofo"));
    }

    void applyFailureKeepsChanges()
    {
        DataView view(m_manager, m_id, ref(QStringLiteral("t")));
        view.reload();
        QVERIFY(waitLoaded(&view));
        TableDataModel *model = modelOf(&view);
        const int nome = column(model, QStringLiteral("nome"));
        QVERIFY(model->setValue(2, nome, QStringLiteral("non deve restare")));
        QVERIFY(model->setValue(3, nome, QVariant())); // NOT NULL: fallisce
        action(&view, "apply")->trigger();
        auto *message = view.findChild<KMessageWidget *>();
        QTRY_VERIFY_WITH_TIMEOUT(!message->isHidden() && message->messageType() == KMessageWidget::Error, 5000);
        QVERIFY(message->text().contains(QLatin1String("NOT NULL")));
        QVERIFY(message->text().contains(QLatin1String("UPDATE")));
        QVERIFY(view.hasChanges());
        QCOMPARE(model->changedRowCount(), 2);
        QCOMPARE(query(QStringLiteral("SELECT nome FROM t WHERE id = 3")).toString(), QStringLiteral("riga 3"));
        action(&view, "revert")->trigger();
        QVERIFY(!view.hasChanges());
    }

    void noKeyUsesRowid()
    {
        DataView view(m_manager, m_id, ref(QStringLiteral("nk")));
        view.reload();
        QVERIFY(waitLoaded(&view));
        TableDataModel *model = modelOf(&view);
        QCOMPARE(model->rowCount(), 2);
        QCOMPARE(model->columnCount(), 2); // rowid nascosto
        QVERIFY(model->canUpdate());
        QVERIFY(model->setValue(1, 0, QStringLiteral("z")));
        action(&view, "apply")->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(!view.hasChanges(), 5000);
        QCOMPARE(query(QStringLiteral("SELECT group_concat(a, '') FROM nk")).toString(), QStringLiteral("xz"));
    }

    void viewIsReadOnly()
    {
        DataView view(m_manager, m_id, ref(QStringLiteral("v"), ObjectKind::View));
        view.reload();
        QVERIFY(waitLoaded(&view));
        TableDataModel *model = modelOf(&view);
        QVERIFY(model->rowCount() > 0);
        QVERIFY(!model->canUpdate());
        QVERIFY(!model->canInsert());
        QVERIFY(!(model->flags(model->index(0, 1)) & Qt::ItemIsEditable));
        QVERIFY(!action(&view, "add_record")->isEnabled());
    }

    /// Salvataggio automatico: la modifica si applica uscendo dal record.
    void autoApplyOnRecordChange()
    {
        DataView view(m_manager, m_id, ref(QStringLiteral("t")));
        view.reload();
        QVERIFY(waitLoaded(&view));
        action(&view, "auto_apply")->setChecked(true);
        TableDataModel *model = modelOf(&view);
        auto *table = view.findChild<QTableView *>();
        const int nome = column(model, QStringLiteral("nome"));
        // Righe per id (i test precedenti hanno eliminato o aggiunto righe).
        const auto rowOf = [model](qint64 id) {
            for (int r = 0; r < model->rowCount(); ++r) {
                if (model->value(r, 0).toLongLong() == id) {
                    return r;
                }
            }
            return -1;
        };
        const int r10 = rowOf(10);
        const int r11 = rowOf(11);
        QVERIFY(r10 >= 0 && r11 == r10 + 1);

        table->setCurrentIndex(model->index(r10, nome));
        QVERIFY(model->setValue(r10, nome, QStringLiteral("automatica")));
        QTest::qWait(50);
        QVERIFY(view.hasChanges()); // finché si resta sul record non si salva
        QCOMPARE(query(QStringLiteral("SELECT nome FROM t WHERE id = 10")).toString(), QStringLiteral("riga 10"));
        table->setCurrentIndex(model->index(r11, nome));
        QTRY_VERIFY_WITH_TIMEOUT(!view.hasChanges(), 5000);
        QCOMPARE(query(QStringLiteral("SELECT nome FROM t WHERE id = 10")).toString(), QStringLiteral("automatica"));
        QCOMPARE(model->value(r10, nome).toString(), QStringLiteral("automatica"));
        QCOMPARE(model->rowState(r10), TableDataModel::RowState::Clean);

        // Vista Form: campo modificato e ▼ senza uscire dal campo.
        action(&view, "form_view")->trigger();
        QCOMPARE(table->currentIndex().row(), r11);
        QLineEdit *field = nullptr;
        for (auto *edit : view.findChildren<QLineEdit *>()) {
            if (edit->text() == QLatin1String("riga 11")) {
                field = edit;
            }
        }
        QVERIFY(field);
        field->setText(QStringLiteral("dal form"));
        action(&view, "next_record")->trigger();
        QTRY_COMPARE_WITH_TIMEOUT(query(QStringLiteral("SELECT nome FROM t WHERE id = 11")).toString(), QStringLiteral("dal form"), 5000);
        action(&view, "grid_view")->trigger();

        // Riga nuova: inserita uscendo dal record, poi la pagina si rilegge.
        const int row = model->addRow();
        table->setCurrentIndex(model->index(row, nome));
        QVERIFY(model->setValue(row, column(model, QStringLiteral("id")), QStringLiteral("7000")));
        QVERIFY(model->setValue(row, nome, QStringLiteral("inserita")));
        table->setCurrentIndex(model->index(0, nome));
        QTRY_COMPARE_WITH_TIMEOUT(query(QStringLiteral("SELECT nome FROM t WHERE id = 7000")).toString(), QStringLiteral("inserita"), 5000);
        QVERIFY(waitLoaded(&view));
        QVERIFY(!view.hasChanges());

        // Chiusura o cambio pagina con la riga corrente modificata: si salva senza chiedere.
        QVERIFY(model->setValue(rowOf(1), nome, QStringLiteral("alla chiusura")));
        QVERIFY(view.confirmDiscard());
        QCOMPARE(query(QStringLiteral("SELECT nome FROM t WHERE id = 1")).toString(), QStringLiteral("alla chiusura"));

        // Errore: la modifica resta in sospeso e l'errore compare nella scheda.
        table->setCurrentIndex(model->index(4, nome));
        QVERIFY(model->setValue(4, nome, QVariant()));
        table->setCurrentIndex(model->index(5, nome));
        auto *message = view.findChild<KMessageWidget *>();
        QTRY_VERIFY_WITH_TIMEOUT(!message->isHidden() && message->messageType() == KMessageWidget::Error, 5000);
        QVERIFY(view.hasChanges());
        action(&view, "revert")->trigger();
    }

    void editorKeys_data()
    {
        QTest::addColumn<int>("key");
        QTest::addColumn<int>("modifiers");
        QTest::addColumn<int>("rowStep");
        QTest::addColumn<int>("columnStep");
        // Sulle tastiere Mac le frecce arrivano con KeypadModifier.
        QTest::newRow("su") << int(Qt::Key_Up) << int(Qt::NoModifier) << -1 << 0;
        QTest::newRow("giu") << int(Qt::Key_Down) << int(Qt::NoModifier) << 1 << 0;
        QTest::newRow("su mac") << int(Qt::Key_Up) << int(Qt::KeypadModifier) << -1 << 0;
        QTest::newRow("giu mac") << int(Qt::Key_Down) << int(Qt::KeypadModifier) << 1 << 0;
        QTest::newRow("tab") << int(Qt::Key_Tab) << int(Qt::NoModifier) << 0 << 1;
        QTest::newRow("maiusc tab") << int(Qt::Key_Backtab) << int(Qt::ShiftModifier) << 0 << -1;
    }

    /// Frecce verticali e Tab confermano il valore, chiudono l'editor e spostano
    /// la cella corrente; le frecce orizzontali restano nel testo.
    void editorKeys()
    {
        QFETCH(int, key);
        QFETCH(int, modifiers);
        QFETCH(int, rowStep);
        QFETCH(int, columnStep);
        DataView view(m_manager, m_id, ref(QStringLiteral("t")));
        view.resize(800, 600);
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));
        view.reload();
        QVERIFY(waitLoaded(&view));
        TableDataModel *model = modelOf(&view);
        auto *table = view.findChild<QTableView *>();
        const int nome = column(model, QStringLiteral("nome"));
        const QModelIndex cell = model->index(20, nome);
        const auto editor = [table] {
            return table->viewport()->findChild<QLineEdit *>();
        };
        table->setFocus();
        table->setCurrentIndex(cell);
        table->edit(cell);
        QVERIFY(editor());
        editor()->setText(QStringLiteral("ab"));

        // Anche al bordo del testo le frecce orizzontali non escono dalla cella.
        const auto mods = Qt::KeyboardModifiers(modifiers & Qt::KeypadModifier);
        QTest::keyClick(editor(), Qt::Key_Left, mods);
        QCOMPARE(editor()->cursorPosition(), 1);
        QTest::keyClicks(editor(), QStringLiteral("X"));
        for (int i = 0; i < 4; ++i) {
            QTest::keyClick(editor(), Qt::Key_Right, mods);
        }
        for (int i = 0; i < 5; ++i) {
            QTest::keyClick(editor(), Qt::Key_Left, mods);
        }
        QVERIFY(editor());
        QCOMPARE(editor()->cursorPosition(), 0);
        QCOMPARE(table->currentIndex(), cell);

        QTest::keyClick(editor(), Qt::Key(key), Qt::KeyboardModifiers(modifiers));
        QTRY_VERIFY(!editor());
        QCOMPARE(model->value(20, nome).toString(), QStringLiteral("aXb"));
        QCOMPARE(table->currentIndex(), model->index(20 + rowStep, nome + columnStep));
        QTRY_VERIFY(table->hasFocus());
        action(&view, "revert")->trigger();
    }

    /// Ctrl+C nella griglia e Modifica ▸ Copia (inoltrato al controllo con il fuoco)
    /// copiano le celle selezionate.
    void copyCells()
    {
        DataView view(m_manager, m_id, ref(QStringLiteral("t")));
        view.resize(800, 600);
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));
        view.reload();
        QVERIFY(waitLoaded(&view));
        TableDataModel *model = modelOf(&view);
        auto *table = view.findChild<QTableView *>();
        const QModelIndex cell = model->index(3, column(model, QStringLiteral("nome")));
        const QString expected = model->data(cell).toString();
        QVERIFY(!expected.isEmpty());
        table->setFocus();
        table->setCurrentIndex(cell);

        QApplication::clipboard()->clear();
        QTest::keySequence(table, QKeySequence::Copy);
        QCOMPARE(QApplication::clipboard()->text().trimmed(), expected);

        QApplication::clipboard()->clear();
        QVERIFY(Ui::editCommandAvailable(Ui::EditCommand::Copy, table));
        QVERIFY(Ui::sendEditCommand(Ui::EditCommand::Copy, table));
        QCOMPARE(QApplication::clipboard()->text().trimmed(), expected);
    }

    void connectionClosedKeepsView()
    {
        DataView view(m_manager, m_id, ref(QStringLiteral("t")));
        view.reload();
        QVERIFY(waitLoaded(&view));
        TableDataModel *model = modelOf(&view);
        QVERIFY(model->setValue(0, 1, QStringLiteral("in sospeso")));
        m_manager->close(m_id);
        QVERIFY(!action(&view, "apply")->isEnabled());
        QVERIFY(view.hasChanges()); // le modifiche restano
        m_manager->open(m_id, nullptr);
        QTRY_COMPARE_WITH_TIMEOUT(m_manager->info(m_id).state, ConnectionManager::State::Open, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(action(&view, "apply")->isEnabled(), 5000);
        action(&view, "revert")->trigger();
    }
};

QTEST_MAIN(DataGridTest)

#include "datagridtest.moc"
