// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "core/update/release.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

namespace SQLNav::Core
{

std::optional<ReleaseAsset> Release::package(const QString &name) const
{
    for (const ReleaseAsset &asset : assets) {
        if (asset.name == name && asset.url.isValid() && asset.size > 0 && !asset.sha256.isEmpty()) {
            return asset;
        }
    }
    return std::nullopt;
}

QVersionNumber parseVersion(const QString &text)
{
    const QString number = text.startsWith(QLatin1Char('v')) ? text.mid(1) : text;
    qsizetype end = 0;
    const QVersionNumber version = QVersionNumber::fromString(number, &end);
    return end == number.size() ? version : QVersionNumber();
}

std::optional<Release> parseRelease(const QByteArray &json)
{
    const QJsonObject root = QJsonDocument::fromJson(json).object();
    Release release;
    release.version = parseVersion(root.value(QLatin1String("tag_name")).toString());
    release.page = QUrl(root.value(QLatin1String("html_url")).toString(), QUrl::StrictMode);
    if (release.version.isNull() || !release.page.isValid()) {
        return std::nullopt;
    }
    const QJsonArray assets = root.value(QLatin1String("assets")).toArray();
    for (const QJsonValue &value : assets) {
        const QJsonObject object = value.toObject();
        ReleaseAsset asset;
        asset.name = object.value(QLatin1String("name")).toString();
        asset.url = QUrl(object.value(QLatin1String("browser_download_url")).toString(), QUrl::StrictMode);
        asset.size = object.value(QLatin1String("size")).toInteger();
        const QString digest = object.value(QLatin1String("digest")).toString();
        const QLatin1String prefix("sha256:");
        if (digest.startsWith(prefix)) {
            const QByteArray hash = QByteArray::fromHex(digest.mid(prefix.size()).toLatin1());
            if (hash.size() == 32) {
                asset.sha256 = hash;
            }
        }
        release.assets.append(asset);
    }
    return release;
}

} // namespace SQLNav::Core
