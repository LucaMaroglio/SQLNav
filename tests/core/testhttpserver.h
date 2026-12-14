// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "core/update/updateinstaller.h"

#include <QCryptographicHash>
#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTcpServer>
#include <QTcpSocket>

/// Server HTTP minimo che fa le veci di GitHub.
class TestHttpServer : public QTcpServer
{
public:
    QHash<QString, QByteArray> files; // percorso -> contenuto; gli altri rispondono 404
    bool stall = false; // invia solo metà del pacchetto e poi tace

    TestHttpServer()
    {
        listen(QHostAddress::LocalHost);
        connect(this, &QTcpServer::newConnection, this, [this] {
            QTcpSocket *socket = nextPendingConnection();
            connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            connect(socket, &QTcpSocket::readyRead, this, [this, socket] {
                const QByteArray request = socket->readAll();
                const QString path = QString::fromLatin1(request.split(' ').value(1));
                const bool found = files.contains(path);
                const QByteArray body = files.value(path);
                socket->write(QByteArrayLiteral("HTTP/1.1 ") + (found ? "200 OK" : "404 Not Found") + "\r\nConnection: close\r\nContent-Length: "
                              + QByteArray::number(body.size()) + "\r\n\r\n");
                if (stall && path != QLatin1String("/latest")) {
                    socket->write(body.left(body.size() / 2));
                    return;
                }
                socket->write(body);
                socket->disconnectFromHost();
            });
        });
    }

    QUrl url(const QString &path) const
    {
        return QUrl(QStringLiteral("http://127.0.0.1:%1%2").arg(serverPort()).arg(path));
    }

    /// Pubblica un rilascio con il pacchetto "package-<versione>".
    void publish(const QString &version, const QByteArray &package)
    {
        const QString name = QStringLiteral("package-") + version;
        files.insert(QLatin1Char('/') + name, package);
        const QJsonObject asset{
            {QStringLiteral("name"), name},
            {QStringLiteral("size"), package.size()},
            {QStringLiteral("digest"), QString(QStringLiteral("sha256:") + QString::fromLatin1(QCryptographicHash::hash(package, QCryptographicHash::Sha256).toHex()))},
            {QStringLiteral("browser_download_url"), url(QLatin1Char('/') + name).toString()},
        };
        const QJsonObject release{
            {QStringLiteral("tag_name"), QString(QStringLiteral("v") + version)},
            {QStringLiteral("html_url"), url(QStringLiteral("/page")).toString()},
            {QStringLiteral("assets"), QJsonArray{asset}},
        };
        files.insert(QStringLiteral("/latest"), QJsonDocument(release).toJson());
    }
};

/// Installatore finto: registra le chiamate.
class TestInstaller : public SQLNav::Core::UpdateInstaller
{
public:
    struct Log {
        bool supported = true;
        bool fail = false;
        QByteArray package;
        int finished = 0;
        bool restart = false;
    };

    explicit TestInstaller(Log *log)
        : m_log(log)
    {
    }
    QString packageName(const QString &version) const override
    {
        return QStringLiteral("package-") + version;
    }
    bool canInstall() const override
    {
        return m_log->supported;
    }
    bool prepare(const QString &package, const QString &, const std::atomic_bool &, QString *error) override
    {
        QFile file(package);
        if (file.open(QIODevice::ReadOnly)) {
            m_log->package = file.readAll();
        }
        *error = QStringLiteral("installazione fallita");
        return !m_log->fail;
    }
    bool finish(bool restart, QString *) override
    {
        ++m_log->finished;
        m_log->restart = restart;
        return true;
    }

private:
    Log *m_log;
};
