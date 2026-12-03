// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "ui/data/tabledatamodel.h"

#include "ui/icons.h"

#include <KFormat>
#include <KLocalizedString>

#include <QApplication>
#include <QColor>
#include <QFont>
#include <QPalette>

namespace SQLNav::Ui
{

using Core::RowEdit;

namespace
{
bool isNull(const QVariant &v)
{
    return !v.isValid() || v.isNull();
}

bool sameValue(const QVariant &a, const QVariant &b)
{
    if (isNull(a) || isNull(b)) {
        return isNull(a) && isNull(b);
    }
    if (a.typeId() == QMetaType::QByteArray || b.typeId() == QMetaType::QByteArray) {
        return a.toByteArray() == b.toByteArray();
    }
    return a.toString() == b.toString();
}

bool isGenerated(const GridColumn &c)
{
    return c.extra.contains(QLatin1String("generated"), Qt::CaseInsensitive) && !c.extra.contains(QLatin1String("identity"), Qt::CaseInsensitive)
        && !c.extra.contains(QLatin1String("default_generated"), Qt::CaseInsensitive);
}

// Colori delle modifiche, semitrasparenti per funzionare con temi chiari e scuri.
const QColor kModified(255, 190, 0, 70);
const QColor kInserted(40, 180, 60, 60);
const QColor kDeleted(220, 50, 50, 60);
} // namespace

TableDataModel::TableDataModel(QObject *parent)
    : QAbstractTableModel(parent)
{
}

void TableDataModel::setColumns(const QList<GridColumn> &columns, bool hiddenKey)
{
    beginResetModel();
    m_columns = columns;
    m_hiddenKey = hiddenKey;
    m_rows.clear();
    m_keyColumns.clear();
    endResetModel();
}

const QList<GridColumn> &TableDataModel::columns() const
{
    return m_columns;
}

void TableDataModel::setKeyColumns(const QList<int> &indexes)
{
    m_keyColumns = indexes;
}

QList<int> TableDataModel::keyColumns() const
{
    return m_keyColumns;
}

void TableDataModel::setEditable(bool updates, bool inserts)
{
    m_canUpdate = updates;
    m_canInsert = inserts;
    if (!m_rows.isEmpty()) {
        Q_EMIT dataChanged(index(0, 0), index(rowCount() - 1, columnCount() - 1));
    }
}

bool TableDataModel::canUpdate() const
{
    return m_canUpdate;
}

bool TableDataModel::canInsert() const
{
    return m_canInsert;
}

void TableDataModel::clearRows()
{
    beginResetModel();
    m_rows.clear();
    endResetModel();
}

void TableDataModel::appendRows(QList<QVariantList> &&rows)
{
    if (rows.isEmpty()) {
        return;
    }
    // Le righe nuove (non ancora salvate) restano in fondo.
    int insertAt = int(m_rows.size());
    while (insertAt > 0 && m_rows.at(insertAt - 1).state == RowState::Inserted) {
        --insertAt;
    }
    beginInsertRows(QModelIndex(), insertAt, insertAt + int(rows.size()) - 1);
    QList<Row> added;
    added.reserve(rows.size());
    const int width = int(m_columns.size()) + (m_hiddenKey ? 1 : 0);
    for (auto &values : rows) {
        Row r;
        values.resize(width);
        r.original = values;
        r.current = std::move(values);
        r.assigned = QBitArray(int(m_columns.size()));
        added.append(std::move(r));
    }
    m_rows.insert(insertAt, added.size(), Row());
    for (int i = 0; i < added.size(); ++i) {
        m_rows[insertAt + i] = std::move(added[i]);
    }
    endInsertRows();
}

void TableDataModel::setRowOffset(qint64 offset)
{
    m_offset = offset;
    if (!m_rows.isEmpty()) {
        Q_EMIT headerDataChanged(Qt::Vertical, 0, rowCount() - 1);
    }
}

int TableDataModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_rows.size());
}

int TableDataModel::columnCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_columns.size());
}

