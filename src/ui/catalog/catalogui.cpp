// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "ui/catalog/catalogui.h"

#include "ui/icons.h"

#include <KFormat>
#include <KLazyLocalizedString>
#include <KLocalizedString>

#include <QDataStream>
#include <QHash>
#include <QIODevice>
#include <QLocale>
#include <QMimeData>

namespace SQLNav::Ui
{

using Core::ObjectKind;

ObjectCategory toolbarCategory(ObjectKind kind)
{
    switch (kind) {
    case ObjectKind::Table:
        return ObjectCategory::Tables;
    case ObjectKind::View:
    case ObjectKind::MaterializedView:
        return ObjectCategory::Views;
    case ObjectKind::Function:
    case ObjectKind::Procedure:
        return ObjectCategory::Functions;
    case ObjectKind::Trigger:
    case ObjectKind::Index:
    case ObjectKind::Sequence:
        return ObjectCategory::Others;
    }
    return ObjectCategory::Others;
}

bool navigatorCategory(ObjectKind kind, ObjectCategory *category)
{
    switch (kind) {
    case ObjectKind::Trigger:
        *category = ObjectCategory::Triggers;
        return true;
    case ObjectKind::Index:
    case ObjectKind::Sequence:
        return false;
    default:
        *category = toolbarCategory(kind);
        return true;
    }
}

bool categoryContains(ObjectCategory category, ObjectKind kind)
{
    if (category == ObjectCategory::Triggers) {
        return kind == ObjectKind::Trigger;
    }
    return toolbarCategory(kind) == category;
}

QString categoryName(ObjectCategory category)
{
    switch (category) {
    case ObjectCategory::Tables:
        return i18n("Tables");
    case ObjectCategory::Views:
        return i18n("Views");
    case ObjectCategory::Functions:
        return i18n("Functions");
    case ObjectCategory::Triggers:
        return i18n("Triggers");
    case ObjectCategory::Others:
        return i18n("Others");
    case ObjectCategory::Users:
        return i18n("Users");
    case ObjectCategory::Queries:
        return i18n("Queries");
    }
    return {};
}

QIcon categoryIcon(ObjectCategory category)
{
    switch (category) {
    case ObjectCategory::Tables:
        return icon(QStringLiteral("sqlnav-table"));
    case ObjectCategory::Views:
        return icon(QStringLiteral("sqlnav-view"));
    case ObjectCategory::Functions:
        return icon(QStringLiteral("sqlnav-function"));
    case ObjectCategory::Triggers:
        return icon(QStringLiteral("sqlnav-trigger"));
    case ObjectCategory::Others:
        return QIcon::fromTheme(QStringLiteral("view-more-symbolic"));
    case ObjectCategory::Users:
        return icon(QStringLiteral("sqlnav-user"));
    case ObjectCategory::Queries:
        return icon(QStringLiteral("sqlnav-query"));
    }
    return {};
}

QString objectKindName(ObjectKind kind)
{
    switch (kind) {
    case ObjectKind::Table:
        return i18nc("object type", "Table");
    case ObjectKind::View:
        return i18nc("object type", "View");
    case ObjectKind::MaterializedView:
        return i18nc("object type", "Materialized View");
    case ObjectKind::Function:
        return i18nc("object type", "Function");
    case ObjectKind::Procedure:
        return i18nc("object type", "Procedure");
    case ObjectKind::Trigger:
        return i18nc("object type", "Trigger");
    case ObjectKind::Index:
        return i18nc("object type", "Index");
    case ObjectKind::Sequence:
        return i18nc("object type", "Sequence");
    }
    return {};
}

QIcon objectKindIcon(ObjectKind kind)
{
    switch (kind) {
    case ObjectKind::Table:
        return icon(QStringLiteral("sqlnav-table"));
    case ObjectKind::View:
        return icon(QStringLiteral("sqlnav-view"));
    case ObjectKind::MaterializedView:
        return icon(QStringLiteral("sqlnav-materialized-view"));
    case ObjectKind::Function:
        return icon(QStringLiteral("sqlnav-function"));
    case ObjectKind::Procedure:
        return icon(QStringLiteral("sqlnav-procedure"));
    case ObjectKind::Trigger:
        return icon(QStringLiteral("sqlnav-trigger"));
    case ObjectKind::Index:
        return icon(QStringLiteral("sqlnav-index"));
    case ObjectKind::Sequence:
        return icon(QStringLiteral("sqlnav-sequence"));
    }
    return {};
}

QString propertyLabel(const QString &key)
{
    static const QHash<QString, KLazyLocalizedString> labels{
        {QStringLiteral("type"), kli18nc("object property", "Type")},
        {QStringLiteral("rows"), kli18nc("object property", "Rows")},
        {QStringLiteral("engine"), kli18nc("object property", "Engine")},
        {QStringLiteral("dataLength"), kli18nc("object property", "Data Length")},
        {QStringLiteral("indexLength"), kli18nc("object property", "Index Length")},
        {QStringLiteral("size"), kli18nc("object property", "Size")},
        {QStringLiteral("autoIncrement"), kli18nc("object property", "Auto Increment")},
        {QStringLiteral("created"), kli18nc("object property", "Created")},
        {QStringLiteral("updated"), kli18nc("object property", "Modified")},
        {QStringLiteral("collation"), kli18nc("object property", "Collation")},
        {QStringLiteral("comment"), kli18nc("object property", "Comment")},
        {QStringLiteral("owner"), kli18nc("object property", "Owner")},
        {QStringLiteral("rootPage"), kli18nc("object property", "Root Page")},
        {QStringLiteral("hasIndexes"), kli18nc("object property", "Has Indexes")},
        {QStringLiteral("hasTriggers"), kli18nc("object property", "Has Triggers")},
        {QStringLiteral("withoutRowid"), kli18nc("object property", "Without Rowid")},
        {QStringLiteral("partitioned"), kli18nc("object property", "Partitioned")},
        {QStringLiteral("partition"), kli18nc("object property", "Partition")},
        {QStringLiteral("definer"), kli18nc("object property", "Definer")},
        {QStringLiteral("security"), kli18nc("object property", "Security")},
        {QStringLiteral("checkOption"), kli18nc("object property", "Check Option")},
        {QStringLiteral("updatable"), kli18nc("object property", "Updatable")},
        {QStringLiteral("returns"), kli18nc("object property", "Returns")},
        {QStringLiteral("language"), kli18nc("object property", "Language")},
        {QStringLiteral("arguments"), kli18nc("object property", "Arguments")},
        {QStringLiteral("table"), kli18nc("object property", "Table")},
        {QStringLiteral("timing"), kli18nc("object property", "Timing")},
        {QStringLiteral("event"), kli18nc("object property", "Event")},
        {QStringLiteral("level"), kli18nc("object property", "Level")},
        {QStringLiteral("function"), kli18nc("object property", "Function")},
        {QStringLiteral("enabled"), kli18nc("object property", "Enabled")},
        {QStringLiteral("unique"), kli18nc("object property", "Unique")},
        {QStringLiteral("primary"), kli18nc("object property", "Primary Key")},
        {QStringLiteral("method"), kli18nc("object property", "Method")},
        {QStringLiteral("columns"), kli18nc("object property", "Columns")},
        {QStringLiteral("dataType"), kli18nc("object property", "Data Type")},
        {QStringLiteral("start"), kli18nc("object property", "Start")},
        {QStringLiteral("increment"), kli18nc("object property", "Increment")},
        {QStringLiteral("minValue"), kli18nc("object property", "Minimum")},
        {QStringLiteral("maxValue"), kli18nc("object property", "Maximum")},
        {QStringLiteral("cycle"), kli18nc("object property", "Cycle")},
    };
    const auto it = labels.constFind(key);
    return it == labels.constEnd() ? key : it->toString();
}

bool isNumericProperty(const QString &key)
{
    static const QStringList numeric{QStringLiteral("rows"),
                                     QStringLiteral("dataLength"),
                                     QStringLiteral("indexLength"),
                                     QStringLiteral("size"),
                                     QStringLiteral("autoIncrement"),
                                     QStringLiteral("rootPage"),
                                     QStringLiteral("start"),
                                     QStringLiteral("increment"),
                                     QStringLiteral("minValue"),
                                     QStringLiteral("maxValue")};
    return numeric.contains(key);
}

QString formatProperty(const QString &key, const QVariant &value)
{
    if (value.isNull()) {
        return {};
    }
    if (value.typeId() == QMetaType::Bool) {
        return value.toBool() ? i18n("Yes") : i18n("No");
    }
    if (key == QLatin1String("dataLength") || key == QLatin1String("indexLength") || key == QLatin1String("size")) {
        return KFormat().formatByteSize(value.toDouble());
    }
    if (key == QLatin1String("rows") || key == QLatin1String("autoIncrement")) {
        return QLocale().toString(value.toLongLong());
    }
    return value.toString();
}

QStringList listColumns(ObjectCategory category)
{
    switch (category) {
    case ObjectCategory::Tables:
        return {QStringLiteral("rows"),
                QStringLiteral("dataLength"),
                QStringLiteral("indexLength"),
                QStringLiteral("size"),
                QStringLiteral("autoIncrement"),
                QStringLiteral("engine"),
                QStringLiteral("rootPage"),
                QStringLiteral("hasIndexes"),
                QStringLiteral("hasTriggers"),
                QStringLiteral("withoutRowid"),
                QStringLiteral("owner"),
                QStringLiteral("updated"),
                QStringLiteral("collation"),
                QStringLiteral("comment")};
    case ObjectCategory::Views:
        return {QStringLiteral("type"),
                QStringLiteral("owner"),
                QStringLiteral("definer"),
                QStringLiteral("security"),
                QStringLiteral("checkOption"),
                QStringLiteral("updatable"),
                QStringLiteral("rows"),
                QStringLiteral("size"),
                QStringLiteral("comment")};
    case ObjectCategory::Functions:
        return {QStringLiteral("type"),
                QStringLiteral("arguments"),
                QStringLiteral("returns"),
                QStringLiteral("language"),
                QStringLiteral("owner"),
                QStringLiteral("definer"),
                QStringLiteral("security"),
                QStringLiteral("updated"),
                QStringLiteral("comment")};
    case ObjectCategory::Triggers:
    case ObjectCategory::Others:
        return {QStringLiteral("type"),
                QStringLiteral("table"),
                QStringLiteral("timing"),
                QStringLiteral("event"),
                QStringLiteral("level"),
                QStringLiteral("columns"),
                QStringLiteral("unique"),
                QStringLiteral("primary"),
                QStringLiteral("method"),
                QStringLiteral("dataType"),
                QStringLiteral("start"),
                QStringLiteral("increment"),
                QStringLiteral("size")};
    case ObjectCategory::Users:
    case ObjectCategory::Queries:
        break;
    }
    return {};
}

QString tablesMimeType()
{
    return QStringLiteral("application/x-sqlnav-tables");
}

QMimeData *tablesMimeData(const QUuid &source, const QList<Core::ObjectRef> &tables)
{
    if (source.isNull() || tables.isEmpty()) {
        return nullptr;
    }
    QByteArray bytes;
    QDataStream out(&bytes, QIODevice::WriteOnly);
    out << source.toString() << qint32(tables.size());
    for (const Core::ObjectRef &t : tables) {
        out << t.database << t.schema << t.name;
    }
    auto *data = new QMimeData;
    data->setData(tablesMimeType(), bytes);
    return data;
}

bool decodeTablesMimeData(const QMimeData *data, QUuid *source, QList<Core::ObjectRef> *tables)
{
    if (!data || !data->hasFormat(tablesMimeType())) {
        return false;
    }
    QDataStream in(data->data(tablesMimeType()));
    QString id;
    qint32 count = 0;
    in >> id >> count;
    QList<Core::ObjectRef> list;
    for (qint32 i = 0; i < count && in.status() == QDataStream::Ok; ++i) {
        Core::ObjectRef ref;
        ref.kind = Core::ObjectKind::Table;
        in >> ref.database >> ref.schema >> ref.name;
        list.append(ref);
    }
    if (in.status() != QDataStream::Ok || list.isEmpty()) {
        return false;
    }
    *source = QUuid::fromString(id);
    *tables = list;
    return true;
}

} // namespace SQLNav::Ui
