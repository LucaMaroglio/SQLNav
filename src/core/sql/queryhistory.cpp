// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "core/sql/queryhistory.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>

namespace SQLNav::Core
{

namespace
{
constexpr auto kOwnerOnly = QFileDevice::ReadOwner | QFileDevice::WriteOwner;

QByteArray toLine(const HistoryEntry &e)
{
    QJsonObject o;
    o.insert(QStringLiteral("time"), e.time.toUTC().toString(Qt::ISODateWithMs));
    o.insert(QStringLiteral("connection"), e.connection);
    o.insert(QStringLiteral("database"), e.database);
    o.insert(QStringLiteral("sql"), e.sql);
    o.insert(QStringLiteral("ok"), e.ok);
    o.insert(QStringLiteral("elapsedMs"), e.elapsedMs);
    o.insert(QStringLiteral("rows"), e.rows);
    if (!e.error.isEmpty()) {
        o.insert(QStringLiteral("error"), e.error);
    }
    return QJsonDocument(o).toJson(QJsonDocument::Compact) + '\n';
}

bool fromLine(const QByteArray &line, HistoryEntry *e)
{
    const QJsonDocument doc = QJsonDocument::fromJson(line);
    if (!doc.isObject()) {
        return false;
    }
    const QJsonObject o = doc.object();
    e->time = QDateTime::fromString(o.value(QStringLiteral("time")).toString(), Qt::ISODateWithMs).toLocalTime();
    e->connection = o.value(QStringLiteral("connection")).toString();
    e->database = o.value(QStringLiteral("database")).toString();
    e->sql = o.value(QStringLiteral("sql")).toString();
    e->ok = o.value(QStringLiteral("ok")).toBool(true);
    e->elapsedMs = qint64(o.value(QStringLiteral("elapsedMs")).toDouble());
    e->rows = qint64(o.value(QStringLiteral("rows")).toDouble(-1));
    e->error = o.value(QStringLiteral("error")).toString();
    return !e->sql.isEmpty();
}
} // namespace

QueryHistory::QueryHistory(QString path, qint64 maxBytes)
    : m_path(std::move(path))
    , m_maxBytes(maxBytes)
{
}

QString QueryHistory::defaultPath()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/sqlnav/history.jsonl");
}

const QString &QueryHistory::path() const
{
    return m_path;
}

bool QueryHistory::append(const HistoryEntry &entry, QString *error)
{
    QDir().mkpath(QFileInfo(m_path).absolutePath());
    QFile f(m_path);
    const bool existed = f.exists();
    if (!f.open(QIODevice::WriteOnly | QIODevice::Append)) {
        if (error) {
            *error = f.errorString();
        }
        return false;
    }
    if (!existed) {
        f.setPermissions(kOwnerOnly);
    }
    const QByteArray line = toLine(entry);
    const bool ok = f.write(line) == line.size();
    if (!ok && error) {
        *error = f.errorString();
    }
    const qint64 size = f.size();
    f.close();
    if (ok && m_maxBytes > 0 && size > m_maxBytes) {
        trim();
    }
    return ok;
}

void QueryHistory::trim()
{
    // Si tiene circa metà del limite, a partire da un inizio riga.
    QFile in(m_path);
    if (!in.open(QIODevice::ReadOnly)) {
        return;
    }
    in.seek(in.size() - m_maxBytes / 2);
    in.readLine(); // riga probabilmente tagliata
    const QByteArray rest = in.readAll();
    in.close();
    QSaveFile out(m_path);
    if (out.open(QIODevice::WriteOnly)) {
        out.write(rest);
        if (out.commit()) {
            QFile::setPermissions(m_path, kOwnerOnly);
        }
    }
}

QList<HistoryEntry> QueryHistory::load(int maxEntries) const
{
    QList<HistoryEntry> out;
    QFile f(m_path);
    if (!f.open(QIODevice::ReadOnly)) {
        return out;
    }
    const QList<QByteArray> lines = f.readAll().split('\n');
    for (auto it = lines.crbegin(); it != lines.crend() && out.size() < maxEntries; ++it) {
        HistoryEntry e;
        if (!it->trimmed().isEmpty() && fromLine(*it, &e)) {
            out.append(e);
        }
    }
    return out;
}

bool QueryHistory::clear(QString *error)
{
    if (!QFile::exists(m_path)) {
        return true;
    }
    QFile f(m_path);
    if (!f.remove()) {
        if (error) {
            *error = f.errorString();
        }
        return false;
    }
    return true;
}

} // namespace SQLNav::Core
