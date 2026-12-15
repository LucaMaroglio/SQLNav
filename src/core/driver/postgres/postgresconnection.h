// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "core/driver/connection.h"

#include <mutex>

struct pg_conn;
struct pg_cancel;

namespace SQLNav::Core
{

/// PostgreSQL tramite libpq.
class PostgresConnection final : public Connection
{
public:
    PostgresConnection();
    ~PostgresConnection() override;

    Engine engine() const override;
    bool open(const ConnectParams &params, DbError *error) override;
    void close() override;
    bool isOpen() const override;
    QString serverVersion() const override;
    QString tlsInfo() const override;
    bool execute(const QString &sql, QueryResult *result, DbError *error) override;
    bool query(const QString &sql, int blockSize, const RowBlockHandler &onBlock, DbError *error, qint64 *affectedRows = nullptr) override;
    QStringList databases(DbError *error) override;
    void cancel() override;
    bool inTransaction() const override;
    QString quoteIdentifier(const QString &name) const override;
    QString quoteLiteral(const QString &value) const override;

private:
    pg_conn *m_conn = nullptr;
    std::mutex m_cancelMutex;
    pg_cancel *m_cancel = nullptr;
};

} // namespace SQLNav::Core
