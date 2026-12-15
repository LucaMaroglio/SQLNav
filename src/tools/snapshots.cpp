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
//   sqlnav-snapshots <cartella-di-output> [--dark] [--console [--user-shell]]

#include "platform/uiplatform.h"
#include "core/connection/connectionstore.h"
#include "core/connection/secretstore.h"
#include "ui/connection/connectiondialog.h"
#include "ui/connection/connectionmanager.h"
#include "ui/data/dataview.h"
#include "ui/data/filterpanel.h"
#include "ui/data/tabledatamodel.h"
#include "ui/data/valueeditor.h"
#include "ui/design/structuresyncdialog.h"
#include "ui/design/tabledesigner.h"
#include "ui/admin/databasedialog.h"
#include "ui/admin/servermonitorview.h"
#include "ui/admin/usereditor.h"
#include "ui/admin/userlist.h"
#include "ui/appearance.h"
#include "ui/icons.h"
#include "ui/settings/settingsdialog.h"
#include "ui/terminal/consolepanel.h"
#include "ui/terminal/terminalwidget.h"
#include "ui/transfer/dumpdialog.h"
#include "ui/transfer/executesqlfiledialog.h"
#include "ui/transfer/exportwizard.h"
#include "ui/transfer/importwizard.h"
#include "ui/transfer/tablecopydialog.h"
#include "core/driver/connection.h"
#include "core/sql/sqlscript.h"
#include "ui/info/infopane.h"
#include "ui/localization.h"
#include "ui/mainwindow/mainwindow.h"
#include "ui/navigator/navigator.h"
#include "ui/objects/erdiagramview.h"
#include "ui/query/querybuilderdialog.h"
#include "ui/objects/objectlist.h"
#include "ui/query/queryview.h"
#include "ui/query/sqlcompletionmodel.h"

#include <KAboutApplicationDialog>
#include <KAboutData>
#include <KActionCollection>
#include <KLocalizedString>
#include <KTextEditor/CodeCompletionModel>
#include <KTextEditor/Document>
#include <KTextEditor/View>

#include <QAbstractItemModel>
#include <QAction>
#include <QApplication>
#include <QBuffer>
#include <QFileInfo>
#include <QIcon>
#include <QImage>
#include <QLinearGradient>
#include <QPainter>
#include <QPointer>
#include <QPlainTextEdit>
#include <QTabBar>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QLineEdit>
#include <QTableView>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QPushButton>
#include <QTimer>
#include <QItemSelectionModel>
#include <QPixmap>
#include <QCursor>
#include <QTreeView>

#ifdef Q_OS_MACOS
#include <unistd.h>
#endif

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
    // Su macOS lo sfondo della finestra lo disegna il sistema e grab() lo lascia trasparente.
    const QPixmap content = w->grab();
    QPixmap image(content.size());
    image.setDevicePixelRatio(content.devicePixelRatio());
    image.fill(w->palette().color(QPalette::Window));
    QPainter(&image).drawPixmap(0, 0, content);
    image.save(path);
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
/// Scheda dati corrente della finestra.
Ui::DataView *currentDataView(QWidget *window)
{
    for (auto *tabs : window->findChildren<QTabWidget *>()) {
        if (auto *view = qobject_cast<Ui::DataView *>(tabs->currentWidget())) {
            return view;
        }
    }
    return nullptr;
}

/// Scheda query corrente della finestra.
Ui::QueryView *currentQueryView(QWidget *window)
{
    for (auto *tabs : window->findChildren<QTabWidget *>()) {
        if (auto *view = qobject_cast<Ui::QueryView *>(tabs->currentWidget())) {
            return view;
        }
    }
    return nullptr;
}

Ui::TableDataModel *gridModel(Ui::DataView *view)
{
    return view ? qobject_cast<Ui::TableDataModel *>(view->findChild<QTableView *>()->model()) : nullptr;
}

int columnIndex(Ui::TableDataModel *model, const QString &name)
{
    const auto &cols = model->columns();
    for (int i = 0; i < cols.size(); ++i) {
        if (cols.at(i).name == name) {
            return i;
        }
    }
    return -1;
}

QAction *viewAction(Ui::DataView *view, const QString &name)
{
    return view->findChild<QAction *>(name);
}

/// Immagine PNG di prova (sfumatura con un'etichetta).
QByteArray samplePng()
{
    QImage image(240, 140, QImage::Format_ARGB32);
    QPainter p(&image);
    QLinearGradient g(0, 0, 240, 140);
    g.setColorAt(0, QColor(0x2a, 0x7a, 0xc0));
    g.setColorAt(1, QColor(0x2e, 0xb8, 0x8a));
    p.fillRect(image.rect(), g);
    p.setPen(Qt::white);
    QFont f = p.font();
    f.setPointSize(18);
    f.setBold(true);
    p.setFont(f);
    p.drawText(image.rect(), Qt::AlignCenter, QStringLiteral("Prodotto 1"));
    p.end();
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, "PNG");
    return bytes;
}

void runSteps(QObject *context, std::shared_ptr<QList<std::function<void()>>> steps, int delayMs)
{
    if (steps->isEmpty()) {
        return;
    }
    auto step = steps->takeFirst();
    step();
    if (steps->isEmpty()) {
        return; // l'ultimo passo chiude la finestra, che è anche il contesto del timer
    }
    QTimer::singleShot(delayMs, context, [context, steps, delayMs] {
        runSteps(context, steps, delayMs);
    });
}
} // namespace

