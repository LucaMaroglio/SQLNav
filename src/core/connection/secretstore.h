// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QHash>
#include <QObject>
#include <QString>

#include <functional>

namespace SQLNav::Core
{

/// Archivio dei segreti (password). Le operazioni sono asincrone: la callback
/// viene chiamata nel thread dell'oggetto, tramite il suo ciclo di eventi.
class SecretStore : public QObject
{
    Q_OBJECT

public:
    using ReadCallback = std::function<void(bool found, const QString &value, const QString &error)>;
    using DoneCallback = std::function<void(bool ok, const QString &error)>;

    using QObject::QObject;

    virtual void read(const QString &key, ReadCallback callback) = 0;
    virtual void write(const QString &key, const QString &value, DoneCallback callback) = 0;
    virtual void remove(const QString &key, DoneCallback callback) = 0;
};

/// Portachiavi di sistema tramite QtKeychain (KWallet o Secret Service su Plasma).
class KeychainSecretStore final : public SecretStore
{
    Q_OBJECT

public:
    explicit KeychainSecretStore(QObject *parent = nullptr);

    void read(const QString &key, ReadCallback callback) override;
    void write(const QString &key, const QString &value, DoneCallback callback) override;
    void remove(const QString &key, DoneCallback callback) override;
};

/// Segreti solo in memoria: per i test e quando il portachiavi non è disponibile.
class MemorySecretStore final : public SecretStore
{
    Q_OBJECT

public:
    using SecretStore::SecretStore;

    void read(const QString &key, ReadCallback callback) override;
    void write(const QString &key, const QString &value, DoneCallback callback) override;
    void remove(const QString &key, DoneCallback callback) override;

private:
    QHash<QString, QString> m_values;
};

} // namespace SQLNav::Core
