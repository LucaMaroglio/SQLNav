// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "core/connection/connectionprofile.h"

#include <QList>
#include <QObject>

namespace SQLNav::Core
{

/// Elenco dei profili di connessione, salvato in un file JSON
/// (predefinito: ~/.config/sqlnav/connections.json). Non contiene password.
class ConnectionStore : public QObject
{
    Q_OBJECT

public:
    explicit ConnectionStore(QObject *parent = nullptr);

    /// Percorso predefinito del file delle connessioni.
    static QString defaultPath();

    void setPath(const QString &path);
    QString path() const;

    /// Carica dal file. Un file assente equivale a un elenco vuoto.
    bool load(QString *error = nullptr);
    /// Salva su file in modo atomico (QSaveFile).
    bool save(QString *error = nullptr) const;

    const QList<ConnectionProfile> &profiles() const;
    const ConnectionProfile *find(const QUuid &id) const;

    /// Aggiunge o sostituisce (per id) e salva.
    bool upsert(const ConnectionProfile &profile, QString *error = nullptr);
    bool remove(const QUuid &id, QString *error = nullptr);

    /// Esporta i profili indicati (tutti se vuoto) senza password.
    bool exportTo(const QString &file, const QList<QUuid> &ids, QString *error = nullptr) const;
    /// Importa da file; ai profili con id già presente assegna un nuovo id.
    /// Restituisce il numero di profili importati, -1 in caso di errore.
    int importFrom(const QString &file, QString *error = nullptr);

    /// Serializzazione del formato file (usata anche da export/import).
    static QByteArray toJsonDocument(const QList<ConnectionProfile> &profiles);
    static bool fromJsonDocument(const QByteArray &data, QList<ConnectionProfile> *out, QString *error);

Q_SIGNALS:
    void changed();

private:
    QString m_path;
    QList<ConnectionProfile> m_profiles;
};

} // namespace SQLNav::Core