QString TableDataModel::imageFormat(const QByteArray &b)
{
    if (b.startsWith("\x89PNG")) {
        return QStringLiteral("PNG");
    }
    if (b.startsWith("\xff\xd8\xff")) {
        return QStringLiteral("JPEG");
    }
    if (b.startsWith("GIF8")) {
        return QStringLiteral("GIF");
    }
    if (b.startsWith("BM") && b.size() > 14) {
        return QStringLiteral("BMP");
    }
    if (b.startsWith("RIFF") && b.mid(8, 4) == "WEBP") {
        return QStringLiteral("WEBP");
    }
    if (b.startsWith("<svg") || (b.startsWith("<?xml") && b.left(256).contains("<svg"))) {
        return QStringLiteral("SVG");
    }
    return {};
}

QString TableDataModel::displayText(const QVariant &value, bool binary, int maxLength)
{
    if (isNull(value)) {
        return QStringLiteral("(NULL)");
    }
    if (value.typeId() == QMetaType::QByteArray || binary) {
        const QByteArray bytes = value.toByteArray();
        const QString size = KFormat().formatByteSize(double(bytes.size()));
        const QString format = imageFormat(bytes);
        if (!format.isEmpty()) {
            return i18nc("cell with an image: format, size", "(Image %1) %2", format, size);
        }
        return i18nc("cell with binary data: size", "(BLOB) %1", size);
    }
    QString text = value.toString();
    if (text.size() > maxLength) {
        text = text.left(maxLength) + QStringLiteral("…");
    }
    text.replace(QLatin1String("\r\n"), QStringLiteral("↵"));
    text.replace(QLatin1Char('\n'), QStringLiteral("↵"));
    text.replace(QLatin1Char('\t'), QLatin1Char(' '));
    return text;
}

QVariant TableDataModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= m_rows.size() || index.column() >= m_columns.size()) {
        return {};
    }
    const Row &r = m_rows.at(index.row());
    const GridColumn &col = m_columns.at(index.column());
    const QVariant &v = r.current.at(index.column());
    const bool unassignedNew = r.state == RowState::Inserted && !r.assigned.testBit(index.column());

    switch (role) {
    case Qt::DisplayRole:
        if (unassignedNew) {
            if (col.defaultValue.isValid() || !col.extra.isEmpty()) {
                return i18nc("new row, column left to its default", "(Default)");
            }
            return col.nullable ? QStringLiteral("(NULL)") : QString();
        }
        return displayText(v, col.binary);
    case Qt::EditRole:
        // Sempre testo: con un intero o un double Qt sceglierebbe uno spin box
        // (limitato a int, o a due decimali).
        return isNull(v) ? QString() : v.toString();
    case Qt::ToolTipRole:
        if (!isNull(v) && v.typeId() != QMetaType::QByteArray && v.toString().size() > 80) {
            return v.toString().left(2000);
        }
        return {};
    case Qt::ForegroundRole:
        if (unassignedNew || isNull(v)) {
            return QApplication::palette().color(QPalette::PlaceholderText);
        }
        return {};
    case Qt::BackgroundRole:
        switch (r.state) {
        case RowState::Inserted:
            return kInserted;
        case RowState::Deleted:
            return kDeleted;
        case RowState::Modified:
            return r.assigned.testBit(index.column()) ? QVariant(kModified) : QVariant();
        case RowState::Clean:
            break;
        }
        return {};
    case Qt::FontRole:
        if (r.state == RowState::Deleted) {
            QFont f;
            f.setStrikeOut(true);
            return f;
        }
        return {};
    case Qt::TextAlignmentRole:
        if (col.numeric && !isNull(v) && !unassignedNew) {
            return QVariant(Qt::AlignRight | Qt::AlignVCenter);
        }
        return QVariant(Qt::AlignLeft | Qt::AlignVCenter);
    case ValueRole:
        return v;
    case IsNullRole:
        return isNull(v);
    case RowStateRole:
        return int(r.state);
    case ModifiedRole:
        return r.assigned.testBit(index.column());
    default:
        return {};
    }
}

bool TableDataModel::setData(const QModelIndex &index, const QVariant &value, int role)
{
    if (!index.isValid() || (role != Qt::EditRole && role != ValueRole)) {
        return false;
    }
    QVariant v = value;
    if (role == Qt::EditRole) {
        // L'editor in linea restituisce testo: lasciare vuota una cella NULL non la
        // trasforma in stringa vuota (per quella c'è l'editor del valore).
        const QVariant current = m_rows.at(index.row()).current.at(index.column());
        if (isNull(current) && v.toString().isEmpty()) {
            return false;
        }
    }
    return setValue(index.row(), index.column(), v);
}

