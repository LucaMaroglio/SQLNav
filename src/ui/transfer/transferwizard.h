// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QDialog>
#include <QPointer>
#include <QUuid>

#include <atomic>
#include <functional>
#include <memory>

class QComboBox;
class QFormLayout;
class QLabel;
class QPlainTextEdit;
class QProgressBar;
class QPushButton;
class QStackedWidget;

namespace SQLNav::Core
{
class Connection;
}

namespace SQLNav::Ui
{

class ConnectionManager;

/// Procedura a passi per import ed export: titolo "Passo (n/N)" e
/// descrizione in alto, pulsanti Indietro, Continua, Avvia e Chiudi in basso.
/// L'ultimo passo è la pagina di avvio (contatori, registro, barra), creata
/// con addRunPage(). Il lavoro gira su una connessione dedicata: Chiudi
/// diventa Ferma mentre è in corso.
class TransferWizard : public QDialog
{
    Q_OBJECT

public:
    TransferWizard(ConnectionManager *manager, const QUuid &connection, const QString &title, QWidget *parent = nullptr);
    ~TransferWizard() override;

    int currentPage() const;
    int pageCount() const;
    /// Passa a una pagina (per i test): come Continua, con le verifiche.
    bool goTo(int page);
    bool isRunning() const
    {
        return m_running;
    }
    bool succeeded() const
    {
        return m_succeeded;
    }
    QString logText() const;

    QPushButton *backButton() const
    {
        return m_back;
    }
    QPushButton *nextButton() const
    {
        return m_next;
    }
    QPushButton *startButton() const
    {
        return m_start;
    }

Q_SIGNALS:
    void finished(bool ok);

protected:
    /// Aggiunge una pagina; restituisce il suo indice.
    int addPage(const QString &title, const QString &description, QWidget *page);
    /// Pagina di avvio con i contatori indicati (etichette); i valori si
    /// impostano con setCounter().
    int addRunPage(const QString &title, const QStringList &counters);
    void setCounter(int index, const QString &value);

    /// Prima di lasciare la pagina in avanti; false = si resta (il messaggio
    /// lo mostra la sottoclasse).
    virtual bool validatePage(int page)
    {
        Q_UNUSED(page)
        return true;
    }
    /// Pagina mostrata (dopo Continua o Indietro).
    virtual void pageShown(int page)
    {
        Q_UNUSED(page)
    }
    /// Pagine da saltare (per esempio le opzioni che non valgono per il formato).
    virtual bool isPageSkipped(int page) const
    {
        Q_UNUSED(page)
        return false;
    }
    /// Avvio: la sottoclasse chiama runJob().
    virtual void startTransfer() = 0;

    /// Esegue work sulla connessione dedicata, nel thread di lavoro. work
    /// restituisce l'esito e compila fatal; post() riporta gli aggiornamenti
    /// nel thread dell'interfaccia.
    using Post = std::function<void(std::function<void(TransferWizard *)>)>;
    void runJob(const QString &database, std::function<bool(Core::Connection *, const Post &post, const std::atomic_bool *stop, QString *fatal)> work);
    /// Al termine (thread dell'interfaccia), prima del messaggio finale.
    virtual void jobFinished(bool ok, const QString &fatal)
    {
        Q_UNUSED(ok)
        Q_UNUSED(fatal)
    }

    void appendLog(const QString &line);
    void setProgress(qint64 value, qint64 maximum);
    /// Aggiorna lo stato dei pulsanti (per esempio dopo un cambio nella pagina).
    void updateButtons();
    /// Pagina corrente pronta per Continua/Avvia.
    virtual bool canContinue(int page) const
    {
        Q_UNUSED(page)
        return true;
    }

    /// Mostra la prima pagina: alla fine del costruttore della sottoclasse.
    void begin();

    void closeEvent(QCloseEvent *event) override;
    void reject() override;

    QPointer<ConnectionManager> m_manager;
    QUuid m_connection;

private:
    void showPage(int page);
    int nextPage(int from, int step) const;
    void stop();
    void askStop();

    const QString m_key;
    const QString m_title;
    std::shared_ptr<std::atomic_bool> m_stop;
    bool m_running = false;
    bool m_succeeded = false;
    bool m_started = false;
    bool m_closeWhenDone = false;

    QLabel *m_heading = nullptr;
    QLabel *m_description = nullptr;
    QStackedWidget *m_stack = nullptr;
    QStringList m_titles;
    QStringList m_descriptions;
    QList<QLabel *> m_counters;
    QPlainTextEdit *m_log = nullptr;
    QProgressBar *m_progress = nullptr;
    QPushButton *m_back = nullptr;
    QPushButton *m_next = nullptr;
    QPushButton *m_start = nullptr;
    QPushButton *m_close = nullptr;
};

/// Codifiche dei file: le più comuni in testa, poi tutte quelle disponibili.
void fillEncodings(QComboBox *combo, const QString &current);

/// Delimitatori di campo e qualificatori di testo proposti, con il nome.
void fillDelimiters(QComboBox *combo, QChar current);
void fillQuotes(QComboBox *combo, QChar current);
QChar comboChar(const QComboBox *combo);
void setComboChar(QComboBox *combo, QChar ch);

} // namespace SQLNav::Ui
