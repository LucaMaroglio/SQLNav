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

public:
    explicit InfoPane(QWidget *parent = nullptr);
    ~InfoPane() override;

    /// Contenuto HTML della scheda Generale.
    void setGeneral(const QString &html);

    /// Scheda DDL: non disponibile per l'elemento selezionato.
    void clearDdl();
    void setDdlLoading();
    void setDdl(const QString &sql, Core::Engine engine);
    void setDdlError(const QString &message);

private:
    void setDdlText(const QString &text, bool sql);

    QTabWidget *m_tabs;
    QLabel *m_general;
    QPlainTextEdit *m_ddl;
    std::unique_ptr<KSyntaxHighlighting::Repository> m_repository;
    KSyntaxHighlighting::SyntaxHighlighter *m_highlighter;
    Core::Engine m_engine = Core::Engine::SQLite;
};

} // namespace SQLNav::Ui
