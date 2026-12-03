// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QDateTime>
#include <QList>
#include <QString>

namespace SQLNav::Core
{

/// Istruzione eseguita dall'editor SQL.
struct HistoryEntry {
    QDateTime time;
    QString connection; // nome del profilo
    QString database;
    QString sql;
    bool ok = true;
    qint64 elapsedMs = 0;
    qint64 rows = -1; // righe lette o interessate, -1 se non note
    QString error;
};

/// Cronologia delle query in un file JSON Lines (una voce per riga), leggibile
/// solo dal proprietario: le query possono contenere dati riservati.
/// Il file si accorcia da solo quando supera maxBytes.
class QueryHistory
{
public:
    explicit QueryHistory(QString path, qint64 maxBytes = 4 * 1024 * 1024);

    /// $XDG_DATA_HOME/sqlnav/history.jsonl
    static QString defaultPath();

    const QString &path() const;
    bool append(const HistoryEntry &entry, QString *error = nullptr);
    /// Ultime voci, dalla più recente.
    QList<HistoryEntry> load(int maxEntries = 1000) const;
    bool clear(QString *error = nullptr);

private:
    void trim();

    QString m_path;
    qint64 m_maxBytes;
};

} // namespace SQLNav::Core
