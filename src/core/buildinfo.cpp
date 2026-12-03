// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "core/buildinfo.h"

#include <libpq-fe.h>
#include <libssh/libssh.h>
#include <mysql.h>
#include <sqlite3.h>
#include <zlib.h>

#include <QtGlobal>

namespace SQLNav::Core
{

namespace
{
// PQlibVersion(): dalla 10 in poi vale major*10000 + minor (es. 160015 -> "16.15").
QString postgresVersion()
{
    const int v = PQlibVersion();
    return QStringLiteral("%1.%2").arg(v / 10000).arg(v % 10000);
}
} // namespace

QList<LibraryInfo> linkedLibraries()
{
    return {
        {QStringLiteral("Qt"), QString::fromLatin1(qVersion()), QStringLiteral("Qt framework")},
        {QStringLiteral("MariaDB Connector/C"), QString::fromLatin1(mysql_get_client_info()), QStringLiteral("MySQL / MariaDB client")},
        {QStringLiteral("libpq"), postgresVersion(), QStringLiteral("PostgreSQL client")},
        {QStringLiteral("SQLite"), QString::fromLatin1(sqlite3_libversion()), QStringLiteral("SQLite engine")},
        {QStringLiteral("libssh"), QString::fromLatin1(ssh_version(0)), QStringLiteral("SSH tunnels")},
        {QStringLiteral("zlib"), QString::fromLatin1(zlibVersion()), QStringLiteral(".sql.gz compression")},
    };
}

} // namespace SQLNav::Core
