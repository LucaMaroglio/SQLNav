// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "core/admin/servermonitor.h"

#include <KLocalizedString>

namespace SQLNav::Core::ServerMonitor
{

namespace
{

bool run(Connection *connection, const QString &sql, QueryResult *result, DbError *error)
{
    if (!connection) {
        error->message = i18n("The connection is closed.");
        return false;
    }
    return connection->execute(sql, result, error);
}

QString text(const QVariant &v)
{
    return v.isNull() ? QString() : v.toString();
}

/// Indice di una colonna per nome, senza distinguere maiuscole.
int column(const QueryResult &r, const char *name)
{
    for (int i = 0; i < r.columns.size(); ++i) {
        if (r.columns.at(i).compare(QLatin1String(name), Qt::CaseInsensitive) == 0) {
            return i;
        }
    }
    return -1;
}

bool nameValues(Connection *connection, const QString &sql, QList<ServerVariable> *out, DbError *error)
{
    QueryResult r;
    if (!run(connection, sql, &r, error)) {
        return false;
    }
    out->clear();
    for (const QVariantList &row : std::as_const(r.rows)) {
        out->append({text(row.value(0)), text(row.value(1))});
    }
    return true;
}

} // namespace

bool supports(Engine engine)
{
    return engine != Engine::SQLite;
}

bool processes(Connection *connection, QList<ServerProcess> *out, DbError *error)
{
    QueryResult r;
    if (connection && connection->engine() == Engine::PostgreSQL) {
        // Connessioni locali (socket): client_port = -1; processi di sistema senza client.
        const QString sql = QStringLiteral(
            "SELECT pid, usename,"
            " CASE WHEN client_addr IS NOT NULL THEN host(client_addr) || ':' || client_port"
            " WHEN client_port = -1 THEN 'local' ELSE '' END,"
            " datname, COALESCE(state, backend_type),"
            " EXTRACT(EPOCH FROM now() - COALESCE(state_change, backend_start))::bigint,"
            " CASE WHEN wait_event IS NOT NULL THEN wait_event_type || ': ' || wait_event END,"
            " query"
            " FROM pg_stat_activity ORDER BY pid");
        if (!run(connection, sql, &r, error)) {
            return false;
        }
        out->clear();
        for (const QVariantList &row : std::as_const(r.rows)) {
            ServerProcess p;
            p.id = row.value(0).toLongLong();
            p.user = text(row.value(1));
            p.host = text(row.value(2));
            p.database = text(row.value(3));
            p.command = text(row.value(4));
            p.seconds = row.value(5).isNull() ? -1 : row.value(5).toLongLong();
            p.state = text(row.value(6));
            p.info = text(row.value(7));
            out->append(p);
        }
        return true;
    }
    // MySQL/MariaDB: le colonne si cercano per nome (MariaDB aggiunge Progress).
    if (!run(connection, QStringLiteral("SHOW FULL PROCESSLIST"), &r, error)) {
        return false;
    }
    const int id = column(r, "Id");
    const int user = column(r, "User");
    const int host = column(r, "Host");
    const int db = column(r, "db");
    const int command = column(r, "Command");
    const int time = column(r, "Time");
    const int state = column(r, "State");
    const int info = column(r, "Info");
    out->clear();
    for (const QVariantList &row : std::as_const(r.rows)) {
        ServerProcess p;
        p.id = row.value(id).toLongLong();
        p.user = text(row.value(user));
        p.host = text(row.value(host));
        p.database = text(row.value(db));
        p.command = text(row.value(command));
        p.seconds = row.value(time).isNull() ? -1 : row.value(time).toLongLong();
        p.state = text(row.value(state));
        p.info = text(row.value(info));
        out->append(p);
    }
    return true;
}

bool variables(Connection *connection, QList<ServerVariable> *out, DbError *error)
{
    if (connection && connection->engine() == Engine::PostgreSQL) {
        return nameValues(connection, QStringLiteral("SELECT name, current_setting(name) FROM pg_settings ORDER BY name"), out, error);
    }
    return nameValues(connection, QStringLiteral("SHOW GLOBAL VARIABLES"), out, error);
}

bool status(Connection *connection, QList<ServerVariable> *out, DbError *error)
{
    if (connection && connection->engine() == Engine::PostgreSQL) {
        // Totali di tutti i database; i contatori si azzerano con pg_stat_reset().
        const QString sql = QStringLiteral(
            "SELECT 'server_version', current_setting('server_version')"
            " UNION ALL SELECT 'start_time', to_char(pg_postmaster_start_time(), 'YYYY-MM-DD HH24:MI:SS TZ')"
            " UNION ALL SELECT 'uptime', date_trunc('second', now() - pg_postmaster_start_time())::text"
            " UNION ALL SELECT 'connections', (SELECT count(*) FROM pg_stat_activity WHERE backend_type = 'client backend')::text"
            " UNION ALL SELECT 'max_connections', current_setting('max_connections')"
            " UNION ALL SELECT key, value FROM jsonb_each_text((SELECT to_jsonb(t) FROM ("
            "  SELECT sum(xact_commit) AS xact_commit, sum(xact_rollback) AS xact_rollback,"
            "  sum(blks_read) AS blks_read, sum(blks_hit) AS blks_hit,"
            "  sum(tup_returned) AS tup_returned, sum(tup_fetched) AS tup_fetched,"
            "  sum(tup_inserted) AS tup_inserted, sum(tup_updated) AS tup_updated, sum(tup_deleted) AS tup_deleted,"
            "  sum(conflicts) AS conflicts, sum(temp_files) AS temp_files, sum(temp_bytes) AS temp_bytes,"
            "  sum(deadlocks) AS deadlocks"
            "  FROM pg_stat_database) t))");
        return nameValues(connection, sql, out, error);
    }
    return nameValues(connection, QStringLiteral("SHOW GLOBAL STATUS"), out, error);
}

bool endProcess(Connection *connection, qlonglong id, DbError *error)
{
    QueryResult r;
    if (connection && connection->engine() == Engine::PostgreSQL) {
        if (!run(connection, QStringLiteral("SELECT pg_terminate_backend(%1)").arg(id), &r, error)) {
            return false;
        }
        // Il driver può restituire il booleano come testo ("t"/"f").
        const QVariant ok = r.rows.value(0).value(0);
        if (ok.typeId() == QMetaType::Bool ? !ok.toBool() : ok.toString() != QLatin1String("t")) {
            error->message = i18n("Process %1 does not exist or cannot be ended.", id);
            return false;
        }
        return true;
    }
    return run(connection, QStringLiteral("KILL %1").arg(id), nullptr, error);
}

qlonglong ownProcessId(Connection *connection, DbError *error)
{
    QueryResult r;
    const bool pg = connection && connection->engine() == Engine::PostgreSQL;
    if (!run(connection, pg ? QStringLiteral("SELECT pg_backend_pid()") : QStringLiteral("SELECT CONNECTION_ID()"), &r, error) || r.rows.isEmpty()) {
        return -1;
    }
    return r.rows.first().value(0).toLongLong();
}

} // namespace SQLNav::Core::ServerMonitor
