// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "core/catalog/catalog.h"
#include "core/design/tabledesign.h"
#include "ui/design/designlistmodel.h"
#include "ui/design/editortab.h"

#include <QUuid>
#include <QWidget>

class KMessageWidget;
class QAction;
class QCheckBox;
class QComboBox;
class QFormLayout;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QTabWidget;
class QTableView;

namespace SQLNav::Ui
{

class ConnectionManager;

/// Scheda "progetta tabella": campi, indici, chiavi esterne, check, trigger,
/// opzioni e anteprima dell'SQL (CREATE o ALTER) che il salvataggio esegue.
class TableDesigner : public EditorTab
{
    Q_OBJECT

public:
    /// object.name vuoto = tabella nuova in object.database / object.schema.
    TableDesigner(ConnectionManager *manager, const QUuid &connection, const Core::ObjectRef &object, QWidget *parent = nullptr);

    QUuid connectionId() const override;
    /// Tabella progettata (nome vuoto finché una tabella nuova non è salvata).
    const Core::ObjectRef &object() const override;
    QString title() const override;
    QString statusText() const override;
    bool hasChanges() const override;
    bool confirmDiscard() override;
    /// Rilegge la struttura dal database (le modifiche non salvate si perdono).
    void reload();
    /// Salva: valida, mostra gli avvisi, esegue lo script.
    void save();

    /// Progetto corrente (per i test).
    const Core::TableDesign &design() const;
    /// Testo dell'anteprima SQL (per i test).
    QString previewText() const;

private:
    enum Page {
        FieldsPage,
        IndexesPage,
        ForeignKeysPage,
        ChecksPage,
        TriggersPage,
        OptionsPage,
        PreviewPage,
    };

    void setupUi();
    QWidget *createFieldsPage();
    QWidget *createListPage(QTableView **view, DesignListModelBase *model);
    QWidget *createTriggersPage();
    QWidget *createOptionsPage();
    QWidget *createPreviewPage();
    void setupColumns();

    void setDesign(const Core::TableDesign &original, const Core::TableDesign &design);
    void onEdited();
    void updateActions();
    void updateFieldPanel();
    void updateTriggerEditor();
    void updateOptions();
    void updatePreview();
    void showError(const QString &message);
    void setChecksSupported(bool supported);
    void commitEditors();

    QTableView *currentView() const;
    DesignListModelBase *currentModel() const;
    void addItem(bool insert);
    void deleteItem();
    void moveField(int delta);
    void togglePrimaryKey();

    /// Nome di campo cambiato: si aggiornano chiave primaria, indici e FK.
    void renameColumnReferences(const QString &from, const QString &to);
    void removeColumnReferences(const QString &name);
    QStringList columnNames() const;
    QStringList tableNames() const;
    QString uniqueName(const QString &base, const QStringList &taken) const;

    ConnectionManager *m_manager;
    QUuid m_connection;
    Core::ObjectRef m_object;
    Core::Engine m_engine;
    Core::TableDesign m_original;
    Core::TableDesign m_design;
    bool m_loading = false;
    bool m_saving = false;
    bool m_loaded = false;
    bool m_updatingPanels = false;

    DesignListModel<Core::DesignColumn> *m_fields;
    DesignListModel<Core::DesignIndex> *m_indexes;
    DesignListModel<Core::DesignForeignKey> *m_foreignKeys;
    DesignListModel<Core::DesignCheck> *m_checks;
    DesignListModel<Core::DesignTrigger> *m_triggers;

    QAction *m_saveAction;
    QAction *m_addAction;
    QAction *m_insertAction;
    QAction *m_deleteAction;
    QAction *m_primaryKeyAction;
    QAction *m_upAction;
    QAction *m_downAction;
    QAction *m_reloadAction;

    KMessageWidget *m_message;
    QTabWidget *m_tabs;
    QTableView *m_fieldsView;
    QTableView *m_indexesView;
    QTableView *m_foreignKeysView;
    QTableView *m_checksView;
    QTableView *m_triggersView;

    // Proprietà del campo selezionato.
    QWidget *m_fieldPanel;
    QComboBox *m_collation;
    QComboBox *m_onUpdate;
    QLineEdit *m_generated;
    QCheckBox *m_generatedStored;
    QCheckBox *m_identityAlways;

    QPlainTextEdit *m_triggerEdit;

    // Opzioni.
    QLineEdit *m_name;
    QComboBox *m_mysqlEngine;
    QComboBox *m_tableCollation;
    QLineEdit *m_autoIncrement;
    QLineEdit *m_comment;
    QLineEdit *m_primaryKeyName;
    QCheckBox *m_withoutRowid;
    QCheckBox *m_strict;

    KMessageWidget *m_previewMessage;
    QPlainTextEdit *m_preview;
};

} // namespace SQLNav::Ui
