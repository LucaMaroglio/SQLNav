// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QDialog>

class QLabel;
class QProgressBar;
class QPushButton;

namespace SQLNav::Core
{
class Updater;
}

namespace SQLNav::Ui
{

/// Finestra degli aggiornamenti: nuova versione, avanzamento, riavvio. Non è
/// modale: si può continuare a lavorare, anche durante l'installazione.
class UpdateDialog : public QDialog
{
    Q_OBJECT

public:
    UpdateDialog(Core::Updater *updater, QWidget *parent);

    /// Controllo chiesto dall'utente: mostra anche "nessun aggiornamento" e gli errori.
    void checkNow();

Q_SIGNALS:
    void restartRequested();

private:
    void updateState();
    void updateProgress(qint64 received, qint64 total);
    /// Mostra la finestra senza togliere il fuoco a chi sta scrivendo; se è
    /// aperta una finestra modale, aspetta che si chiuda.
    void notify();

    Core::Updater *m_updater;
    bool m_requested = false; // controllo chiesto dall'utente

    QLabel *m_title;
    QLabel *m_text;
    QLabel *m_notes;
    QWidget *m_activity;
    QProgressBar *m_progress;
    QLabel *m_amount;
    QPushButton *m_updateButton;
    QPushButton *m_restartButton;
    QPushButton *m_pageButton;
    QPushButton *m_stopButton;
    QPushButton *m_closeButton;
};

} // namespace SQLNav::Ui
