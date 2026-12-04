// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only
//
// Elenco ed editor degli utenti sui DB di prova (SQLNAV_TEST_DB=1): crea,
// modifica ed elimina l'account di prova sqlnav_ue (MariaDB come root del
// container di prova, PostgreSQL con l'utente di prova).

#include "core/admin/useradmin.h"
#include "core/connection/connectionstore.h"
#include "core/connection/secretstore.h"
#include "core/connection/session.h"
#include "ui/admin/usereditor.h"
#include "ui/admin/userlist.h"
#include "ui/connection/connectionmanager.h"
#include "../core/testenv.h"

#include <KLocalizedString>
#include <QAction>
#include <QComboBox>
#include <QLineEdit>
#include <QSignalSpy>
#include <QSpinBox>
#include <QStandardPaths>
#include <QTest>
#include <QTreeView>

using namespace SQLNav;
using namespace SQLNav::Core;

Q_DECLARE_METATYPE(SQLNav::Core::Engine)

class UserEditorTest : public QObject
{
    Q_OBJECT

    Ui::ConnectionManager *m_manager = nullptr;
    QHash<int, QUuid> m_ids;

    std::unique_ptr<Connection> admin(Engine engine)
    {
        ConnectionProfile p = TestEnv::profile(engine);
        Secrets s;
        s.password = TestEnv::password();
        if (engine != Engine::PostgreSQL) {
            p.user = QStringLiteral("root");
            s.password = TestEnv::env("SQLNAV_TEST_ROOT_PASSWORD", QStringLiteral("sqlnav_root_pw"));
        }
        auto c = createConnection(engine);
        DbError e;
        return c->open(Session::makeParams(p, s), &e) ? std::move(c) : nullptr;
    }

    void dropTestUser(Engine engine)
    {
        auto c = admin(engine);
        const UserServer server = UserServer::of(c.get());
        UserAccount a;
        DbError e;
        if (UserAdmin::load(c.get(), QStringLiteral("sqlnav_ue"), engine == Engine::PostgreSQL ? QString() : QStringLiteral("%"), &a, &e)) {
            for (const QString &sql : UserAdmin::dropScript(server, a)) {
                c->execute(sql, nullptr, &e);
            }
        }
    }

    static bool listed(Ui::UserList *list, const QString &display)
    {
        const QAbstractItemModel *m = list->view()->model();
        for (int r = 0; r < m->rowCount(); ++r) {
            if (m->index(r, 0).data().toString() == display) {
                return true;
            }
        }
        return false;
    }

private Q_SLOTS:
    void initTestCase()
    {
        SKIP_WITHOUT_TEST_DB();
        QStandardPaths::setTestModeEnabled(true);
        KLocalizedString::setLanguages({QStringLiteral("en_US")});
        m_manager = new Ui::ConnectionManager(this, new MemorySecretStore);
        for (const ConnectionProfile &p : m_manager->store()->profiles()) {
            QString error;
            m_manager->removeProfile(p.id, &error);
        }
        for (Engine engine : {Engine::MariaDB, Engine::PostgreSQL}) {
            ConnectionProfile p = TestEnv::profile(engine);
            Secrets s;
            s.password = TestEnv::password();
            if (engine != Engine::PostgreSQL) {
                p.user = QStringLiteral("root");
                s.password = TestEnv::env("SQLNAV_TEST_ROOT_PASSWORD", QStringLiteral("sqlnav_root_pw"));
            }
            QString error;
            QVERIFY2(m_manager->saveProfile(p, s, &error), qPrintable(error));
            m_ids.insert(int(engine), p.id);
            m_manager->open(p.id, nullptr);
            QTRY_VERIFY_WITH_TIMEOUT(m_manager->isOpen(p.id), 10000);
            dropTestUser(engine);
        }
    }

    void editUser_data()
    {
        QTest::addColumn<Engine>("engine");
        QTest::newRow("mariadb") << Engine::MariaDB;
        QTest::newRow("postgresql") << Engine::PostgreSQL;
    }

