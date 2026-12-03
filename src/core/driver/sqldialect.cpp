// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "core/driver/sqldialect.h"

namespace SQLNav::Core
{

SqlDialect::SqlDialect(Engine engine, bool noBackslashEscapes)
    : m_engine(engine)
    , m_noBackslashEscapes(noBackslashEscapes)
{
}

QString SqlDialect::identifier(const QString &name) const
{
    const QChar quote = isMySqlFamily(m_engine) ? QLatin1Char('`') : QLatin1Char('"');
    QString escaped = name;
    escaped.replace(quote, QString(quote) + quote);
    return quote + escaped + quote;
}

QString SqlDialect::qualified(const QString &container, const QString &name) const
{
    if (container.isEmpty()) {
        return identifier(name);
    }
    return identifier(container) + QLatin1Char('.') + identifier(name);
}

QString SqlDialect::stringLiteral(const QString &value) const
{
    QString escaped = value;
    if (isMySqlFamily(m_engine) && !m_noBackslashEscapes) {
        // Con le impostazioni predefinite il backslash è un carattere di escape;
        // NUL va scritto come \0.
        escaped.replace(QLatin1Char('\\'), QStringLiteral("\\\\"));
        escaped.replace(QChar(u'\0'), QStringLiteral("\\0"));
        escaped.replace(QLatin1Char('\''), QStringLiteral("\\'"));
        return QLatin1Char('\'') + escaped + QLatin1Char('\'');
    }
    escaped.replace(QLatin1Char('\''), QStringLiteral("''"));
    if (m_engine == Engine::PostgreSQL && value.contains(QLatin1Char('\\'))) {
        // E'...' interpreta i backslash allo stesso modo qualunque sia
        // standard_conforming_strings.
        escaped.replace(QLatin1Char('\\'), QStringLiteral("\\\\"));
        return QStringLiteral("E'") + escaped + QLatin1Char('\'');
    }
    return QLatin1Char('\'') + escaped + QLatin1Char('\'');
}

QString SqlDialect::binaryLiteral(const QByteArray &value) const
{
    const QString hex = QString::fromLatin1(value.toHex());
    if (m_engine == Engine::PostgreSQL) {
        return QStringLiteral("decode('%1', 'hex')").arg(hex);
    }
    return QStringLiteral("X'%1'").arg(hex);
}

QString SqlDialect::literal(const QVariant &value) const
{
    if (!value.isValid() || value.isNull()) {
        return QStringLiteral("NULL");
    }
    switch (value.typeId()) {
    case QMetaType::QByteArray:
        return binaryLiteral(value.toByteArray());
    case QMetaType::Int:
    case QMetaType::UInt:
    case QMetaType::LongLong:
    case QMetaType::ULongLong:
        return value.toString();
    case QMetaType::Double: {
        const double d = value.toDouble();
        if (qIsFinite(d)) {
            return QString::number(d, 'g', 17);
        }
        return stringLiteral(value.toString());
    }
    case QMetaType::Bool:
        return value.toBool() ? QStringLiteral("1") : QStringLiteral("0");
    default:
        return stringLiteral(value.toString());
    }
}

QString SqlDialect::limitClause(qint64 offset, qint64 count) const
{
    if (count < 0) {
        if (offset <= 0) {
            return {};
        }
        // Senza limite ma con offset: serve comunque un LIMIT.
        if (isMySqlFamily(m_engine)) {
            return QStringLiteral("LIMIT %1,18446744073709551615").arg(offset);
        }
        if (m_engine == Engine::SQLite) {
            return QStringLiteral("LIMIT -1 OFFSET %1").arg(offset);
        }
        return QStringLiteral("OFFSET %1").arg(offset);
    }
    if (isMySqlFamily(m_engine)) {
        return QStringLiteral("LIMIT %1,%2").arg(offset).arg(count);
    }
    return QStringLiteral("LIMIT %1 OFFSET %2").arg(count).arg(offset);
}

QString SqlDialect::asText(const QString &quotedColumn) const
{
    if (m_engine == Engine::PostgreSQL) {
        return quotedColumn + QStringLiteral("::text");
    }
    return quotedColumn;
}

QString SqlDialect::likeOperator() const
{
    return m_engine == Engine::PostgreSQL ? QStringLiteral("ILIKE") : QStringLiteral("LIKE");
}

QString SqlDialect::beginTransaction() const
{
    return isMySqlFamily(m_engine) ? QStringLiteral("START TRANSACTION") : QStringLiteral("BEGIN");
}

} // namespace SQLNav::Core
