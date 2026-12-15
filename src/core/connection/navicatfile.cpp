// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "core/connection/navicatfile.h"

#include <KLocalizedString>

#include <QStringDecoder>
#include <QXmlStreamReader>
#include <QXmlStreamWriter>

#include <openssl/evp.h>

#include <memory>

namespace SQLNav::Core::Navicat
{

namespace
{
constexpr int kBlock = 16;
const unsigned char kKey[kBlock + 1] = "libcckeylibcckey";
const unsigned char kIv[kBlock + 1] = "libcciv libcciv ";

std::optional<QByteArray> aes(const QByteArray &input, bool encrypt)
{
    const std::unique_ptr<EVP_CIPHER_CTX, decltype(&EVP_CIPHER_CTX_free)> ctx(EVP_CIPHER_CTX_new(), &EVP_CIPHER_CTX_free);
    QByteArray output(input.size() + kBlock, '\0');
    auto *out = reinterpret_cast<unsigned char *>(output.data());
    int length = 0;
    int tail = 0;
    if (!ctx || EVP_CipherInit_ex(ctx.get(), EVP_aes_128_cbc(), nullptr, kKey, kIv, encrypt ? 1 : 0) != 1
        || EVP_CipherUpdate(ctx.get(), out, &length, reinterpret_cast<const unsigned char *>(input.constData()), int(input.size())) != 1
        || EVP_CipherFinal_ex(ctx.get(), out + length, &tail) != 1) {
        return std::nullopt;
    }
    output.truncate(length + tail);
    return output;
}

std::optional<Engine> engineFromType(const QString &type)
{
    if (type == QLatin1String("MYSQL")) {
        return Engine::MySQL;
    }
    if (type == QLatin1String("MARIADB")) {
        return Engine::MariaDB;
    }
    if (type == QLatin1String("POSTGRESQL")) {
        return Engine::PostgreSQL;
    }
    if (type == QLatin1String("SQLITE")) {
        return Engine::SQLite;
    }
    return std::nullopt;
}

QString typeFromEngine(Engine engine)
{
    switch (engine) {
    case Engine::MySQL:
        return QStringLiteral("MYSQL");
    case Engine::MariaDB:
        return QStringLiteral("MARIADB");
    case Engine::PostgreSQL:
        return QStringLiteral("POSTGRESQL");
    case Engine::SQLite:
        return QStringLiteral("SQLITE");
    }
    return {};
}

/// Nome leggibile dei tipi che SQLNav non gestisce.
QString unsupportedTypeName(const QString &type)
{
    if (type == QLatin1String("SQLSERVER")) {
        return QStringLiteral("SQL Server");
    }
    if (type == QLatin1String("ORACLE")) {
        return QStringLiteral("Oracle");
    }
    if (type == QLatin1String("MONGODB")) {
        return QStringLiteral("MongoDB");
    }
    return type.isEmpty() ? i18nc("unknown database type", "unknown") : type;
}

QString sslModeText(SslMode mode)
{
    switch (mode) {
    case SslMode::VerifyCa:
        return QStringLiteral("VERIFY_CA");
    case SslMode::VerifyFull:
        return QStringLiteral("VERIFY_FULL");
    case SslMode::Disabled:
    case SslMode::Preferred:
    case SslMode::Required:
        break;
    }
    return QStringLiteral("REQUIRE");
}

QString boolText(bool value)
{
    return value ? QStringLiteral("true") : QStringLiteral("false");
}

/// Lettura degli attributi di un elemento Connection.
class Attributes
{
public:
    explicit Attributes(const QXmlStreamAttributes &attributes)
        : m_attributes(attributes)
    {
    }
    QString text(const char *name) const
    {
        return m_attributes.value(QLatin1String(name)).toString();
    }
    bool flag(const char *name) const
    {
        return m_attributes.value(QLatin1String(name)).compare(QLatin1String("true"), Qt::CaseInsensitive) == 0;
    }
    int number(const char *name, int min, int max, int fallback) const
    {
        bool ok = false;
        const int value = m_attributes.value(QLatin1String(name)).toInt(&ok);
        return ok && value >= min && value <= max ? value : fallback;
    }

private:
    const QXmlStreamAttributes m_attributes;
};

void readConnection(const Attributes &a, ConnectionFileContent *out)
{
    const QString name = a.text("ConnectionName").trimmed();
    const QString type = a.text("ConnType").toUpper();
    const auto engine = engineFromType(type);
    if (!engine) {
        out->notes.append(i18n("%1: not imported, %2 databases are not supported.", name, unsupportedTypeName(type)));
        return;
    }
    if (name.isEmpty()) {
        out->notes.append(i18n("A connection without a name was not imported."));
        return;
    }

    ConnectionEntry entry;
    ConnectionProfile &p = entry.profile;
    p.name = name;
    p.engine = *engine;
    p.autoConnect = a.flag("AutoConnect");
    if (p.engine == Engine::SQLite) {
        // Host, password e tunnel compaiono anche qui, ma non hanno significato.
        p.sqliteFile = a.text("DatabaseFileName");
        if (a.flag("SQLiteEncrypt")) {
            out->notes.append(i18n("%1: encrypted SQLite files are not supported.", name));
        }
        out->entries.append(entry);
        return;
    }

    // Segreto presente e riconosciuto: altrimenti si chiede all'apertura.
    const auto readSecret = [&](const char *attribute, QString *target) {
        const QString encoded = a.text(attribute);
        if (encoded.isEmpty()) {
            return false;
        }
        const auto password = decodePassword(encoded);
        if (!password) {
            out->notes.append(i18n("%1: the password encoding was not recognized, enter the password again.", name));
            return false;
        }
        *target = *password;
        return true;
    };

    p.host = a.text("Host");
    p.port = a.number("Port", 1, 65535, 0);
    if (p.port == defaultPort(p.engine)) {
        p.port = 0;
    }
    p.user = a.text("UserName");
    p.savePassword = a.flag("SavePassword") && readSecret("Password", &entry.secrets.password);
    p.initialDatabase = a.text("Database");
    p.keepAliveSeconds = a.flag("Keepalive") ? a.number("KeepaliveInterval", 1, 3600, p.keepAliveSeconds) : 0;
    p.compression = a.flag("Compression");
    if (a.flag("NamedPipe")) {
        p.socketPath = a.text("NamedPipeSocket");
    }

    // Senza SSL in Navicat resta la modalità predefinita di SQLNav (TLS se disponibile).
    if (a.flag("SSL")) {
        const QString mode = a.text("SSL_PGSSLMode").toUpper().replace(QLatin1Char('-'), QLatin1Char('_'));
        p.ssl.mode = SslMode::Required;
        if (mode == sslModeText(SslMode::VerifyFull)) {
            p.ssl.mode = SslMode::VerifyFull;
        } else if (mode == sslModeText(SslMode::VerifyCa)) {
            p.ssl.mode = SslMode::VerifyCa;
        }
        if (a.flag("SSL_Authen")) {
            p.ssl.caFile = a.text("SSL_CACert");
            p.ssl.certFile = a.text("SSL_ClientCert");
            p.ssl.keyFile = a.text("SSL_ClientKey");
            p.ssl.cipher = a.text("SSL_Clpher"); // scritto così da Navicat
            if (p.ssl.mode == SslMode::Required && !p.ssl.caFile.isEmpty()) {
                p.ssl.mode = SslMode::VerifyCa; // una CA indicata va verificata
            }
        }
    }

    p.ssh.enabled = a.flag("SSH");
    p.ssh.host = a.text("SSH_Host");
    p.ssh.port = a.number("SSH_Port", 1, 65535, 22);
    p.ssh.user = a.text("SSH_UserName");
    p.ssh.compression = a.flag("SSH_Compress");
    p.ssh.keyFile = a.text("SSH_PrivateKey");
    if (a.text("SSH_AuthenMethod").contains(QLatin1String("KEY"), Qt::CaseInsensitive)) {
        // Chiave pubblica senza file: così serialize() scrive l'agente SSH.
        p.ssh.auth = p.ssh.keyFile.isEmpty() ? SshAuth::Agent : SshAuth::PublicKey;
    }
    if (p.ssh.enabled && p.ssh.auth == SshAuth::PublicKey) {
        p.ssh.savePassword = a.flag("SSH_SavePassphrase") && readSecret("SSH_Passphrase", &entry.secrets.sshSecret);
    } else if (p.ssh.enabled && p.ssh.auth == SshAuth::Password) {
        p.ssh.savePassword = a.flag("SSH_SavePassword") && readSecret("SSH_Password", &entry.secrets.sshSecret);
    }

    if (a.flag("HTTP")) {
        out->notes.append(i18n("%1: the HTTP tunnel is not supported, the connection will be direct.", name));
    }
    out->entries.append(entry);
}
} // namespace

QString encodePassword(const QString &password)
{
    const auto data = aes(password.toUtf8(), true);
    return data ? QString::fromLatin1(data->toHex().toUpper()) : QString();
}

std::optional<QString> decodePassword(const QString &encoded)
{
    const QByteArray hex = encoded.toLatin1();
    const QByteArray data = QByteArray::fromHex(hex);
    // fromHex() scarta i caratteri non validi: il confronto li fa emergere.
    if (data.isEmpty() || data.size() % kBlock != 0 || data.toHex() != hex.toLower()) {
        return std::nullopt;
    }
    const auto plain = aes(data, false);
    if (!plain) {
        return std::nullopt;
    }
    QStringDecoder utf8(QStringDecoder::Utf8);
    const QString password = utf8(*plain);
    return utf8.hasError() ? std::nullopt : std::optional<QString>(password);
}

bool parse(const QByteArray &data, ConnectionFileContent *out, QString *error)
{
    *out = {};
    out->format = ConnectionFileFormat::Navicat;
    QXmlStreamReader xml(data);
    if (xml.readNextStartElement() && xml.name() != QLatin1String("Connections")) {
        if (error) {
            *error = i18n("The file is not a Navicat connections file.");
        }
        return false;
    }
    while (!xml.atEnd()) {
        if (xml.readNext() == QXmlStreamReader::StartElement && xml.name() == QLatin1String("Connection")) {
            readConnection(Attributes(xml.attributes()), out);
        }
    }
    if (xml.hasError()) {
        if (error) {
            *error = i18n("The file is damaged: %1 (line %2)", xml.errorString(), QString::number(xml.lineNumber()));
        }
        return false;
    }
    return true;
}

QByteArray serialize(const QList<ConnectionEntry> &entries)
{
    QByteArray data;
    QXmlStreamWriter xml(&data);
    xml.setAutoFormatting(true);
    xml.setAutoFormattingIndent(-1); // una tabulazione, come Navicat
    xml.writeStartDocument();
    xml.writeStartElement(QStringLiteral("Connections"));
    xml.writeAttribute(QStringLiteral("Ver"), QStringLiteral("1.4"));

    // Stessi attributi e stesso ordine di Navicat, anche per le funzioni che SQLNav non ha.
    const auto put = [&xml](const char *name, const QString &value = QString()) {
        xml.writeAttribute(QLatin1String(name), value);
    };
    const auto flag = [&put](const char *name, bool value) {
        put(name, boolText(value));
    };
    for (const ConnectionEntry &entry : entries) {
        const ConnectionProfile &p = entry.profile;
        const bool network = isNetworkEngine(p.engine);
        const bool mysql = isMySqlFamily(p.engine);
        const QString password = network && !entry.secrets.password.isEmpty() ? encodePassword(entry.secrets.password) : QString();
        const bool ssl = network && p.ssl.mode != SslMode::Disabled && p.ssl.mode != SslMode::Preferred;
        const bool sslFiles = ssl && !(p.ssl.caFile.isEmpty() && p.ssl.certFile.isEmpty() && p.ssl.keyFile.isEmpty() && p.ssl.cipher.isEmpty());
        const bool ssh = network && p.ssh.enabled;
        const bool sshKey = p.ssh.auth != SshAuth::Password;
        const QString sshSecret = ssh && p.ssh.auth != SshAuth::Agent && !entry.secrets.sshSecret.isEmpty() ? encodePassword(entry.secrets.sshSecret) : QString();
        const QString sshPassword = sshKey ? QString() : sshSecret;
        const QString sshPassphrase = sshKey ? sshSecret : QString();

        xml.writeEmptyElement(QStringLiteral("Connection"));
        put("ConnectionName", p.name);
        put("ProjectUUID");
        put("ConnType", typeFromEngine(p.engine));
        put("OraConnType");
        put("ServiceProvider", QStringLiteral("Default"));
        put("Host", network ? p.host : QString());
        put("Port", network ? QString::number(p.effectivePort()) : QString());
        put("Database", network ? p.initialDatabase : QString());
        put("OraServiceNameType");
        put("TNS");
        put("MSSQLAuthenMode");
        put("MSSQLAuthenWindowsDomain");
        put("DatabaseFileName", network ? QString() : p.sqliteFile);
        put("UserName", network ? p.user : QString());
        put("Password", password);
        flag("SavePassword", !password.isEmpty());
        put("SettingsSavePath"); // percorso locale dell'installazione di Navicat
        if (network) {
            put("SessionLimit", QStringLiteral("0"));
        }
        // Codepage: 0 = automatica (MySQL usa il proprio set di caratteri), 65001 = UTF-8.
        put("Encoding", mysql ? QStringLiteral("0") : (network ? QStringLiteral("65001") : QString()));
        flag("Keepalive", network && p.keepAliveSeconds > 0);
        put("KeepaliveInterval", network ? QString::number(p.keepAliveSeconds > 0 ? p.keepAliveSeconds : 240) : QString());
        flag("MySQLCharacterSet", mysql);
        flag("Compression", mysql && p.compression);
        flag("AutoConnect", p.autoConnect);
        flag("NamedPipe", mysql && !p.socketPath.isEmpty());
        put("NamedPipeSocket", mysql ? p.socketPath : QString());
        put("OraRole");
        flag("OraOSAuthen", false);
        flag("SQLiteEncrypt", false);
        put("SQLiteEncryptPassword");
        flag("SQLiteSaveEncryptPassword", false);
        flag("UseAdvanced", false);
        flag("SSL", ssl);
        flag("SSL_Authen", sslFiles);
        put("SSL_PGSSLMode", sslModeText(p.ssl.mode));
        put("SSL_ClientKey", sslFiles ? p.ssl.keyFile : QString());
        put("SSL_ClientCert", sslFiles ? p.ssl.certFile : QString());
        put("SSL_CACert", sslFiles ? p.ssl.caFile : QString());
        put("SSL_Clpher", sslFiles ? p.ssl.cipher : QString());
        put("SSL_PGSSLCRL");
        flag("SSL_WeakCertValidation", false);
        flag("SSL_AllowInvalidHostName", false);
        put("SSL_PEMClientKeyPassword");
        flag("SSH", ssh);
        put("SSH_Host", ssh ? p.ssh.host : QString());
        put("SSH_Port", QString::number(ssh ? p.ssh.port : 22));
        put("SSH_UserName", ssh ? p.ssh.user : QString());
        put("SSH_AuthenMethod", ssh && sshKey ? QStringLiteral("PUBLICKEY") : QStringLiteral("PASSWORD"));
        put("SSH_Password", sshPassword);
        flag("SSH_SavePassword", !sshPassword.isEmpty());
        put("SSH_PrivateKey", ssh && p.ssh.auth == SshAuth::PublicKey ? p.ssh.keyFile : QString());
        put("SSH_Passphrase", sshPassphrase);
        flag("SSH_SavePassphrase", !sshPassphrase.isEmpty());
        flag("SSH_Compress", ssh && p.ssh.compression);
        flag("HTTP", false);
        for (const char *name : {"HTTP_URL",
                                 "HTTP_PA",
                                 "HTTP_PA_UserName",
                                 "HTTP_PA_Password",
                                 "HTTP_PA_SavePassword",
                                 "HTTP_EQ",
                                 "HTTP_CA",
                                 "HTTP_CA_ClientKey",
                                 "HTTP_CA_ClientCert",
                                 "HTTP_CA_CACert",
                                 "HTTP_CA_Passphrase",
                                 "HTTP_Proxy",
                                 "HTTP_Proxy_Host",
                                 "HTTP_Proxy_Port",
                                 "HTTP_Proxy_UserName",
                                 "HTTP_Proxy_Password",
                                 "HTTP_Proxy_SavePassword"}) {
            put(name);
        }
    }
    xml.writeEndElement();
    xml.writeEndDocument();
    return data;
}

} // namespace SQLNav::Core::Navicat
