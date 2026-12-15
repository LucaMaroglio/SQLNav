// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "core/driver/connection.h"

#include <atomic>

struct sqlite3;

namespace SQLNav::Core
{

/// SQLite tramite l'API C sqlite3.
class SqliteConnection final : public Connection
{
public:
    SqliteConnection();
    ~SqliteConnection() override;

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
    void fillError(DbError *error) const;

    std::atomic<sqlite3 *> m_db{nullptr};
};

} // namespace SQLNav::Core
