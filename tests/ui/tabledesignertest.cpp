// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only
//
// Scheda "progetta tabella" su un file SQLite temporaneo: lettura, modifiche
// dalle griglie, anteprima, salvataggio con conferma, tabella nuova.

#include "core/connection/secretstore.h"
#include "core/driver/connection.h"
#include "ui/connection/connectionmanager.h"
#include "ui/design/objecteditor.h"
#include "ui/design/tabledesigner.h"

#include <KMessageWidget>
#include <KTextEditor/Document>

#include <QAction>
#include <QApplication>
#include <QDialog>
#include <QLineEdit>
#include <QStandardPaths>
#include <QTabWidget>
#include <QTableView>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>

using namespace SQLNav;
using namespace SQLNav::Core;
using Ui::ConnectionManager;
using Ui::ObjectEditor;
using Ui::TableDesigner;

namespace
{

QAction *action(TableDesigner *view, const char *name)
{
    return view->findChild<QAction *>(QString::fromLatin1(name));
}

QAbstractItemModel *gridModel(TableDesigner *view, const char *name)
{
    return view->findChild<QTableView *>(QString::fromLatin1(name))->model();
}

/// Accetta (Invio) la prossima finestra modale che si apre.
void acceptNextDialog(bool *seen)
{
    QTimer::singleShot(100, [seen] {
        if (QWidget *w = QApplication::activeModalWidget()) {
            *seen = true;
            QTest::keyClick(w, Qt::Key_Return);
        }
    });
}

} // namespace

class TableDesignerTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir m_dir;
    ConnectionManager *m_manager = nullptr;
    QUuid m_id;

    QString dbFile() const
    {
        return m_dir.filePath(QStringLiteral("designer.sqlite"));
    }

    QStringList query(const QString &sql)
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
        QStringList out;
        for (const auto &row : std::as_const(r.rows)) {
            QStringList cells;
            for (const QVariant &v : row) {
                cells.append(v.isNull() ? QStringLiteral("<NULL>") : v.toString());
            }
            out.append(cells.join(QLatin1Char('|')));
        }
        return out;
    }

    static ObjectRef table(const QString &name)
    {
        ObjectRef r;
        r.database = QStringLiteral("main");
        r.name = name;
        return r;
    }