int main(int argc, char *argv[])
{
    if (argc < 2) {
        qWarning("uso: sqlnav-snapshots <cartella-di-output> [--dark]");
        return 2;
    }
    const QString out = QDir(QString::fromLocal8Bit(argv[1])).absolutePath();
    QDir(out).removeRecursively();
    QDir().mkpath(out + QStringLiteral("/xdg/config"));
    QDir().mkpath(out + QStringLiteral("/xdg/data"));
    qputenv("XDG_CONFIG_HOME", (out + QStringLiteral("/xdg/config")).toLocal8Bit());
    qputenv("XDG_DATA_HOME", (out + QStringLiteral("/xdg/data")).toLocal8Bit());

#ifdef Q_OS_MACOS
    // macOS ignora XDG_*: si sposta la home vista dalle librerie di sistema.
    // Va impostata prima che il processo parta, quindi il programma si rilancia.
    const QByteArray home = (out + QStringLiteral("/xdg")).toLocal8Bit();
    if (qgetenv("CFFIXED_USER_HOME") != home) {
        qputenv("CFFIXED_USER_HOME", home);
        execv(QFile::encodeName(QFileInfo(QString::fromLocal8Bit(argv[0])).absoluteFilePath()).constData(), argv);
        qCritical("configurazione temporanea non attiva: mi fermo");
        return 1;
    }
#endif

    SQLNav::Platform::beforeApplication();
    QApplication app(argc, argv);
    SQLNav::Platform::setupApplication();
    Ui::initLocalization();
    KAboutData about(QStringLiteral("sqlnav"), QStringLiteral("SQLNav"), QStringLiteral("dev"));
    about.setShortDescription(i18n("Database client for MySQL, MariaDB, PostgreSQL and SQLite"));
    KAboutData::setApplicationData(about);
    Ui::registerIcons();
    QApplication::setWindowIcon(QIcon(QStringLiteral(":/sqlnav-app/icon.svg")));
    // --dark: modalità scura (Breeze Scuro), per verificare colori e icone.
    if (QCoreApplication::arguments().contains(QStringLiteral("--dark"))) {
        Ui::applyColorMode(Ui::ColorMode::Dark);
    } else {
        Ui::applyColorMode(Ui::ColorMode::Light);
    }

    // --- Profili di prova -----------------------------------------------
    using Core::Engine;
    using Core::Environment;
    // Schermate in inglese (LANGUAGE=en): anche il nome del gruppo.
    const bool english = KLocalizedString::languages().value(0).startsWith(QLatin1String("en"));
    const QString group = english ? QStringLiteral("Test containers") : QStringLiteral("Container di prova");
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
    // --console: solo il pannello Console, senza i server di prova.
    if (QCoreApplication::arguments().contains(QStringLiteral("--console"))) {
        // --user-shell: la shell dell'utente, senza scrivere nulla (cronologia intatta).
        const bool userShell = QCoreApplication::arguments().contains(QStringLiteral("--user-shell"));
        steps->append([select] {
            select({QStringLiteral("sqlnav_test.sqlite"), QStringLiteral("main")}, true);
        });
        steps->append([select, window, userShell] {
            select({QStringLiteral("sqlnav_test.sqlite"), QStringLiteral("main"), i18n("Tables")}, true);
            if (!userShell) {
                window->findChild<Ui::ConsolePanel *>()->setCommand({QStringLiteral("/bin/sh"), {}, true, {}});
            }
            window->actionCollection()->action(QStringLiteral("console"))->trigger();
        });
        steps->append([window, userShell] {
            if (userShell) {
                return;
            }
            QWidget *terminal = window->findChild<Ui::TerminalWidget *>();
            const QString command = QStringLiteral("cd /; clear; ls -la --color 2>/dev/null | head -6; for i in 1 2 3 4 5 6; do printf \"\\033[3${i}m colore$i \\033[9${i}m chiaro$i\\033[0m\"; done; echo; printf '\\033[1mgrassetto\\033[0m \\033[4msottolineato\\033[0m \\033[7minverso\\033[0m perché 漢字 ┌──┐\\n'");
            for (const QChar c : command) {
                QKeyEvent press(QEvent::KeyPress, 0, Qt::NoModifier, QString(c));
                QApplication::sendEvent(terminal, &press);
            }
            QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier, QStringLiteral("\r"));
            QApplication::sendEvent(terminal, &enter);
        });
        steps->append([window, out] {
            save(window, out, QStringLiteral("console"));
        });
        steps->append([window, &app] {
            window->close();
            app.quit();
        });
        QTimer::singleShot(1500, window, [window, steps] {
            runSteps(window, steps, 1500);
        });
        return app.exec();
    }
    // Nessuna selezione: pannello informazioni con il logo.
    steps->append([window, out] {
        save(window, out, QStringLiteral("00-avvio"));
    });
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
    // Database del server: menu contestuali, finestra e conferma di eliminazione.
    const auto contextMenu = [window, tree, out](const QString &name) {
        QTimer::singleShot(300, window, [window, out, name] {
            if (QWidget *menu = QApplication::activePopupWidget()) {
                QPixmap shot = window->grab();
                QPainter painter(&shot);
                painter.drawPixmap(window->mapFromGlobal(menu->mapToGlobal(QPoint(0, 0))), menu->grab());
                painter.end();
                shot.save(out + QLatin1Char('/') + name);
                qInfo("%s", qPrintable(out + QLatin1Char('/') + name));
                menu->close();
            }
        });
        const QPoint at = tree->viewport()->mapToGlobal(tree->visualRect(tree->currentIndex()).center());
        Q_EMIT window->findChild<Ui::Navigator *>()->contextMenuRequested(at);
    };
    steps->append([select, contextMenu] {
        select({QStringLiteral("MariaDB 11.4")});
        contextMenu(QStringLiteral("10-menu-connessione.png"));
    });
    steps->append([select, contextMenu] {
        select({QStringLiteral("PostgreSQL 17"), QStringLiteral("postgres")});
        contextMenu(QStringLiteral("11-menu-database.png"));
    });
    const auto databaseDialog = [window, out](const QUuid &id, const QString &database, const QString &name) {
        auto *dialog = new Ui::DatabaseDialog(window->connectionManager(), id, database, window);
        dialog->show();
        QTimer::singleShot(700, dialog, [dialog, out, name] {
            save(dialog, out, name);
            dialog->deleteLater();
        });
    };
    steps->append([databaseDialog, id = profiles.at(1).id] {
        databaseDialog(id, QString(), QStringLiteral("12-nuovo-database"));
    });
    steps->append([databaseDialog, id = profiles.at(1).id] {
        databaseDialog(id, QStringLiteral("sqlnav_test"), QStringLiteral("13-modifica-database-mysql"));
    });
    steps->append([databaseDialog, id = profiles.at(2).id] {
        databaseDialog(id, QStringLiteral("postgres"), QStringLiteral("14-modifica-database-postgresql"));
    });
    steps->append([window, out] {
        QTimer::singleShot(300, window, [out] {
            if (auto *question = qobject_cast<QDialog *>(QApplication::activeModalWidget())) {
                save(question, out, QStringLiteral("15-elimina-database"));
                question->reject(); // niente viene eliminato
            }
        });
        window->actionCollection()->action(QStringLiteral("delete_database"))->trigger();
    });
    // --- Fase 3: griglia dati ------------------------------------------------
    const auto activate = [tree, select](const QStringList &path) {
        select(path);
        Q_EMIT tree->activated(tree->currentIndex());
    };
    steps->append([select] {
        select({QStringLiteral("sqlnav_test.sqlite"), QStringLiteral("main"), i18n("Tables")}, true);
    });
    steps->append([activate] {
        activate({QStringLiteral("sqlnav_test.sqlite"), QStringLiteral("main"), i18n("Tables"), QStringLiteral("prodotti")});
    });
    steps->append([window, out] {
        save(window, out, QStringLiteral("20-griglia-sqlite"));
    });
    // Modifiche in sospeso (non applicate): cella cambiata, immagine, riga eliminata, riga nuova.
    steps->append([window, out] {
        auto *model = gridModel(currentDataView(window));
        model->setValue(0, columnIndex(model, QStringLiteral("nome")), KLocalizedString::languages().value(0).startsWith(QLatin1String("en")) ? QStringLiteral("Prodotto 1 (edited)") : QStringLiteral("Prodotto 1 (modificato)"));
        model->setValue(0, columnIndex(model, QStringLiteral("immagine")), samplePng());
        model->setValue(1, columnIndex(model, QStringLiteral("peso_kg")), QVariant());
        model->toggleDelete({2});
        const int row = model->addRow();
        model->setValue(row, columnIndex(model, QStringLiteral("nome")), KLocalizedString::languages().value(0).startsWith(QLatin1String("en")) ? QStringLiteral("New product") : QStringLiteral("Nuovo prodotto"));
        auto *table = currentDataView(window)->findChild<QTableView *>();
        table->setCurrentIndex(model->index(0, columnIndex(model, QStringLiteral("immagine"))));
        QApplication::processEvents();
        save(window, out, QStringLiteral("21-griglia-modifiche"));
    });
    // Anteprima SQL: si fotografa il dialogo e lo si annulla (nulla viene applicato).
    steps->append([window, out] {
        QTimer::singleShot(600, window, [out] {
            if (QWidget *dialog = QApplication::activeModalWidget()) {
                save(dialog, out, QStringLiteral("22-anteprima-sql"));
                QMetaObject::invokeMethod(dialog, "reject", Qt::QueuedConnection);
            }
        });
        viewAction(currentDataView(window), QStringLiteral("apply"))->trigger();
    });
    steps->append([window, out] {
        auto *model = gridModel(currentDataView(window));
        Ui::ValueEditorDialog::Options o;
        o.column = QStringLiteral("immagine");
        o.type = QStringLiteral("BLOB");
        o.binary = true;
        auto *dlg = new Ui::ValueEditorDialog(model->value(0, columnIndex(model, QStringLiteral("immagine"))), o, window);
        dlg->show();
        QApplication::processEvents();
        save(dlg, out, QStringLiteral("23-editor-immagine"));
        dlg->close();
        o.column = QStringLiteral("attributi");
        o.type = QStringLiteral("TEXT");
        o.binary = false;
        auto *json = new Ui::ValueEditorDialog(model->value(0, columnIndex(model, QStringLiteral("attributi"))), o, window);
        json->show();
        QApplication::processEvents();
        save(json, out, QStringLiteral("24-editor-json"));
        json->close();
    });
    steps->append([window, out] {
        auto *view = currentDataView(window);
        viewAction(view, QStringLiteral("form_view"))->trigger();
        QApplication::processEvents();
        save(window, out, QStringLiteral("25-vista-form"));
        viewAction(view, QStringLiteral("grid_view"))->trigger();
        gridModel(view)->revertAll();
    });
    // Filtro visuale: prezzo > 50 e nome che contiene "1".
    steps->append([window] {
        auto *view = currentDataView(window);
        viewAction(view, QStringLiteral("filter"))->trigger();
        Core::Filter filter;
        filter.conditions = {
            {true, QStringLiteral("prezzo"), Core::FilterOperator::Greater, QStringLiteral("50"), {}},
            {true, QStringLiteral("nome"), Core::FilterOperator::Contains, QStringLiteral("1"), {}},
        };
        auto *panel = view->findChild<Ui::FilterPanel *>();
        panel->setFilter(filter);
        Q_EMIT panel->applyRequested();
    });
    steps->append([window, out] {
        save(window, out, QStringLiteral("26-filtro"));
    });
    steps->append([activate] {
        activate({QStringLiteral("MariaDB 11.4"), QStringLiteral("sqlnav_test"), i18n("Tables"), QStringLiteral("clienti")});
    });
    steps->append([window, out] {
        save(window, out, QStringLiteral("27-mariadb-clienti"));
    });
    steps->append([select] {
        select({QStringLiteral("PostgreSQL 17"), QStringLiteral("sqlnav_test"), QStringLiteral("anagrafiche")}, true);
    });
    steps->append([select] {
        select({QStringLiteral("PostgreSQL 17"), QStringLiteral("sqlnav_test"), QStringLiteral("anagrafiche"), i18n("Tables")}, true);
    });
    steps->append([activate] {
        activate({QStringLiteral("PostgreSQL 17"), QStringLiteral("sqlnav_test"), QStringLiteral("anagrafiche"), i18n("Tables"), QStringLiteral("prodotti")});
    });
    steps->append([window, out] {
        save(window, out, QStringLiteral("28-postgres-prodotti"));
    });
    steps->append([select] {
        select({QStringLiteral("PostgreSQL 17"), QStringLiteral("sqlnav_test"), QStringLiteral("public")}, true);
    });
    steps->append([select] {
        select({QStringLiteral("PostgreSQL 17"), QStringLiteral("sqlnav_test"), QStringLiteral("public"), i18n("Tables")}, true);
    });
    steps->append([activate] {
        activate({QStringLiteral("PostgreSQL 17"), QStringLiteral("sqlnav_test"), QStringLiteral("public"), i18n("Tables"), QStringLiteral("registro_eventi")});
    });
    steps->append([window, out] {
        save(window, out, QStringLiteral("29-postgres-senza-chiave"));
    });

    // --- Fase 4: editor SQL ---------------------------------------------------
    const auto newQuery = [window] {
        window->actionCollection()->action(QStringLiteral("new_query"))->trigger();
    };
    steps->append([select, newQuery] {
        select({QStringLiteral("MariaDB 11.4"), QStringLiteral("sqlnav_test")});
        newQuery();
    });
    steps->append([window] {
        auto *q = currentQueryView(window);
        q->setText(QStringLiteral("-- Ordini per cliente\n"
                                  "SELECT c.ragione_sociale, c.citta, COUNT(o.id) AS ordini, SUM(o.totale) AS totale\n"
                                  "FROM clienti c\n"
                                  "LEFT JOIN ordini o ON o.cliente_id = c.id\n"
                                  "GROUP BY c.id\n"
                                  "ORDER BY totale DESC;\n\n"
                                  "SELECT stato, COUNT(*) AS n FROM ordini GROUP BY stato;\n\n"
                                  "UPDATE prodotti SET prezzo = prezzo WHERE id = 1;\n"));
        q->runAll();
    });
    steps->append([window, out] {
        save(window, out, QStringLiteral("30-query-risultati"));
    });
    steps->append([window, out] {
        auto *q = currentQueryView(window);
        q->findChild<QPlainTextEdit *>(QStringLiteral("messages"))->parentWidget()->parentWidget()->findChild<QTabBar *>()->setCurrentIndex(0);
        QApplication::processEvents();
        save(window, out, QStringLiteral("31-query-messaggi"));
    });
    // Completamento dopo "o.": prima si leggono le colonne, poi si apre il popup.
    steps->append([window] {
        auto *q = currentQueryView(window);
        q->setText(QStringLiteral("SELECT o.\nFROM ordini o\nJOIN clienti c ON c.id = o.cliente_id"));
        q->editor()->setCursorPosition(KTextEditor::Cursor(0, 9));
        q->completionModel()->completionInvoked(q->editor(), KTextEditor::Range(0, 9, 0, 9), KTextEditor::CodeCompletionModel::UserInvocation);
    });
    steps->append([window] {
        auto *q = currentQueryView(window);
        q->editor()->setFocus();
        q->editor()->startCompletion(KTextEditor::Range(0, 9, 0, 9), q->completionModel());
    });
    steps->append([window, out] {
        save(window, out, QStringLiteral("32-query-completamento"));
        currentQueryView(window)->editor()->abortCompletion();
    });
    steps->append([window, out] {
        auto *q = currentQueryView(window);
        q->setText(QStringLiteral("select c.citta, count(*) as clienti, sum(o.totale) as totale from clienti c join ordini o on o.cliente_id = c.id "
                                  "where o.stato in ('spedito', 'consegnato') and o.totale > 10 group by c.citta having count(*) > 1 order by totale desc"));
        q->formatSql();
        q->findChild<QTabWidget *>()->setCurrentIndex(1); // cronologia nel pannello laterale
        QApplication::processEvents();
        for (auto *tabs : q->findChildren<QTabWidget *>()) {
            if (tabs->count() == 2 && tabs->tabText(1) == i18n("History")) {
                tabs->setCurrentIndex(1);
            }
        }
        save(window, out, QStringLiteral("33-query-formattata-cronologia"));
    });
    steps->append([select, newQuery] {
        select({QStringLiteral("PostgreSQL 17"), QStringLiteral("sqlnav_test")});
        newQuery();
    });
    steps->append([window] {
        auto *q = currentQueryView(window);
        q->setText(QStringLiteral("SELECT p.nome, c.nome AS categoria, p.prezzo\nFROM anagrafiche.prodotti p\n"
                                  "JOIN anagrafiche.categorie c ON c.id = p.categoria_id\nWHERE p.prezzo > 10\nORDER BY p.prezzo DESC;"));
        q->explain();
    });
    steps->append([window, out] {
        save(window, out, QStringLiteral("34-query-explain-postgres"));
    });
    steps->append([window] {
        // Nessuna richiesta di salvataggio alla chiusura.
        for (auto *q : window->findChildren<Ui::QueryView *>()) {
            q->document()->setModified(false);
        }
    });

    steps->append([window, out] {
        auto *dlg = new Ui::SettingsDialog(window);
        dlg->show();
        QApplication::processEvents();
        save(dlg, out, QStringLiteral("40-impostazioni-aspetto"));
        dlg->close();
        dlg->deleteLater();
    });
    steps->append([window, out] {
        auto *dlg = new KAboutApplicationDialog(KAboutData::applicationData(), window);
        dlg->show();
        QApplication::processEvents();
        save(dlg, out, QStringLiteral("41-informazioni"));
        dlg->close();
        dlg->deleteLater();
    });
    // Dump SQL (MariaDB) ed esecuzione di un file con errori (SQLite, solo SELECT).
    {
        const QUuid mariaId = profiles[0].id;
        const QUuid liteId = lite.id;
        auto dumpDialog = std::make_shared<QPointer<Ui::DumpDialog>>();
        auto execDialog = std::make_shared<QPointer<Ui::ExecuteSqlFileDialog>>();
        steps->append([window, out, mariaId, dumpDialog] {
            Core::SqlDumpOptions options;
            options.database = QStringLiteral("sqlnav_test");
            *dumpDialog = new Ui::DumpDialog(window->connectionManager(), mariaId, options, QDir(out).filePath(QStringLiteral("xdg/sqlnav_test.sql.gz")), window);
            (*dumpDialog)->show();
            (*dumpDialog)->start();
        });
        steps->append([] { }); // attesa della fine del dump
        steps->append([out, dumpDialog] {
            if (*dumpDialog) {
                save(dumpDialog->data(), out, QStringLiteral("50-dump"));
                (*dumpDialog)->close();
            }
        });
        steps->append([window, out, liteId, execDialog] {
            const QString file = QDir(out).filePath(QStringLiteral("xdg/prova.sql"));
            QFile f(file);
            if (f.open(QIODevice::WriteOnly)) {
                f.write("-- Solo letture: il file di prova non cambia.\nSELECT count(*) FROM clienti;\nSELEC 1;\nSELECT count(*) FROM ordini;\nSELECT * FROM manca;\n");
            }
            *execDialog = new Ui::ExecuteSqlFileDialog(window->connectionManager(), liteId, QStringLiteral("main"), window);
            (*execDialog)->setFile(file);
            (*execDialog)->setContinueOnError(true);
            (*execDialog)->show();
            (*execDialog)->start();
        });
        steps->append([out, execDialog] {
            if (*execDialog) {
                auto *tabs = (*execDialog)->findChild<QTabWidget *>();
                tabs->setCurrentIndex(0);
                QApplication::processEvents();
                save(execDialog->data(), out, QStringLiteral("51-esegui-file"));
                tabs->setCurrentIndex(1);
                QApplication::processEvents();
                save(execDialog->data(), out, QStringLiteral("52-esegui-file-registro"));
                (*execDialog)->close();
            }
        });
    }
    // Designer: tabella MariaDB esistente (campi, indici, FK, anteprima di una
    // modifica non salvata) e tabella nuova PostgreSQL (anteprima del CREATE).
    {
        auto designer = [window]() -> Ui::TableDesigner * {
            for (auto *tabs : window->findChildren<QTabWidget *>()) {
                if (auto *view = qobject_cast<Ui::TableDesigner *>(tabs->currentWidget())) {
                    return view;
                }
            }
            return nullptr;
        };
        auto page = [](Ui::TableDesigner *view, int index) {
            view->findChild<QTabWidget *>(QStringLiteral("pages"))->setCurrentIndex(index);
            QApplication::processEvents();
        };
        steps->append([select] {
            select({QStringLiteral("MariaDB 11.4"), QStringLiteral("sqlnav_test"), i18n("Tables"), QStringLiteral("ordini")});
        });
        steps->append([window] {
            window->actionCollection()->action(QStringLiteral("design_object"))->trigger();
        });
        steps->append([window, out, designer] {
            if (auto *view = designer()) {
                auto *fields = view->findChild<QTableView *>(QStringLiteral("fields"));
                fields->setCurrentIndex(fields->model()->index(3, 0));
                QApplication::processEvents();
                save(window, out, QStringLiteral("60-designer-campi"));
            }
        });
        steps->append([window, out, designer, page] {
            if (auto *view = designer()) {
                page(view, 1);
                save(window, out, QStringLiteral("61-designer-indici"));
                page(view, 2);
                save(window, out, QStringLiteral("62-designer-chiavi-esterne"));
                // Modifica di prova, solo in anteprima.
                page(view, 0);
                view->findChild<QAction *>(QStringLiteral("add"))->trigger();
                auto *fields = view->findChild<QTableView *>(QStringLiteral("fields"))->model();
                const int row = fields->rowCount() - 1;
                fields->setData(fields->index(row, 0), QStringLiteral("note"), Qt::EditRole);
                fields->setData(fields->index(row, 1), QStringLiteral("text"), Qt::EditRole);
                fields->setData(fields->index(1, 1), QStringLiteral("bigint unsigned"), Qt::EditRole);
                page(view, 6);
                save(window, out, QStringLiteral("63-designer-anteprima"));
                view->reload(); // scarta la modifica
            }
        });
        steps->append([select] {
            select({QStringLiteral("PostgreSQL 17"), QStringLiteral("sqlnav_test"), QStringLiteral("vendite")});
        });
        steps->append([window, out, designer, page] {
            window->actionCollection()->action(QStringLiteral("new_table"))->trigger();
            auto *view = designer();
            if (!view) {
                return;
            }
            page(view, 5);
            auto *name = view->findChild<QLineEdit *>(QStringLiteral("table_name"));
            name->setText(QStringLiteral("spedizioni"));
            Q_EMIT name->textEdited(name->text());
            page(view, 0);
            auto *fields = view->findChild<QTableView *>(QStringLiteral("fields"))->model();
            auto *add = view->findChild<QAction *>(QStringLiteral("add"));
            const struct {
                const char *name;
                const char *type;
                bool notNull;
                const char *def;
            } cols[] = {{"ordine_id", "integer", true, ""}, {"corriere", "character varying(60)", true, ""}, {"spedita_il", "timestamp with time zone", false, "now()"}};
            for (const auto &c : cols) {
                add->trigger();
                const int row = fields->rowCount() - 1;
                fields->setData(fields->index(row, 0), QString::fromLatin1(c.name), Qt::EditRole);
                fields->setData(fields->index(row, 1), QString::fromLatin1(c.type), Qt::EditRole);
                if (c.notNull) {
                    fields->setData(fields->index(row, 2), Qt::Checked, Qt::CheckStateRole);
                }
                fields->setData(fields->index(row, 5), QString::fromLatin1(c.def), Qt::EditRole);
            }
            page(view, 2);
            view->findChild<QAction *>(QStringLiteral("add"))->trigger();
            auto *fks = view->findChild<QTableView *>(QStringLiteral("foreign_keys"))->model();
            fks->setData(fks->index(0, 1), QStringLiteral("ordine_id"), Qt::EditRole);
            fks->setData(fks->index(0, 3), QStringLiteral("ordini"), Qt::EditRole);
            fks->setData(fks->index(0, 4), QStringLiteral("id"), Qt::EditRole);
            fks->setData(fks->index(0, 5), QStringLiteral("CASCADE"), Qt::EditRole);
            page(view, 0);
            save(window, out, QStringLiteral("64-designer-nuova-campi"));
            page(view, 6);
            save(window, out, QStringLiteral("65-designer-nuova-anteprima"));
            // Chiusura senza salvare.
            for (auto *tabs : window->findChildren<QTabWidget *>()) {
                const int i = tabs->indexOf(view);
                if (i >= 0) {
                    tabs->removeTab(i);
                    view->deleteLater();
                }
            }
        });
        // Editor di una funzione PostgreSQL (aperta con doppio clic).
        steps->append([select] {
            select({QStringLiteral("PostgreSQL 17"), QStringLiteral("sqlnav_test"), QStringLiteral("vendite"), i18n("Functions"),
                    QStringLiteral("f_totale_cliente(p_cliente integer)")});
        });
        steps->append([window] {
            window->actionCollection()->action(QStringLiteral("design_object"))->trigger();
        });
        steps->append([window, out] {
            save(window, out, QStringLiteral("66-editor-funzione"));
        });
    }
    // Copia per trascinamento: menu al rilascio (MariaDB → PostgreSQL) e
    // finestra di avanzamento. La copia va in uno schema di prova, eliminato alla fine.
    {
        const QUuid maria = profiles[0].id;
        const QUuid pg = profiles[2].id;
        auto pgExec = [](const QString &sql) {
            auto c = Core::createConnection(Engine::PostgreSQL);
            Core::ConnectParams p;
            p.engine = Engine::PostgreSQL;
            p.host = QStringLiteral("127.0.0.1");
            p.port = 15432;
            p.user = QStringLiteral("sqlnav");
            p.password = QStringLiteral("sqlnav_test_pw");
            p.database = QStringLiteral("sqlnav_test");
            Core::DbError e;
            Core::QueryResult r;
            if (!c->open(p, &e) || !c->execute(sql, &r, &e)) {
                qWarning("%s: %s", qPrintable(sql), qPrintable(e.message));
            }
        };
        const QStringList names{QStringLiteral("clienti"), QStringLiteral("ordini"), QStringLiteral("righe_ordine")};
        steps->append([select] {
            select({QStringLiteral("PostgreSQL 17"), QStringLiteral("sqlnav_test"), QStringLiteral("anagrafiche")}, true);
        });
        steps->append([window, tree, out, maria, pg, names, select] {
            // Selezione multipla delle tabelle trascinate.
            select({QStringLiteral("MariaDB 11.4"), QStringLiteral("sqlnav_test"), i18n("Tables"), names.first()});
            for (const QString &n : names) {
                const QModelIndex idx = walk(tree, {QStringLiteral("MariaDB 11.4"), QStringLiteral("sqlnav_test"), i18n("Tables"), n}, false);
                tree->selectionModel()->select(idx, QItemSelectionModel::Select);
            }
            const QModelIndex target = walk(tree, {QStringLiteral("PostgreSQL 17"), QStringLiteral("sqlnav_test"), QStringLiteral("anagrafiche")}, false);
            const QRect rect = tree->visualRect(target);
            // Il menu si apre dove si rilascia: sopra lo schema di destinazione.
            QCursor::setPos(tree->viewport()->mapToGlobal(rect.center() + QPoint(40, 0)));
            QTimer::singleShot(700, window, [window, out] {
                if (QWidget *menu = QApplication::activePopupWidget()) {
                    QPixmap shot = window->grab();
                    QPainter painter(&shot);
                    painter.drawPixmap(window->mapFromGlobal(menu->mapToGlobal(QPoint(0, 0))), menu->grab());
                    painter.end();
                    shot.save(out + QStringLiteral("/70-copia-menu.png"));
                    qInfo("%s", qPrintable(out + QStringLiteral("/70-copia-menu.png")));
                    menu->close();
                }
            });
            QList<Core::ObjectRef> tables;
            for (const QString &n : names) {
                tables.append(Core::ObjectRef{QStringLiteral("sqlnav_test"), {}, Core::ObjectKind::Table, n, {}, {}});
            }
            Q_EMIT window->findChild<Ui::Navigator *>()->tablesDropped(maria, tables, pg, QStringLiteral("sqlnav_test"), QStringLiteral("anagrafiche"));
        });
        auto copyDialog = std::make_shared<QPointer<Ui::TableCopyDialog>>();
        steps->append([window, maria, pg, names, pgExec, copyDialog] {
            pgExec(QStringLiteral("DROP SCHEMA IF EXISTS sqlnav_snap CASCADE; CREATE SCHEMA sqlnav_snap"));
            Core::TableCopyOptions o;
            for (const QString &n : names) {
                o.tables.append(Core::ObjectRef{QStringLiteral("sqlnav_test"), {}, Core::ObjectKind::Table, n, {}, {}});
            }
            o.targetDatabase = QStringLiteral("sqlnav_test");
            o.targetSchema = QStringLiteral("sqlnav_snap");
            *copyDialog = new Ui::TableCopyDialog(window->connectionManager(), maria, pg, o, window);
            (*copyDialog)->show();
            (*copyDialog)->start();
        });
        steps->append([] { });
        steps->append([] { });
        steps->append([out, copyDialog, pgExec] {
            if (*copyDialog) {
                save(copyDialog->data(), out, QStringLiteral("71-copia-avanzamento"));
                (*copyDialog)->close();
            }
            pgExec(QStringLiteral("DROP SCHEMA IF EXISTS sqlnav_snap CASCADE"));
        });
        // Scheda Oggetti: più tabelle selezionate e menu contestuale.
        steps->append([select] {
            select({QStringLiteral("MariaDB 11.4"), QStringLiteral("sqlnav_test")});
        });
        steps->append([window, out, names] {
            auto *list = window->findChild<Ui::ObjectList *>();
            for (QWidget *w = list->parentWidget(); w; w = w->parentWidget()) {
                if (auto *tabs = qobject_cast<QTabWidget *>(w)) {
                    tabs->setCurrentWidget(list);
                    break;
                }
            }
            QTreeView *view = list->view();
            view->setFocus();
            view->clearSelection();
            QModelIndex last;
            for (int r = 0; r < view->model()->rowCount(); ++r) {
                const QModelIndex idx = view->model()->index(r, 0);
                if (names.contains(idx.data().toString())) {
                    view->selectionModel()->select(idx, QItemSelectionModel::Select | QItemSelectionModel::Rows);
                    last = idx;
                }
            }
            view->selectionModel()->setCurrentIndex(last, QItemSelectionModel::NoUpdate);
            const QPoint at = view->viewport()->mapToGlobal(view->visualRect(last).center());
            QTimer::singleShot(700, window, [window, out] {
                if (QWidget *menu = QApplication::activePopupWidget()) {
                    QPixmap shot = window->grab();
                    QPainter painter(&shot);
                    painter.drawPixmap(window->mapFromGlobal(menu->mapToGlobal(QPoint(0, 0))), menu->grab());
                    painter.end();
                    shot.save(out + QStringLiteral("/72-oggetti-menu.png"));
                    qInfo("%s", qPrintable(out + QStringLiteral("/72-oggetti-menu.png")));
                    menu->close();
                }
            });
            Q_EMIT list->contextMenuRequested(at);
        });

        // Procedure di export e import: export di due tabelle in CSV (in una
        // cartella temporanea), poi import del file di clienti, senza avviarlo.
        auto tmp = std::make_shared<QTemporaryDir>();
        auto exportWizard = std::make_shared<QPointer<Ui::ExportWizard>>();
        steps->append([window, maria, tmp, exportWizard, out] {
            QList<Core::ObjectRef> objects;
            for (const Core::ObjectInfo &info : window->connectionManager()->objects(maria, QStringLiteral("sqlnav_test"), QString())) {
                if (info.ref.kind == Core::ObjectKind::Table || info.ref.kind == Core::ObjectKind::View) {
                    objects.append(info.ref);
                }
            }
            QList<Core::ObjectRef> selected;
            for (const Core::ObjectRef &o : std::as_const(objects)) {
                if (o.name == QLatin1String("clienti") || o.name == QLatin1String("prodotti")) {
                    selected.append(o);
                }
            }
            auto *w = new Ui::ExportWizard(window->connectionManager(), maria, QStringLiteral("sqlnav_test"), QString(), objects, selected, window);
            *exportWizard = w;
            w->setFolder(tmp->path());
            w->show();
            w->setFormat(Core::DataFormat::Csv);
            QApplication::processEvents();
            save(w, out, QStringLiteral("73-export-formato"));
            w->goTo(Ui::ExportWizard::FilesPage);
            QApplication::processEvents();
            save(w, out, QStringLiteral("74-export-file"));
            w->goTo(Ui::ExportWizard::FieldsPage);
        });
        steps->append([exportWizard, out] {
            if (Ui::ExportWizard *w = *exportWizard) {
                save(w, out, QStringLiteral("75-export-campi"));
                w->goTo(Ui::ExportWizard::OptionsPage);
                QApplication::processEvents();
                save(w, out, QStringLiteral("76-export-opzioni"));
                w->goTo(Ui::ExportWizard::RunPage);
                w->startButton()->click();
            }
        });
        steps->append([] { });
        steps->append([exportWizard, out] {
            if (Ui::ExportWizard *w = *exportWizard) {
                save(w, out, QStringLiteral("77-export-avvio"));
                w->close();
            }
        });
        auto importWizard = std::make_shared<QPointer<Ui::ImportWizard>>();
        steps->append([window, maria, tmp, importWizard, out] {
            auto *w = Ui::ImportWizard::importData(window, window->connectionManager(), maria, QStringLiteral("sqlnav_test"), QString(), QString());
            *importWizard = w;
            w->setFormat(Core::DataFormat::Csv);
            w->addFile(tmp->filePath(QStringLiteral("clienti.csv")));
            w->goTo(Ui::ImportWizard::FilesPage);
            QApplication::processEvents();
            save(w, out, QStringLiteral("78-import-file"));
            w->goTo(Ui::ImportWizard::RowsPage);
            QApplication::processEvents();
            save(w, out, QStringLiteral("79-import-formati"));
            w->goTo(Ui::ImportWizard::TablesPage);
            QApplication::processEvents();
            save(w, out, QStringLiteral("80-import-tabelle"));
            w->goTo(Ui::ImportWizard::FieldsPage);
        });
        steps->append([importWizard, out] {
            if (Ui::ImportWizard *w = *importWizard) {
                save(w, out, QStringLiteral("81-import-campi"));
                w->setMode(Core::ImportMode::AppendUpdate);
                w->goTo(Ui::ImportWizard::ModePage);
                QApplication::processEvents();
                save(w, out, QStringLiteral("82-import-modalita"));
                w->goTo(Ui::ImportWizard::RunPage);
                QApplication::processEvents();
                save(w, out, QStringLiteral("83-import-avvio"));
                // Formati e opzioni di XML.
                w->goTo(Ui::ImportWizard::FormatPage);
                w->setFormat(Core::DataFormat::Xml);
                QApplication::processEvents();
                save(w, out, QStringLiteral("84-import-tipo"));
                w->goTo(Ui::ImportWizard::FileOptionsPage);
                QApplication::processEvents();
                save(w, out, QStringLiteral("85-import-xml"));
                w->close();
            }
        });
    }
    // Monitor del server (MariaDB e MySQL 8 insieme) e utenti PostgreSQL
    // (l'utente di prova di MySQL/MariaDB non legge mysql.user).
    {
        const QUuid maria = profiles[0].id;
        const QUuid mysql = profiles[1].id;
        const QUuid pg = profiles[2].id;
        auto monitor = std::make_shared<QPointer<Ui::ServerMonitorView>>();
        steps->append([window, maria, mysql, monitor] {
            auto *v = new Ui::ServerMonitorView(window->connectionManager(), Engine::MySQL, maria);
            v->setAttribute(Qt::WA_DeleteOnClose);
            v->resize(1100, 560);
            v->setServerChecked(mysql, true);
            v->show();
            *monitor = v;
        });
        steps->append([] { });
        steps->append([monitor, out] {
            if (Ui::ServerMonitorView *v = *monitor) {
                v->view(Ui::ServerMonitorView::ProcessPage)->resizeColumnToContents(Ui::ServerMonitorView::ServerColumn);
                save(v, out, QStringLiteral("86-monitor-processi"));
                v->setPage(Ui::ServerMonitorView::VariablePage);
                v->setFilter(QStringLiteral("max_conn"));
            }
        });
        steps->append([] { });
        steps->append([monitor, out] {
            if (Ui::ServerMonitorView *v = *monitor) {
                v->view(Ui::ServerMonitorView::VariablePage)->resizeColumnToContents(1);
                save(v, out, QStringLiteral("87-monitor-variabili"));
                v->close();
            }
        });
        auto users = std::make_shared<QPointer<Ui::UserList>>();
        auto editor = std::make_shared<QPointer<Ui::UserEditor>>();
        steps->append([window, pg, users, editor] {
            auto *list = new Ui::UserList(window->connectionManager());
            list->setAttribute(Qt::WA_DeleteOnClose);
            list->resize(1000, 400);
            list->setConnection(pg, QStringLiteral("sqlnav_test"));
            list->show();
            *users = list;
            auto *e = new Ui::UserEditor(window->connectionManager(), pg, QStringLiteral("sqlnav_test"), QString(), QString());
            e->setAttribute(Qt::WA_DeleteOnClose);
            e->resize(820, 560);
            e->show();
            *editor = e;
        });
        steps->append([] { });
        steps->append([users, editor, out] {
            if (Ui::UserList *list = *users) {
                save(list, out, QStringLiteral("88-utenti-elenco"));
                list->close();
            }
            if (Ui::UserEditor *e = *editor) {
                if (!e->isLoaded()) { // senza il server di prova la scheda resta vuota
                    e->deleteLater();
                    return;
                }
                qobject_cast<QLineEdit *>(e->field(QStringLiteral("user_name")))->setText(QStringLiteral("lettore"));
                e->setServerPrivilege(QStringLiteral("LOGIN"), true);
                e->addGrant({Core::GrantLevel::Database, QStringLiteral("sqlnav_test"), QString(), QString(), {QStringLiteral("CONNECT")}});
                e->addGrant({Core::GrantLevel::Schema, QStringLiteral("sqlnav_test"), QStringLiteral("anagrafiche"), QString(), {QStringLiteral("USAGE")}});
                e->addGrant({Core::GrantLevel::Table,
                             QStringLiteral("sqlnav_test"),
                             QStringLiteral("anagrafiche"),
                             QStringLiteral("clienti"),
                             {QStringLiteral("SELECT")}});
                QApplication::processEvents();
                save(e, out, QStringLiteral("89-utente-generale"));
                e->setPage(Ui::UserEditor::ServerPage);
                QApplication::processEvents();
                save(e, out, QStringLiteral("90-utente-attributi"));
                e->setPage(Ui::UserEditor::ObjectPage);
                QApplication::processEvents();
                save(e, out, QStringLiteral("91-utente-oggetti"));
                e->setPage(Ui::UserEditor::PreviewPage);
                QApplication::processEvents();
                save(e, out, QStringLiteral("92-utente-anteprima"));
                // Chiusura senza salvare (nessuna domanda: la scheda è chiusa dal programma).
                e->deleteLater();
            }
        });
    }
    // Sincronizzazione della struttura fra due schemi PostgreSQL di prova
    // (sqlnav_sync_a → sqlnav_sync_b), eliminati alla fine. Lo script non si
    // esegue: il registro si mostra con uno script di sola creazione.
    {
        const QUuid pg = profiles[2].id;
        auto pgExec = [](const QString &sql) {
            auto c = Core::createConnection(Engine::PostgreSQL);
            Core::ConnectParams p;
            p.engine = Engine::PostgreSQL;
            p.host = QStringLiteral("127.0.0.1");
            p.port = 15432;
            p.user = QStringLiteral("sqlnav");
            p.password = QStringLiteral("sqlnav_test_pw");
            p.database = QStringLiteral("sqlnav_test");
            Core::DbError e;
            if (!c->open(p, &e)) {
                qWarning("%s", qPrintable(e.message));
                return;
            }
            for (const Core::SqlStatement &st : Core::splitSql(sql, Engine::PostgreSQL)) {
                if (!c->execute(st.text, nullptr, &e)) {
                    qWarning("%s: %s", qPrintable(st.text), qPrintable(e.message));
                }
            }
        };
        auto sync = std::make_shared<QPointer<Ui::StructureSyncDialog>>();
        steps->append([window, pg, pgExec, sync] {
            pgExec(QStringLiteral(
                "DROP SCHEMA IF EXISTS sqlnav_sync_a CASCADE; DROP SCHEMA IF EXISTS sqlnav_sync_b CASCADE;"
                "CREATE SCHEMA sqlnav_sync_a; CREATE SCHEMA sqlnav_sync_b;"
                "CREATE TABLE sqlnav_sync_a.clienti (id integer GENERATED BY DEFAULT AS IDENTITY PRIMARY KEY, ragione_sociale varchar(120) NOT NULL,"
                " partita_iva varchar(11), email varchar(200), creato timestamp DEFAULT now());"
                "CREATE INDEX ix_clienti_piva ON sqlnav_sync_a.clienti (partita_iva);"
                "CREATE TABLE sqlnav_sync_a.prodotti (id integer PRIMARY KEY, descrizione text NOT NULL, prezzo numeric(10,2));"
                "CREATE TABLE sqlnav_sync_a.ordini (id integer PRIMARY KEY, cliente integer NOT NULL REFERENCES sqlnav_sync_a.clienti (id), data date NOT NULL);"
                "CREATE TABLE sqlnav_sync_a.righe_ordine (ordine integer REFERENCES sqlnav_sync_a.ordini (id), prodotto integer REFERENCES sqlnav_sync_a.prodotti (id),"
                " quantita integer NOT NULL DEFAULT 1, PRIMARY KEY (ordine, prodotto));"
                "CREATE VIEW sqlnav_sync_a.v_clienti AS SELECT id, ragione_sociale, email FROM sqlnav_sync_a.clienti;"
                "CREATE FUNCTION sqlnav_sync_a.totale_ordine(o integer) RETURNS numeric LANGUAGE sql AS $$"
                " SELECT sum(r.quantita * p.prezzo) FROM sqlnav_sync_a.righe_ordine r JOIN sqlnav_sync_a.prodotti p ON p.id = r.prodotto WHERE r.ordine = o $$;"
                "CREATE TABLE sqlnav_sync_b.clienti (id integer GENERATED BY DEFAULT AS IDENTITY PRIMARY KEY, ragione_sociale varchar(80), partita_iva varchar(11), fax varchar(20));"
                "CREATE TABLE sqlnav_sync_b.prodotti (id integer PRIMARY KEY, descrizione text NOT NULL, prezzo numeric(10,2));"
                "CREATE TABLE sqlnav_sync_b.magazzino_vecchio (id integer PRIMARY KEY);"
                "CREATE VIEW sqlnav_sync_b.v_clienti AS SELECT id, ragione_sociale FROM sqlnav_sync_b.clienti;"));
            auto *d = new Ui::StructureSyncDialog(window->connectionManager(), window);
            d->setAttribute(Qt::WA_DeleteOnClose);
            d->resize(900, 720);
            d->setSource(pg, QStringLiteral("sqlnav_test"), QStringLiteral("sqlnav_sync_a"));
            d->setTarget(pg, QStringLiteral("sqlnav_test"), QStringLiteral("sqlnav_sync_b"));
            d->show();
            *sync = d;
        });
        steps->append([] { });
        steps->append([sync, out] {
            if (Ui::StructureSyncDialog *d = *sync) {
                save(d, out, QStringLiteral("93-sync-origine"));
                d->compare();
            }
        });
        steps->append([] { });
        steps->append([] { });
        steps->append([sync, out] {
            if (Ui::StructureSyncDialog *d = *sync) {
                for (int i = 0; i < d->items().size(); ++i) {
                    if (d->items().at(i).name == QLatin1String("clienti")) {
                        QTreeWidgetItemIterator it(d->tree());
                        for (; *it; ++it) {
                            if ((*it)->data(0, Qt::UserRole + 1).toInt() == i && (*it)->parent()) {
                                d->tree()->setCurrentItem(*it);
                            }
                        }
                    }
                }
                QApplication::processEvents();
                save(d, out, QStringLiteral("94-sync-confronto"));
                d->deploy();
                QApplication::processEvents();
                save(d, out, QStringLiteral("95-sync-script"));
            }
        });
        steps->append([sync] {
            if (Ui::StructureSyncDialog *d = *sync) {
                d->setContinueOnError(true);
                d->execute();
            }
        });
        steps->append([] { });
        steps->append([sync, out, pgExec] {
            if (Ui::StructureSyncDialog *d = *sync) {
                save(d, out, QStringLiteral("96-sync-registro"));
                d->close();
            }
            pgExec(QStringLiteral("DROP SCHEMA IF EXISTS sqlnav_sync_a CASCADE; DROP SCHEMA IF EXISTS sqlnav_sync_b CASCADE"));
        });
    }
    // Vista ER (sola lettura) delle tabelle di MariaDB sqlnav_test: disposizione
    // automatica, poi una tabella selezionata e la ricerca.
    steps->append([select] {
        select({QStringLiteral("MariaDB 11.4"), QStringLiteral("sqlnav_test")});
    });
    steps->append([window] {
        auto *list = window->findChild<Ui::ObjectList *>();
        for (QWidget *w = list->parentWidget(); w; w = w->parentWidget()) {
            if (auto *tabs = qobject_cast<QTabWidget *>(w)) {
                tabs->setCurrentWidget(list);
                break;
            }
        }
        list->setViewMode(Ui::ObjectList::ViewMode::Diagram);
    });
    steps->append([] { });
    steps->append([] { });
    steps->append([window, out] {
        auto *list = window->findChild<Ui::ObjectList *>();
        list->diagram()->autoLayout();
        QApplication::processEvents();
        save(window, out, QStringLiteral("97-er-diagramma"));
        Core::ObjectRef ordini;
        ordini.database = QStringLiteral("sqlnav_test");
        ordini.name = QStringLiteral("ordini");
        list->selectObject(ordini);
        list->diagram()->setZoom(0.8);
        QApplication::processEvents();
        save(window, out, QStringLiteral("98-er-selezione"));
        list->setViewMode(Ui::ObjectList::ViewMode::List);
    });
    // Query builder su MariaDB sqlnav_test: ordini ⋈ clienti (tutti i clienti),
    // campi scelti, condizione, ordinamento; poi l'anteprima SQL.
    {
        const QUuid maria = profiles[0].id;
        auto builder = std::make_shared<QPointer<Ui::QueryBuilderDialog>>();
        steps->append([window, maria, builder] {
            auto *d = new Ui::QueryBuilderDialog(window->connectionManager(), maria, QStringLiteral("sqlnav_test"), window);
            d->setAttribute(Qt::WA_DeleteOnClose);
            d->resize(1000, 700);
            d->show();
            const int ordini = d->addTable(QStringLiteral("sqlnav_test"), QString(), QStringLiteral("ordini"));
            const int clienti = d->addTable(QStringLiteral("sqlnav_test"), QString(), QStringLiteral("clienti"));
            d->addJoin(ordini, QStringLiteral("cliente_id"), clienti, QStringLiteral("id"));
            d->setJoinType(0, Core::QbJoinType::RightPreserved);
            d->setFieldChecked(clienti, QStringLiteral("ragione_sociale"), true);
            d->setFieldChecked(ordini, QStringLiteral("data_ordine"), true);
            d->setFieldChecked(ordini, QStringLiteral("totale"), true);
            d->setFieldAlias(2, QStringLiteral("importo"));
            d->setWhere(QStringLiteral("sqlnav_test.ordini.stato <> 'annullato'"));
            d->addOrder(QStringLiteral("sqlnav_test.clienti.ragione_sociale"));
            *builder = d;
        });
        steps->append([] { });
        steps->append([builder, out] {
            if (Ui::QueryBuilderDialog *d = *builder) {
                save(d, out, QStringLiteral("99-query-builder"));
                if (auto *tabs = d->findChild<QTabBar *>(QStringLiteral("qb_tabs"))) {
                    tabs->setCurrentIndex(5);
                }
                QApplication::processEvents();
                save(d, out, QStringLiteral("99-query-builder-sql"));
                d->close();
            }
        });
    }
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
    // Senza i server di prova restano aperti i messaggi di errore: si chiudono prima
    // della finestra principale, che li contiene.
    steps->append([] {
        while (QWidget *modal = QApplication::activeModalWidget()) {
            if (!modal->close()) {
                break;
            }
        }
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
