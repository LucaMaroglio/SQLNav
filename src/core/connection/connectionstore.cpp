// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "core/connection/connectionstore.h"

#include <QFile>
#include <QStandardPaths>

namespace SQLNav::Core
{

ConnectionStore::ConnectionStore(QObject *parent)
    : QObject(parent)
    , m_path(defaultPath())
{
}

QString ConnectionStore::defaultPath()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation) + QStringLiteral("/connections.json");
}

void ConnectionStore::setPath(const QString &path)
{
    m_path = path;
}

QString ConnectionStore::path() const
{
    return m_path;
}

bool ConnectionStore::load(QString *error)
{
    if (!QFile::exists(m_path)) {
        m_profiles.clear();
        Q_EMIT changed();
        return true;
    }
    ConnectionFileContent content;
    if (!readConnectionFile(m_path, &content, error)) {
        return false;
    }
    m_profiles.clear();
    for (const auto &entry : std::as_const(content.entries)) {
        m_profiles.append(entry.profile);
    }
    Q_EMIT changed();
    return true;
}

bool ConnectionStore::save(QString *error) const
{
    QList<ConnectionEntry> entries;
    for (const auto &p : m_profiles) {
        entries.append({p, {}});
    }
    return writeConnectionFile(m_path, ConnectionFileFormat::SQLNav, entries, false, error);
}

const QList<ConnectionProfile> &ConnectionStore::profiles() const
{
    return m_profiles;
}

const ConnectionProfile *ConnectionStore::find(const QUuid &id) const
{
    for (const auto &p : m_profiles) {
        if (p.id == id) {
            return &p;
        }
    }
    return nullptr;
}

bool ConnectionStore::upsert(const ConnectionProfile &profile, QString *error)
{
    bool replaced = false;
    for (auto &p : m_profiles) {
        if (p.id == profile.id) {
            p = profile;
            replaced = true;
            break;
        }
    }
    if (!replaced) {
        m_profiles.append(profile);
    }
    const bool ok = save(error);
    Q_EMIT changed();
    return ok;
}

bool ConnectionStore::remove(const QUuid &id, QString *error)
{
    const auto removed = m_profiles.removeIf([&id](const ConnectionProfile &p) {
        return p.id == id;
    });
    if (removed == 0) {
        return true;
    }
    const bool ok = save(error);
    Q_EMIT changed();
    return ok;
}

bool ConnectionStore::append(QList<ConnectionEntry> *entries, QString *error)
{
    const QList<ConnectionProfile> previous = m_profiles;
    for (auto &entry : *entries) {
        if (find(entry.profile.id)) {
            entry.profile.id = QUuid::createUuid();
        }
        m_profiles.append(entry.profile);
    }
    if (!save(error)) {
        m_profiles = previous;
        return false;
    }
    Q_EMIT changed();
    return true;
}

} // namespace SQLNav::Core
