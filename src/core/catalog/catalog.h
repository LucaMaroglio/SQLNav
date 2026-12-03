// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "core/driver/connection.h"
#include "core/driver/engine.h"

#include <QList>
#include <QString>
#include <QStringList>
#include <QVariant>

#include <memory>
#include <utility>

namespace SQLNav::Core
{

/// Tipi di oggetto mostrati nel navigatore e nella lista oggetti.
enum class ObjectKind {
    Table,
    View,
    MaterializedView, // PostgreSQL
    Function,
    Procedure,
    Trigger,
    Index,
    Sequence, // PostgreSQL
};

QString objectKindId(ObjectKind kind);

/// Riferimento a un oggetto del catalogo.
///
/// - MySQL/MariaDB: database = schema del server; schema vuoto.
/// - PostgreSQL: database e schema.
/// - SQLite: database = nome dello schema SQLite ("main" o un database collegato).
struct ObjectRef {
    QString database;
    QString schema;
    ObjectKind kind = ObjectKind::Table;
    QString name;
    QString table; // trigger e indici: tabella di appartenenza
    QString arguments; // funzioni PostgreSQL: argomenti, per distinguere gli overload

    /// Nome da mostrare: per le funzioni PostgreSQL include gli argomenti.
    QString displayName() const;
    bool operator==(const ObjectRef &other) const = default;
};

/// Oggetto con le sue proprietà (dipendono dal motore e dal tipo).
///
/// Chiavi delle proprietà (valori già pronti da mostrare, come stringhe o numeri):
///   rows, engine, dataLength, indexLength, size, autoIncrement, created, updated,
///   collation, comment, owner, rootPage, hasIndexes, hasTriggers, withoutRowid,
///   definer, security, checkOption, updatable, returns, language, arguments,
///   table, timing, event, unique, primary, method, columns, dataType, start,
///   increment, minValue, maxValue, cycle
struct ObjectInfo {
    ObjectRef ref;
    QList<std::pair<QString, QVariant>> properties;

    QVariant property(const QString &key) const;
    void set(const QString &key, const QVariant &value);
};

/// Colonna di una tabella o vista.
struct ColumnInfo {
    QString name;
    QString type;
    bool nullable = true;
    QVariant defaultValue; // espressione SQL; QVariant() = nessun default
    bool primaryKey = false;
    QString extra; // es. auto_increment, identity, generated
    QString collation;
    QString comment;
};

/// Codice di DbError quando il server non mostra la definizione dell'oggetto
/// all'utente (es. MySQL 8: routine di un altro definer senza SHOW_ROUTINE).
inline constexpr int DefinitionNotVisibleError = -1001;

/// Lettura dei metadati di un database. Le funzioni sono bloccanti: vanno
/// chiamate da un thread di lavoro, con la connessione giusta per il database
/// (Session::connectionFor) e con il lock della sessione.
class Catalog
{
public:
    virtual ~Catalog() = default;

    static std::unique_ptr<Catalog> create(Engine engine);

    /// true se gli oggetti stanno in schemi dentro il database (PostgreSQL).
    virtual bool hasSchemas() const
    {
        return false;
    }

    /// Tipi di oggetto gestiti dal motore.
    virtual QList<ObjectKind> kinds() const = 0;

    /// Schemi del database corrente della connessione (solo PostgreSQL),
    /// esclusi quelli di sistema.
    virtual QStringList schemas(Connection *connection, DbError *error);

    /// Tutti gli oggetti di un database (o di uno schema per PostgreSQL),
    /// ordinati per tipo e nome.
    virtual QList<ObjectInfo> objects(Connection *connection, const QString &database, const QString &schema, DbError *error) = 0;

    /// Colonne di una tabella o vista.
    virtual QList<ColumnInfo> columns(Connection *connection, const ObjectRef &object, DbError *error) = 0;

    /// Istruzioni SQL che ricreano l'oggetto. Per una tabella include indici e
    /// trigger. Ogni istruzione termina con ";".
    virtual QString ddl(Connection *connection, const ObjectRef &object, DbError *error) = 0;

protected:
    /// Esegue una query di servizio; restituisce false e compila error se fallisce.
    static bool query(Connection *connection, const QString &sql, QueryResult *result, DbError *error);
};

} // namespace SQLNav::Core
