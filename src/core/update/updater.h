// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "core/update/release.h"
#include "core/update/updateinstaller.h"

#include <QCryptographicHash>
#include <QFile>
#include <QFuture>
#include <QObject>
#include <QPointer>

class QNetworkAccessManager;
class QNetworkReply;
class QNetworkRequest;

namespace SQLNav::Core
{

/// Aggiornamento di SQLNav: controllo dell'ultimo rilascio, scaricamento,
/// verifica e installazione. Tutto è asincrono; nessuna parte dell'interfaccia.
class Updater : public QObject
{
    Q_OBJECT

public:
    enum class State {
        Idle,
        Checking,
        UpToDate,
        CheckFailed,
        Available, // c'è una versione più recente
        Downloading,
        Installing,
        Ready, // la nuova versione parte dal prossimo avvio
        UpdateFailed,
    };
    Q_ENUM(State)

    /// latestRelease: indirizzo "releases/latest" dell'API di GitHub.
    /// downloadDir: cartella dei pacchetti scaricati; è riservata e viene svuotata.
    Updater(const QString &currentVersion,
            const QUrl &latestRelease,
            const QString &downloadDir,
            std::unique_ptr<UpdateInstaller> installer,
            QObject *parent = nullptr);
    ~Updater() override;

    State state() const;
    QString currentVersion() const;
    /// Versione trovata dal controllo; vuota se non ce n'è una più recente.
    QString newVersion() const;
    QUrl releasePage() const;
    QString errorMessage() const;
    /// Vero se la nuova versione si può scaricare e installare da qui.
    bool canUpdate() const;

    /// Controlla l'ultimo rilascio; ignorata durante e dopo un aggiornamento.
    void check();
    /// Scarica e installa la versione trovata.
    void update();
    /// Interrompe lo scaricamento e torna a Available.
    void cancelDownload();

    /// Con restart, finish() avvia la nuova versione.
    void setRestart(bool restart);
    /// Da chiamare alla fine di main(), a finestre chiuse: completa
    /// l'aggiornamento pronto, se c'è. Falso in caso di errore.
    bool finish(QString *error);

Q_SIGNALS:
    void stateChanged(SQLNav::Core::Updater::State state);
    void downloadProgress(qint64 received, qint64 total);

private:
    std::optional<ReleaseAsset> package() const;
    void setState(State state, const QString &error = QString());
    QNetworkReply *get(QNetworkRequest &request, int timeoutMs);
    void checkFinished(QNetworkReply *reply);
    bool storeChunk(QNetworkReply *reply);
    void downloadFinished(QNetworkReply *reply);
    void failDownload(QNetworkReply *reply, const QString &error);
    void install();

    const QString m_currentVersion;
    const QUrl m_latestRelease;
    const QString m_downloadDir;
    const std::unique_ptr<UpdateInstaller> m_installer;

    State m_state = State::Idle;
    QString m_error;
    std::optional<Release> m_release; // solo se più recente
    QNetworkAccessManager *m_network = nullptr;

    ReleaseAsset m_package;
    QFile m_file;
    QCryptographicHash m_hash{QCryptographicHash::Sha256};
    QPointer<QNetworkReply> m_download;

    QFuture<void> m_installation;
    std::atomic_bool m_stop = false;
    bool m_restart = false;
};

} // namespace SQLNav::Core
