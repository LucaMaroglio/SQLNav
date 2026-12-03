// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "core/connection/secretstore.h"

#include <qt6keychain/keychain.h>

#include <QMetaObject>

namespace SQLNav::Core
{

namespace
{
const QString kService = QStringLiteral("SQLNav");
}

KeychainSecretStore::KeychainSecretStore(QObject *parent)
    : SecretStore(parent)
{
}

void KeychainSecretStore::read(const QString &key, ReadCallback callback)
{
    auto *job = new QKeychain::ReadPasswordJob(kService, this);
    job->setAutoDelete(true);
    job->setKey(key);
    connect(job, &QKeychain::Job::finished, this, [job, callback](QKeychain::Job *) {
        if (job->error() == QKeychain::NoError) {
            callback(true, job->textData(), QString());
        } else if (job->error() == QKeychain::EntryNotFound) {
            callback(false, QString(), QString());
        } else {
            callback(false, QString(), job->errorString());
        }
    });
    job->start();
}

void KeychainSecretStore::write(const QString &key, const QString &value, DoneCallback callback)
{
    auto *job = new QKeychain::WritePasswordJob(kService, this);
    job->setAutoDelete(true);
    job->setKey(key);
    job->setTextData(value);
    connect(job, &QKeychain::Job::finished, this, [job, callback](QKeychain::Job *) {
        callback(job->error() == QKeychain::NoError, job->errorString());
    });
    job->start();
}

void KeychainSecretStore::remove(const QString &key, DoneCallback callback)
{
    auto *job = new QKeychain::DeletePasswordJob(kService, this);
    job->setAutoDelete(true);
    job->setKey(key);
    connect(job, &QKeychain::Job::finished, this, [job, callback](QKeychain::Job *) {
        const bool ok = job->error() == QKeychain::NoError || job->error() == QKeychain::EntryNotFound;
        callback(ok, ok ? QString() : job->errorString());
    });
    job->start();
}

// Le callback vengono rinviate al ciclo di eventi, come per il portachiavi reale.
void MemorySecretStore::read(const QString &key, ReadCallback callback)
{
    const bool found = m_values.contains(key);
    const QString value = m_values.value(key);
    QMetaObject::invokeMethod(
        this,
        [callback, found, value] {
            callback(found, value, QString());
        },
        Qt::QueuedConnection);
}

void MemorySecretStore::write(const QString &key, const QString &value, DoneCallback callback)
{
    m_values.insert(key, value);
    QMetaObject::invokeMethod(
        this,
        [callback] {
            callback(true, QString());
        },
        Qt::QueuedConnection);
}

void MemorySecretStore::remove(const QString &key, DoneCallback callback)
{
    m_values.remove(key);
    QMetaObject::invokeMethod(
        this,
        [callback] {
            callback(true, QString());
        },
        Qt::QueuedConnection);
}

} // namespace SQLNav::Core
