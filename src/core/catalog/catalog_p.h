// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only
//
// Implementazioni del catalogo per motore (interne a sqlnav_core).

#pragma once

#include "core/catalog/catalog.h"

namespace SQLNav::Core
{

/// Ordina per tipo e poi per nome (senza distinzione di maiuscole).
void sortObjects(QList<ObjectInfo> *objects);

/// Prima cella della prima riga, o stringa vuota.
QString firstValue(const QueryResult &result);

/// Toglie spazi e ";" finali e aggiunge un solo ";".
QString terminated(const QString &statement);

class MySqlCatalog final : public Catalog
{
public:
    explicit MySqlCatalog(Engine engine);
    QList<ObjectKind> kinds() const override;
    QList<ObjectInfo> objects(Connection *connection, const QString &database, const QString &schema, DbError *error) override;
    QList<ColumnInfo> columns(Connection *connection, const ObjectRef &object, DbError *error) override;
    QString ddl(Connection *connection, const ObjectRef &object, DbError *error) override;

private:
    QString indexDdl(Connection *connection, const ObjectRef &object, DbError *error);
    Engine m_engine;
};

class PostgresCatalog final : public Catalog
{
public:
    bool hasSchemas() const override
    {
        return true;
    }
    QList<ObjectKind> kinds() const override;
    QStringList schemas(Connection *connection, DbError *error) override;
    QList<ObjectInfo> objects(Connection *connection, const QString &database, const QString &schema, DbError *error) override;
    QList<ColumnInfo> columns(Connection *connection, const ObjectRef &object, DbError *error) override;
    QString ddl(Connection *connection, const ObjectRef &object, DbError *error) override;

private:
    QString relationOid(Connection *connection, const QString &schema, const QString &name, DbError *error);
    QString tableDdl(Connection *connection, const ObjectRef &object, DbError *error);
    QString indexDdl(Connection *connection, const ObjectRef &object, DbError *error);
    QString sequenceDdl(Connection *connection, const ObjectRef &object, DbError *error);
    /// Indici (esclusi quelli dei vincoli) e trigger di una relazione.
    QString dependentsDdl(Connection *connection, const QString &oid, DbError *error);
};

class SqliteCatalog final : public Catalog
{
public:
    QList<ObjectKind> kinds() const override;
    QList<ObjectInfo> objects(Connection *connection, const QString &database, const QString &schema, DbError *error) override;
    QList<ColumnInfo> columns(Connection *connection, const ObjectRef &object, DbError *error) override;
    QString ddl(Connection *connection, const ObjectRef &object, DbError *error) override;
};

} // namespace SQLNav::Core
