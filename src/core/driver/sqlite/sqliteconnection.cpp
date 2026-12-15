// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "core/driver/sqlite/sqliteconnection.h"

#include <sqlite3.h>

namespace SQLNav::Core
{

SqliteConnection::SqliteConnection() = default;

SqliteConnection::~SqliteConnection()
{
    close();
}

Engine SqliteConnection::engine() const
{
    return Engine::SQLite;
}

void SqliteConnection::fillError(DbError *error) const
{
    if (error && m_db) {
        error->code = sqlite3_extended_errcode(m_db);
        error->sqlState.clear();
        error->message = QString::fromUtf8(sqlite3_errmsg(m_db));
    }
}

bool SqliteConnection::open(const ConnectParams &params, DbError *error)
{
    close();
    if (params.sqliteFile.isEmpty()) {
        if (error) {
            error->message = QStringLiteral("no database file specified");
        }
        return false;
    }
    int flags = SQLITE_OPEN_READWRITE | SQLITE_OPEN_FULLMUTEX;
    if (params.sqliteCreate) {
        flags |= SQLITE_OPEN_CREATE;
    }
    sqlite3 *db = nullptr;
    const QByteArray path = params.sqliteFile.toUtf8();
    const int rc = sqlite3_open_v2(path.constData(), &db, flags, nullptr);
    if (rc != SQLITE_OK) {
        if (error) {
            error->code = rc;
            error->message = db ? QString::fromUtf8(sqlite3_errmsg(db)) : QString::fromUtf8(sqlite3_errstr(rc));
        }
        sqlite3_close_v2(db);
        return false;
    }
    sqlite3_extended_result_codes(db, 1);
    sqlite3_busy_timeout(db, 5000);
    m_db = db;

    // Verifica che sia davvero un database SQLite (sqlite3_open non legge il file).
    QueryResult ignored;
    if (!execute(QStringLiteral("PRAGMA foreign_keys = ON; SELECT count(*) FROM sqlite_schema"), &ignored, error)) {
        close();
        return false;
    }
    return true;
}

void SqliteConnection::close()
{
    if (sqlite3 *db = m_db.exchange(nullptr)) {
        sqlite3_close_v2(db);
    }
}

bool SqliteConnection::isOpen() const
{
    return m_db != nullptr;
}

QString SqliteConnection::serverVersion() const
{
    return QString::fromLatin1(sqlite3_libversion());
}

QString SqliteConnection::tlsInfo() const
{
    return {};
}

bool SqliteConnection::execute(const QString &sql, QueryResult *result, DbError *error)
{
    sqlite3 *db = m_db;
    if (!db) {
        if (error) {
            error->message = QStringLiteral("not connected");
        }
        return false;
    }
    const QByteArray query = sql.toUtf8();
    const char *tail = query.constData();
    const char *end = query.constData() + query.size();
    QueryResult last;

    while (tail && tail < end) {
        sqlite3_stmt *stmt = nullptr;
        const char *next = nullptr;
        if (sqlite3_prepare_v2(db, tail, int(end - tail), &stmt, &next) != SQLITE_OK) {
            fillError(error);
            return false;
        }
        tail = next;
        if (!stmt) { // solo spazi o commenti
            continue;
        }
        QueryResult current;
        const int cols = sqlite3_column_count(stmt);
        for (int c = 0; c < cols; ++c) {
            current.columns.append(QString::fromUtf8(sqlite3_column_name(stmt, c)));
        }
        int rc;
        while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
            QVariantList values;
            values.reserve(cols);
            for (int c = 0; c < cols; ++c) {
                switch (sqlite3_column_type(stmt, c)) {
                case SQLITE_NULL:
                    values.append(QVariant());
                    break;
                case SQLITE_INTEGER:
                    values.append(qint64(sqlite3_column_int64(stmt, c)));
                    break;
                case SQLITE_FLOAT:
                    values.append(sqlite3_column_double(stmt, c));
                    break;
                case SQLITE_BLOB:
                    values.append(QByteArray(static_cast<const char *>(sqlite3_column_blob(stmt, c)), sqlite3_column_bytes(stmt, c)));
                    break;
                default:
                    values.append(QString::fromUtf8(reinterpret_cast<const char *>(sqlite3_column_text(stmt, c)), sqlite3_column_bytes(stmt, c)));
                    break;
                }
            }
            current.rows.append(values);
        }
        if (rc != SQLITE_DONE) {
            fillError(error);
            sqlite3_finalize(stmt);
            return false;
        }
        if (cols == 0) {
            current.affectedRows = sqlite3_changes64(db);
        }
        sqlite3_finalize(stmt);
        last = current;
    }
    if (result) {
        *result = last;
    }
    return true;
}

