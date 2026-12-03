// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "core/catalog/catalog.h"
#include "core/driver/engine.h"

#include <KTextEditor/CodeCompletionModel>
#include <KTextEditor/CodeCompletionModelControllerInterface>

#include <QHash>

namespace SQLNav::Ui
{

/// Completamento dell'editor SQL: parole chiave, funzioni, tabelle e viste del
/// database corrente, colonne delle tabelle citate nell'istruzione.
/// Dopo "alias." propone solo le colonne della tabella corrispondente.
///
/// Il modello non legge il catalogo: chi lo usa fornisce oggetti e colonne e
/// riceve columnsNeeded() per le tabelle citate di cui mancano le colonne.
class SqlCompletionModel : public KTextEditor::CodeCompletionModel, public KTextEditor::CodeCompletionModelControllerInterface
{
    Q_OBJECT
    Q_INTERFACES(KTextEditor::CodeCompletionModelControllerInterface)

public:
    explicit SqlCompletionModel(QObject *parent = nullptr);

    void setEngine(Core::Engine engine);
    void setObjects(const QList<Core::ObjectInfo> &objects);
    /// Colonne di una tabella o vista (nome come nel catalogo).
    void setColumns(const QString &table, const QList<Core::ColumnInfo> &columns);
    bool hasColumns(const QString &table) const;
    void clearColumns();

    /// Tabelle citate in un'istruzione, con gli alias: alias (o nome) → tabella.
    /// Solo i nomi presenti tra gli oggetti noti.
    QHash<QString, QString> referencedTables(const QString &statement) const;

    struct Item {
        enum class Kind {
            Keyword,
            Function,
            Table,
            View,
            Column,
        };
        QString name;
        Kind kind = Kind::Keyword;
        QString detail; // tipo della colonna, tabella di appartenenza
    };
    /// Elementi proposti per il testo dell'istruzione fino al cursore (per i test).
    QList<Item> itemsFor(const QString &statementBeforeCursor, const QString &statement) const;

    void completionInvoked(KTextEditor::View *view, const KTextEditor::Range &range, InvocationType invocationType) override;
    QVariant data(const QModelIndex &index, int role) const override;
    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QModelIndex index(int row, int column, const QModelIndex &parent = QModelIndex()) const override;
    QModelIndex parent(const QModelIndex &index) const override;

    // Il completamento parte anche dopo un punto (alias.colonna).
    bool shouldStartCompletion(KTextEditor::View *view, const QString &insertedText, bool userInsertion, const KTextEditor::Cursor &position) override;

Q_SIGNALS:
    /// Mancano le colonne di queste tabelle (citate nell'istruzione corrente).
    void columnsNeeded(const QStringList &tables);

private:
    QString key(const QString &name) const;

    Core::Engine m_engine = Core::Engine::MySQL;
    QList<Core::ObjectInfo> m_objects;
    QHash<QString, QString> m_objectNames; // chiave → nome originale
    QHash<QString, QList<Core::ColumnInfo>> m_columns; // chiave → colonne
    QList<Item> m_items;
};

} // namespace SQLNav::Ui
