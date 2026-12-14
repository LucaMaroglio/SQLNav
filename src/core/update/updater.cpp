// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "core/update/updater.h"

#include <KLocalizedString>

#include <QDir>
#include <QFutureWatcher>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QtConcurrent>

namespace SQLNav::Core
{

namespace
{
constexpr int kCheckTimeoutMs = 15000;
constexpr int kDownloadTimeoutMs = 30000; // senza ricevere dati
constexpr qint64 kMaxReleaseSize = 4 * 1024 * 1024;

QString networkError(const QNetworkReply *reply)
{
    // Le richieste annullate da SQLNav non arrivano qui: resta il tempo scaduto.
    return reply->error() == QNetworkReply::OperationCanceledError ? i18n("The server did not answer in time.") : reply->errorString();
}
} // namespace

bool runUpdateCommand(const QString &program, const QStringList &arguments, const std::atomic_bool &stop, QString *error)
{
    QProcess process;
    process.setProcessChannelMode(QProcess::MergedChannels);
    process.setStandardInputFile(QProcess::nullDevice());
    process.start(program, arguments);
    if (!process.waitForStarted()) {
        *error = i18n("Cannot run %1: %2", program, process.errorString());
        return false;
    }
    while (!process.waitForFinished(200)) {
        if (process.state() == QProcess::NotRunning) {
            break;
        }
        if (stop) {
            process.terminate();
            if (!process.waitForFinished(5000)) {
                process.kill();
                process.waitForFinished();
            }
            *error = i18n("The update was interrupted.");
            return false;
        }
    }
    if (process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0) {
        return true;
    }
    // Le ultime righe dicono il motivo; prima c'è l'avanzamento.
    const QString output = QString::fromLocal8Bit(process.readAll()).trimmed().right(600);
    *error = output.isEmpty() ? i18n("%1 failed with exit code %2.", program, process.exitCode()) : output;
    return false;
}

Updater::Updater(const QString &currentVersion,
                 const QUrl &latestRelease,
                 const QString &downloadDir,
                 std::unique_ptr<UpdateInstaller> installer,
                 QObject *parent)
    : QObject(parent)
    , m_currentVersion(currentVersion)
    , m_latestRelease(latestRelease)
    , m_downloadDir(downloadDir)
    , m_installer(std::move(installer))
{
}

Updater::~Updater()
{
    // L'installazione usa questo oggetto: si ferma e si attende che abbia finito.
    m_stop = true;
    m_installation.waitForFinished();
    if (m_download) {
        m_download->disconnect(this);
        m_download->abort();
        m_file.close();
        m_file.remove();
    }
}

Updater::State Updater::state() const
{
    return m_state;
}

QString Updater::currentVersion() const
{
    return m_currentVersion;
}

QString Updater::newVersion() const
{
    return m_release ? m_release->version.toString() : QString();
}

QUrl Updater::releasePage() const
{
    return m_release ? m_release->page : QUrl();
}

QString Updater::errorMessage() const
{
    return m_error;
}

bool Updater::canUpdate() const
{
    return package().has_value();
}

std::optional<ReleaseAsset> Updater::package() const
{
    if (!m_release || !m_installer->canInstall()) {
        return std::nullopt;
    }
    std::optional<ReleaseAsset> found = m_release->package(m_installer->packageName(newVersion()));
    if (found && found->url.scheme() != m_latestRelease.scheme()) {
        return std::nullopt; // mai da https a http
    }
    return found;
}

void Updater::setState(State state, const QString &error)
{
    m_state = state;
    m_error = error;
    Q_EMIT stateChanged(state);
}

QNetworkReply *Updater::get(QNetworkRequest &request, int timeoutMs)
{
    if (!m_network) {
        m_network = new QNetworkAccessManager(this);
    }
    request.setTransferTimeout(timeoutMs);
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("SQLNav/%1").arg(m_currentVersion));
    return m_network->get(request);
}

void Updater::check()
{
    switch (m_state) {
    case State::Checking:
    case State::Downloading:
    case State::Installing:
    case State::Ready:
        return;
    default:
        break;
    }
    m_release.reset();
    setState(State::Checking);
    QNetworkRequest request(m_latestRelease);
    request.setRawHeader("Accept", "application/vnd.github+json");
    QNetworkReply *reply = get(request, kCheckTimeoutMs);
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        checkFinished(reply);
    });
}

