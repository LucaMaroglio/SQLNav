// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "ui/highlight.h"

#include <KSyntaxHighlighting/Definition>
#include <KSyntaxHighlighting/Repository>
#include <KSyntaxHighlighting/SyntaxHighlighter>
#include <KSyntaxHighlighting/Theme>

#include <QEvent>
#include <QPlainTextEdit>

namespace SQLNav::Ui
{

namespace
{
KSyntaxHighlighting::Repository &repository()
{
    static KSyntaxHighlighting::Repository repo;
    return repo;
}

/// Aggiorna il tema della sintassi quando cambia la palette (chiaro/scuro).
class PaletteWatcher : public QObject
{
public:
    PaletteWatcher(QPlainTextEdit *edit, KSyntaxHighlighting::SyntaxHighlighter *highlighter)
        : QObject(edit)
        , m_highlighter(highlighter)
    {
        edit->installEventFilter(this);
    }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (event->type() == QEvent::PaletteChange) {
            m_highlighter->setTheme(repository().themeForPalette(static_cast<QWidget *>(watched)->palette()));
            m_highlighter->rehighlight();
        }
        return false;
    }

private:
    KSyntaxHighlighting::SyntaxHighlighter *m_highlighter;
};

void apply(QPlainTextEdit *edit, const KSyntaxHighlighting::Definition &definition)
{
    auto *highlighter = new KSyntaxHighlighting::SyntaxHighlighter(edit->document());
    highlighter->setTheme(repository().themeForPalette(edit->palette()));
    highlighter->setDefinition(definition);
    new PaletteWatcher(edit, highlighter);
}
} // namespace

void highlightSql(QPlainTextEdit *edit, Core::Engine engine)
{
    QString name = QStringLiteral("SQL");
    if (Core::isMySqlFamily(engine)) {
        name = QStringLiteral("SQL (MySQL)");
    } else if (engine == Core::Engine::PostgreSQL) {
        name = QStringLiteral("SQL (PostgreSQL)");
    }
    auto def = repository().definitionForName(name);
    apply(edit, def.isValid() ? def : repository().definitionForName(QStringLiteral("SQL")));
}

void highlightJson(QPlainTextEdit *edit)
{
    apply(edit, repository().definitionForName(QStringLiteral("JSON")));
}

} // namespace SQLNav::Ui
