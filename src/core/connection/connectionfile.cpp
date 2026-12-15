// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "core/connection/connectionfile.h"

#include "core/connection/navicatfile.h"

#include <KLocalizedString>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>

namespace SQLNav::Core
{

namespace
{
const QString kFormat = QStringLiteral("sqlnav-connections");
constexpr int kVersion = 1;
/// Codifica delle password nel JSON: la stessa dei file .ncx.
const QString kPasswordEncoding = QStringLiteral("navicat12");

QJsonObject secretsToJson(const Secrets &secrets)
{
    QJsonObject json{{QStringLiteral("encoding"), kPasswordEncoding}};
    if (!secrets.password.isEmpty()) {
        json.insert(QStringLiteral("password"), Navicat::encodePassword(secrets.password));
    }
    if (!secrets.sshSecret.isEmpty()) {
        json.insert(QStringLiteral("ssh"), Navicat::encodePassword(secrets.sshSecret));
    }
    return json;
}

/// Restituisce false se una password presente non si può leggere.
bool secretsFromJson(const QJsonObject &json, Secrets *out)
{
    bool ok = true;
    const bool known = json.value(QStringLiteral("encoding")).toString() == kPasswordEncoding;
    const auto read = [&](const QString &key, QString *target) {
        const QString encoded = json.value(key).toString();
        if (encoded.isEmpty()) {
            return;
        }
        const auto password = known ? Navicat::decodePassword(encoded) : std::nullopt;
        if (password) {
            *target = *password;
        } else {
            ok = false;
        }
    };
    read(QStringLiteral("password"), &out->password);
    read(QStringLiteral("ssh"), &out->sshSecret);
    return ok;
}

QByteArray toJson(const QList<ConnectionEntry> &entries)
{
    QJsonArray list;
    for (const auto &entry : entries) {
        QJsonObject json = entry.profile.toJson();
        if (!entry.secrets.password.isEmpty() || !entry.secrets.sshSecret.isEmpty()) {
            json.insert(QStringLiteral("passwords"), secretsToJson(entry.secrets));
        }
        list.append(json);
    }
    const QJsonObject root{
        {QStringLiteral("format"), kFormat},
        {QStringLiteral("version"), kVersion},
        {QStringLiteral("connections"), list},
    };
    return QJsonDocument(root).toJson(QJsonDocument::Indented);
}

bool fromJson(const QByteArray &data, ConnectionFileContent *out, QString *error)
{
    *out = {};
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(data, &parseError);
    QString message;
    if (doc.isNull()) {
        message = parseError.errorString();
    } else if (doc.object().value(QStringLiteral("format")).toString() != kFormat) {
        message = i18n("The file is not a SQLNav connections file.");
    } else if (doc.object().value(QStringLiteral("version")).toInt() > kVersion) {
        message = i18n("This connections file was created by a newer version of SQLNav.");
    }
    if (!message.isEmpty()) {
        if (error) {
            *error = message;
        }
        return false;
    }
    const QJsonArray connections = doc.object().value(QStringLiteral("connections")).toArray();
    for (const auto &v : connections) {
        ConnectionEntry entry;
        if (!ConnectionProfile::fromJson(v.toObject(), &entry.profile)) {
            out->notes.append(i18n("%1: not imported, the data is incomplete or of an unsupported type.", v.toObject().value(QStringLiteral("name")).toString()));
            continue;
        }
        if (!secretsFromJson(v.toObject().value(QStringLiteral("passwords")).toObject(), &entry.secrets)) {
            out->notes.append(i18n("%1: the password encoding was not recognized, enter the password again.", entry.profile.name));
        }
        out->entries.append(entry);
    }
    return true;
}
} // namespace

bool parseConnections(const QByteArray &data, ConnectionFileContent *out, QString *error)
{
    // UTF-16 compare solo nei file XML; il BOM UTF-8 non è accettato da QJsonDocument.
    const bool utf16 = data.startsWith("\xFF\xFE") || data.startsWith("\xFE\xFF");
    const QByteArray content = data.startsWith("\xEF\xBB\xBF") ? data.mid(3) : data;
    const QByteArray start = content.left(256).trimmed();
    if (utf16 || start.startsWith('<')) {
        return Navicat::parse(content, out, error);
    }
    if (start.startsWith('{')) {
        return fromJson(content, out, error);
    }
    if (error) {
        *error = i18n("The file format was not recognized: SQLNav (JSON) and Navicat (NCX) connections files are supported.");
    }
    return false;
}

bool readConnectionFile(const QString &path, ConnectionFileContent *out, QString *error)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        if (error) {
            *error = file.errorString();
        }
        return false;
    }
    return parseConnections(file.readAll(), out, error);
}

QByteArray serializeConnections(ConnectionFileFormat format, const QList<ConnectionEntry> &entries, bool passwords)
{
    QList<ConnectionEntry> list = entries;
    if (!passwords) {
        for (auto &entry : list) {
            entry.secrets = {};
        }
    }
    return format == ConnectionFileFormat::Navicat ? Navicat::serialize(list) : toJson(list);
}

bool writeConnectionFile(const QString &path, ConnectionFileFormat format, const QList<ConnectionEntry> &entries, bool passwords, QString *error)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        if (error) {
            *error = file.errorString();
        }
        return false;
    }
    // Leggibile solo dal proprietario, anche quando non contiene password.
    file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    file.write(serializeConnections(format, entries, passwords));
    if (!file.commit()) {
        if (error) {
            *error = file.errorString();
        }
        return false;
    }
    return true;
}

QString connectionFileSuffix(ConnectionFileFormat format)
{
    return format == ConnectionFileFormat::Navicat ? QStringLiteral("ncx") : QStringLiteral("json");
}

} // namespace SQLNav::Core
