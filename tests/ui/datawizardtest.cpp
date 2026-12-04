// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only
//
// Procedure di export e import dei dati su file SQLite temporanei:
// passi, campi, opzioni, file scritti e record importati. Configurazione in
// modalità test.

#include "core/connection/connectionstore.h"
#include "core/connection/secretstore.h"
#include "core/driver/connection.h"
#include "ui/connection/connectionmanager.h"
#include "ui/transfer/exportwizard.h"
#include "ui/transfer/importwizard.h"

#include <KLocalizedString>
#include <KSharedConfig>
#include <KConfigGroup>

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFile>
#include <QLineEdit>
#include <QListWidget>
#include <QSpinBox>
#include <QPointer>
#include <QPushButton>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QTreeWidget>

using namespace SQLNav;
using namespace SQLNav::Core;
using Ui::ConnectionManager;

namespace
{
QByteArray readFile(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

bool writeFile(const QString &path, const QByteArray &bytes)
{
    QFile f(path);
    return f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size();
}

ObjectRef table(const QString &name, ObjectKind kind = ObjectKind::Table)
{
    ObjectRef r;
    r.database = QStringLiteral("main");
    r.kind = kind;
    r.name = name;
    return r;
}

/// Risponde alla prossima finestra modale con il pulsante del ruolo indicato.
void answerNextDialog(QDialogButtonBox::ButtonRole role)
{
    auto *timer = new QTimer;
    timer->setInterval(50);
    QObject::connect(timer, &QTimer::timeout, timer, [timer, role] {
        auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!dialog) {
            return;
        }
        if (role == QDialogButtonBox::RejectRole) {
            timer->deleteLater();
            dialog->reject(); // Annulla (KMessageBox gli dà un altro ruolo)
            return;
        }
        for (QDialogButtonBox *box : dialog->findChildren<QDialogButtonBox *>()) {
            for (QAbstractButton *b : box->buttons()) {
                if (box->buttonRole(b) == role) {
                    timer->deleteLater();
                    b->click();
                    return;
                }
            }
        }
    });
    timer->start();
}
} // namespace

class DataWizardTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir m_dir;
    ConnectionManager *m_manager = nullptr;
    QUuid m_source;

    QUuid addSqlite(const QString &name, const QString &file)
    {
        ConnectionProfile profile;
        profile.name = name;
        profile.engine = Engine::SQLite;
        profile.sqliteFile = file;
        QString error;
        if (!m_manager->saveProfile(profile, {}, &error)) {
            qWarning("%s", qPrintable(error));
        }
        return profile.id;
    }

    QPointer<Ui::ExportWizard> newExport(const QList<ObjectRef> &selected)
    {
        const QList<ObjectRef> objects = {table(QStringLiteral("clienti")),
                                          table(QStringLiteral("prodotti")),
                                          table(QStringLiteral("v_ordini_clienti"), ObjectKind::View)};
        auto *w = new Ui::ExportWizard(m_manager, m_source, QStringLiteral("main"), QString(), objects, selected);
        w->setFolder(m_dir.path());
        w->show();
        return w;
    }

    QStringList query(const QString &sql)
    {
        auto c = createConnection(Engine::SQLite);
        ConnectParams p;
        p.engine = Engine::SQLite;
        p.sqliteFile = m_dir.filePath(QStringLiteral("sorgente.sqlite"));
        DbError e;
        QueryResult r;
        if (!c->open(p, &e) || !c->execute(sql, &r, &e)) {
            qWarning("%s: %s", qPrintable(sql), qPrintable(e.message));
            return {QStringLiteral("ERRORE")};
        }
        QStringList out;
        for (const QVariantList &row : std::as_const(r.rows)) {
            QStringList cells;
            for (const QVariant &v : row) {
                cells.append(v.isNull() ? QStringLiteral("<NULL>") : v.toString());
            }
            out.append(cells.join(QLatin1Char('|')));
        }
        return out;
    }

    QPointer<Ui::ImportWizard> newImport(const QString &target = QString())
    {
        QList<ObjectRef> tables;
        for (const QString &name : query(QStringLiteral("SELECT name FROM sqlite_master WHERE type = 'table' AND name NOT LIKE 'sqlite_%' ORDER BY name"))) {
            tables.append(table(name));
        }
        auto *w = new Ui::ImportWizard(m_manager, m_source, QStringLiteral("main"), QString(), tables, target);
        w->show();
        return w;
    }

    bool runToEnd(Ui::TransferWizard *w)
    {
        QSignalSpy finished(w, &Ui::TransferWizard::finished);
        w->startButton()->click();
        return finished.wait(30000) && !finished.isEmpty();
    }

