// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "core/driver/postgres/postgresconnection.h"

#include "platform/corepaths.h"

#include <QDir>
#include <QFileInfo>

#include <libpq-fe.h>

#include <vector>

namespace SQLNav::Core
{

namespace
{
constexpr Oid kByteaOid = 17;

/// Nome dei tipi più comuni (per l'export: date, booleani, numeri).
QString typeNameOf(Oid oid)
{
    switch (oid) {
    case 16:
        return QStringLiteral("bool");
    case 17:
        return QStringLiteral("bytea");
    case 20:
        return QStringLiteral("int8");
    case 21:
        return QStringLiteral("int2");
    case 23:
        return QStringLiteral("int4");
    case 25:
        return QStringLiteral("text");
    case 114:
        return QStringLiteral("json");
    case 700:
        return QStringLiteral("float4");
    case 701:
        return QStringLiteral("float8");
    case 1043:
        return QStringLiteral("varchar");
    case 1082:
        return QStringLiteral("date");
    case 1083:
        return QStringLiteral("time");
    case 1114:
        return QStringLiteral("timestamp");
    case 1184:
        return QStringLiteral("timestamptz");
    case 1266:
        return QStringLiteral("timetz");
    case 1700:
        return QStringLiteral("numeric");
    case 3802:
        return QStringLiteral("jsonb");
    default:
        return {};
    }
}

bool isNumericOid(Oid oid)
{
    switch (oid) {
    case 20: // int8
    case 21: // int2
    case 23: // int4
    case 26: // oid
    case 700: // float4
    case 701: // float8
    case 1700: // numeric
        return true;
    default:
        return false;
    }
}

QVariant pgValue(const PGresult *res, int row, int col, bool binary)
{
    if (PQgetisnull(res, row, col)) {
        return QVariant();
    }
    if (binary) {
        size_t len = 0;
        unsigned char *bytes = PQunescapeBytea(reinterpret_cast<const unsigned char *>(PQgetvalue(res, row, col)), &len);
        QByteArray value(reinterpret_cast<const char *>(bytes), qsizetype(len));
        PQfreemem(bytes);
        return value;
    }
    return QString::fromUtf8(PQgetvalue(res, row, col), PQgetlength(res, row, col));
}

const char *sslModeKeyword(SslMode m)
{
    switch (m) {
    case SslMode::Disabled:
        return "disable";
    case SslMode::Preferred:
        return "prefer";
    case SslMode::Required:
        return "require";
    case SslMode::VerifyCa:
        return "verify-ca";
    case SslMode::VerifyFull:
        return "verify-full";
    }
    return "prefer";
}

void fillFromResult(const PGresult *res, PGconn *conn, DbError *error)
{
    if (!error) {
        return;
    }
    error->code = 0;
    const char *state = res ? PQresultErrorField(res, PG_DIAG_SQLSTATE) : nullptr;
    error->sqlState = QString::fromLatin1(state ? state : "");
    const char *msg = res ? PQresultErrorMessage(res) : PQerrorMessage(conn);
    error->message = QString::fromUtf8(msg).trimmed();
}
} // namespace

PostgresConnection::PostgresConnection() = default;

PostgresConnection::~PostgresConnection()
{
    close();
}

Engine PostgresConnection::engine() const
{
    return Engine::PostgreSQL;
}

bool PostgresConnection::open(const ConnectParams &p, DbError *error)
{
    close();

    // Coppie chiave/valore per PQconnectdbParams; i QByteArray restano vivi fino alla chiamata.
    std::vector<QByteArray> keys;
    std::vector<QByteArray> values;
    auto add = [&](const char *k, const QString &v) {
        if (!v.isEmpty()) {
            keys.emplace_back(k);
            values.emplace_back(v.toUtf8());
        }
    };
    add("host", p.host);
    add("port", p.port > 0 ? QString::number(p.port) : QString());
    add("user", p.user);
    add("password", p.password);
    add("dbname", p.database.isEmpty() ? QStringLiteral("postgres") : p.database);
    add("connect_timeout", QString::number(qMax(2, p.connectTimeoutSeconds)));
    add("application_name", QStringLiteral("SQLNav"));
    add("client_encoding", QStringLiteral("UTF8"));
    add("sslmode", QString::fromLatin1(sslModeKeyword(p.ssl.mode)));
    // Con le CA pubbliche la sola VerifyCa accetterebbe il certificato di
    // qualunque sito: senza un file CA si usano solo se si verifica anche il nome.
    const bool ownRootCert = QFileInfo::exists(QDir::homePath() + QStringLiteral("/.postgresql/root.crt"));
    const bool useSystemCa = p.ssl.caFile.isEmpty() && p.ssl.mode == SslMode::VerifyFull && !ownRootCert;
    add("sslrootcert", useSystemCa ? Platform::systemCaFile() : p.ssl.caFile);
    add("sslcert", p.ssl.certFile);
    add("sslkey", p.ssl.keyFile);
    if (p.keepAliveSeconds > 0) {
        add("keepalives", QStringLiteral("1"));
        add("keepalives_idle", QString::number(p.keepAliveSeconds));
    }

    std::vector<const char *> k;
    std::vector<const char *> v;
    for (size_t i = 0; i < keys.size(); ++i) {
        k.push_back(keys[i].constData());
        v.push_back(values[i].constData());
    }
    k.push_back(nullptr);
    v.push_back(nullptr);

    m_conn = PQconnectdbParams(k.data(), v.data(), 0);
    if (PQstatus(m_conn) != CONNECTION_OK) {
        fillFromResult(nullptr, m_conn, error);
        close();
        return false;
    }
    std::lock_guard lock(m_cancelMutex);
    m_cancel = PQgetCancel(m_conn);
    return true;
}

void PostgresConnection::close()
{
    {
        std::lock_guard lock(m_cancelMutex);
        if (m_cancel) {
            PQfreeCancel(m_cancel);
            m_cancel = nullptr;
        }
    }
    if (m_conn) {
        PQfinish(m_conn);
        m_conn = nullptr;
    }
}

bool PostgresConnection::isOpen() const
{
    return m_conn != nullptr;
}

QString PostgresConnection::serverVersion() const
{
    if (!m_conn) {
        return {};
    }
    const char *v = PQparameterStatus(m_conn, "server_version");
    return QString::fromLatin1(v ? v : "");
}

QString PostgresConnection::tlsInfo() const
{
    if (!m_conn || !PQsslInUse(m_conn)) {
        return {};
    }
    const char *protocol = PQsslAttribute(m_conn, "protocol");
    const char *cipher = PQsslAttribute(m_conn, "cipher");
    return QStringLiteral("%1 (%2)").arg(QString::fromLatin1(protocol ? protocol : "TLS"), QString::fromLatin1(cipher ? cipher : ""));
}

bool PostgresConnection::execute(const QString &sql, QueryResult *result, DbError *error)
{
    if (!m_conn) {
        if (error) {
            error->message = QStringLiteral("not connected");
        }
        return false;
    }
    const QByteArray query = sql.toUtf8();
    PGresult *res = PQexec(m_conn, query.constData());
    const ExecStatusType status = PQresultStatus(res);
    if (status != PGRES_TUPLES_OK && status != PGRES_COMMAND_OK && status != PGRES_EMPTY_QUERY) {
        fillFromResult(res, m_conn, error);
        PQclear(res);
        return false;
    }

    QueryResult r;
    if (status == PGRES_TUPLES_OK) {
        const int cols = PQnfields(res);
        const int rows = PQntuples(res);
        for (int c = 0; c < cols; ++c) {
            r.columns.append(QString::fromUtf8(PQfname(res, c)));
        }
        r.rows.reserve(rows);
        for (int i = 0; i < rows; ++i) {
            QVariantList values;
            values.reserve(cols);
            for (int c = 0; c < cols; ++c) {
                if (PQgetisnull(res, i, c)) {
                    values.append(QVariant());
                } else if (PQftype(res, c) == kByteaOid) {
                    size_t len = 0;
                    unsigned char *bytes = PQunescapeBytea(reinterpret_cast<const unsigned char *>(PQgetvalue(res, i, c)), &len);
                    values.append(QByteArray(reinterpret_cast<const char *>(bytes), qsizetype(len)));
                    PQfreemem(bytes);
                } else {
                    values.append(QString::fromUtf8(PQgetvalue(res, i, c), PQgetlength(res, i, c)));
                }
            }
            r.rows.append(values);
        }
    } else {
        const char *affected = PQcmdTuples(res);
        r.affectedRows = (affected && *affected) ? QByteArray(affected).toLongLong() : -1;
    }
    PQclear(res);
    if (result) {
        *result = r;
    }
    return true;
}

bool PostgresConnection::query(const QString &sql, int blockSize, const RowBlockHandler &onBlock, DbError *error, qint64 *affectedRows)
{
    if (affectedRows) {
        *affectedRows = -1;
    }
    if (!m_conn) {
        if (error) {
            error->message = QStringLiteral("not connected");
        }
        return false;
    }
    const QByteArray q = sql.toUtf8();
    if (!PQsendQuery(m_conn, q.constData())) {
        fillFromResult(nullptr, m_conn, error);
        return false;
    }
    // Modalità a riga singola: libpq consegna una riga per volta invece di
    // accumulare tutto il risultato in memoria.
    PQsetSingleRowMode(m_conn);

    const int size = qMax(1, blockSize);
    QList<ColumnMeta> columns;
    QList<QVariantList> block;
    bool delivered = false;
    bool more = true;
    bool ok = true;
    bool cancelled = false;
    while (PGresult *res = PQgetResult(m_conn)) {
        const ExecStatusType status = PQresultStatus(res);
        if (!more) {
            PQclear(res); // si scartano le righe arrivate dopo l'interruzione
            continue;
        }
        if (status == PGRES_SINGLE_TUPLE || status == PGRES_TUPLES_OK) {
            if (columns.isEmpty()) {
                const int n = PQnfields(res);
                for (int c = 0; c < n; ++c) {
                    ColumnMeta meta;
                    meta.name = QString::fromUtf8(PQfname(res, c));
                    meta.binary = PQftype(res, c) == kByteaOid;
                    meta.numeric = isNumericOid(PQftype(res, c));
                    meta.typeName = typeNameOf(PQftype(res, c));
                    columns.append(meta);
                }
            }
            const int cols = int(columns.size());
            for (int r = 0; r < PQntuples(res); ++r) {
                QVariantList values;
                values.reserve(cols);
                for (int c = 0; c < cols; ++c) {
                    values.append(pgValue(res, r, c, columns.at(c).binary));
                }
                block.append(std::move(values));
            }
            if (block.size() >= size || (status == PGRES_TUPLES_OK && (!block.isEmpty() || !delivered))) {
                more = onBlock(columns, std::move(block));
                block = {};
                delivered = true;
                if (!more && status == PGRES_SINGLE_TUPLE && !cancelled) {
                    cancel(); // evita di ricevere le righe rimaste
                    cancelled = true;
                }
            }
        } else if (status == PGRES_COMMAND_OK) {
            const char *tuples = PQcmdTuples(res);
            if (affectedRows && tuples && *tuples) {
                *affectedRows = QByteArray(tuples).toLongLong();
            }
        } else if (status != PGRES_EMPTY_QUERY) {
            fillFromResult(res, m_conn, error);
            ok = false;
            more = false;
        }
        PQclear(res);
    }
    // Un errore di annullamento richiesto da noi non è un errore per il chiamante.
    return ok || cancelled;
}

QStringList PostgresConnection::databases(DbError *error)
{
    QueryResult r;
    if (!execute(QStringLiteral("SELECT datname FROM pg_database WHERE datallowconn AND NOT datistemplate ORDER BY datname"), &r, error)) {
        return {};
    }
    QStringList names;
    for (const auto &row : r.rows) {
        names.append(row.value(0).toString());
    }
    return names;
}

void PostgresConnection::cancel()
{
    std::lock_guard lock(m_cancelMutex);
    if (m_cancel) {
        char buf[256];
        PQcancel(m_cancel, buf, sizeof buf);
    }
}

bool PostgresConnection::inTransaction() const
{
    // Una transazione già fallita (PQTRANS_INERROR) non ha nulla da confermare.
    return m_conn && PQtransactionStatus(m_conn) == PQTRANS_INTRANS;
}

QString PostgresConnection::quoteIdentifier(const QString &name) const
{
    QString escaped = name;
    escaped.replace(QLatin1Char('"'), QStringLiteral("\"\""));
    return QLatin1Char('"') + escaped + QLatin1Char('"');
}

QString PostgresConnection::quoteLiteral(const QString &value) const
{
    const QByteArray in = value.toUtf8();
    if (m_conn) {
        // Gestisce standard_conforming_strings (usa E'...' se servono backslash).
        if (char *out = PQescapeLiteral(m_conn, in.constData(), size_t(in.size()))) {
            const QString result = QString::fromUtf8(out);
            PQfreemem(out);
            return result;
        }
    }
    QString escaped = value;
    escaped.replace(QLatin1Char('\''), QStringLiteral("''"));
    return QLatin1Char('\'') + escaped + QLatin1Char('\'');
}

} // namespace SQLNav::Core
