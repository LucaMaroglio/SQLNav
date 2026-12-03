// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "core/data/tablequery.h"

#include <QAbstractTableModel>
#include <QBitArray>
#include <QList>

namespace SQLNav::Ui
{

/// Colonna della griglia: metadati del risultato uniti a quelli del catalogo.
struct GridColumn {
    QString name;
    QString type; // tipo dal catalogo (o dal risultato)
    bool nullable = true;
    bool primaryKey = false;
    bool binary = false;
    bool numeric = false;
    QVariant defaultValue; // espressione SQL; QVariant() = nessun default
    QString extra; // auto_increment, identity, generated…
};

/// Righe di una pagina con le modifiche non ancora applicate.
///
/// Le modifiche restano nel modello (valori originali + valori correnti) finché
/// non vengono applicate o annullate: edits() le restituisce come RowEdit per
/// generare l'SQL. Una colonna nascosta finale (rowid di SQLite) può fare da
/// chiave senza comparire nella griglia.
class TableDataModel : public QAbstractTableModel
{
    Q_OBJECT

public:
    enum Role {
        ValueRole = Qt::UserRole + 1, // valore corrente (QVariant() = NULL)
        IsNullRole,
        RowStateRole,
        ModifiedRole, // la cella ha un valore diverso dall'originale
    };
    enum class RowState {
        Clean,
        Modified,
        Inserted,
        Deleted,
    };

    explicit TableDataModel(QObject *parent = nullptr);

    /// Imposta le colonne visibili e svuota le righe. hiddenKey: true se ogni
    /// riga ha in fondo una colonna in più, non visibile (rowid).
    void setColumns(const QList<GridColumn> &columns, bool hiddenKey);
    const QList<GridColumn> &columns() const;
    /// Indici (nelle righe) delle colonne chiave; può includere la colonna nascosta.
    void setKeyColumns(const QList<int> &indexes);
    QList<int> keyColumns() const;
    /// Permessi: aggiornamento ed eliminazione richiedono una chiave.
    void setEditable(bool updates, bool inserts);
    bool canUpdate() const;
    bool canInsert() const;

    void clearRows();
    void appendRows(QList<QVariantList> &&rows);
    /// Numero della prima riga della pagina (per l'intestazione verticale).
    void setRowOffset(qint64 offset);

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    int columnCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    bool setData(const QModelIndex &index, const QVariant &value, int role = Qt::EditRole) override;
    QVariant headerData(int section, Qt::Orientation orientation, int role = Qt::DisplayRole) const override;
    Qt::ItemFlags flags(const QModelIndex &index) const override;

    QVariant value(int row, int column) const;
    /// Valore originale (prima delle modifiche).
    QVariant originalValue(int row, int column) const;
    bool isCellEditable(int row, int column) const;
    /// Imposta un valore (NULL = QVariant()). false se la cella non è modificabile.
    bool setValue(int row, int column, const QVariant &value);
    RowState rowState(int row) const;
    /// Per le righe nuove: true se la colonna ha ricevuto un valore.
    bool isAssigned(int row, int column) const;

    /// Aggiunge una riga nuova in fondo; ne restituisce l'indice (-1 se non permesso).
    int addRow();
    /// Righe nuove: rimosse. Altre: marcate da eliminare (o ripristinate se già marcate).
    void toggleDelete(const QList<int> &rows);
    void revertAll();
    bool hasChanges() const;
    int changedRowCount() const;

    /// Modifiche in sospeso, con le chiavi nell'ordine di keyColumns().
    QList<Core::RowEdit> edits() const;
    /// Modifiche delle sole righe indicate.
    QList<Core::RowEdit> edits(const QList<int> &rows) const;
    /// Righe con modifiche in sospeso, in ordine.
    QList<int> changedRows() const;
    /// Righe modificate già salvate nel database: i valori correnti diventano
    /// gli originali. Le righe nuove o eliminate richiedono invece una rilettura.
    void acceptUpdatedRows(const QList<int> &rows);

    /// Testo da mostrare per un valore (NULL, BLOB, testo su più righe).
    static QString displayText(const QVariant &value, bool binary, int maxLength = 300);
    /// Formato immagine riconosciuto dai primi byte ("PNG", "JPEG"…), vuoto se non è un'immagine.
    static QString imageFormat(const QByteArray &bytes);

private:
    struct Row {
        QVariantList original;
        QVariantList current;
        QBitArray assigned; // colonne modificate (o impostate, per le righe nuove)
        RowState state = RowState::Clean;
    };

    void updateRowState(int row);

    QList<GridColumn> m_columns;
    bool m_hiddenKey = false;
    QList<int> m_keyColumns;
    bool m_canUpdate = false;
    bool m_canInsert = false;
    QList<Row> m_rows;
    qint64 m_offset = 0;
};

} // namespace SQLNav::Ui
