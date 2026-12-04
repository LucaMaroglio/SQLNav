// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

// Monitor del server: processi, variabili e stato di MySQL/MariaDB e
// PostgreSQL. Funzioni bloccanti, da un thread di lavoro.

#include "core/driver/connection.h"

#include <QList>
#include <QString>

namespace SQLNav::Core
{

/// Processo (thread MySQL, backend PostgreSQL) del server.
struct ServerProcess {
    qlonglong id = 0;
    QString user;
    QString host;
    QString database;
    QString command; // MySQL: Command; PostgreSQL: stato (active, idle…) o tipo di backend
    qlonglong seconds = -1; // da quanto è nello stato attuale; -1 = non noto
    QString state; // MySQL: State; PostgreSQL: evento di attesa
    QString info; // istruzione in corso o ultima
};

/// Variabile o contatore di stato: nome e valore come li mostra il server.
struct ServerVariable {
    QString name;
    QString value;
};

namespace ServerMonitor
{

/// true per i motori con monitor (non SQLite).
bool supports(Engine engine);

bool processes(Connection *connection, QList<ServerProcess> *out, DbError *error);
/// Variabili globali (MySQL: SHOW GLOBAL VARIABLES; PostgreSQL: pg_settings).
bool variables(Connection *connection, QList<ServerVariable> *out, DbError *error);
/// Stato del server (MySQL: SHOW GLOBAL STATUS; PostgreSQL: avvio, versione e
/// totali di pg_stat_database).
bool status(Connection *connection, QList<ServerVariable> *out, DbError *error);
/// Termina il processo (MySQL: KILL; PostgreSQL: pg_terminate_backend).
bool endProcess(Connection *connection, qlonglong id, DbError *error);
/// Processo della connessione stessa; -1 se non si legge.
qlonglong ownProcessId(Connection *connection, DbError *error);

} // namespace ServerMonitor

} // namespace SQLNav::Core
