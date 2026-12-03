// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "ui/info/infopane.h"

#include <KLocalizedString>
#include <KSyntaxHighlighting/Definition>
#include <KSyntaxHighlighting/Repository>
#include <KSyntaxHighlighting/SyntaxHighlighter>
#include <KSyntaxHighlighting/Theme>

#include <QFontDatabase>
#include <QLabel>
#include <QPlainTextEdit>
#include <QScrollArea>
#include <QTabWidget>
#include <QVBoxLayout>

namespace SQLNav::Ui
{

using namespace SQLNav::Core;

namespace
{
/// Definizione di sintassi per il dialetto, con ripiego su "SQL".
KSyntaxHighlighting::Definition definitionFor(const KSyntaxHighlighting::Repository &repo, Engine engine)
{
    QString name = QStringLiteral("SQL");
    if (isMySqlFamily(engine)) {
        name = QStringLiteral("SQL (MySQL)");
    } else if (engine == Engine::PostgreSQL) {
        name = QStringLiteral("SQL (PostgreSQL)");
    }
    auto def = repo.definitionForName(name);
    return def.isValid() ? def : repo.definitionForName(QStringLiteral("SQL"));
}
} // namespace

InfoPane::InfoPane(QWidget *parent)
    : QWidget(parent)
    , m_tabs(new QTabWidget(this))
    , m_general(new QLabel)
    , m_ddl(new QPlainTextEdit)
    , m_repository(std::make_unique<KSyntaxHighlighting::Repository>())
    , m_highlighter(new KSyntaxHighlighting::SyntaxHighlighter(m_ddl->document()))
{
    auto *scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    m_general->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    m_general->setWordWrap(true);
    m_general->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_general->setContentsMargins(8, 8, 8, 8);
    scroll->setWidget(m_general);

    m_ddl->setReadOnly(true);
    m_ddl->setFrameShape(QFrame::NoFrame);
    m_ddl->setLineWrapMode(QPlainTextEdit::NoWrap);
    m_ddl->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    m_highlighter->setTheme(m_repository->themeForPalette(palette()));

    m_tabs->setDocumentMode(true);
    m_tabs->addTab(scroll, QIcon::fromTheme(QStringLiteral("documentinfo")), i18nc("information pane tab", "General"));
    m_tabs->addTab(m_ddl, QIcon::fromTheme(QStringLiteral("text-x-sql"), QIcon::fromTheme(QStringLiteral("text-plain"))), i18nc("information pane tab", "DDL"));

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(m_tabs);
    clearDdl();
}

InfoPane::~InfoPane() = default;

void InfoPane::setGeneral(const QString &html)
{
    m_general->setText(html);
}

void InfoPane::setDdlText(const QString &text, bool sql)
{
    m_highlighter->setDefinition(sql ? definitionFor(*m_repository, m_engine) : KSyntaxHighlighting::Definition());
    // L'SQL resta su righe lunghe (scorrimento orizzontale); i messaggi vanno a capo.
    m_ddl->setLineWrapMode(sql ? QPlainTextEdit::NoWrap : QPlainTextEdit::WidgetWidth);
    m_ddl->setPlainText(text);
}

void InfoPane::clearDdl()
{
    setDdlText(i18n("-- Select a table, view, function or other object to see its DDL."), false);
}

void InfoPane::setDdlLoading()
{
    setDdlText(i18n("-- Loading…"), false);
}

void InfoPane::setDdl(const QString &sql, Engine engine)
{
    m_engine = engine;
    setDdlText(sql, true);
}

void InfoPane::setDdlError(const QString &message)
{
    setDdlText(QStringLiteral("-- ") + message.split(QLatin1Char('\n')).join(QStringLiteral("\n-- ")), false);
}

} // namespace SQLNav::Ui
