// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "core/driver/engine.h"

#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QUuid>

namespace SQLNav::Core
{

/// Modalità TLS, con la semantica di libpq (sslmode).
enum class SslMode {
    Disabled,   // mai TLS
    Preferred,  // TLS se il server lo supporta, senza verifica del certificato
    Required,   // TLS obbligatorio, senza verifica del certificato
    VerifyCa,   // TLS + certificato firmato dalla CA indicata
    VerifyFull, // come VerifyCa + nome host nel certificato
};

enum class SshAuth {
    Password,
    PublicKey,
    Agent,
};

/// Etichetta di ambiente: serve a distinguere a colpo d'occhio i server reali.
enum class Environment {
    None,
    Development,
    Test,
    Production,
};

struct SslSettings {
    SslMode mode = SslMode::Preferred;
    QString caFile;
    QString certFile;
    QString keyFile;
    QString cipher;

    bool operator==(const SslSettings &) const = default;
};

struct SshSettings {
    bool enabled = false;
    QString host;
    int port = 22;
    QString user;
    SshAuth auth = SshAuth::Password;
    QString keyFile;          // per SshAuth::PublicKey
    bool savePassword = true; // password o passphrase nel portachiavi
    bool compression = false;

    bool operator==(const SshSettings &) const = default;
};

/// Profilo di connessione salvato. Non contiene password: quelle stanno nel
/// portachiavi (vedi SecretStore), indicizzate per id.
struct ConnectionProfile {
    QUuid id = QUuid::createUuid();
    QString name;
    QString group; // gruppo nel navigatore (vuoto = nessuno)
    Engine engine = Engine::MySQL;
    Environment environment = Environment::None;

    // Generale
    QString host = QStringLiteral("localhost");
    int port = 0; // 0 = porta predefinita del motore
    QString user;
    bool savePassword = true;
    QString initialDatabase; // PostgreSQL: database a cui collegarsi; MySQL: schema predefinito
    QString sqliteFile;

    // Avanzate
    bool autoConnect = false;
    int connectTimeoutSeconds = 10;
    int keepAliveSeconds = 240; // 0 = disattivato
    bool compression = false;
    QString socketPath; // MySQL/MariaDB: socket Unix al posto di host/porta
    QString charset = QStringLiteral("utf8mb4");

    // Database
    bool customDatabaseList = false;
    QStringList databases;

    SslSettings ssl;
    SshSettings ssh;

    int effectivePort() const;

    QJsonObject toJson() const;
    /// Legge un profilo da JSON; i campi mancanti restano ai valori predefiniti.
    /// Restituisce false se mancano id, nome o motore validi.
    static bool fromJson(const QJsonObject &json, ConnectionProfile *out);

    bool operator==(const ConnectionProfile &) const = default;
};

/// Segreti necessari per aprire una connessione (letti dal portachiavi o chiesti all'utente).
struct Secrets {
    QString password;
    QString sshSecret; // password SSH o passphrase della chiave
};

/// Chiavi per il portachiavi.
QString secretKeyPassword(const QUuid &id);
QString secretKeySsh(const QUuid &id);

QString environmentId(Environment env);
Environment environmentFromId(const QString &id);

} // namespace SQLNav::Core
