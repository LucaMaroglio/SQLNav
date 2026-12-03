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
#include "ui/info/infopane.h"
#include "ui/localization.h"
#include "ui/mainwindow/mainwindow.h"
#include "ui/navigator/navigator.h"

#include <KAboutData>
#include <KActionCollection>
#include <KLocalizedString>

#include <QAbstractItemModel>
#include <QApplication>
#include <QDir>
#include <QTabWidget>
#include <QTimer>
#include <QTreeView>

#include <functional>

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

/// Nodo del navigatore dato il percorso dei testi; espande i nodi intermedi.
QModelIndex walk(QTreeView *tree, const QStringList &path, bool expandLast)
{
    QModelIndex parent;
    QAbstractItemModel *model = tree->model();
    for (qsizetype i = 0; i < path.size(); ++i) {
        const auto hits = model->match(model->index(0, 0, parent), Qt::DisplayRole, path.at(i), 1, Qt::MatchExactly | (i == 0 ? Qt::MatchRecursive : Qt::MatchFlags()));
        if (hits.isEmpty()) {
            qWarning("nodo non trovato: %s", qPrintable(path.mid(0, i + 1).join(QStringLiteral(" / "))));
            return {};
        }
        parent = hits.first();
        if (i + 1 < path.size() || expandLast) {
            tree->expand(parent);
        }
    }
    return parent;
}

/// Esegue i passi in sequenza, con una pausa dopo ciascuno (caricamenti asincroni).
void runSteps(QObject *context, std::shared_ptr<QList<std::function<void()>>> steps, int delayMs)
{
    if (steps->isEmpty()) {
        return;
    }
    auto step = steps->takeFirst();
    step();
    QTimer::singleShot(delayMs, context, [context, steps, delayMs] {
        runSteps(context, steps, delayMs);
    });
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
    Ui::initLocalization();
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

    // Dopo le connessioni automatiche: esplora l'albero e salva le immagini.
    auto *tree = window->findChild<Ui::Navigator *>()->view();
    auto *infoTabs = window->findChild<Ui::InfoPane *>()->findChild<QTabWidget *>();
    auto select = [tree](const QStringList &path, bool expand = false) {
        const QModelIndex idx = walk(tree, path, expand);
        if (idx.isValid()) {
            tree->setCurrentIndex(idx);
            tree->scrollTo(idx);
        }
    };
    auto steps = std::make_shared<QList<std::function<void()>>>();
    // MariaDB: espande il database (carica gli oggetti) e seleziona la tabella ordini.
    steps->append([select] {
        select({QStringLiteral("MariaDB 11.4"), QStringLiteral("sqlnav_test")}, true);
    });
    steps->append([select] {
        select({QStringLiteral("MariaDB 11.4"), QStringLiteral("sqlnav_test"), i18n("Tables")}, true);
    });
    steps->append([select] {
        select({QStringLiteral("MariaDB 11.4"), QStringLiteral("sqlnav_test"), i18n("Tables")});
    });
    steps->append([window, out] {
        save(window, out, QStringLiteral("01-finestra"));
    });
    steps->append([select] {
        select({QStringLiteral("MariaDB 11.4"), QStringLiteral("sqlnav_test"), i18n("Tables"), QStringLiteral("ordini")});
    });
    steps->append([window, out, infoTabs] {
        infoTabs->setCurrentIndex(1);
        QApplication::processEvents();
        save(window, out, QStringLiteral("02-mariadb-ddl"));
    });
    // PostgreSQL: database → schema vendite → funzioni.
    steps->append([select] {
        select({QStringLiteral("PostgreSQL 17"), QStringLiteral("sqlnav_test")}, true);
    });
    steps->append([select] {
        select({QStringLiteral("PostgreSQL 17"), QStringLiteral("sqlnav_test"), QStringLiteral("vendite")}, true);
    });
    steps->append([select] {
        select({QStringLiteral("PostgreSQL 17"), QStringLiteral("sqlnav_test"), QStringLiteral("vendite"), i18n("Functions")}, true);
    });
    steps->append([select] {
        select({QStringLiteral("PostgreSQL 17"), QStringLiteral("sqlnav_test"), QStringLiteral("vendite"), i18n("Functions"), QStringLiteral("f_totale_cliente(p_cliente integer)")});
    });
    steps->append([window, out] {
        save(window, out, QStringLiteral("03-postgres-funzione"));
    });
    steps->append([select, window] {
        select({QStringLiteral("PostgreSQL 17"), QStringLiteral("sqlnav_test"), QStringLiteral("vendite")});
        window->actionCollection()->action(QStringLiteral("category_others"))->trigger();
    });
    steps->append([window, out, infoTabs] {
        infoTabs->setCurrentIndex(0);
        save(window, out, QStringLiteral("04-postgres-altri"));
    });
    // SQLite: tabelle con le colonne del riferimento e DDL di una tabella WITHOUT ROWID.
    steps->append([select, window] {
        window->actionCollection()->action(QStringLiteral("category_tables"))->trigger();
        select({QStringLiteral("sqlnav_test.sqlite"), QStringLiteral("main")}, true);
    });
    steps->append([select] {
        select({QStringLiteral("sqlnav_test.sqlite"), QStringLiteral("main"), i18n("Tables")}, true);
    });
    steps->append([select] {
        select({QStringLiteral("sqlnav_test.sqlite"), QStringLiteral("main"), i18n("Tables"), QStringLiteral("righe_ordine")});
    });
    steps->append([window, out, infoTabs] {
        infoTabs->setCurrentIndex(1);
        save(window, out, QStringLiteral("05-sqlite-ddl"));
    });
    // MySQL 8: DDL di una funzione non visibile all'utente di prova.
    steps->append([select] {
        select({QStringLiteral("MySQL 8.4"), QStringLiteral("sqlnav_test")}, true);
    });
    steps->append([select] {
        select({QStringLiteral("MySQL 8.4"), QStringLiteral("sqlnav_test"), i18n("Functions")}, true);
    });
    steps->append([select] {
        select({QStringLiteral("MySQL 8.4"), QStringLiteral("sqlnav_test"), i18n("Functions"), QStringLiteral("f_totale_cliente")});
    });
    steps->append([window, out] {
        save(window, out, QStringLiteral("06-mysql-ddl-nascosto"));
    });
    // Aggiornamento (F5) della connessione MariaDB: i nodi espansi si ripristinano.
    steps->append([select, window] {
        select({QStringLiteral("MariaDB 11.4")});
        window->actionCollection()->action(QStringLiteral("refresh_connection"))->trigger();
    });
    steps->append([window, out] {
        save(window, out, QStringLiteral("07-dopo-aggiornamento"));
    });
    // Dialogo di connessione con tunnel SSH, una immagine per scheda.
    steps->append([window, out] {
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
        const char *names[] = {"10-dialogo-generale", "11-dialogo-avanzate", "12-dialogo-database", "13-dialogo-ssl", "14-dialogo-ssh"};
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
        save(dlgLite, out, QStringLiteral("15-dialogo-sqlite"));
        dlgLite->close();
    });
    steps->append([window, &app] {
        window->close();
        app.quit();
    });
    QTimer::singleShot(4000, window, [window, steps] {
        runSteps(window, steps, 1200);
    });
    return app.exec();
}