QVariant TableDataModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (orientation == Qt::Horizontal) {
        if (section < 0 || section >= m_columns.size()) {
            return {};
        }
        const GridColumn &c = m_columns.at(section);
        switch (role) {
        case Qt::DisplayRole:
            return c.name;
        case Qt::DecorationRole:
            return c.primaryKey ? icon(QStringLiteral("sqlnav-primary-key")) : QVariant();
        case Qt::ToolTipRole: {
            QStringList parts{c.type};
            if (c.primaryKey) {
                parts.append(i18n("primary key"));
            }
            if (!c.nullable) {
                parts.append(QStringLiteral("NOT NULL"));
            }
            if (!c.extra.isEmpty()) {
                parts.append(c.extra);
            }
            parts.removeAll(QString());
            return QStringLiteral("<b>%1</b><br>%2").arg(c.name.toHtmlEscaped(), parts.join(QStringLiteral(", ")).toHtmlEscaped());
        }
        default:
            return {};
        }
    }
    if (section < 0 || section >= m_rows.size()) {
        return {};
    }
    if (role == Qt::DisplayRole) {
        switch (m_rows.at(section).state) {
        case RowState::Inserted:
            return QStringLiteral("*");
        default:
            return QString::number(m_offset + section + 1);
        }
    }
    if (role == Qt::TextAlignmentRole) {
        return QVariant(Qt::AlignRight | Qt::AlignVCenter);
    }
    return {};
}

bool TableDataModel::isCellEditable(int row, int column) const
{
    if (row < 0 || row >= m_rows.size() || column < 0 || column >= m_columns.size()) {
        return false;
    }
    const Row &r = m_rows.at(row);
    if (r.state == RowState::Deleted || isGenerated(m_columns.at(column))) {
        return false;
    }
    return r.state == RowState::Inserted ? m_canInsert : m_canUpdate;
}

Qt::ItemFlags TableDataModel::flags(const QModelIndex &index) const
{
    Qt::ItemFlags f = QAbstractTableModel::flags(index);
    // I binari si modificano solo con l'editor del valore.
    if (index.isValid() && isCellEditable(index.row(), index.column()) && !m_columns.at(index.column()).binary) {
        f |= Qt::ItemIsEditable;
    }
    return f;
}

QVariant TableDataModel::value(int row, int column) const
{
    if (row < 0 || row >= m_rows.size()) {
        return {};
    }
    return m_rows.at(row).current.value(column);
}

QVariant TableDataModel::originalValue(int row, int column) const
{
    if (row < 0 || row >= m_rows.size()) {
        return {};
    }
    return m_rows.at(row).original.value(column);
}

bool TableDataModel::setValue(int row, int column, const QVariant &value)
{
    if (!isCellEditable(row, column)) {
        return false;
    }
    Row &r = m_rows[row];
    if (r.state == RowState::Inserted) {
        r.current[column] = value;
        r.assigned.setBit(column);
    } else {
        r.current[column] = value;
        r.assigned.setBit(column, !sameValue(value, r.original.at(column)));
    }
    updateRowState(row);
    Q_EMIT dataChanged(index(row, 0), index(row, columnCount() - 1));
    Q_EMIT headerDataChanged(Qt::Vertical, row, row);
    return true;
}

TableDataModel::RowState TableDataModel::rowState(int row) const
{
    return row >= 0 && row < m_rows.size() ? m_rows.at(row).state : RowState::Clean;
}

bool TableDataModel::isAssigned(int row, int column) const
{
    return row >= 0 && row < m_rows.size() && m_rows.at(row).assigned.testBit(column);
}

void TableDataModel::updateRowState(int row)
{
    Row &r = m_rows[row];
    if (r.state == RowState::Inserted || r.state == RowState::Deleted) {
        return;
    }
    r.state = r.assigned.count(true) > 0 ? RowState::Modified : RowState::Clean;
}

int TableDataModel::addRow()
{
    if (!m_canInsert) {
        return -1;
    }
    const int row = int(m_rows.size());
    beginInsertRows(QModelIndex(), row, row);
    Row r;
    const int width = int(m_columns.size()) + (m_hiddenKey ? 1 : 0);
    r.original = QVariantList(width);
    r.current = QVariantList(width);
    r.assigned = QBitArray(int(m_columns.size()));
    r.state = RowState::Inserted;
    m_rows.append(std::move(r));
    endInsertRows();
    return row;
}

