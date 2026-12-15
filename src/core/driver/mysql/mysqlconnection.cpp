// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "core/driver/mysql/mysqlconnection.h"

#include "platform/corepaths.h"

#include <errmsg.h>
#include <mysql.h>

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>

#ifdef Q_OS_WIN
#include <winsock2.h>
#else
#include <sys/socket.h>
#endif

namespace SQLNav::Core
{

namespace
{
constexpr unsigned int kBinaryCharset = 63; // charsetnr dei campi binari (BLOB, VARBINARY)

/// Campo binario (BLOB, VARBINARY). JSON di MySQL 8 ha anch'esso il set di
/// caratteri binario, ma è testo UTF-8.
bool isBinaryField(const MYSQL_FIELD &field)
{
    return field.charsetnr == kBinaryCharset && IS_BLOB(field.flags) && field.type != MYSQL_TYPE_JSON;
}

void ensureLibraryInit()
{
    static std::once_flag flag;
    std::call_once(flag, [] {
        mysql_library_init(0, nullptr, nullptr);
    });
}

QByteArray toUtf8OrNull(const QString &s)
{
    return s.isEmpty() ? QByteArray() : s.toUtf8();
}

const char *cstrOrNull(const QByteArray &b)
{
    return b.isEmpty() ? nullptr : b.constData();
}
} // namespace

MySqlConnection::MySqlConnection(Engine engine)
    : m_engine(engine)
{
    ensureLibraryInit();
}

MySqlConnection::~MySqlConnection()
{
    close();
}

Engine MySqlConnection::engine() const
{
    return m_engine;
}

namespace
{
/// Errori per cui ritentare senza TLS è inutile: host non raggiungibile o
/// inesistente, server che non risponde, credenziali rifiutate.
bool isFinalConnectError(int code)
{
    switch (code) {
    case CR_CONNECTION_ERROR:
    case CR_CONN_HOST_ERROR:
    case CR_UNKNOWN_HOST:
    case CR_SERVER_LOST:
    case 1045: // ER_ACCESS_DENIED_ERROR
        return true;
    default:
        return false;
    }
}
} // namespace

bool MySqlConnection::connectHandle(st_mysql *handle, const ConnectParams &p, bool useTls, DbError *error) const
{
    const unsigned int timeout = unsigned(qMax(1, p.connectTimeoutSeconds));
    mysql_optionsv(handle, MYSQL_OPT_CONNECT_TIMEOUT, &timeout);
    const QByteArray charset = p.charset.isEmpty() ? QByteArrayLiteral("utf8mb4") : p.charset.toUtf8();
    mysql_optionsv(handle, MYSQL_SET_CHARSET_NAME, charset.constData());
    if (p.compression) {
        mysql_optionsv(handle, MYSQL_OPT_COMPRESS, nullptr);
    }

    if (const QString pluginDir = Platform::mysqlPluginDir(); !pluginDir.isEmpty()) {
        mysql_optionsv(handle, MYSQL_PLUGIN_DIR, pluginDir.toUtf8().constData());
    }

    const QByteArray key = toUtf8OrNull(p.ssl.keyFile);
    const QByteArray cert = toUtf8OrNull(p.ssl.certFile);
    const bool verifyServer = p.ssl.mode == SslMode::VerifyCa || p.ssl.mode == SslMode::VerifyFull;
    const QByteArray ca = toUtf8OrNull(p.ssl.caFile.isEmpty() && verifyServer ? Platform::systemCaFile() : p.ssl.caFile);
    const QByteArray cipher = toUtf8OrNull(p.ssl.cipher);
    if (useTls) {
        mysql_ssl_set(handle, cstrOrNull(key), cstrOrNull(cert), cstrOrNull(ca), nullptr, cstrOrNull(cipher));
        // libmariadb non separa la verifica della CA da quella del nome host:
        // VerifyCa e VerifyFull attivano entrambe la verifica completa.
        const my_bool verify = verifyServer ? 1 : 0;
        mysql_optionsv(handle, MYSQL_OPT_SSL_VERIFY_SERVER_CERT, &verify);
        // Attenzione: in libmariadb MYSQL_OPT_SSL_ENFORCE riscrive anche use_ssl,
        // quindi impostarla a 0 disattiverebbe il TLS. Per "Preferred" non si tocca.
        if (p.ssl.mode != SslMode::Preferred) {
            const my_bool enforce = 1;
            mysql_optionsv(handle, MYSQL_OPT_SSL_ENFORCE, &enforce);
        }
    }

    const QByteArray host = toUtf8OrNull(p.host);
    const QByteArray user = toUtf8OrNull(p.user);
    const QByteArray password = p.password.toUtf8();
    const QByteArray db = toUtf8OrNull(p.database);
    const QByteArray socket = toUtf8OrNull(p.socketPath);

    if (!mysql_real_connect(handle, cstrOrNull(host), cstrOrNull(user), password.constData(), cstrOrNull(db), unsigned(qMax(0, p.port)),
                            cstrOrNull(socket), CLIENT_MULTI_STATEMENTS | CLIENT_MULTI_RESULTS | CLIENT_FOUND_ROWS)) {
        if (error) {
            error->code = int(mysql_errno(handle));
            error->sqlState = QString::fromLatin1(mysql_sqlstate(handle));
            error->message = QString::fromUtf8(mysql_error(handle));
        }
        return false;
    }
    return true;
}

bool MySqlConnection::open(const ConnectParams &params, DbError *error)
{
    close();
    m_params = params;

    const bool wantTls = params.ssl.mode != SslMode::Disabled;
    m_mysql = mysql_init(nullptr);
    DbError tlsError;
    if (connectHandle(m_mysql, params, wantTls, &tlsError)) {
        m_tlsActive = wantTls && mysql_get_ssl_cipher(m_mysql) != nullptr;
    } else if (params.ssl.mode == SslMode::Preferred && !isFinalConnectError(tlsError.code)) {
        // "Preferred": se il TLS fallisce, si riprova in chiaro.
        mysql_close(m_mysql);
        m_mysql = mysql_init(nullptr);
        DbError plainError;
        if (!connectHandle(m_mysql, params, false, &plainError)) {
            if (error) {
                *error = plainError;
            }
            close();
            return false;
        }
        m_tlsActive = false;
    } else {
        if (error) {
            *error = tlsError;
        }
        close();
        return false;
    }

    m_threadId = mysql_thread_id(m_mysql);
    return true;
}

void MySqlConnection::close()
{
    if (m_mysql) {
        mysql_close(m_mysql);
        m_mysql = nullptr;
    }
    m_threadId = 0;
    m_tlsActive = false;
}

bool MySqlConnection::isOpen() const
{
    return m_mysql != nullptr;
}

QString MySqlConnection::serverVersion() const
{
    return m_mysql ? QString::fromUtf8(mysql_get_server_info(m_mysql)) : QString();
}

QString MySqlConnection::tlsInfo() const
{
    if (!m_mysql || !m_tlsActive) {
        return {};
    }
    const char *version = nullptr;
    mariadb_get_infov(m_mysql, MARIADB_CONNECTION_TLS_VERSION, &version);
    const char *cipher = mysql_get_ssl_cipher(m_mysql);
    return QStringLiteral("%1 (%2)").arg(QString::fromLatin1(version ? version : "TLS"), QString::fromLatin1(cipher ? cipher : ""));
}

void MySqlConnection::fillError(DbError *error) const
{
    if (error && m_mysql) {
        error->code = int(mysql_errno(m_mysql));
        error->sqlState = QString::fromLatin1(mysql_sqlstate(m_mysql));
        error->message = QString::fromUtf8(mysql_error(m_mysql));
    }
}

bool MySqlConnection::execute(const QString &sql, QueryResult *result, DbError *error)
{
    if (!m_mysql) {
        if (error) {
            error->message = QStringLiteral("not connected");
        }
        return false;
    }
    const QByteArray query = sql.toUtf8();
    if (mysql_real_query(m_mysql, query.constData(), static_cast<unsigned long>(query.size())) != 0) {
        fillError(error);
        return false;
    }

    QueryResult last;
    for (;;) {
        MYSQL_RES *res = mysql_store_result(m_mysql);
        if (res) {
            QueryResult current;
            const unsigned int n = mysql_num_fields(res);
            MYSQL_FIELD *fields = mysql_fetch_fields(res);
            for (unsigned int i = 0; i < n; ++i) {
                current.columns.append(QString::fromUtf8(fields[i].name));
            }
            while (MYSQL_ROW row = mysql_fetch_row(res)) {
                const unsigned long *lengths = mysql_fetch_lengths(res);
                QVariantList values;
                values.reserve(int(n));
                for (unsigned int i = 0; i < n; ++i) {
                    if (!row[i]) {
                        values.append(QVariant());
                    } else if (isBinaryField(fields[i])) {
                        values.append(QByteArray(row[i], qsizetype(lengths[i])));
                    } else {
                        values.append(QString::fromUtf8(row[i], qsizetype(lengths[i])));
                    }
                }
                current.rows.append(values);
            }
            mysql_free_result(res);
            last = current;
        } else if (mysql_field_count(m_mysql) != 0) {
            fillError(error);
            return false;
        } else {
            last = QueryResult();
            last.affectedRows = qint64(mysql_affected_rows(m_mysql));
        }

        const int next = mysql_next_result(m_mysql);
        if (next > 0) {
            fillError(error);
            return false;
        }
        if (next == -1) {
            break;
        }
    }
    if (result) {
        *result = last;
    }
    return true;
}

bool MySqlConnection::query(const QString &sql, int blockSize, const RowBlockHandler &onBlock, DbError *error, qint64 *affectedRows)
{
    if (affectedRows) {
        *affectedRows = -1;
    }
    if (!m_mysql) {
        if (error) {
            error->message = QStringLiteral("not connected");
        }
        return false;
    }
    const QByteArray q = sql.toUtf8();
    if (mysql_real_query(m_mysql, q.constData(), static_cast<unsigned long>(q.size())) != 0) {
        fillError(error);
        return false;
    }
    // mysql_use_result: le righe arrivano dal server man mano che si leggono.
    MYSQL_RES *res = mysql_use_result(m_mysql);
    bool ok = true;
    bool more = true; // false: lettura interrotta dal chiamante
    if (res) {
        const unsigned int n = mysql_num_fields(res);
        MYSQL_FIELD *fields = mysql_fetch_fields(res);
        QList<ColumnMeta> columns;
        for (unsigned int i = 0; i < n; ++i) {
            ColumnMeta meta;
            meta.name = QString::fromUtf8(fields[i].name);
            meta.binary = isBinaryField(fields[i]);
            meta.numeric = IS_NUM(fields[i].type);
            switch (fields[i].type) {
            case MYSQL_TYPE_DATE:
            case MYSQL_TYPE_NEWDATE:
                meta.typeName = QStringLiteral("date");
                break;
            case MYSQL_TYPE_DATETIME:
                meta.typeName = QStringLiteral("datetime");
                break;
            case MYSQL_TYPE_TIMESTAMP:
                meta.typeName = QStringLiteral("timestamp");
                break;
            case MYSQL_TYPE_TIME:
                meta.typeName = QStringLiteral("time");
                break;
            case MYSQL_TYPE_YEAR:
                meta.typeName = QStringLiteral("year");
                break;
            case MYSQL_TYPE_DECIMAL:
            case MYSQL_TYPE_NEWDECIMAL:
                meta.typeName = QStringLiteral("decimal");
                break;
            case MYSQL_TYPE_FLOAT:
            case MYSQL_TYPE_DOUBLE:
                meta.typeName = QStringLiteral("double");
                break;
            case MYSQL_TYPE_JSON:
                meta.typeName = QStringLiteral("json");
                break;
            default:
                break;
            }
            columns.append(meta);
        }
        const int size = qMax(1, blockSize);
        QList<QVariantList> block;
        bool delivered = false;
        while (more) {
            MYSQL_ROW row = mysql_fetch_row(res);
            if (!row) {
                break;
            }
            const unsigned long *lengths = mysql_fetch_lengths(res);
            QVariantList values;
            values.reserve(int(n));
            for (unsigned int i = 0; i < n; ++i) {
                if (!row[i]) {
                    values.append(QVariant());
                } else if (columns.at(int(i)).binary) {
                    values.append(QByteArray(row[i], qsizetype(lengths[i])));
                } else {
                    values.append(QString::fromUtf8(row[i], qsizetype(lengths[i])));
                }
            }
            block.append(std::move(values));
            if (block.size() >= size) {
                more = onBlock(columns, std::move(block));
                block = {};
                delivered = true;
            }
        }
        if (more && mysql_errno(m_mysql) != 0) {
            fillError(error);
            ok = false;
        } else if (more && (!block.isEmpty() || !delivered)) {
            onBlock(columns, std::move(block));
        }
        // Se la lettura è stata interrotta, mysql_free_result scarta le righe rimaste.
        mysql_free_result(res);
    } else if (mysql_field_count(m_mysql) != 0) {
        fillError(error);
        ok = false;
    } else if (affectedRows) {
        *affectedRows = qint64(mysql_affected_rows(m_mysql));
    }
    // Risultati successivi (CALL): si scartano, ma un errore arrivato dopo il
    // primo risultato è un errore dell'istruzione.
    while (mysql_more_results(m_mysql)) {
        const int next = mysql_next_result(m_mysql); // 0 altro risultato, -1 fine, > 0 errore
        if (next < 0) {
            break;
        }
        if (next == 0) {
            if (MYSQL_RES *extra = mysql_store_result(m_mysql)) {
                mysql_free_result(extra);
                continue;
            }
            if (mysql_field_count(m_mysql) == 0) {
                continue;
            }
        }
        if (ok && more) {
            fillError(error);
            ok = false;
        }
        break;
    }
    return ok;
}

SqlDialect MySqlConnection::dialect() const
{
    unsigned int status = 0;
    if (m_mysql) {
        mariadb_get_infov(m_mysql, MARIADB_CONNECTION_SERVER_STATUS, &status);
    }
    return SqlDialect(m_engine, (status & SERVER_STATUS_NO_BACKSLASH_ESCAPES) != 0);
}

QStringList MySqlConnection::databases(DbError *error)
{
    QueryResult r;
    if (!execute(QStringLiteral("SHOW DATABASES"), &r, error)) {
        return {};
    }
    QStringList names;
    for (const auto &row : r.rows) {
        names.append(row.value(0).toString());
    }
    return names;
}

void MySqlConnection::cancel()
{
    const unsigned long id = m_threadId;
    if (id == 0) {
        return;
    }
    // KILL QUERY va inviato da una seconda connessione con gli stessi parametri.
    // Senza database: quello iniziale può essere stato eliminato nel frattempo.
    ConnectParams params = m_params;
    params.database.clear();
    MYSQL *service = mysql_init(nullptr);
    if (connectHandle(service, params, params.ssl.mode != SslMode::Disabled, nullptr)) {
        const QByteArray kill = "KILL QUERY " + QByteArray::number(qulonglong(id));
        mysql_real_query(service, kill.constData(), static_cast<unsigned long>(kill.size()));
    }
    mysql_close(service);
}

bool MySqlConnection::inTransaction() const
{
    unsigned int status = 0;
    if (m_mysql) {
        mariadb_get_infov(m_mysql, MARIADB_CONNECTION_SERVER_STATUS, &status);
    }
    return (status & SERVER_STATUS_IN_TRANS) != 0;
}

bool MySqlConnection::ping()
{
    if (!m_mysql) {
        return false;
    }
    // Se la rete non risponde, mysql_ping() attende il timeout del sistema
    // (minuti) e blocca chi aspetta la connessione: scaduto il tempo si chiude il socket.
    const my_socket socket = mysql_get_socket(m_mysql);
    const std::chrono::seconds timeout(qMax(1, m_params.connectTimeoutSeconds));
    std::mutex mutex;
    std::condition_variable answered;
    bool done = false;
    std::thread watchdog([&] {
        std::unique_lock lock(mutex);
        if (!answered.wait_for(lock, timeout, [&] {
                return done;
            })) {
#ifdef Q_OS_WIN
            ::shutdown(socket, SD_BOTH);
#else
            ::shutdown(socket, SHUT_RDWR);
#endif
        }
    });
    const bool ok = mysql_ping(m_mysql) == 0;
    {
        std::lock_guard lock(mutex);
        done = true;
    }
    answered.notify_one();
    watchdog.join();
    return ok;
}

QString MySqlConnection::quoteIdentifier(const QString &name) const
{
    QString escaped = name;
    escaped.replace(QLatin1Char('`'), QStringLiteral("``"));
    return QLatin1Char('`') + escaped + QLatin1Char('`');
}

QString MySqlConnection::quoteLiteral(const QString &value) const
{
    const QByteArray in = value.toUtf8();
    if (m_mysql) {
        // Rispetta NO_BACKSLASH_ESCAPES e il set di caratteri della connessione.
        QByteArray out(in.size() * 2 + 1, Qt::Uninitialized);
        const unsigned long n = mysql_real_escape_string(m_mysql, out.data(), in.constData(), static_cast<unsigned long>(in.size()));
        out.truncate(qsizetype(n));
        return QLatin1Char('\'') + QString::fromUtf8(out) + QLatin1Char('\'');
    }
    QString escaped = value;
    escaped.replace(QLatin1Char('\\'), QStringLiteral("\\\\")).replace(QLatin1Char('\''), QStringLiteral("''"));
    return QLatin1Char('\'') + escaped + QLatin1Char('\'');
}

} // namespace SQLNav::Core