namespace
{
QVariant sqliteValue(sqlite3_stmt *stmt, int c)
{
    switch (sqlite3_column_type(stmt, c)) {
    case SQLITE_NULL:
        return QVariant();
    case SQLITE_INTEGER:
        return qint64(sqlite3_column_int64(stmt, c));
    case SQLITE_FLOAT:
        return sqlite3_column_double(stmt, c);
    case SQLITE_BLOB:
        return QByteArray(static_cast<const char *>(sqlite3_column_blob(stmt, c)), sqlite3_column_bytes(stmt, c));
    default:
        return QString::fromUtf8(reinterpret_cast<const char *>(sqlite3_column_text(stmt, c)), sqlite3_column_bytes(stmt, c));
    }
}

/// Affinità dal tipo dichiarato (regole della sezione 3.1 della documentazione SQLite).
void affinity(const QString &declared, ColumnMeta *meta)
{
    const QString t = declared.toUpper();
    if (t.contains(QLatin1String("INT"))) {
        meta->numeric = true;
    } else if (t.contains(QLatin1String("CHAR")) || t.contains(QLatin1String("CLOB")) || t.contains(QLatin1String("TEXT"))) {
        // testo
    } else if (t.contains(QLatin1String("BLOB"))) {
        meta->binary = true;
    } else if (t.contains(QLatin1String("REAL")) || t.contains(QLatin1String("FLOA")) || t.contains(QLatin1String("DOUB"))) {
        meta->numeric = true;
    } else if (!t.isEmpty()) {
        meta->numeric = true; // NUMERIC
    }
}
} // namespace

bool SqliteConnection::query(const QString &sql, int blockSize, const RowBlockHandler &onBlock, DbError *error, qint64 *affectedRows)
{
    if (affectedRows) {
        *affectedRows = -1;
    }
    sqlite3 *db = m_db;
    if (!db) {
        if (error) {
            error->message = QStringLiteral("not connected");
        }
        return false;
    }
    const QByteArray q = sql.toUtf8();
    sqlite3_stmt *stmt = nullptr;
    if (sqlite3_prepare_v2(db, q.constData(), int(q.size()), &stmt, nullptr) != SQLITE_OK) {
        fillError(error);
        return false;
    }
    if (!stmt) {
        return true;
    }
    const int cols = sqlite3_column_count(stmt);
    QList<ColumnMeta> columns;
    for (int c = 0; c < cols; ++c) {
        ColumnMeta meta;
        meta.name = QString::fromUtf8(sqlite3_column_name(stmt, c));
        const char *declared = sqlite3_column_decltype(stmt, c);
        meta.typeName = QString::fromUtf8(declared ? declared : "");
        affinity(meta.typeName, &meta);
        columns.append(meta);
    }
    const int size = qMax(1, blockSize);
    QList<QVariantList> block;
    bool delivered = false;
    bool more = true;
    int rc = SQLITE_DONE;
    while (more && (rc = sqlite3_step(stmt)) == SQLITE_ROW) {
        QVariantList values;
        values.reserve(cols);
        for (int c = 0; c < cols; ++c) {
            values.append(sqliteValue(stmt, c));
        }
        block.append(std::move(values));
        if (block.size() >= size) {
            more = onBlock(columns, std::move(block));
            block = {};
            delivered = true;
        }
    }
    bool ok = true;
    if (more) {
        if (rc != SQLITE_DONE) {
            fillError(error);
            ok = false;
        } else if (cols > 0 && (!block.isEmpty() || !delivered)) {
            onBlock(columns, std::move(block));
        } else if (cols == 0 && affectedRows && sqlite3_stmt_readonly(stmt) == 0) {
            *affectedRows = sqlite3_changes64(db);
        }
    }
    sqlite3_finalize(stmt);
    return ok;
}

QStringList SqliteConnection::databases(DbError *error)
{
    QueryResult r;
    if (!execute(QStringLiteral("PRAGMA database_list"), &r, error)) {
        return {};
    }
    QStringList names;
    for (const auto &row : r.rows) {
        const QString name = row.value(1).toString();
        if (name != QLatin1String("temp")) {
            names.append(name);
        }
    }
    return names;
}

void SqliteConnection::cancel()
{
    if (sqlite3 *db = m_db) {
        sqlite3_interrupt(db);
    }
}

bool SqliteConnection::inTransaction() const
{
    return m_db && sqlite3_get_autocommit(m_db) == 0;
}

QString SqliteConnection::quoteIdentifier(const QString &name) const
{
    QString escaped = name;
    escaped.replace(QLatin1Char('"'), QStringLiteral("\"\""));
    return QLatin1Char('"') + escaped + QLatin1Char('"');
}

QString SqliteConnection::quoteLiteral(const QString &value) const
{
    QString escaped = value;
    escaped.replace(QLatin1Char('\''), QStringLiteral("''"));
    return QLatin1Char('\'') + escaped + QLatin1Char('\'');
}

} // namespace SQLNav::Core