void Updater::checkFinished(QNetworkReply *reply)
{
    reply->deleteLater();
    if (reply->error() != QNetworkReply::NoError) {
        setState(State::CheckFailed, networkError(reply));
        return;
    }
    const std::optional<Release> release = parseRelease(reply->read(kMaxReleaseSize));
    if (!release || release->page.scheme() != m_latestRelease.scheme()) {
        setState(State::CheckFailed, i18n("The reply from GitHub is not valid."));
        return;
    }
    const QVersionNumber current = parseVersion(m_currentVersion);
    if (current.isNull() || release->version.normalized() <= current.normalized()) {
        setState(State::UpToDate);
        return;
    }
    m_release = release;
    setState(State::Available);
}

void Updater::update()
{
    const std::optional<ReleaseAsset> found = package();
    if ((m_state != State::Available && m_state != State::UpdateFailed) || !found) {
        return;
    }
    m_package = *found;

    QDir dir(m_downloadDir);
    dir.removeRecursively(); // resti di uno scaricamento precedente
    m_file.setFileName(dir.filePath(m_package.name));
    if (!dir.mkpath(QStringLiteral(".")) || !m_file.open(QIODevice::WriteOnly)) {
        setState(State::UpdateFailed, i18n("Cannot write %1: %2", m_file.fileName(), m_file.errorString()));
        return;
    }
    m_hash.reset();
    setState(State::Downloading);
    Q_EMIT downloadProgress(0, m_package.size);

    QNetworkRequest request(m_package.url);
    QNetworkReply *reply = get(request, kDownloadTimeoutMs);
    m_download = reply;
    connect(reply, &QNetworkReply::readyRead, this, [this, reply] {
        storeChunk(reply);
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        downloadFinished(reply);
    });
}

void Updater::cancelDownload()
{
    if (m_state == State::Downloading && m_download) {
        failDownload(m_download, QString());
        setState(State::Available);
    }
}

/// Ferma lo scaricamento e ne elimina il file; con error passa a UpdateFailed.
void Updater::failDownload(QNetworkReply *reply, const QString &error)
{
    m_download.clear();
    reply->disconnect(this);
    reply->abort();
    reply->deleteLater();
    m_file.close();
    m_file.remove();
    if (!error.isEmpty()) {
        setState(State::UpdateFailed, error);
    }
}

bool Updater::storeChunk(QNetworkReply *reply)
{
    const QByteArray data = reply->readAll();
    if (data.isEmpty()) {
        return true;
    }
    m_hash.addData(data);
    if (m_file.write(data) != data.size()) {
        failDownload(reply, i18n("Cannot write %1: %2", m_file.fileName(), m_file.errorString()));
        return false;
    }
    if (m_file.pos() > m_package.size) {
        failDownload(reply, i18n("The downloaded file does not match the one published on GitHub."));
        return false;
    }
    Q_EMIT downloadProgress(m_file.pos(), m_package.size);
    return true;
}

void Updater::downloadFinished(QNetworkReply *reply)
{
    if (reply->error() != QNetworkReply::NoError) {
        failDownload(reply, networkError(reply));
        return;
    }
    if (!storeChunk(reply)) {
        return;
    }
    if (!m_file.flush()) {
        failDownload(reply, i18n("Cannot write %1: %2", m_file.fileName(), m_file.errorString()));
        return;
    }
    if (m_file.pos() != m_package.size || m_hash.result() != m_package.sha256) {
        failDownload(reply, i18n("The downloaded file does not match the one published on GitHub."));
        return;
    }
    m_download.clear();
    reply->deleteLater();
    m_file.close();
    install();
}

void Updater::install()
{
    setState(State::Installing);
    auto result = std::make_shared<std::pair<bool, QString>>(false, QString());
    auto *watcher = new QFutureWatcher<void>(this);
    connect(watcher, &QFutureWatcher<void>::finished, this, [this, watcher, result] {
        watcher->deleteLater();
        if (result->first) {
            setState(State::Ready);
        } else {
            m_file.remove();
            setState(State::UpdateFailed, result->second);
        }
    });
    m_installation = QtConcurrent::run([this, result, package = m_file.fileName(), version = newVersion()] {
        result->first = m_installer->prepare(package, version, m_stop, &result->second);
    });
    watcher->setFuture(m_installation);
}

void Updater::setRestart(bool restart)
{
    m_restart = restart;
}

bool Updater::finish(QString *error)
{
    return m_state != State::Ready || m_installer->finish(m_restart, error);
}

} // namespace SQLNav::Core
