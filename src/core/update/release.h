// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QByteArray>
#include <QList>
#include <QString>
#include <QUrl>
#include <QVersionNumber>

#include <optional>

namespace SQLNav::Core
{

/// File allegato a un rilascio su GitHub.
struct ReleaseAsset {
    QString name;
    QUrl url;
    qint64 size = 0;
    QByteArray sha256; // binario; vuoto se GitHub non lo indica
};

/// Rilascio pubblicato su GitHub.
struct Release {
    QVersionNumber version;
    QUrl page;
    QList<ReleaseAsset> assets;

    /// Pacchetto con questo nome, se è completo (indirizzo, dimensione e SHA-256).
    std::optional<ReleaseAsset> package(const QString &name) const;
};

/// Versione da un testo come "0.2.2" o "v0.2.2"; nulla se contiene altro.
QVersionNumber parseVersion(const QString &text);

/// Legge la risposta di GitHub a "releases/latest"; nullopt se non è valida.
std::optional<Release> parseRelease(const QByteArray &json);

} // namespace SQLNav::Core
