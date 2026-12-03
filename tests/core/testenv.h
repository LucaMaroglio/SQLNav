// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only
//
// Parametri dei DB di PROVA (dev/testdb.sh). I test che li usano partono solo
// con SQLNAV_TEST_DB=1 (impostato da scripts/build.sh --db-tests).

#pragma once

#include "core/connection/connectionprofile.h"

#include <QString>
#include <QTest>

namespace TestEnv
{

inline bool dbTestsEnabled()
{
    return qEnvironmentVariableIntValue("SQLNAV_TEST_DB") == 1;
}

#define SKIP_WITHOUT_TEST_DB()                                                                                                                                 \
    do {                                                                                                                                                       \
        if (!TestEnv::dbTestsEnabled())                                                                                                                        \
            QSKIP("DB di prova non abilitati: avviare dev/testdb.sh up ed esportare SQLNAV_TEST_DB=1");                                                         \
    } while (false)

inline QString env(const char *name, const QString &fallback)
{
    const QString v = qEnvironmentVariable(name);
    return v.isEmpty() ? fallback : v;
}

inline QString password()
{
    return env("SQLNAV_TEST_PASSWORD", QStringLiteral("sqlnav_test_pw"));
}

inline SQLNav::Core::ConnectionProfile profile(SQLNav::Core::Engine engine)
{
    using namespace SQLNav::Core;
    ConnectionProfile p;
    p.name = QStringLiteral("test-") + engineId(engine);
    p.engine = engine;
    p.host = QStringLiteral("127.0.0.1");
    p.user = QStringLiteral("sqlnav");
    p.initialDatabase = QStringLiteral("sqlnav_test");
    p.connectTimeoutSeconds = 5;
    switch (engine) {
    case Engine::MariaDB:
        p.port = 13306;
        break;
    case Engine::MySQL:
        // SQLNAV_TEST_MYSQL_PORT: altro server MySQL di prova (es. una 5.6).
        p.port = env("SQLNAV_TEST_MYSQL_PORT", QStringLiteral("13307")).toInt();
        break;
    case Engine::PostgreSQL:
        p.port = 15432;
        break;
    case Engine::SQLite:
        break;
    }
    return p;
}

/// Nome host e porta del DB visti dal server SSH di prova (rete Podman).
inline QPair<QString, int> remoteFromSsh(SQLNav::Core::Engine engine)
{
    using SQLNav::Core::Engine;
    switch (engine) {
    case Engine::MariaDB:
        return {QStringLiteral("sqlnav-mariadb"), 3306};
    case Engine::MySQL:
        return {QStringLiteral("sqlnav-mysql8"), 3306};
    case Engine::PostgreSQL:
        return {QStringLiteral("sqlnav-postgres"), 5432};
    case Engine::SQLite:
        break;
    }
    return {};
}

inline SQLNav::Core::SshSettings ssh()
{
    SQLNav::Core::SshSettings s;
    s.enabled = true;
    s.host = QStringLiteral("127.0.0.1");
    s.port = 12222;
    s.user = QStringLiteral("sqlnav");
    return s;
}

inline QString sshPassword()
{
    return QStringLiteral("sqlnav_ssh_pw");
}

inline QString sshKey(bool withPassphrase)
{
    return QStringLiteral(SQLNAV_SOURCE_DIR "/dev/data/ssh/") + (withPassphrase ? QStringLiteral("id_test_pp") : QStringLiteral("id_test"));
}

inline QString sshKeyPassphrase()
{
    return QStringLiteral("sqlnav_key_pw");
}

} // namespace TestEnv
