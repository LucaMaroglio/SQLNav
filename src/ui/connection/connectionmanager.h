// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "core/connection/connectionstore.h"
#include "core/connection/secretstore.h"
#include "core/connection/session.h"

#include <QHash>
#include <QObject>
#include <QPointer>
#include <QUuid>

#include <functional>
#include <memory>

class QWidget;

namespace SQLNav::Ui
{

/// Stato delle connessioni aperte e accesso a profili e segreti.
/// Le operazioni bloccanti (apertura, elenco database) girano in un thread di
/// lavoro; i risultati tornano nel thread della GUI tramite segnali.
class ConnectionManager : public QObject
{
    Q_OBJECT

public:
    enum class State {
        Closed,
        Opening,
        Open,
    };

    struct Info {
        State state = State::Closed;
        QString serverVersion;
        QString tls;
        QStringList databases;
        QString lastError;
    };

    /// secrets: archivio dei segreti; se nullo si usa il portachiavi di sistema.
    /// Il gestore ne diventa proprietario.
    explicit ConnectionManager(QObject *parent = nullptr, Core::SecretStore *secrets = nullptr);
    ~ConnectionManager() override;

    Core::ConnectionStore *store();
    Core::SecretStore *secrets();

    Info info(const QUuid &id) const;
    bool isOpen(const QUuid &id) const;

    /// Apre la connessione; chiede password e conferme a `parent` se servono.
    void open(const QUuid &id, QWidget *parent);
    void close(const QUuid &id);
    void closeAll();
    /// Rilegge l'elenco dei database di una connessione aperta.
    void refresh(const QUuid &id);

    /// Elimina il profilo e le sue password.
    bool removeProfile(const QUuid &id, QString *error);
    /// Salva profilo e password (vuota = eliminata dal portachiavi).
    bool saveProfile(const Core::ConnectionProfile &profile, const Core::Secrets &secrets, QString *error);

    /// Legge dal portachiavi le password salvate di un profilo.
    void loadSecrets(const Core::ConnectionProfile &profile, std::function<void(const Core::Secrets &)> callback);

    /// Esegue open() della sessione in un thread di lavoro, gestendo la conferma
    /// della chiave SSH sconosciuta. Usato anche da "Prova connessione".
    struct TestOutcome {
        bool ok = false;
        bool cancelled = false; // l'utente ha rifiutato la chiave SSH
        QString error;
        QString serverVersion;
        QString tls;
        QStringList databases;
    };
    static void openSessionAsync(std::shared_ptr<Core::Session> session,
                                 const Core::Secrets &secrets,
                                 QWidget *parent,
                                 QObject *context,
                                 std::function<void(const TestOutcome &)> done,
                                 bool keepOpen = true,
                                 bool sqliteCreate = false,
                                 bool acceptUnknownHostKey = false);

Q_SIGNALS:
    void stateChanged(const QUuid &id);
    void openFailed(const QUuid &id, const QString &message);

private:
    void setState(const QUuid &id, State state);
    void startOpen(const QUuid &id, const Core::Secrets &secrets, QPointer<QWidget> parent);

    Core::ConnectionStore *m_store;
    Core::SecretStore *m_secrets;
    QHash<QUuid, std::shared_ptr<Core::Session>> m_sessions;
    QHash<QUuid, Info> m_info;
};

} // namespace SQLNav::Ui
