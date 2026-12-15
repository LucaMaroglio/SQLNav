// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "core/driver/connection.h"

#include <atomic>

struct st_mysql;

namespace SQLNav::Core
{

/// MySQL e MariaDB tramite MariaDB Connector/C (libmariadb).
class MySqlConnection final : public Connection
{
public:
    explicit MySqlConnection(Engine engine);
    ~MySqlConnection() override;

    Engine engine() const override;
    bool open(const ConnectParams &params, DbError *error) override;
    void close() override;
    bool isOpen() const override;
    QString serverVersion() const override;
    QString tlsInfo() const override;
    bool execute(const QString &sql, QueryResult *result, DbError *error) override;
    bool query(const QString &sql, int blockSize, const RowBlockHandler &onBlock, DbError *error, qint64 *affectedRows = nullptr) override;
    SqlDialect dialect() const override;
    QStringList databases(DbError *error) override;
    void cancel() override;
    bool inTransaction() const override;
    bool ping() override;
    QString quoteIdentifier(const QString &name) const override;
    QString quoteLiteral(const QString &value) const override;

private:
    bool connectHandle(st_mysql *handle, const ConnectParams &params, bool useTls, DbError *error) const;
    void fillError(DbError *error) const;

    Engine m_engine;
    st_mysql *m_mysql = nullptr;
    ConnectParams m_params;          // per la connessione di servizio di cancel()
    bool m_tlsActive = false;
    std::atomic<unsigned long> m_threadId{0};
};

} // namespace SQLNav::Core