private Q_SLOTS:
    void initTestCase()
    {
        QVERIFY(m_dir.isValid());
        QStandardPaths::setTestModeEnabled(true);
        auto c = createConnection(Engine::SQLite);
        ConnectParams p;
        p.engine = Engine::SQLite;
        p.sqliteFile = dbFile();
        p.sqliteCreate = true;
        DbError e;
        QVERIFY2(c->open(p, &e), qPrintable(e.message));
        QVERIFY2(c->execute(QStringLiteral("CREATE TABLE t (id INTEGER PRIMARY KEY, nome TEXT NOT NULL, vecchio INTEGER);"
                                           "INSERT INTO t VALUES (1, 'uno', 7), (2, 'due', 7);"
                                           "CREATE INDEX ix_t_nome ON t (nome);"),
                            nullptr,
                            &e),
                 qPrintable(e.message));
        c->close();

        ConnectionProfile profile;
        profile.name = QStringLiteral("designer");
        profile.engine = Engine::SQLite;
        profile.sqliteFile = dbFile();
        m_id = profile.id;
        m_manager = new ConnectionManager(this, new MemorySecretStore);
        QString error;
        QVERIFY2(m_manager->saveProfile(profile, {}, &error), qPrintable(error));
        m_manager->open(m_id, nullptr);
        QTRY_COMPARE_WITH_TIMEOUT(m_manager->info(m_id).state, ConnectionManager::State::Open, 5000);
    }

    void editExisting()
    {
        TableDesigner view(m_manager, m_id, table(QStringLiteral("t")));
        view.resize(900, 600);
        view.show();
        QTRY_COMPARE_WITH_TIMEOUT(view.design().columns.size(), 3, 5000);
        QVERIFY(!view.hasChanges());
        QVERIFY(!view.title().startsWith(QLatin1Char('*')));
        QVERIFY(!action(&view, "save")->isEnabled());
        QCOMPARE(view.design().indexes.size(), 1);

        // Campo rinominato: indice e chiave seguono il nuovo nome.
        QAbstractItemModel *fields = gridModel(&view, "fields");
        QCOMPARE(fields->rowCount(), 3);
        QVERIFY(fields->setData(fields->index(1, 0), QStringLiteral("descrizione"), Qt::EditRole));
        QCOMPARE(view.design().indexes.first().columns, QStringList{QStringLiteral("descrizione")});
        QVERIFY(view.hasChanges());
        QVERIFY(view.title().startsWith(QStringLiteral("* ")));
        QVERIFY(action(&view, "save")->isEnabled());

        // Campo nuovo in fondo, campo eliminato.
        action(&view, "add")->trigger();
        QCOMPARE(fields->rowCount(), 4);
        QVERIFY(fields->setData(fields->index(3, 0), QStringLiteral("email"), Qt::EditRole));
        view.findChild<QTableView *>(QStringLiteral("fields"))->setCurrentIndex(fields->index(2, 0));
        action(&view, "delete")->trigger();
        QCOMPARE(fields->rowCount(), 3);
        QCOMPARE(view.design().columns.at(2).name, QStringLiteral("email"));

        // Anteprima: ricostruzione della tabella con copia dei dati.
        view.findChild<QTabWidget *>(QStringLiteral("pages"))->setCurrentIndex(6);
        QVERIFY2(view.previewText().contains(QStringLiteral("INSERT INTO \"main\".\"sqlnav_new_t\"")), qPrintable(view.previewText()));
        QVERIFY(view.previewText().contains(QStringLiteral("CREATE INDEX \"main\".\"ix_t_nome\" ON \"t\" (\"descrizione\")")));

        // Salvataggio: il campo eliminato chiede conferma.
        bool confirmed = false;
        acceptNextDialog(&confirmed);
        view.save();
        QVERIFY(confirmed);
        QTRY_VERIFY_WITH_TIMEOUT(!view.hasChanges(), 5000);
        QCOMPARE(view.findChild<KMessageWidget *>(QStringLiteral("message"))->messageType(), KMessageWidget::Positive);
        QCOMPARE(query(QStringLiteral("SELECT id, descrizione, email FROM t ORDER BY id")), (QStringList{QStringLiteral("1|uno|<NULL>"), QStringLiteral("2|due|<NULL>")}));
        QCOMPARE(query(QStringLiteral("SELECT sql FROM sqlite_schema WHERE name = 'ix_t_nome'")).value(0), QStringLiteral("CREATE INDEX \"ix_t_nome\" ON \"t\" (\"descrizione\")"));
        QVERIFY(view.previewText().contains(QStringLiteral("-- ")));

        // Indice nuovo dalla griglia: senza ricostruzione.
        view.findChild<QTabWidget *>(QStringLiteral("pages"))->setCurrentIndex(1);
        action(&view, "add")->trigger();
        QAbstractItemModel *indexes = gridModel(&view, "indexes");
        QCOMPARE(indexes->rowCount(), 2);
        QVERIFY(indexes->setData(indexes->index(1, 1), QStringLiteral("email, lower(descrizione)"), Qt::EditRole));
        QVERIFY(indexes->setData(indexes->index(1, 2), Qt::Checked, Qt::CheckStateRole));
        QCOMPARE(view.design().indexes.at(1).columns, (QStringList{QStringLiteral("email"), QStringLiteral("lower(descrizione)")}));
        view.save();
        QTRY_VERIFY_WITH_TIMEOUT(!view.hasChanges(), 5000);
        QCOMPARE(query(QStringLiteral("SELECT sql FROM sqlite_schema WHERE name = 'ix_t'")).value(0),
                 QStringLiteral("CREATE UNIQUE INDEX \"ix_t\" ON \"t\" (\"email\", lower(descrizione))"));
        QCOMPARE(query(QStringLiteral("SELECT count(*) FROM t")).value(0), QStringLiteral("2"));
    }

    void createNew()
    {
        TableDesigner view(m_manager, m_id, table(QString()));
        view.resize(900, 600);
        view.show();
        QVERIFY(!view.hasChanges());
        QVERIFY(action(&view, "save")->isEnabled());
        QCOMPARE(view.design().columns.size(), 1);
        QCOMPARE(view.design().primaryKey, QStringList{QStringLiteral("id")});

        view.findChild<QTabWidget *>(QStringLiteral("pages"))->setCurrentIndex(5);
        auto *name = view.findChild<QLineEdit *>(QStringLiteral("table_name"));
        QTest::keyClicks(name, QStringLiteral("nuova"));
        QCOMPARE(view.design().name, QStringLiteral("nuova"));

        view.findChild<QTabWidget *>(QStringLiteral("pages"))->setCurrentIndex(0);
        action(&view, "add")->trigger();
        QAbstractItemModel *fields = gridModel(&view, "fields");
        QVERIFY(fields->setData(fields->index(1, 0), QStringLiteral("titolo"), Qt::EditRole));
        QVERIFY(fields->setData(fields->index(1, 2), Qt::Checked, Qt::CheckStateRole)); // NOT NULL
        QVERIFY(fields->setData(fields->index(1, 5), QStringLiteral("'senza titolo'"), Qt::EditRole));
        // AUTOINCREMENT solo sulla chiave INTEGER.
        QVERIFY(!(fields->flags(fields->index(1, 4)) & Qt::ItemIsEnabled));
        QVERIFY(fields->setData(fields->index(0, 4), Qt::Checked, Qt::CheckStateRole));

        view.save();
        QTRY_COMPARE_WITH_TIMEOUT(view.object().name, QStringLiteral("nuova"), 5000);
        QVERIFY(!view.hasChanges());
        QVERIFY(view.title().startsWith(QStringLiteral("nuova@main")));
        QCOMPARE(query(QStringLiteral("SELECT sql FROM sqlite_schema WHERE name = 'nuova'")).value(0),
                 QStringLiteral("CREATE TABLE \"nuova\" (\n    \"id\" INTEGER PRIMARY KEY AUTOINCREMENT,\n    \"titolo\" TEXT NOT NULL DEFAULT 'senza titolo'\n)"));
    }

    void invalidDesign()
    {
        TableDesigner view(m_manager, m_id, table(QString()));
        view.show();
        view.findChild<QTabWidget *>(QStringLiteral("pages"))->setCurrentIndex(5);
        QTest::keyClicks(view.findChild<QLineEdit *>(QStringLiteral("table_name")), QStringLiteral("doppia"));
        view.findChild<QTabWidget *>(QStringLiteral("pages"))->setCurrentIndex(0);
        action(&view, "add")->trigger();
        QAbstractItemModel *fields = gridModel(&view, "fields");
        QVERIFY(fields->setData(fields->index(1, 0), QStringLiteral("id"), Qt::EditRole));
        view.save();
        auto *message = view.findChild<KMessageWidget *>(QStringLiteral("message"));
        QCOMPARE(message->messageType(), KMessageWidget::Error);
        QVERIFY(query(QStringLiteral("SELECT name FROM sqlite_schema WHERE name = 'doppia'")).isEmpty());
    }

    void viewEditor()
    {
        // Vista nuova dal modello.
        ObjectRef ref;
        ref.database = QStringLiteral("main");
        ref.kind = ObjectKind::View;
        ObjectEditor view(m_manager, m_id, ref);
        view.show();
        QVERIFY(view.document()->text().startsWith(QStringLiteral("CREATE VIEW \"nuova_vista\"")));
        QVERIFY(!view.hasChanges());
        view.document()->setText(QStringLiteral("CREATE VIEW v_nomi AS SELECT id, descrizione FROM t;"));
        QVERIFY(view.hasChanges());
        QVERIFY(view.title().startsWith(QStringLiteral("* ")));
        view.save();
        QTRY_COMPARE_WITH_TIMEOUT(view.object().name, QStringLiteral("v_nomi"), 5000);
        QVERIFY(!view.hasChanges());
        QCOMPARE(query(QStringLiteral("SELECT count(*) FROM v_nomi")).value(0), QStringLiteral("2"));

        // Modifica e nuovo nome: la vecchia vista sparisce.
        ObjectEditor edit(m_manager, m_id, view.object());
        edit.show();
        QTRY_VERIFY2_WITH_TIMEOUT(edit.document()->text().contains(QStringLiteral("v_nomi")),
                                  qPrintable(edit.findChild<KMessageWidget *>(QStringLiteral("message"))->text() + QLatin1Char('|') + edit.document()->text()),
                                  5000);
        edit.document()->setText(QStringLiteral("CREATE VIEW v_primo AS SELECT id FROM t WHERE id = 1"));
        edit.save();
        QTRY_COMPARE_WITH_TIMEOUT(edit.object().name, QStringLiteral("v_primo"), 5000);
        QCOMPARE(query(QStringLiteral("SELECT group_concat(name) FROM sqlite_schema WHERE type = 'view'")).value(0), QStringLiteral("v_primo"));

        // Testo non valido: errore, nulla cambia.
        edit.document()->setText(QStringLiteral("CREATE VIEW v_primo AS SELEC 1"));
        edit.save();
        auto *message = edit.findChild<KMessageWidget *>(QStringLiteral("message"));
        QTRY_COMPARE_WITH_TIMEOUT(message->messageType(), KMessageWidget::Error, 5000);
        QVERIFY(edit.hasChanges());
        QCOMPARE(query(QStringLiteral("SELECT count(*) FROM v_primo")).value(0), QStringLiteral("1"));
    }
};

QTEST_MAIN(TableDesignerTest)

#include "tabledesignertest.moc"
