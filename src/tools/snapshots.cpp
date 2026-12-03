// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only
//
// Strumento di sviluppo: avvia SQLNav con una configurazione TEMPORANEA e
// profili verso i DB di prova (dev/testdb.sh), poi salva le immagini della
// finestra principale e del dialogo di connessione con QWidget::grab().
//
// Non tocca la configurazione reale né il portachiavi: XDG_CONFIG_HOME e
// XDG_DATA_HOME puntano a <cartella>/xdg e le password stanno solo in memoria.
//
//   sqlnav-snapshots <cartella-di-output>

#include "core/connection/connectionstore.h"
#include "core/connection/secretstore.h"
#include "ui/connection/connectiondialog.h"
#include "ui/connection/connectionmanager.h"
#include "ui/icons.h"
#include "ui/mainwindow/mainwindow.h"

#include <KAboutData>
#include <KLocalizedString>

#include <QAbstractItemModel>
#include <QApplication>
#include <QDir>
#include <QTabWidget>
#include <QTimer>
#include <QTreeView>

using namespace SQLNav;

namespace
{
Core::ConnectionProfile make(const QString &name, Core::Engine engine, int port, Core::Environment env, const QString &group, bool autoConnect)
{
    Core::ConnectionProfile p;
    p.name = name;
    p.engine = engine;
    p.host = QStringLiteral("127.0.0.1");
    p.port = port;
    p.user = QStringLiteral("sqlnav");
    p.environment = env;
    p.group = group;
    p.autoConnect = autoConnect;
    p.connectTimeoutSeconds = 5;
    return p;
}

void save(QWidget *w, const QString &dir, const QString &name)
{
    const QString path = dir + QLatin1Char('/') + name + QStringLiteral(".png");
    w->grab().save(path);
    qInfo("%s", qPrintable(path));
}
} // namespace

int main(int argc, char *argv[])
{
    if (argc < 2) {
        qWarning("uso: sqlnav-snapshots <cartella-di-output>");
        return 2;
    }
    const QString out = QDir(QString::fromLocal8Bit(argv[1])).absolutePath();
    QDir(out).removeRecursively();
    QDir().mkpath(out + QStringLiteral("/xdg/config"));
    QDir().mkpath(out + QStringLiteral("/xdg/data"));
    qputenv("XDG_CONFIG_HOME", (out + QStringLiteral("/xdg/config")).toLocal8Bit());
    qputenv("XDG_DATA_HOME", (out + QStringLiteral("/xdg/data")).toLocal8Bit());

    QApplication app(argc, argv);
    KLocalizedString::setApplicationDomain("sqlnav");
    KAboutData about(QStringLiteral("sqlnav"), QStringLiteral("SQLNav"), QStringLiteral("dev"));
    KAboutData::setApplicationData(about);
    Ui::registerIcons();

    // --- Profili di prova -----------------------------------------------
    using Core::Engine;
    using Core::Environment;
    const QString group = QStringLiteral("Container di prova");
    QList<Core::ConnectionProfile> profiles{
        make(QStringLiteral("MariaDB 11.4"), Engine::MariaDB, 13306, Environment::Test, group, true),
        make(QStringLiteral("MySQL 8.4"), Engine::MySQL, 13307, Environment::Test, group, true),
        make(QStringLiteral("PostgreSQL 17"), Engine::PostgreSQL, 15432, Environment::Development, group, true),
        make(QStringLiteral("Gestionale (esempio)"), Engine::MariaDB, 3306, Environment::Production, QString(), false),
    };
    profiles[2].initialDatabase = QStringLiteral("sqlnav_test");
    profiles[3].host = QStringLiteral("db.example.invalid");
    Core::ConnectionProfile lite;
    lite.name = QStringLiteral("sqlnav_test.sqlite");
    lite.engine = Engine::SQLite;
    lite.sqliteFile = QStringLiteral(SQLNAV_SOURCE_DIR "/dev/data/sqlnav_test.sqlite");
    lite.autoConnect = true;
    profiles.append(lite);

    auto *secrets = new Core::MemorySecretStore;
    {
        Core::ConnectionStore store;
        store.setPath(Core::ConnectionStore::defaultPath());
        for (const auto &p : std::as_const(profiles)) {
            store.upsert(p);
            if (Core::isNetworkEngine(p.engine)) {
                secrets->write(Core::secretKeyPassword(p.id), QStringLiteral("sqlnav_test_pw"), [](bool, const QString &) { });
            }
        }
    }

    auto *manager = new Ui::ConnectionManager(nullptr, secrets);
    auto *window = new Ui::MainWindow(manager);
    window->resize(1280, 760);
    window->show();

    // Dopo le connessioni automatiche: seleziona MariaDB e salva le immagini.
    QTimer::singleShot(4000, window, [window, out, &app] {
        if (auto *tree = window->findChild<QTreeView *>()) {
            const auto hits = tree->model()->match(tree->model()->index(0, 0), Qt::DisplayRole, QStringLiteral("MariaDB 11.4"), 1, Qt::MatchRecursive);
            if (!hits.isEmpty()) {
                tree->setCurrentIndex(hits.first());
            }
        }
        QApplication::processEvents();
        save(window, out, QStringLiteral("01-finestra"));

        // Dialogo di connessione con tunnel SSH, una immagine per scheda.
        Core::ConnectionProfile demo = make(QString(), Engine::MariaDB, 3306, Environment::Production, QString(), false);
        demo.name = QStringLiteral("Gestionale");
        demo.host = QStringLiteral("localhost");
        demo.user = QStringLiteral("app");
        demo.ssh.enabled = true;
        demo.ssh.host = QStringLiteral("bastion.example.invalid");
        demo.ssh.user = QStringLiteral("ops");
        demo.ssh.auth = Core::SshAuth::PublicKey;
        demo.ssh.keyFile = QStringLiteral("~/.ssh/id_ed25519");
        auto *dlg = new Ui::ConnectionDialog(demo, true, window->connectionManager(), window);
        dlg->show();
        QApplication::processEvents();
        auto *tabs = dlg->findChild<QTabWidget *>();
        const char *names[] = {"02-dialogo-generale", "03-dialogo-avanzate", "04-dialogo-database", "05-dialogo-ssl", "06-dialogo-ssh"};
        for (int i = 0; i < tabs->count() && i < 5; ++i) {
            tabs->setCurrentIndex(i);
            QApplication::processEvents();
            save(dlg, out, QString::fromLatin1(names[i]));
        }
        dlg->close();

        Core::ConnectionProfile sqlite;
        sqlite.engine = Engine::SQLite;
        auto *dlgLite = new Ui::ConnectionDialog(sqlite, true, window->connectionManager(), window);
        dlgLite->show();
        QApplication::processEvents();
        save(dlgLite, out, QStringLiteral("07-dialogo-sqlite"));
        dlgLite->close();

        window->close();
        app.quit();
    });
    return app.exec();
}
