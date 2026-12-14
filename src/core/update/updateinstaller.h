// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QString>
#include <QStringList>

#include <atomic>
#include <memory>

namespace SQLNav::Core
{

/// Installazione di un aggiornamento: la sola parte che cambia da un sistema
/// all'altro. Controllo, scaricamento, verifica e finestre sono comuni.
class UpdateInstaller
{
public:
    virtual ~UpdateInstaller() = default;

    /// Nome del pacchetto di questo sistema fra i file del rilascio.
    virtual QString packageName(const QString &version) const = 0;

    /// Falso se questa copia di SQLNav non si può aggiornare da sé (build dai
    /// sorgenti, cartella non scrivibile…): si propone la pagina del rilascio.
    virtual bool canInstall() const = 0;

    /// Installa il pacchetto già verificato, o lo prepara per finish(). È
    /// eseguita in un altro thread; si interrompe quando stop diventa vero.
    virtual bool prepare(const QString &package, const QString &version, const std::atomic_bool &stop, QString *error) = 0;

    /// Dopo la chiusura delle finestre, con prepare() riuscita: completa
    /// l'aggiornamento e, con restart, avvia la nuova versione.
    virtual bool finish(bool restart, QString *error) = 0;
};

/// Esegue un programma e ne attende la fine, per le implementazioni di
/// prepare(). In caso di errore error contiene i messaggi del programma.
bool runUpdateCommand(const QString &program, const QStringList &arguments, const std::atomic_bool &stop, QString *error);

} // namespace SQLNav::Core

namespace SQLNav::Platform
{

/// Installatore di questo sistema (src/platform/<sistema>/updateinstaller.cpp).
std::unique_ptr<Core::UpdateInstaller> createUpdateInstaller();

} // namespace SQLNav::Platform
