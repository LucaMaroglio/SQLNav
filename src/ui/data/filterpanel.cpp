// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "ui/data/filterpanel.h"

#include <KLocalizedString>

#include <QCheckBox>
#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QToolButton>
#include <QVBoxLayout>

namespace SQLNav::Ui
{

using Core::FilterCondition;
using Core::FilterOperator;
using Core::SortKey;

namespace
{
const QList<FilterOperator> kOperators{
    FilterOperator::Equal,       FilterOperator::NotEqual,      FilterOperator::Less,          FilterOperator::LessOrEqual, FilterOperator::Greater,
    FilterOperator::GreaterOrEqual, FilterOperator::Contains,   FilterOperator::NotContains,   FilterOperator::BeginsWith,  FilterOperator::NotBeginsWith,
    FilterOperator::EndsWith,    FilterOperator::NotEndsWith,   FilterOperator::IsNull,        FilterOperator::IsNotNull,   FilterOperator::IsEmpty,
    FilterOperator::IsNotEmpty,  FilterOperator::Between,       FilterOperator::NotBetween,    FilterOperator::InList,      FilterOperator::NotInList,
    FilterOperator::Custom,
};

QToolButton *iconButton(const QString &icon, const QString &tip)
{
    auto *b = new QToolButton;
    b->setIcon(QIcon::fromTheme(icon));
    b->setToolTip(tip);
    b->setAutoRaise(true);
    return b;
}

void fillColumns(QComboBox *combo, const QStringList &columns, const QString &current)
{
    QSignalBlocker block(combo);
    combo->clear();
    combo->addItems(columns);
    const int i = combo->findText(current);
    combo->setCurrentIndex(i >= 0 ? i : 0);
}
} // namespace

QString filterOperatorLabel(FilterOperator op)
{
    switch (op) {
    case FilterOperator::Equal:
        return QStringLiteral("=");
    case FilterOperator::NotEqual:
        return QStringLiteral("!=");
    case FilterOperator::Less:
        return QStringLiteral("<");
    case FilterOperator::LessOrEqual:
        return QStringLiteral("<=");
    case FilterOperator::Greater:
        return QStringLiteral(">");
    case FilterOperator::GreaterOrEqual:
        return QStringLiteral(">=");
    case FilterOperator::Contains:
        return i18nc("filter operator", "contains");
    case FilterOperator::NotContains:
        return i18nc("filter operator", "does not contain");
    case FilterOperator::BeginsWith:
        return i18nc("filter operator", "begins with");
    case FilterOperator::NotBeginsWith:
        return i18nc("filter operator", "does not begin with");
    case FilterOperator::EndsWith:
        return i18nc("filter operator", "ends with");
    case FilterOperator::NotEndsWith:
        return i18nc("filter operator", "does not end with");
    case FilterOperator::IsNull:
        return i18nc("filter operator", "is null");
    case FilterOperator::IsNotNull:
        return i18nc("filter operator", "is not null");
    case FilterOperator::IsEmpty:
        return i18nc("filter operator", "is empty");
    case FilterOperator::IsNotEmpty:
        return i18nc("filter operator", "is not empty");
    case FilterOperator::Between:
        return i18nc("filter operator", "is between");
    case FilterOperator::NotBetween:
        return i18nc("filter operator", "is not between");
    case FilterOperator::InList:
        return i18nc("filter operator", "is in list");
    case FilterOperator::NotInList:
        return i18nc("filter operator", "is not in list");
    case FilterOperator::Custom:
        return i18nc("filter operator", "[Custom SQL]");
    }
    return {};
}

// --- FilterPanel --------------------------------------------------------------

FilterPanel::FilterPanel(QWidget *parent)
    : QFrame(parent)
    , m_match(new QComboBox)
    , m_rowsLayout(new QVBoxLayout)
{
    setFrameShape(QFrame::StyledPanel);
    m_match->addItem(i18nc("filter: combine conditions with AND", "all conditions (AND)"), true);
    m_match->addItem(i18nc("filter: combine conditions with OR", "any condition (OR)"), false);

    auto *add = new QPushButton(QIcon::fromTheme(QStringLiteral("list-add")), i18n("Add Condition"));
    auto *clear = new QPushButton(QIcon::fromTheme(QStringLiteral("edit-clear-all")), i18n("Clear"));
    auto *apply = new QPushButton(QIcon::fromTheme(QStringLiteral("view-filter")), i18n("Apply Filter"));
    apply->setDefault(true);
    connect(add, &QPushButton::clicked, this, [this] {
        FilterCondition c;
        c.column = m_columns.value(0);
        addRow(c);
    });
    connect(clear, &QPushButton::clicked, this, [this] {
        setFilter({});
        Q_EMIT applyRequested();
    });
    connect(apply, &QPushButton::clicked, this, &FilterPanel::applyRequested);

    auto *top = new QHBoxLayout;
    top->addWidget(new QLabel(i18nc("filter: show rows matching …", "Rows matching")));
    top->addWidget(m_match);
    top->addStretch(1);
    top->addWidget(add);
    top->addWidget(clear);
    top->addWidget(apply);

    m_rowsLayout->setSpacing(2);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(6, 4, 6, 4);
    layout->addLayout(top);
    layout->addLayout(m_rowsLayout);
}

void FilterPanel::setColumns(const QStringList &columns)
{
    m_columns = columns;
    for (QWidget *row : std::as_const(m_rows)) {
        auto *combo = row->findChild<QComboBox *>(QStringLiteral("column"));
        fillColumns(combo, columns, combo->currentText());
    }
}

void FilterPanel::addRow(const FilterCondition &c)
{
    auto *row = new QWidget;
    auto *h = new QHBoxLayout(row);
    h->setContentsMargins(0, 0, 0, 0);

    auto *enabled = new QCheckBox;
    enabled->setObjectName(QStringLiteral("enabled"));
    enabled->setChecked(c.enabled);
    enabled->setToolTip(i18n("Use this condition"));

    auto *column = new QComboBox;
    column->setObjectName(QStringLiteral("column"));
    fillColumns(column, m_columns, c.column);

    auto *op = new QComboBox;
    op->setObjectName(QStringLiteral("operator"));
    for (FilterOperator o : kOperators) {
        op->addItem(filterOperatorLabel(o), int(o));
    }
    op->setCurrentIndex(int(kOperators.indexOf(c.op)));

    auto *value = new QLineEdit(c.value);
    value->setObjectName(QStringLiteral("value"));
    value->setClearButtonEnabled(true);
    auto *and_ = new QLabel(i18nc("between X and Y", "and"));
    and_->setObjectName(QStringLiteral("and"));
    auto *value2 = new QLineEdit(c.value2);
    value2->setObjectName(QStringLiteral("value2"));

    auto *remove = iconButton(QStringLiteral("list-remove"), i18n("Remove Condition"));

    h->addWidget(enabled);
    h->addWidget(column, 2);
    h->addWidget(op, 2);
    h->addWidget(value, 3);
    h->addWidget(and_);
    h->addWidget(value2, 3);
    h->addWidget(remove);

    const auto updateOperands = [column, op, value, and_, value2] {
        const auto o = FilterOperator(op->currentData().toInt());
        const int n = Core::filterOperandCount(o);
        column->setEnabled(o != FilterOperator::Custom);
        value->setVisible(n >= 1);
        and_->setVisible(n == 2);
        value2->setVisible(n == 2);
        if (o == FilterOperator::Custom) {
            value->setPlaceholderText(i18n("SQL condition, e.g. price > 10 AND city = 'Turin'"));
        } else if (o == FilterOperator::InList || o == FilterOperator::NotInList) {
            value->setPlaceholderText(i18n("values separated by commas"));
        } else {
            value->setPlaceholderText(QString());
        }
    };
    updateOperands();
    connect(op, &QComboBox::currentIndexChanged, row, updateOperands);
    connect(value, &QLineEdit::returnPressed, this, &FilterPanel::applyRequested);
    connect(value2, &QLineEdit::returnPressed, this, &FilterPanel::applyRequested);
    connect(remove, &QToolButton::clicked, this, [this, row] {
        removeRow(row);
    });

    m_rowsLayout->addWidget(row);
    m_rows.append(row);
    value->setFocus();
}

void FilterPanel::removeRow(QWidget *row)
{
    m_rows.removeAll(row);
    row->deleteLater();
}

Core::Filter FilterPanel::filter() const
{
    Core::Filter f;
    f.matchAll = m_match->currentData().toBool();
    for (QWidget *row : m_rows) {
        FilterCondition c;
        c.enabled = row->findChild<QCheckBox *>(QStringLiteral("enabled"))->isChecked();
        c.op = FilterOperator(row->findChild<QComboBox *>(QStringLiteral("operator"))->currentData().toInt());
        c.column = c.op == FilterOperator::Custom ? QString() : row->findChild<QComboBox *>(QStringLiteral("column"))->currentText();
        c.value = row->findChild<QLineEdit *>(QStringLiteral("value"))->text();
        c.value2 = row->findChild<QLineEdit *>(QStringLiteral("value2"))->text();
        f.conditions.append(c);
    }
    return f;
}

void FilterPanel::setFilter(const Core::Filter &filter)
{
    for (QWidget *row : std::as_const(m_rows)) {
        row->deleteLater();
    }
    m_rows.clear();
    m_match->setCurrentIndex(filter.matchAll ? 0 : 1);
    for (const auto &c : filter.conditions) {
        addRow(c);
    }
}

void FilterPanel::addCondition(const FilterCondition &condition)
{
    addRow(condition);
}

// --- SortPanel ----------------------------------------------------------------

SortPanel::SortPanel(QWidget *parent)
    : QFrame(parent)
    , m_rowsLayout(new QVBoxLayout)
{
    setFrameShape(QFrame::StyledPanel);
    auto *add = new QPushButton(QIcon::fromTheme(QStringLiteral("list-add")), i18n("Add Column"));
    auto *clear = new QPushButton(QIcon::fromTheme(QStringLiteral("edit-clear-all")), i18n("Clear"));
    auto *apply = new QPushButton(QIcon::fromTheme(QStringLiteral("view-sort")), i18n("Apply Sort"));
    connect(add, &QPushButton::clicked, this, [this] {
        addRow({m_columns.value(0), true});
    });
    connect(clear, &QPushButton::clicked, this, [this] {
        setSort({});
        Q_EMIT applyRequested();
    });
    connect(apply, &QPushButton::clicked, this, &SortPanel::applyRequested);

    auto *top = new QHBoxLayout;
    top->addWidget(new QLabel(i18n("Sort rows by")));
    top->addStretch(1);
    top->addWidget(add);
    top->addWidget(clear);
    top->addWidget(apply);

    m_rowsLayout->setSpacing(2);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(6, 4, 6, 4);
    layout->addLayout(top);
    layout->addLayout(m_rowsLayout);
}

void SortPanel::setColumns(const QStringList &columns)
{
    m_columns = columns;
    for (QWidget *row : std::as_const(m_rows)) {
        auto *combo = row->findChild<QComboBox *>(QStringLiteral("column"));
        fillColumns(combo, columns, combo->currentText());
    }
}

void SortPanel::addRow(const SortKey &key)
{
    auto *row = new QWidget;
    auto *h = new QHBoxLayout(row);
    h->setContentsMargins(0, 0, 0, 0);
    auto *column = new QComboBox;
    column->setObjectName(QStringLiteral("column"));
    fillColumns(column, m_columns, key.column);
    auto *direction = new QComboBox;
    direction->setObjectName(QStringLiteral("direction"));
    direction->addItem(QIcon::fromTheme(QStringLiteral("view-sort-ascending")), i18nc("sort direction", "Ascending"), true);
    direction->addItem(QIcon::fromTheme(QStringLiteral("view-sort-descending")), i18nc("sort direction", "Descending"), false);
    direction->setCurrentIndex(key.ascending ? 0 : 1);
    auto *remove = iconButton(QStringLiteral("list-remove"), i18n("Remove Column"));
    h->addWidget(column, 2);
    h->addWidget(direction, 1);
    h->addWidget(remove);
    h->addStretch(3);
    connect(remove, &QToolButton::clicked, this, [this, row] {
        m_rows.removeAll(row);
        row->deleteLater();
    });
    m_rowsLayout->addWidget(row);
    m_rows.append(row);
}

QList<SortKey> SortPanel::sort() const
{
    QList<SortKey> out;
    for (QWidget *row : m_rows) {
        SortKey k;
        k.column = row->findChild<QComboBox *>(QStringLiteral("column"))->currentText();
        k.ascending = row->findChild<QComboBox *>(QStringLiteral("direction"))->currentData().toBool();
        if (!k.column.isEmpty()) {
            out.append(k);
        }
    }
    return out;
}

void SortPanel::setSort(const QList<SortKey> &sort)
{
    for (QWidget *row : std::as_const(m_rows)) {
        row->deleteLater();
    }
    m_rows.clear();
    for (const auto &k : sort) {
        addRow(k);
    }
}

} // namespace SQLNav::Ui
