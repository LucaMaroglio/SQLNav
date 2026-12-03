// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "ui/highlight.h"

#include <KSyntaxHighlighting/Definition>
#include <KSyntaxHighlighting/Repository>
#include <KSyntaxHighlighting/SyntaxHighlighter>
#include <KSyntaxHighlighting/Theme>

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

void apply(QPlainTextEdit *edit, const KSyntaxHighlighting::Definition &definition)
{
    auto *highlighter = new KSyntaxHighlighting::SyntaxHighlighter(edit->document());
    highlighter->setTheme(repository().themeForPalette(edit->palette()));
    highlighter->setDefinition(definition);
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
