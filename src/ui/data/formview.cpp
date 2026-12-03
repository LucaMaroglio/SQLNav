// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "ui/data/formview.h"

#include "ui/data/tabledatamodel.h"
#include "ui/icons.h"

#include <KLocalizedString>

#include <QFormLayout>
#include <QHBoxLayout>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QToolButton>

namespace SQLNav::Ui
{

FormView::FormView(TableDataModel *model, QWidget *parent)
    : QScrollArea(parent)
    , m_model(model)
    , m_container(new QWidget)
    , m_form(new QFormLayout(m_container))
{
    setWidgetResizable(true);
    setFrameShape(QFrame::NoFrame);
    m_form->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    m_form->setContentsMargins(12, 12, 12, 12);
    setWidget(m_container);

    connect(m_model, &QAbstractItemModel::modelReset, this, &FormView::refresh);
    connect(m_model, &QAbstractItemModel::rowsInserted, this, &FormView::refresh);
    connect(m_model, &QAbstractItemModel::rowsRemoved, this, &FormView::refresh);
    connect(m_model, &QAbstractItemModel::dataChanged, this, [this](const QModelIndex &from, const QModelIndex &to) {
        if (m_row >= from.row() && m_row <= to.row()) {
            refresh();
        }
    });
}

int FormView::currentRow() const
{
    return m_row;
}

void FormView::setCurrentRow(int row)
{
    // Salva nel modello i campi in modifica prima di cambiare record (i
    // pulsanti di navigazione non tolgono il fuoco al campo).
    commitAll();
    m_row = row;
    refresh();
}

void FormView::rebuild()
{
    while (m_form->rowCount() > 0) {
        m_form->removeRow(0);
    }
    m_fields.clear();
    const auto &columns = m_model->columns();
    for (int c = 0; c < columns.size(); ++c) {
        const GridColumn &col = columns.at(c);
        auto *label = new QLabel(col.name);
        label->setToolTip(col.type);
        if (col.primaryKey) {
            QFont f = label->font();
            f.setBold(true);
            label->setFont(f);
        }
        Field field;
        auto *row = new QWidget;
        auto *h = new QHBoxLayout(row);
        h->setContentsMargins(0, 0, 0, 0);
        if (col.binary) {
            field.preview = new QLabel;
            field.preview->setMinimumHeight(24);
            h->addWidget(field.preview, 1);
        } else {
            field.edit = new QLineEdit;
            h->addWidget(field.edit, 1);
            connect(field.edit, &QLineEdit::editingFinished, this, [this, c] {
                commitField(c);
            });
        }
        field.more = new QToolButton;
        field.more->setText(QStringLiteral("…"));
        field.more->setToolTip(i18n("Open the value editor"));
        connect(field.more, &QToolButton::clicked, this, [this, c] {
            if (m_row >= 0) {
                Q_EMIT editValueRequested(m_row, c);
            }
        });
        h->addWidget(field.more);
        m_form->addRow(label, row);
        m_fields.append(field);
    }
    refresh();
}

void FormView::refresh()
{
    if (m_fields.size() != m_model->columnCount()) {
        return;
    }
    m_refreshing = true;
    const bool valid = m_row >= 0 && m_row < m_model->rowCount();
    for (int c = 0; c < m_fields.size(); ++c) {
        const Field &f = m_fields.at(c);
        const QModelIndex index = m_model->index(m_row, c);
        const QVariant v = valid ? m_model->value(m_row, c) : QVariant();
        const bool isNull = !v.isValid() || v.isNull();
        const bool editable = valid && m_model->isCellEditable(m_row, c);
        const QVariant background = valid ? m_model->data(index, Qt::BackgroundRole) : QVariant();
        const QString style = background.isValid() ? QStringLiteral("background-color: %1;").arg(background.value<QColor>().name(QColor::HexArgb)) : QString();
        if (f.edit) {
            f.edit->setText(isNull ? QString() : v.toString());
            f.edit->setPlaceholderText(valid ? m_model->data(index, Qt::DisplayRole).toString() : QString());
            f.edit->setReadOnly(!editable);
            f.edit->setEnabled(valid);
            f.edit->setStyleSheet(style);
            f.edit->setCursorPosition(0);
        } else if (f.preview) {
            const QByteArray bytes = v.toByteArray();
            const QImage image = isNull ? QImage() : QImage::fromData(bytes);
            if (!image.isNull()) {
                const QPixmap pixmap = QPixmap::fromImage(image.height() > 160 ? image.scaledToHeight(160, Qt::SmoothTransformation) : image);
                f.preview->setPixmap(pixmap);
                f.preview->setFixedHeight(pixmap.height());
            } else {
                f.preview->setPixmap(QPixmap());
                f.preview->setText(valid ? TableDataModel::displayText(v, true) : QString());
                f.preview->setFixedHeight(f.preview->sizeHint().height());
            }
            f.preview->setStyleSheet(style);
        }
        f.more->setEnabled(valid);
    }
    m_refreshing = false;
}

void FormView::commitAll()
{
    for (int c = 0; c < m_fields.size(); ++c) {
        commitField(c);
    }
}

void FormView::commitField(int column)
{
    if (m_refreshing || m_row < 0 || column >= m_fields.size() || !m_fields.at(column).edit) {
        return;
    }
    QLineEdit *edit = m_fields.at(column).edit;
    if (edit->isReadOnly()) {
        return;
    }
    const QVariant current = m_model->value(m_row, column);
    const bool isNull = !current.isValid() || current.isNull();
    const QString text = edit->text();
    // Campo NULL lasciato vuoto: resta NULL.
    if ((isNull && text.isEmpty()) || (!isNull && text == current.toString())) {
        return;
    }
    m_model->setValue(m_row, column, text);
}

} // namespace SQLNav::Ui