    void editUser()
    {
        QFETCH(Engine, engine);
        const bool pg = engine == Engine::PostgreSQL;
        const QUuid id = m_ids.value(int(engine));
        const QString display = pg ? QStringLiteral("sqlnav_ue") : QStringLiteral("'sqlnav_ue'@'%'");

        // Elenco.
        Ui::UserList list(m_manager);
        QSignalSpy loaded(&list, &Ui::UserList::loaded);
        list.setConnection(id, QStringLiteral("sqlnav_test"));
        QVERIFY(loaded.wait(10000));
        QVERIFY(list.view()->model()->rowCount() > 0);
        QVERIFY(listed(&list, pg ? QStringLiteral("sqlnav") : QStringLiteral("'root'@'%'")));
        QVERIFY(list.summary().contains(pg ? QStringLiteral(" role") : QStringLiteral(" user")));
        QVERIFY(!listed(&list, display));

        // Utente nuovo.
        Ui::UserEditor editor(m_manager, id, QStringLiteral("sqlnav_test"), QString(), QString());
        QTRY_VERIFY_WITH_TIMEOUT(editor.isLoaded(), 10000);
        QVERIFY(editor.isNew());
        QVERIFY(!editor.hasChanges());
        QVERIFY(editor.title().startsWith(QStringLiteral("Untitled (")));
        qobject_cast<QLineEdit *>(editor.field(QStringLiteral("user_name")))->setText(QStringLiteral("sqlnav_ue"));
        qobject_cast<QLineEdit *>(editor.field(QStringLiteral("user_password")))->setText(QStringLiteral("Ue_pw-1234"));
        qobject_cast<QLineEdit *>(editor.field(QStringLiteral("user_confirm_password")))->setText(QStringLiteral("Ue_pw-1234"));
        if (pg) {
            QCOMPARE(qobject_cast<QSpinBox *>(editor.field(QStringLiteral("user_connection_limit")))->value(), -1);
            editor.setServerPrivilege(QStringLiteral("LOGIN"), true);
            editor.addGrant({GrantLevel::Schema, QStringLiteral("sqlnav_test"), QStringLiteral("anagrafiche"), QString(), {QStringLiteral("USAGE")}});
        } else {
            QCOMPARE(qobject_cast<QLineEdit *>(editor.field(QStringLiteral("user_host")))->text(), QStringLiteral("%"));
            qobject_cast<QSpinBox *>(editor.field(QStringLiteral("user_max_queries")))->setValue(10);
            editor.setServerPrivilege(QStringLiteral("PROCESS"), true);
            editor.addGrant({GrantLevel::Database, QStringLiteral("sqlnav_test"), QString(), QString(), {QStringLiteral("SELECT")}});
        }
        QVERIFY(editor.hasChanges());
        QVERIFY(editor.title().startsWith(QStringLiteral("* ")));
        const QString preview = editor.previewText();
        QVERIFY2(preview.startsWith(pg ? QStringLiteral("CREATE ROLE \"sqlnav_ue\" WITH LOGIN PASSWORD '********';")
                                       : QStringLiteral("CREATE USER 'sqlnav_ue'@'%' IDENTIFIED BY '********' WITH MAX_QUERIES_PER_HOUR 10;")),
                 qPrintable(preview));
        QVERIFY(!preview.contains(QStringLiteral("Ue_pw")));
        QSignalSpy saved(&editor, &Ui::UserEditor::userSaved);
        editor.save();
        QVERIFY(saved.wait(10000));
        QTRY_VERIFY(!editor.isBusy());
        QVERIFY2(editor.lastError().isEmpty(), qPrintable(editor.lastError()));
        QVERIFY(!editor.isNew());
        QCOMPARE(editor.userName(), QStringLiteral("sqlnav_ue"));
        QVERIFY(!editor.hasChanges());
        QCOMPARE(editor.previewText(), QStringLiteral("-- No changes"));
        QCOMPARE(editor.grantRows(), 1);

        // Modifica: un privilegio in più sull'oggetto.
        editor.setGrantPrivilege(0, pg ? QStringLiteral("CREATE") : QStringLiteral("INSERT"), true);
        QVERIFY(editor.hasChanges());
        QCOMPARE(editor.previewText(),
                 pg ? QStringLiteral("GRANT CREATE ON SCHEMA \"anagrafiche\" TO \"sqlnav_ue\";") : QStringLiteral("GRANT INSERT ON `sqlnav_test`.* TO 'sqlnav_ue'@'%';"));
        editor.save();
        QVERIFY(saved.wait(10000));
        QTRY_VERIFY(!editor.isBusy());
        QVERIFY2(editor.lastError().isEmpty(), qPrintable(editor.lastError()));
        auto c = admin(engine);
        UserAccount a;
        DbError e;
        QVERIFY2(UserAdmin::load(c.get(), QStringLiteral("sqlnav_ue"), pg ? QString() : QStringLiteral("%"), &a, &e), qPrintable(e.message));
        QCOMPARE(a.grants.size(), 1);
        QCOMPARE(a.grants.first().privileges, pg ? (QStringList{QStringLiteral("CREATE"), QStringLiteral("USAGE")}) : (QStringList{QStringLiteral("INSERT"), QStringLiteral("SELECT")}));
        QVERIFY(a.serverPrivileges.contains(pg ? QStringLiteral("LOGIN") : QStringLiteral("PROCESS")));

        // Un secondo editor sullo stesso utente lo legge dal server.
        Ui::UserEditor existing(m_manager, id, QStringLiteral("sqlnav_test"), QStringLiteral("sqlnav_ue"), pg ? QString() : QStringLiteral("%"));
        QTRY_VERIFY_WITH_TIMEOUT(existing.isLoaded(), 10000);
        QVERIFY(existing.serverPrivilege(pg ? QStringLiteral("LOGIN") : QStringLiteral("PROCESS")));
        QCOMPARE(existing.grantRows(), 1);
        QCOMPARE(qobject_cast<QLineEdit *>(existing.field(QStringLiteral("user_password")))->placeholderText(), QStringLiteral("Unchanged"));
        if (!pg) {
            QCOMPARE(qobject_cast<QSpinBox *>(existing.field(QStringLiteral("user_max_queries")))->value(), 10);
        }

        // Eliminazione dall'elenco.
        list.refresh();
        QVERIFY(loaded.wait(10000));
        QVERIFY(listed(&list, display));
        list.view()->clearSelection();
        for (int r = 0; r < list.view()->model()->rowCount(); ++r) {
            if (list.view()->model()->index(r, 0).data().toString() == display) {
                list.view()->selectionModel()->select(list.view()->model()->index(r, 0), QItemSelectionModel::Select | QItemSelectionModel::Rows);
            }
        }
        QCOMPARE(list.selectedUsers().size(), 1);
        QVERIFY(list.deleteAction()->isEnabled());
        list.deleteSelected(false);
        QVERIFY(loaded.wait(10000));
        QVERIFY(!listed(&list, display));
    }

    void cleanupTestCase()
    {
        if (m_manager) {
            m_manager->closeAll();
        }
    }
};

QTEST_MAIN(UserEditorTest)

#include "usereditortest.moc"
