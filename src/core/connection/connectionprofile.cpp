// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "core/connection/connectionprofile.h"

#include <QJsonArray>

namespace SQLNav::Core
{

namespace
{
QString sslModeId(SslMode m)
{
    switch (m) {
    case SslMode::Disabled:
        return QStringLiteral("disabled");
    case SslMode::Preferred:
        return QStringLiteral("preferred");
    case SslMode::Required:
        return QStringLiteral("required");
    case SslMode::VerifyCa:
        return QStringLiteral("verify-ca");
    case SslMode::VerifyFull:
        return QStringLiteral("verify-full");
    }
    return {};
}

SslMode sslModeFromId(const QString &id)
{
    for (SslMode m : {SslMode::Disabled, SslMode::Preferred, SslMode::Required, SslMode::VerifyCa, SslMode::VerifyFull}) {
        if (sslModeId(m) == id) {
            return m;
        }
    }
    return SslMode::Preferred;
}

QString sshAuthId(SshAuth a)
{
    switch (a) {
    case SshAuth::Password:
        return QStringLiteral("password");
    case SshAuth::PublicKey:
        return QStringLiteral("publickey");
    case SshAuth::Agent:
        return QStringLiteral("agent");
    }
    return {};
}

SshAuth sshAuthFromId(const QString &id)
{
    if (id == QLatin1String("publickey")) {
        return SshAuth::PublicKey;
    }
    if (id == QLatin1String("agent")) {
        return SshAuth::Agent;
    }
    return SshAuth::Password;
}
} // namespace

QString environmentId(Environment env)
{
    switch (env) {
    case Environment::None:
        return QStringLiteral("none");
    case Environment::Development:
        return QStringLiteral("development");
    case Environment::Test:
        return QStringLiteral("test");
    case Environment::Production:
        return QStringLiteral("production");
    }
    return {};
}

Environment environmentFromId(const QString &id)
{
    for (Environment e : {Environment::None, Environment::Development, Environment::Test, Environment::Production}) {
        if (environmentId(e) == id) {
            return e;
        }
    }
    return Environment::None;
}

int ConnectionProfile::effectivePort() const
{
    return port > 0 ? port : defaultPort(engine);
}

QJsonObject ConnectionProfile::toJson() const
{
    QJsonObject ssl{
        {QStringLiteral("mode"), sslModeId(this->ssl.mode)},
        {QStringLiteral("caFile"), this->ssl.caFile},
        {QStringLiteral("certFile"), this->ssl.certFile},
        {QStringLiteral("keyFile"), this->ssl.keyFile},
        {QStringLiteral("cipher"), this->ssl.cipher},
    };
    QJsonObject ssh{
        {QStringLiteral("enabled"), this->ssh.enabled},
        {QStringLiteral("host"), this->ssh.host},
        {QStringLiteral("port"), this->ssh.port},
        {QStringLiteral("user"), this->ssh.user},
        {QStringLiteral("auth"), sshAuthId(this->ssh.auth)},
        {QStringLiteral("keyFile"), this->ssh.keyFile},
        {QStringLiteral("savePassword"), this->ssh.savePassword},
        {QStringLiteral("compression"), this->ssh.compression},
    };
    return QJsonObject{
        {QStringLiteral("id"), id.toString(QUuid::WithoutBraces)},
        {QStringLiteral("name"), name},
        {QStringLiteral("group"), group},
        {QStringLiteral("engine"), engineId(engine)},
        {QStringLiteral("environment"), environmentId(environment)},
        {QStringLiteral("host"), host},
        {QStringLiteral("port"), port},
        {QStringLiteral("user"), user},
        {QStringLiteral("savePassword"), savePassword},
        {QStringLiteral("initialDatabase"), initialDatabase},
        {QStringLiteral("sqliteFile"), sqliteFile},
        {QStringLiteral("autoConnect"), autoConnect},
        {QStringLiteral("connectTimeout"), connectTimeoutSeconds},
        {QStringLiteral("keepAlive"), keepAliveSeconds},
        {QStringLiteral("compression"), compression},
        {QStringLiteral("socketPath"), socketPath},
        {QStringLiteral("charset"), charset},
        {QStringLiteral("customDatabaseList"), customDatabaseList},
        {QStringLiteral("databases"), QJsonArray::fromStringList(databases)},
        {QStringLiteral("ssl"), ssl},
        {QStringLiteral("ssh"), ssh},
    };
}

bool ConnectionProfile::fromJson(const QJsonObject &json, ConnectionProfile *out)
{
    const QUuid id = QUuid::fromString(json.value(QStringLiteral("id")).toString());
    const auto engine = engineFromId(json.value(QStringLiteral("engine")).toString());
    const QString name = json.value(QStringLiteral("name")).toString();
    if (id.isNull() || !engine || name.isEmpty()) {
        return false;
    }

    ConnectionProfile p; // valori predefiniti per i campi mancanti
    p.id = id;
    p.name = name;
    p.engine = *engine;
    p.group = json.value(QStringLiteral("group")).toString();
    p.environment = environmentFromId(json.value(QStringLiteral("environment")).toString());
    p.host = json.value(QStringLiteral("host")).toString(p.host);
    p.port = json.value(QStringLiteral("port")).toInt(p.port);
    p.user = json.value(QStringLiteral("user")).toString();
    p.savePassword = json.value(QStringLiteral("savePassword")).toBool(p.savePassword);
    p.initialDatabase = json.value(QStringLiteral("initialDatabase")).toString();
    p.sqliteFile = json.value(QStringLiteral("sqliteFile")).toString();
    p.autoConnect = json.value(QStringLiteral("autoConnect")).toBool(p.autoConnect);
    p.connectTimeoutSeconds = json.value(QStringLiteral("connectTimeout")).toInt(p.connectTimeoutSeconds);
    p.keepAliveSeconds = json.value(QStringLiteral("keepAlive")).toInt(p.keepAliveSeconds);
    p.compression = json.value(QStringLiteral("compression")).toBool(p.compression);
    p.socketPath = json.value(QStringLiteral("socketPath")).toString();
    p.charset = json.value(QStringLiteral("charset")).toString(p.charset);
    p.customDatabaseList = json.value(QStringLiteral("customDatabaseList")).toBool(false);
    for (const auto &v : json.value(QStringLiteral("databases")).toArray()) {
        p.databases.append(v.toString());
    }

    const QJsonObject ssl = json.value(QStringLiteral("ssl")).toObject();
    p.ssl.mode = sslModeFromId(ssl.value(QStringLiteral("mode")).toString(sslModeId(p.ssl.mode)));
    p.ssl.caFile = ssl.value(QStringLiteral("caFile")).toString();
    p.ssl.certFile = ssl.value(QStringLiteral("certFile")).toString();
    p.ssl.keyFile = ssl.value(QStringLiteral("keyFile")).toString();
    p.ssl.cipher = ssl.value(QStringLiteral("cipher")).toString();

    const QJsonObject ssh = json.value(QStringLiteral("ssh")).toObject();
    p.ssh.enabled = ssh.value(QStringLiteral("enabled")).toBool(false);
    p.ssh.host = ssh.value(QStringLiteral("host")).toString();
    p.ssh.port = ssh.value(QStringLiteral("port")).toInt(22);
    p.ssh.user = ssh.value(QStringLiteral("user")).toString();
    p.ssh.auth = sshAuthFromId(ssh.value(QStringLiteral("auth")).toString());
    p.ssh.keyFile = ssh.value(QStringLiteral("keyFile")).toString();
    p.ssh.savePassword = ssh.value(QStringLiteral("savePassword")).toBool(true);
    p.ssh.compression = ssh.value(QStringLiteral("compression")).toBool(false);

    *out = p;
    return true;
}

QString secretKeyPassword(const QUuid &id)
{
    return id.toString(QUuid::WithoutBraces) + QStringLiteral("/password");
}

QString secretKeySsh(const QUuid &id)
{
    return id.toString(QUuid::WithoutBraces) + QStringLiteral("/ssh");
}

} // namespace SQLNav::Core
