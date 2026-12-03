// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "core/driver/engine.h"

#include <QWidget>

class QLabel;
class QPlainTextEdit;
class QTabWidget;

namespace KSyntaxHighlighting
{
class Repository;
class SyntaxHighlighter;
}

namespace SQLNav::Ui
{

/// Pannello informazioni (destra): scheda "Generale" con le proprietà
/// dell'elemento selezionato e scheda "DDL" con l'SQL che lo ricrea.
class InfoPane : public QWidget
{
    Q_OBJECT

protected:
    /// Cambio di palette (tema chiaro/scuro): aggiorna i colori della sintassi.
    void changeEvent(QEvent *event) override;

public:
    explicit InfoPane(QWidget *parent = nullptr);
    ~InfoPane() override;

    /// Contenuto HTML della scheda Generale; welcome: con il logo sopra
    /// (nessun elemento selezionato).
    void setGeneral(const QString &html, bool welcome = false);

    /// Scheda DDL: non disponibile per l'elemento selezionato.
    void clearDdl();
    void setDdlLoading();
    void setDdl(const QString &sql, Core::Engine engine);
    void setDdlError(const QString &message);

private:
    void setDdlText(const QString &text, bool sql);
    void updateLogo();

    QTabWidget *m_tabs;
    QLabel *m_logo;
    QLabel *m_general;
    QPlainTextEdit *m_ddl;
    std::unique_ptr<KSyntaxHighlighting::Repository> m_repository;
    KSyntaxHighlighting::SyntaxHighlighter *m_highlighter;
    Core::Engine m_engine = Core::Engine::SQLite;
};

} // namespace SQLNav::Ui
