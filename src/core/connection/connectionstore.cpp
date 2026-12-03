// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "core/connection/connectionstore.h"

#include <KLocalizedString>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QStandardPaths>

namespace SQLNav::Core
{

namespace
{
const QString kFormat = QStringLiteral("sqlnav-connections");
constexpr int kVersion = 1;

bool writeFile(const QString &path, const QByteArray &data, QString *error)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        if (error) {
            *error = file.errorString();
        }
        return false;
    }
    // Il file non contiene password, ma resta comunque privato.
    file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    file.write(data);
    if (!file.commit()) {
        if (error) {
            *error = file.errorString();
        }
        return false;
    }
    return true;
}
} // namespace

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
    QFile file(m_path);
    if (!file.exists()) {
        m_profiles.clear();
        Q_EMIT changed();
        return true;
    }
    if (!file.open(QIODevice::ReadOnly)) {
        if (error) {
            *error = file.errorString();
        }
        return false;
    }
    QList<ConnectionProfile> loaded;
    if (!fromJsonDocument(file.readAll(), &loaded, error)) {
        return false;
    }
    m_profiles = loaded;
    Q_EMIT changed();
    return true;
}

bool ConnectionStore::save(QString *error) const
{
    return writeFile(m_path, toJsonDocument(m_profiles), error);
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

bool ConnectionStore::exportTo(const QString &file, const QList<QUuid> &ids, QString *error) const
{
    QList<ConnectionProfile> selected;
    for (const auto &p : m_profiles) {
        if (ids.isEmpty() || ids.contains(p.id)) {
            selected.append(p);
        }
    }
    return writeFile(file, toJsonDocument(selected), error);
}

int ConnectionStore::importFrom(const QString &file, QString *error)
{
    QFile in(file);
    if (!in.open(QIODevice::ReadOnly)) {
        if (error) {
            *error = in.errorString();
        }
        return -1;
    }
    QList<ConnectionProfile> imported;
    if (!fromJsonDocument(in.readAll(), &imported, error)) {
        return -1;
    }
    for (auto p : imported) {
        if (find(p.id)) {
            p.id = QUuid::createUuid();
        }
        m_profiles.append(p);
    }
    if (!save(error)) {
        return -1;
    }
    Q_EMIT changed();
    return int(imported.size());
}

QByteArray ConnectionStore::toJsonDocument(const QList<ConnectionProfile> &profiles)
{
    QJsonArray list;
    for (const auto &p : profiles) {
        list.append(p.toJson());
    }
    const QJsonObject root{
        {QStringLiteral("format"), kFormat},
        {QStringLiteral("version"), kVersion},
        {QStringLiteral("connections"), list},
    };
    return QJsonDocument(root).toJson(QJsonDocument::Indented);
}

bool ConnectionStore::fromJsonDocument(const QByteArray &data, QList<ConnectionProfile> *out, QString *error)
{
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(data, &parseError);
    if (doc.isNull() || !doc.isObject()) {
        if (error) {
            *error = parseError.errorString();
        }
        return false;
    }
    const QJsonObject root = doc.object();
    if (root.value(QStringLiteral("format")).toString() != kFormat) {
        if (error) {
            *error = i18n("The file is not a SQLNav connections file.");
        }
        return false;
    }
    if (root.value(QStringLiteral("version")).toInt() > kVersion) {
        if (error) {
            *error = i18n("This connections file was created by a newer version of SQLNav.");
        }
        return false;
    }
    out->clear();
    for (const auto &v : root.value(QStringLiteral("connections")).toArray()) {
        ConnectionProfile p;
        if (ConnectionProfile::fromJson(v.toObject(), &p)) {
            out->append(p);
        }
    }
    return true;
}

} // namespace SQLNav::Core
