// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "core/catalog/catalog.h"
#include "core/transfer/dataexport.h"
#include "ui/transfer/transferwizard.h"

#include <QElapsedTimer>
#include <QHash>

class QButtonGroup;
class QCheckBox;
class QComboBox;
class QGroupBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QRadioButton;
class QTimer;
class QTreeWidget;

namespace SQLNav::Ui
{

/// Export dei dati di tabelle e viste in file di testo, CSV, JSON o SQL, un
/// file per oggetto: formato, file, campi, opzioni, avvio.
class ExportWizard : public TransferWizard
{
    Q_OBJECT

public:
    enum Page {
        FormatPage,
        FilesPage,
        FieldsPage,
        OptionsPage,
        RunPage,
    };

    /// objects: tabelle e viste del database/schema; selected: quelle da
    /// spuntare (vuoto = nessuna).
    ExportWizard(ConnectionManager *manager,
                 const QUuid &connection,
                 const QString &database,
                 const QString &schema,
                 const QList<Core::ObjectRef> &objects,
                 const QList<Core::ObjectRef> &selected,
                 QWidget *parent = nullptr);
    ~ExportWizard() override;

    /// Apre la procedura (non modale) sul database/schema, con gli oggetti indicati spuntati.
    static ExportWizard *exportData(QWidget *parent,
                                    ConnectionManager *manager,
                                    const QUuid &connection,
                                    const QString &database,
                                    const QString &schema,
                                    const QList<Core::ObjectRef> &selected);

    // Per i test.
    void setFormat(Core::DataFormat format);
    Core::DataFormat format() const;
    void setFolder(const QString &folder);
    QString folder() const;
    /// Oggetti spuntati, con il nome del file (senza la data/ora).
    QList<std::pair<Core::ObjectRef, QString>> checkedFiles() const;
    void setChecked(const QString &name, bool checked);
    void setFileName(const QString &name, const QString &file);
    /// Campi da esportare di un oggetto; vuoto = tutti.
    void setFields(const QString &name, const QStringList &fields);
    /// Opzioni come le userà l'export (senza tabella).
    Core::DataExportOptions options() const;
    QWidget *optionWidget(const QString &objectName) const;

protected:
    bool canContinue(int page) const override;
    bool validatePage(int page) override;
    void pageShown(int page) override;
    void startTransfer() override;
    void jobFinished(bool ok, const QString &fatal) override;

private:
    struct Fields {
        QStringList all; // colonne, nell'ordine della tabella
        QStringList chosen;
        bool allFields = true;
        bool loading = false;
        QString error;
    };

    QWidget *createFormatPage();
    QWidget *createFilesPage();
    QWidget *createFieldsPage();
    QWidget *createOptionsPage();
    void formatChanged();
    void updateFolderLabel();
    void showFields();
    void loadFields(const QString &name);
    void storeFields();
    void updateOptionStates();
    void saveSettings() const;
    QString filePath(const QString &fileName) const;

    QString m_database;
    QString m_schema;
    QList<Core::ObjectRef> m_objects;
    QHash<QString, Fields> m_fields;
    QString m_shownFields; // oggetto mostrato nella pagina dei campi
    QString m_folder;
    Core::DataFormat m_lastFormat = Core::DataFormat::Csv;
    bool m_delimiterInitialized = false;
    QElapsedTimer m_clock;
    QTimer *m_clockTimer = nullptr;
    qint64 m_doneRows = 0;
    int m_failed = 0;

    QButtonGroup *m_formats = nullptr;
    QLabel *m_folderLabel = nullptr;
    QTreeWidget *m_files = nullptr;
    QComboBox *m_encoding = nullptr;
    QCheckBox *m_timestamp = nullptr;
    QComboBox *m_timestampFormat = nullptr;
    QComboBox *m_sourceTable = nullptr;
    QListWidget *m_fieldList = nullptr;
    QCheckBox *m_allFields = nullptr;
    QLabel *m_fieldsStatus = nullptr;
    QCheckBox *m_header = nullptr;
    QCheckBox *m_blankIfZero = nullptr;
    QCheckBox *m_append = nullptr;
    QCheckBox *m_continueOnError = nullptr;
    QComboBox *m_lineEnd = nullptr;
    QComboBox *m_delimiter = nullptr;
    QComboBox *m_quote = nullptr;
    QGroupBox *m_formatBox = nullptr;
    QComboBox *m_dateOrder = nullptr;
    QLineEdit *m_dateDelimiter = nullptr;
    QComboBox *m_zeroPadding = nullptr;
    QLineEdit *m_timeDelimiter = nullptr;
    QLineEdit *m_decimalSymbol = nullptr;
    QComboBox *m_binary = nullptr;
};

} // namespace SQLNav::Ui