void TableDataModel::toggleDelete(const QList<int> &rows)
{
    QList<int> sorted = rows;
    std::sort(sorted.begin(), sorted.end(), std::greater<>());
    sorted.erase(std::unique(sorted.begin(), sorted.end()), sorted.end());
    // Se tutte le righe esistenti sono già marcate, la funzione le ripristina.
    bool allDeleted = true;
    for (int row : sorted) {
        if (row >= 0 && row < m_rows.size() && m_rows.at(row).state != RowState::Inserted && m_rows.at(row).state != RowState::Deleted) {
            allDeleted = false;
        }
    }
    for (int row : sorted) {
        if (row < 0 || row >= m_rows.size()) {
            continue;
        }
        Row &r = m_rows[row];
        if (r.state == RowState::Inserted) {
            beginRemoveRows(QModelIndex(), row, row);
            m_rows.removeAt(row);
            endRemoveRows();
            continue;
        }
        if (!m_canUpdate) {
            continue;
        }
        if (allDeleted) {
            r.state = RowState::Clean;
            updateRowState(row);
        } else {
            r.state = RowState::Deleted;
        }
        Q_EMIT dataChanged(index(row, 0), index(row, columnCount() - 1));
        Q_EMIT headerDataChanged(Qt::Vertical, row, row);
    }
}

void TableDataModel::revertAll()
{
    beginResetModel();
    for (int i = int(m_rows.size()) - 1; i >= 0; --i) {
        Row &r = m_rows[i];
        if (r.state == RowState::Inserted) {
            m_rows.removeAt(i);
            continue;
        }
        r.current = r.original;
        r.assigned.fill(false);
        r.state = RowState::Clean;
    }
    endResetModel();
}

bool TableDataModel::hasChanges() const
{
    return changedRowCount() > 0;
}

int TableDataModel::changedRowCount() const
{
    int n = 0;
    for (const Row &r : m_rows) {
        if (r.state != RowState::Clean) {
            ++n;
        }
    }
    return n;
}

QList<RowEdit> TableDataModel::edits() const
{
    return edits(changedRows());
}

QList<int> TableDataModel::changedRows() const
{
    QList<int> rows;
    for (int i = 0; i < m_rows.size(); ++i) {
        if (m_rows.at(i).state != RowState::Clean) {
            rows.append(i);
        }
    }
    return rows;
}

void TableDataModel::acceptUpdatedRows(const QList<int> &rows)
{
    for (int row : rows) {
        if (row < 0 || row >= m_rows.size() || m_rows.at(row).state != RowState::Modified) {
            continue;
        }
        Row &r = m_rows[row];
        r.original = r.current;
        r.assigned.fill(false);
        r.state = RowState::Clean;
        Q_EMIT dataChanged(index(row, 0), index(row, columnCount() - 1));
        Q_EMIT headerDataChanged(Qt::Vertical, row, row);
    }
}

QList<RowEdit> TableDataModel::edits(const QList<int> &rows) const
{
    QList<RowEdit> out;
    for (int row : rows) {
        if (row < 0 || row >= m_rows.size()) {
            continue;
        }
        const Row &r = m_rows.at(row);
        RowEdit e;
        switch (r.state) {
        case RowState::Clean:
            continue;
        case RowState::Inserted:
            e.kind = RowEdit::Kind::Insert;
            break;
        case RowState::Modified:
            e.kind = RowEdit::Kind::Update;
            break;
        case RowState::Deleted:
            e.kind = RowEdit::Kind::Delete;
            break;
        }
        if (e.kind != RowEdit::Kind::Insert) {
            for (int k : m_keyColumns) {
                e.key.append(r.original.value(k));
            }
        }
        if (e.kind != RowEdit::Kind::Delete) {
            for (int c = 0; c < m_columns.size(); ++c) {
                if (r.assigned.testBit(c)) {
                    e.values.append({m_columns.at(c).name, r.current.at(c)});
                }
            }
        }
        out.append(e);
    }
    return out;
}

} // namespace SQLNav::Ui