private Q_SLOTS:
    void initTestCase()
    {
        QVERIFY(m_dir.isValid());
        QStandardPaths::setTestModeEnabled(true);
        KLocalizedString::setLanguages({QStringLiteral("en_US")});
        // Opzioni ricordate da esecuzioni precedenti.
        for (const char *group : {"ExportWizard", "ImportWizard"}) {
            KSharedConfig::openConfig()->deleteGroup(QString::fromLatin1(group));
        }
        const QString source = m_dir.filePath(QStringLiteral("sorgente.sqlite"));
        QVERIFY(QFile::copy(QStringLiteral(SQLNAV_SOURCE_DIR "/dev/data/sqlnav_test.sqlite"), source));
        QFile::setPermissions(source, QFile::ReadOwner | QFile::WriteOwner);
        m_manager = new ConnectionManager(this, new MemorySecretStore);
        const QList<ConnectionProfile> old = m_manager->store()->profiles();
        for (const ConnectionProfile &p : old) {
            QString error;
            m_manager->removeProfile(p.id, &error);
        }
        m_source = addSqlite(QStringLiteral("sorgente"), source);
        m_manager->open(m_source, nullptr);
        QTRY_COMPARE_WITH_TIMEOUT(m_manager->info(m_source).state, ConnectionManager::State::Open, 5000);
    }

    void exportSteps()
    {
        QPointer<Ui::ExportWizard> w = newExport({table(QStringLiteral("prodotti"))});
        QCOMPARE(w->currentPage(), int(Ui::ExportWizard::FormatPage));
        QVERIFY(!w->backButton()->isEnabled());
        w->setFormat(DataFormat::Csv);
        w->nextButton()->click();
        QCOMPARE(w->currentPage(), int(Ui::ExportWizard::FilesPage));
        QCOMPARE(w->checkedFiles().size(), 1);
        QCOMPARE(w->checkedFiles().first().second, QStringLiteral("prodotti.csv"));
        // Cambio di formato: cambia l'estensione.
        w->setFormat(DataFormat::Json);
        QCOMPARE(w->checkedFiles().first().second, QStringLiteral("prodotti.json"));
        w->setFormat(DataFormat::Text);
        QCOMPARE(w->checkedFiles().first().second, QStringLiteral("prodotti.txt"));
        QCOMPARE(qobject_cast<QComboBox *>(w->optionWidget(QStringLiteral("opt_delimiter")))->currentData().toString(), QStringLiteral("\t"));
        // Nessun oggetto spuntato: non si prosegue.
        w->setChecked(QStringLiteral("prodotti"), false);
        QVERIFY(!w->nextButton()->isEnabled());
        w->setChecked(QStringLiteral("prodotti"), true);
        w->setChecked(QStringLiteral("clienti"), true);
        QVERIFY(w->nextButton()->isEnabled());
        // Due oggetti sullo stesso file: errore.
        w->setFileName(QStringLiteral("clienti"), QStringLiteral("prodotti.txt"));
        answerNextDialog(QDialogButtonBox::AcceptRole);
        w->nextButton()->click();
        QCOMPARE(w->currentPage(), int(Ui::ExportWizard::FilesPage));
        w->setFileName(QStringLiteral("clienti"), QStringLiteral("clienti.txt"));

        // Campi: letti dal database; deselezionarli tutti blocca.
        w->nextButton()->click();
        QCOMPARE(w->currentPage(), int(Ui::ExportWizard::FieldsPage));
        auto *source = w->findChild<QComboBox *>(QStringLiteral("export_source_table"));
        auto *fields = w->findChild<QListWidget *>(QStringLiteral("export_fields"));
        auto *all = w->findChild<QCheckBox *>(QStringLiteral("export_all_fields"));
        QCOMPARE(source->count(), 2);
        source->setCurrentIndex(source->findText(QStringLiteral("prodotti")));
        QTRY_COMPARE(fields->count(), 10);
        QCOMPARE(fields->item(0)->text(), QStringLiteral("id"));
        QVERIFY(all->isChecked());
        QVERIFY(!fields->isEnabled());
        all->setChecked(false);
        for (int i = 0; i < fields->count(); ++i) {
            fields->item(i)->setCheckState(Qt::Unchecked);
        }
        QVERIFY(!w->nextButton()->isEnabled());
        fields->item(3)->setCheckState(Qt::Checked); // nome
        fields->item(2)->setCheckState(Qt::Checked); // codice
        QVERIFY(w->nextButton()->isEnabled());

        // Opzioni: Testo → delimitatore, formato date attivi; JSON no.
        w->nextButton()->click();
        QCOMPARE(w->currentPage(), int(Ui::ExportWizard::OptionsPage));
        QVERIFY(w->optionWidget(QStringLiteral("opt_delimiter"))->isEnabled());
        QVERIFY(w->optionWidget(QStringLiteral("opt_date_order"))->isEnabled());
        w->nextButton()->click();
        QCOMPARE(w->currentPage(), int(Ui::ExportWizard::RunPage));
        QVERIFY(!w->nextButton()->isEnabled());
        QVERIFY(w->startButton()->isEnabled());

        QVERIFY(runToEnd(w));
        QVERIFY2(w->succeeded(), qPrintable(w->logText()));
        const QByteArray prodotti = readFile(m_dir.filePath(QStringLiteral("prodotti.txt")));
        QVERIFY2(prodotti.startsWith("codice\tnome\nP0000001\tProdotto 1\n"), prodotti.left(100).constData());
        QCOMPARE(prodotti.count('\n'), 121);
        QVERIFY(readFile(m_dir.filePath(QStringLiteral("clienti.txt"))).startsWith("id\t"));
        QVERIFY(w->logText().contains(QStringLiteral("prodotti: 120 records")));

        // Seconda volta: i file ci sono, si chiede conferma; Annulla non scrive.
        QFile::remove(m_dir.filePath(QStringLiteral("clienti.txt")));
        answerNextDialog(QDialogButtonBox::RejectRole);
        w->startButton()->click();
        QTest::qWait(200);
        QVERIFY(!w->isRunning());
        QVERIFY(!QFile::exists(m_dir.filePath(QStringLiteral("clienti.txt"))));
        w->close();
        QTRY_VERIFY(w.isNull());
    }

    void exportOptions()
    {
        // CSV con punto e virgola, CRLF, senza titoli, accodando; una vista.
        QPointer<Ui::ExportWizard> w = newExport({table(QStringLiteral("v_ordini_clienti"), ObjectKind::View)});
        w->setFormat(DataFormat::Csv);
        w->setFields(QStringLiteral("v_ordini_clienti"), {});
        QVERIFY(w->goTo(Ui::ExportWizard::OptionsPage));
        auto *delimiter = qobject_cast<QComboBox *>(w->optionWidget(QStringLiteral("opt_delimiter")));
        delimiter->setCurrentIndex(delimiter->findData(QStringLiteral(";")));
        auto *lineEnd = qobject_cast<QComboBox *>(w->optionWidget(QStringLiteral("opt_line_end")));
        lineEnd->setCurrentIndex(lineEnd->findText(QStringLiteral("CRLF")));
        qobject_cast<QCheckBox *>(w->optionWidget(QStringLiteral("opt_header")))->setChecked(false);
        qobject_cast<QCheckBox *>(w->optionWidget(QStringLiteral("opt_append")))->setChecked(true);
        const DataExportOptions o = w->options();
        QCOMPARE(o.csv.delimiter, QLatin1Char(';'));
        QCOMPARE(o.csv.lineEnd, QStringLiteral("\r\n"));
        QVERIFY(!o.csv.header);
        QVERIFY(o.append);
        QVERIFY(w->goTo(Ui::ExportWizard::RunPage));
        QVERIFY(runToEnd(w));
        QVERIFY2(w->succeeded(), qPrintable(w->logText()));
        const QString path = m_dir.filePath(QStringLiteral("v_ordini_clienti.csv"));
        const QByteArray first = readFile(path);
        QVERIFY(first.size() > 0);
        QVERIFY(first.contains(";"));
        QVERIFY(first.endsWith("\r\n"));
        // Accodando non si chiede conferma: il file raddoppia.
        QVERIFY(runToEnd(w));
        QCOMPARE(readFile(path), first + first);

        // JSON: niente accodamento, opzioni del testo disattivate.
        w->backButton()->click();
        QCOMPARE(w->currentPage(), int(Ui::ExportWizard::OptionsPage));
        QVERIFY(w->goTo(Ui::ExportWizard::FormatPage));
        w->setFormat(DataFormat::Json);
        QVERIFY(!w->optionWidget(QStringLiteral("opt_append"))->isEnabled());
        QVERIFY(!w->optionWidget(QStringLiteral("opt_delimiter"))->isEnabled());
        QVERIFY(!w->options().append);
        w->close();
        QTRY_VERIFY(w.isNull());
    }

    void importSteps()
    {
        // CSV con un campo in più e i nomi in maiuscolo: Append/Update in categorie.
        const QString csv = m_dir.filePath(QStringLiteral("Categorie.csv"));
        QVERIFY(writeFile(csv, "ID,NOME,extra\n1,Hardware PC,x\n9,Nuova,y\n"));
        QPointer<Ui::ImportWizard> w = newImport();
        QCOMPARE(w->currentPage(), int(Ui::ImportWizard::FormatPage));
        w->setFormat(DataFormat::Csv);
        w->nextButton()->click();
        QCOMPARE(w->currentPage(), int(Ui::ImportWizard::FilesPage));
        QVERIFY(!w->nextButton()->isEnabled());
        w->addFile(csv);
        w->addFile(csv); // doppione ignorato
        QCOMPARE(w->files().size(), 1);
        w->nextButton()->click();
        QCOMPARE(w->currentPage(), int(Ui::ImportWizard::FileOptionsPage));
        w->nextButton()->click();
        QCOMPARE(w->currentPage(), int(Ui::ImportWizard::RowsPage));
        w->nextButton()->click();
        QCOMPARE(w->currentPage(), int(Ui::ImportWizard::TablesPage));
        // Tabella esistente trovata senza distinguere le maiuscole.
        QCOMPARE(w->target(0), QStringLiteral("categorie"));
        QVERIFY(!w->isNewTable(0));
        w->nextButton()->click();
        QCOMPARE(w->currentPage(), int(Ui::ImportWizard::FieldsPage));
        // Mappatura per nome e chiave primaria proposte quando arrivano le colonne.
        QTRY_COMPARE(w->mapping(0).size(), 2);
        QCOMPARE(w->mapping(0).at(0).target, QStringLiteral("id"));
        QCOMPARE(w->mapping(0).at(1).target, QStringLiteral("nome"));
        QCOMPARE(w->keys(0), QStringList{QStringLiteral("id")});
        auto *fields = w->findChild<QTreeWidget *>(QStringLiteral("import_fields"));
        QCOMPARE(fields->topLevelItemCount(), 3);
        QCOMPARE(fields->topLevelItem(0)->checkState(2), Qt::Checked);
        w->nextButton()->click();
        QCOMPARE(w->currentPage(), int(Ui::ImportWizard::ModePage));
        // Update senza chiave: non si prosegue.
        w->setMode(ImportMode::AppendUpdate);
        w->goTo(Ui::ImportWizard::FieldsPage);
        QCOMPARE(w->currentPage(), int(Ui::ImportWizard::FieldsPage));
        w->setKey(0, QStringLiteral("id"), false);
        QVERIFY(w->keys(0).isEmpty());
        w->nextButton()->click();
        QCOMPARE(w->currentPage(), int(Ui::ImportWizard::ModePage));
        QVERIFY(!w->nextButton()->isEnabled());
        w->backButton()->click();
        w->setKey(0, QStringLiteral("id"), true);
        QVERIFY(w->goTo(Ui::ImportWizard::RunPage));
        QVERIFY(runToEnd(w));
        QVERIFY2(w->succeeded(), qPrintable(w->logText()));
        QCOMPARE(query(QStringLiteral("SELECT id, nome, descrizione FROM categorie WHERE id IN (1, 9) ORDER BY id")),
                 (QStringList{QStringLiteral("1|Hardware PC|Componenti e periferiche"), QStringLiteral("9|Nuova|<NULL>")}));
        QVERIFY(w->logText().contains(QStringLiteral("2 read, 1 added, 1 updated")));

        // Delete: con conferma; Annulla non tocca niente.
        w->setMode(ImportMode::Delete);
        answerNextDialog(QDialogButtonBox::RejectRole);
        w->startButton()->click();
        QTest::qWait(300);
        QVERIFY(!w->isRunning());
        QCOMPARE(query(QStringLiteral("SELECT count(*) FROM categorie WHERE id IN (1, 9)")), QStringList{QStringLiteral("2")});
        // Conferma: si eliminano solo i record del file (1 ha righe collegate in prodotti? no: ON DELETE RESTRICT).
        QVERIFY(writeFile(csv, "ID,NOME\n9,Nuova\n"));
        w->goTo(Ui::ImportWizard::FormatPage);
        QVERIFY(w->goTo(Ui::ImportWizard::RunPage));
        answerNextDialog(QDialogButtonBox::YesRole);
        QVERIFY(runToEnd(w));
        QVERIFY2(w->succeeded(), qPrintable(w->logText()));
        QCOMPARE(query(QStringLiteral("SELECT count(*) FROM categorie WHERE id = 9")), QStringList{QStringLiteral("0")});
        w->close();
        QTRY_VERIFY(w.isNull());
    }

    void importNewTable()
    {
        // Testo con tabulatore, titolo prima dei nomi, date gg/mm/aaaa e virgola decimale.
        const QString txt = m_dir.filePath(QStringLiteral("misure.txt"));
        QVERIFY(writeFile(txt, "Misure di prova\ncodice\tgiorno\tvalore\tnota\nA\t04/09/2026\t1.234,5\tuno\nB\t31/01/1999\t-0,25\t\nC\t01/01/2000\t0\tultimo\n"));
        QPointer<Ui::ImportWizard> w = newImport();
        w->setFormat(DataFormat::Text);
        QCOMPARE(qobject_cast<QComboBox *>(w->optionWidget(QStringLiteral("opt_delimiter")))->currentData().toString(), QStringLiteral("\t"));
        w->addFile(txt);
        QVERIFY(w->goTo(Ui::ImportWizard::RowsPage));
        auto *nameRow = qobject_cast<QSpinBox *>(w->optionWidget(QStringLiteral("opt_field_name_row")));
        auto *firstRow = qobject_cast<QSpinBox *>(w->optionWidget(QStringLiteral("opt_first_data_row")));
        auto *lastRow = qobject_cast<QSpinBox *>(w->optionWidget(QStringLiteral("opt_last_data_row")));
        nameRow->setValue(2);
        QCOMPARE(firstRow->value(), 3);
        lastRow->setValue(4); // C escluso
        auto *dateOrder = qobject_cast<QComboBox *>(w->optionWidget(QStringLiteral("opt_date_order")));
        dateOrder->setCurrentIndex(dateOrder->findData(int(DateOrder::DMY)));
        qobject_cast<QLineEdit *>(w->optionWidget(QStringLiteral("opt_date_delimiter")))->setText(QStringLiteral("/"));
        qobject_cast<QLineEdit *>(w->optionWidget(QStringLiteral("opt_decimal_symbol")))->setText(QStringLiteral(","));
        qobject_cast<QLineEdit *>(w->optionWidget(QStringLiteral("opt_thousand_separator")))->setText(QStringLiteral("."));
        lastRow->setValue(2);
        answerNextDialog(QDialogButtonBox::AcceptRole);
        w->nextButton()->click(); // ultima riga prima della prima: errore
        QCOMPARE(w->currentPage(), int(Ui::ImportWizard::RowsPage));
        lastRow->setValue(4);
        QVERIFY(w->goTo(Ui::ImportWizard::TablesPage));
        QCOMPARE(w->target(0), QStringLiteral("misure"));
        QVERIFY(w->isNewTable(0));
        w->setTarget(0, QStringLiteral("misure_nuove"));
        QVERIFY(w->goTo(Ui::ImportWizard::FieldsPage));
        QTRY_COMPARE(w->mapping(0).size(), 4);
        // Tabella nuova: nomi liberi, "nota" non importata, codice chiave.
        w->setMapping(0, QStringLiteral("valore"), QStringLiteral("importo"));
        w->setMapping(0, QStringLiteral("nota"), QString());
        w->setKey(0, QStringLiteral("codice"), true);
        QCOMPARE(w->mapping(0).size(), 3);
        QVERIFY(w->goTo(Ui::ImportWizard::RunPage));
        QVERIFY(runToEnd(w));
        QVERIFY2(w->succeeded(), qPrintable(w->logText()));
        // Colonne nuove di testo: i valori restano come nel file.
        QCOMPARE(query(QStringLiteral("SELECT codice, giorno, importo FROM misure_nuove ORDER BY codice")),
                 (QStringList{QStringLiteral("A|04/09/2026|1.234,5"), QStringLiteral("B|31/01/1999|-0,25")}));
        const DataImportOptions o = w->options();
        QCOMPARE(o.values.dateOrder, DateOrder::DMY);
        QCOMPARE(o.values.decimalSymbol, QStringLiteral(","));
        QCOMPARE(o.rows.fieldNameRow, 2);
        QCOMPARE(o.rows.lastDataRow, 4);
        QCOMPARE(query(QStringLiteral("SELECT name FROM pragma_table_info('misure_nuove') WHERE pk > 0")), QStringList{QStringLiteral("codice")});
        // Secondo avvio: la tabella ora esiste; chiave doppia senza "continua" → niente cambia.
        QVERIFY(!w->isNewTable(0));
        QVERIFY(!runToEnd(w) || !w->succeeded());
        QVERIFY(!w->succeeded());
        QVERIFY(w->logText().contains(QStringLiteral("The table is unchanged")));
        QCOMPARE(query(QStringLiteral("SELECT count(*) FROM misure_nuove")), QStringList{QStringLiteral("2")});
        w->close();
        QTRY_VERIFY(w.isNull());
    }

    void importJson()
    {
        // JSON: le pagine del testo si saltano; Copy sostituisce i record.
        QVERIFY(query(QStringLiteral("CREATE TABLE etichette (id INTEGER PRIMARY KEY, testo TEXT)")).isEmpty());
        QVERIFY(query(QStringLiteral("INSERT INTO etichette VALUES (1, 'vecchia'), (2, 'altra')")).isEmpty());
        const QString json = m_dir.filePath(QStringLiteral("etichette.json"));
        QVERIFY(writeFile(json, R"([{"id": 5, "testo": "nuova"}, {"id": 6, "testo": null}])"));
        QPointer<Ui::ImportWizard> w = newImport(QStringLiteral("etichette"));
        w->setFormat(DataFormat::Json);
        w->nextButton()->click();
        w->addFile(json);
        w->nextButton()->click();
        QCOMPARE(w->currentPage(), int(Ui::ImportWizard::TablesPage));
        QCOMPARE(w->target(0), QStringLiteral("etichette"));
        w->backButton()->click();
        QCOMPARE(w->currentPage(), int(Ui::ImportWizard::FilesPage));
        QVERIFY(w->goTo(Ui::ImportWizard::FieldsPage));
        QTRY_COMPARE(w->mapping(0).size(), 2);
        QVERIFY(w->goTo(Ui::ImportWizard::ModePage));
        w->setMode(ImportMode::Copy);
        QVERIFY(w->goTo(Ui::ImportWizard::RunPage));
        answerNextDialog(QDialogButtonBox::YesRole);
        QVERIFY(runToEnd(w));
        QVERIFY2(w->succeeded(), qPrintable(w->logText()));
        QCOMPARE(query(QStringLiteral("SELECT id, testo FROM etichette ORDER BY id")), (QStringList{QStringLiteral("5|nuova"), QStringLiteral("6|<NULL>")}));
        w->close();
        QTRY_VERIFY(w.isNull());
    }
    void xmlXlsxRoundTrip()
    {
        // Export di clienti in XML e XLSX, poi import dei due file in tabelle
        // nuove: i campi restano nell'ordine del file (quello delle colonne).
        const QStringList columns = query(QStringLiteral("SELECT name FROM pragma_table_info('clienti') ORDER BY cid"));
        const QStringList ids = query(QStringLiteral("SELECT id FROM clienti ORDER BY id"));
        QVERIFY(columns.size() > 2);
        QPointer<Ui::ExportWizard> w = newExport({table(QStringLiteral("clienti"))});
        w->setFormat(DataFormat::Xml);
        QCOMPARE(w->checkedFiles().first().second, QStringLiteral("clienti.xml"));
        QVERIFY(w->goTo(Ui::ExportWizard::OptionsPage));
        QVERIFY(!w->optionWidget(QStringLiteral("opt_header"))->isEnabled());
        QVERIFY(!w->optionWidget(QStringLiteral("opt_delimiter"))->isEnabled());
        QVERIFY(!w->optionWidget(QStringLiteral("opt_append"))->isEnabled());
        QVERIFY(w->optionWidget(QStringLiteral("export_encoding"))->isEnabled());
        QVERIFY(w->goTo(Ui::ExportWizard::RunPage));
        QVERIFY(runToEnd(w));
        QVERIFY2(w->succeeded(), qPrintable(w->logText()));
        const QByteArray xml = readFile(m_dir.filePath(QStringLiteral("clienti.xml")));
        QVERIFY2(xml.startsWith("<?xml version=\"1.0\" encoding=\"UTF-8\"?>"), xml.left(80).constData());
        QVERIFY(xml.contains("<RECORDS>"));
        QCOMPARE(xml.count("<RECORD>"), ids.size());

        QVERIFY(w->goTo(Ui::ExportWizard::FormatPage));
        w->setFormat(DataFormat::Xlsx);
        QCOMPARE(w->checkedFiles().first().second, QStringLiteral("clienti.xlsx"));
        QVERIFY(w->goTo(Ui::ExportWizard::OptionsPage));
        QVERIFY(w->optionWidget(QStringLiteral("opt_header"))->isEnabled());
        QVERIFY(!w->optionWidget(QStringLiteral("opt_date_order"))->isEnabled());
        QVERIFY(!w->optionWidget(QStringLiteral("opt_append"))->isEnabled());
        QVERIFY(!w->optionWidget(QStringLiteral("export_encoding"))->isEnabled());
        qobject_cast<QCheckBox *>(w->optionWidget(QStringLiteral("opt_header")))->setChecked(true);
        QVERIFY(w->goTo(Ui::ExportWizard::RunPage));
        QVERIFY(runToEnd(w));
        QVERIFY2(w->succeeded(), qPrintable(w->logText()));
        QVERIFY(readFile(m_dir.filePath(QStringLiteral("clienti.xlsx"))).startsWith("PK"));
        QVERIFY(!QFile::exists(m_dir.filePath(QStringLiteral("clienti.xlsx.sqlnav-part"))));
        w->close();
        QTRY_VERIFY(w.isNull());

        for (const DataFormat format : {DataFormat::Xml, DataFormat::Xlsx}) {
            const bool isXml = format == DataFormat::Xml;
            const QString suffix = isXml ? QStringLiteral("xml") : QStringLiteral("xlsx");
            const QString newTable = QStringLiteral("clienti_") + suffix;
            QPointer<Ui::ImportWizard> iw = newImport();
            iw->setFormat(format);
            iw->addFile(m_dir.filePath(QStringLiteral("clienti.") + suffix));
            QVERIFY(iw->goTo(Ui::ImportWizard::FileOptionsPage));
            if (isXml) {
                qobject_cast<QLineEdit *>(iw->optionWidget(QStringLiteral("opt_xml_row_tag")))->setText(QStringLiteral("RECORD"));
                QVERIFY(iw->optionWidget(QStringLiteral("opt_xml_row_tag"))->isVisible());
            } else {
                auto *sheet = qobject_cast<QComboBox *>(iw->optionWidget(QStringLiteral("opt_sheet")));
                QVERIFY(sheet->isVisible());
                QCOMPARE(sheet->count(), 2); // primo foglio + "clienti"
                QCOMPARE(sheet->itemText(1), QStringLiteral("clienti"));
                sheet->setCurrentIndex(1);
                QCOMPARE(iw->options().sheet, QStringLiteral("clienti"));
                QVERIFY(!iw->optionWidget(QStringLiteral("import_encoding"))->isEnabled());
            }
            iw->nextButton()->click();
            // XML: niente righe e formati; XLSX: righe sì, date e numeri no.
            QCOMPARE(iw->currentPage(), int(isXml ? Ui::ImportWizard::TablesPage : Ui::ImportWizard::RowsPage));
            if (!isXml) {
                // Riga dei nomi ricordata da importNewTable: si riporta alla prima.
                qobject_cast<QSpinBox *>(iw->optionWidget(QStringLiteral("opt_field_name_row")))->setValue(1);
                qobject_cast<QSpinBox *>(iw->optionWidget(QStringLiteral("opt_first_data_row")))->setValue(2);
                QVERIFY(!iw->optionWidget(QStringLiteral("opt_date_order"))->isEnabled());
                QVERIFY(iw->optionWidget(QStringLiteral("opt_first_data_row"))->isEnabled());
            }
            QVERIFY(iw->goTo(Ui::ImportWizard::TablesPage));
            iw->setTarget(0, newTable);
            QVERIFY(iw->isNewTable(0));
            QVERIFY(iw->goTo(Ui::ImportWizard::FieldsPage));
            QTRY_COMPARE(iw->mapping(0).size(), columns.size());
            QStringList sources;
            for (const FieldMapping &m : iw->mapping(0)) {
                sources.append(m.source);
            }
            QCOMPARE(sources, columns);
            QVERIFY(iw->goTo(Ui::ImportWizard::RunPage));
            QVERIFY(runToEnd(iw));
            QVERIFY2(iw->succeeded(), qPrintable(iw->logText()));
            QCOMPARE(query(QStringLiteral("SELECT name FROM pragma_table_info('%1') ORDER BY cid").arg(newTable)), columns);
            QCOMPARE(query(QStringLiteral("SELECT id FROM %1 ORDER BY CAST(id AS INTEGER)").arg(newTable)), ids);
            iw->close();
            QTRY_VERIFY(iw.isNull());
        }
        // Formato e opzioni ricordati.
        const KConfigGroup config = KSharedConfig::openConfig()->group(QStringLiteral("ImportWizard"));
        QCOMPARE(config.readEntry("Format", QString()), QStringLiteral("xlsx"));
        QCOMPARE(config.readEntry("XmlRowTag", QString()), QStringLiteral("RECORD"));
        QCOMPARE(config.readEntry("Sheet", QString()), QStringLiteral("clienti"));
    }
};

QTEST_MAIN(DataWizardTest)

#include "datawizardtest.moc"
