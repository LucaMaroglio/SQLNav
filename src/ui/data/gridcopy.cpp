// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "ui/data/gridcopy.h"

#include "ui/data/tabledatamodel.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

namespace SQLNav::Ui
{

namespace
{
bool isNullValue(const QVariant &v)
{
    return !v.isValid() || v.isNull();
}

QString tsvValue(const QVariant &v)
{
    if (isNullValue(v)) {
        return {};
    }
    if (v.typeId() == QMetaType::QByteArray) {
        return QStringLiteral("0x") + QString::fromLatin1(v.toByteArray().toHex());
    }
    QString s = v.toString();
    s.replace(QLatin1Char('\t'), QLatin1Char(' '));
    s.replace(QLatin1String("\r\n"), QStringLiteral(" "));
    s.replace(QLatin1Char('\n'), QLatin1Char(' '));
    return s;
}
} // namespace

QString gridToTsv(const TableDataModel *model, const QList<int> &rows, const QList<int> &columns, bool names, bool data)
{
    const auto &cols = model->columns();
    QStringList lines;
    if (names) {
        QStringList header;
        for (int c : columns) {
            header.append(cols.at(c).name);
        }
        lines.append(header.join(QLatin1Char('\t')));
    }
    if (data) {
        for (int row : rows) {
            QStringList values;
            for (int c : columns) {
                values.append(tsvValue(model->value(row, c)));
            }
            lines.append(values.join(QLatin1Char('\t')));
        }
    }
    return lines.join(QLatin1Char('\n'));
}

QString gridToJson(const TableDataModel *model, const QList<int> &rows, const QList<int> &columns)
{
    const auto &cols = model->columns();
    QJsonArray array;
    for (int row : rows) {
        QJsonObject obj;
        for (int c : columns) {
            const QVariant v = model->value(row, c);
            if (isNullValue(v)) {
                obj.insert(cols.at(c).name, QJsonValue::Null);
            } else if (v.typeId() == QMetaType::QByteArray) {
                obj.insert(cols.at(c).name, QString::fromLatin1(v.toByteArray().toBase64()));
            } else if (cols.at(c).numeric) {
                bool ok = false;
                const double d = v.toString().toDouble(&ok);
                obj.insert(cols.at(c).name, ok ? QJsonValue(d) : QJsonValue(v.toString()));
            } else {
                obj.insert(cols.at(c).name, v.toString());
            }
        }
        array.append(obj);
    }
    return QString::fromUtf8(QJsonDocument(array).toJson(QJsonDocument::Indented)).trimmed();
}

} // namespace SQLNav::Ui
