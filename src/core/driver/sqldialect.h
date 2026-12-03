// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "core/driver/engine.h"

#include <QString>
#include <QVariant>

namespace SQLNav::Core
{

/// Regole di scrittura dell'SQL per un motore: identificatori, letterali,
/// LIMIT. È un valore copiabile, usabile da qualsiasi thread (non tocca la
/// connessione); si ottiene da Connection::dialect().
class SqlDialect
{
public:
    /// noBackslashEscapes: MySQL/MariaDB con sql_mode NO_BACKSLASH_ESCAPES
    /// (il backslash nei letterali non è un carattere di escape).
    explicit SqlDialect(Engine engine = Engine::SQLite, bool noBackslashEscapes = false);

    Engine engine() const
    {
        return m_engine;
    }

    /// `nome` (MySQL/MariaDB) o "nome" (PostgreSQL, SQLite).
    QString identifier(const QString &name) const;
    /// Nome qualificato: `db`.`t` (MySQL), "schema"."t" (PostgreSQL), "main"."t" (SQLite).
    /// container: database (MySQL, SQLite) o schema (PostgreSQL); vuoto = non qualificato.
    QString qualified(const QString &container, const QString &name) const;

    /// Letterale stringa con l'escape corretto.
    QString stringLiteral(const QString &value) const;
    /// Letterale binario: X'..' (MySQL, SQLite) o decode('..', 'hex') (PostgreSQL).
    QString binaryLiteral(const QByteArray &value) const;
    /// Letterale per un valore qualsiasi: QVariant non valido o nullo → NULL,
    /// QByteArray → binario, interi e decimali → numero, il resto → stringa.
    QString literal(const QVariant &value) const;

    /// Clausola di paginazione ("LIMIT 0,1000" o "LIMIT 1000 OFFSET 0").
    /// count < 0 = senza limite (stringa vuota se anche offset è 0).
    QString limitClause(qint64 offset, qint64 count) const;

    /// Espressione testuale di una colonna, per LIKE e confronti con ''.
    /// PostgreSQL: col::text (LIKE non si applica ai tipi non testuali).
    QString asText(const QString &quotedColumn) const;
    /// Operatore LIKE senza distinzione maiuscole/minuscole: ILIKE in PostgreSQL;
    /// LIKE altrove (MySQL dipende dalla collation; SQLite lo è già per ASCII).
    QString likeOperator() const;

    QString beginTransaction() const;

private:
    Engine m_engine;
    bool m_noBackslashEscapes;
};

} // namespace SQLNav::Core
