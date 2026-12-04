// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "core/catalog/catalog.h"
#include "core/transfer/dataimport.h"
#include "ui/transfer/transferwizard.h"

#include <QElapsedTimer>
#include <QHash>

class QButtonGroup;
class QCheckBox;
class QComboBox;
class QLineEdit;
class QLabel;
class QSpinBox;
class QStackedWidget;
class QTimer;
class QTreeWidget;

namespace SQLNav::Ui
{

/// Import di file di testo, CSV, JSON, XML o XLSX in tabelle esistenti o nuove, un file
/// per tabella: formato, file, opzioni del file, righe e formati, tabelle,
/// campi, modalità, avvio.
class ImportWizard : public TransferWizard
{
    Q_OBJECT

public:
    enum Page {
        FormatPage,
        FilesPage,
        FileOptionsPage,
        RowsPage,
        TablesPage,
        FieldsPage,
        ModePage,
        RunPage,
    };

    /// tables: tabelle del database/schema; target: tabella proposta per il
    /// primo file (vuoto = dal nome del file).
    ImportWizard(ConnectionManager *manager,
                 const QUuid &connection,
                 const QString &database,
                 const QString &schema,
                 const QList<Core::ObjectRef> &tables,
                 const QString &target,
                 QWidget *parent = nullptr);
    ~ImportWizard() override;

    static ImportWizard *importData(QWidget *parent,
                                    ConnectionManager *manager,
                                    const QUuid &connection,
                                    const QString &database,
                                    const QString &schema,
                                    const QString &target);

    // Per i test.
    void setFormat(Core::DataFormat format);
    Core::DataFormat format() const;
    void addFile(const QString &path);
    QStringList files() const;
    void setTarget(int file, const QString &table);
    QString target(int file) const;
    bool isNewTable(int file) const;
    /// Mappatura del file (dopo la pagina dei campi): campo → colonna, chiavi.
    QList<Core::FieldMapping> mapping(int file) const;
    QStringList keys(int file) const;
    void setMapping(int file, const QString &source, const QString &target);
    void setKey(int file, const QString &target, bool key);
    void setMode(Core::ImportMode mode);
    QWidget *optionWidget(const QString &objectName) const;
    /// Opzioni comuni (senza tabella e mappatura).
    Core::DataImportOptions options() const;

protected:
    bool canContinue(int page) const override;
    bool validatePage(int page) override;
    void pageShown(int page) override;
    bool isPageSkipped(int page) const override;
    void startTransfer() override;
    void jobFinished(bool ok, const QString &fatal) override;

private:
    struct Source {
        QString path;
        QString target;
        QStringList fields; // campi del file
        QString fieldsError;
        bool fieldsRead = false;
        QHash<QString, QString> mapping; // campo → colonna ("" = non importato)
        QStringList keys; // colonne chiave
        bool mapped = false; // mappatura proposta (si propone una volta per tabella)
        QString mappedTable;
    };
    struct TableColumns {
        QStringList columns;
        QStringList primaryKey;
        bool loading = false;
        QString error;
    };

    QWidget *createFormatPage();
    QWidget *createFilesPage();
    QWidget *createFileOptionsPage();
    QWidget *createRowsPage();
    QWidget *createTablesPage();
    QWidget *createFieldsPage();
    QWidget *createModePage();
    void fillTables();
    void updateFormatStates();
    void fillSheets();
    void readFields(Source &source);
    void loadColumns(const QString &table);
    bool tableExists(const QString &table) const;
    void proposeMapping(Source &source);
    void showMapping();
    void storeMapping();
    void saveSettings() const;
    Core::ObjectRef tableRef(const QString &name) const;

    QString m_database;
    QString m_schema;
    QList<Core::ObjectRef> m_tables;
    QString m_firstTarget;
    QList<Source> m_sources;
    QHash<QString, TableColumns> m_columns; // per nome di tabella
    int m_shownMapping = -1;
    QElapsedTimer m_clock;
    QTimer *m_clockTimer = nullptr;
    QStringList m_created; // tabelle create dall'ultimo import

    QButtonGroup *m_formats = nullptr;
    QTreeWidget *m_fileList = nullptr;
    QComboBox *m_encoding = nullptr;
    QComboBox *m_delimiter = nullptr;
    QComboBox *m_quote = nullptr;
    QLineEdit *m_nullText = nullptr;
    QStackedWidget *m_fileOptions = nullptr;
    QLineEdit *m_xmlRowTag = nullptr;
    QCheckBox *m_xmlAttributes = nullptr;
    QComboBox *m_sheet = nullptr;
    QLabel *m_sheetError = nullptr;
    QWidget *m_valuesBox = nullptr;
    QCheckBox *m_hasFieldNames = nullptr;
    QSpinBox *m_fieldNameRow = nullptr;
    QSpinBox *m_firstDataRow = nullptr;
    QSpinBox *m_lastDataRow = nullptr;
    QComboBox *m_dateOrder = nullptr;
    QCheckBox *m_fourDigitYears = nullptr;
    QLineEdit *m_dateDelimiter = nullptr;
    QLineEdit *m_timeDelimiter = nullptr;
    QLineEdit *m_decimalSymbol = nullptr;
    QLineEdit *m_thousandSeparator = nullptr;
    QTreeWidget *m_tableMap = nullptr;
    QComboBox *m_mappingFor = nullptr;
    QTreeWidget *m_fieldMap = nullptr;
    QButtonGroup *m_modes = nullptr;
    QCheckBox *m_continueOnError = nullptr;
};

} // namespace SQLNav::Ui
