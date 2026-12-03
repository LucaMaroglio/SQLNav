// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "ui/query/sqlcompletionmodel.h"

#include "core/sql/sqlscript.h"
#include "ui/icons.h"

#include <KTextEditor/Document>
#include <KTextEditor/View>

#include <QRegularExpression>
#include <QSet>

namespace SQLNav::Ui
{

using namespace SQLNav::Core;
using Type = SqlToken::Type;

namespace
{
QString unquote(const QString &s)
{
    if (s.size() >= 2) {
        const QChar a = s.front();
        const QChar b = s.back();
        if ((a == QLatin1Char('"') && b == a) || (a == QLatin1Char('`') && b == a) || (a == QLatin1Char('[') && b == QLatin1Char(']'))) {
            QString inner = s.mid(1, s.size() - 2);
            if (a != QLatin1Char('[')) {
                inner.replace(QString(2, a), QString(a));
            }
            return inner;
        }
    }
    return s;
}

/// Parole che chiudono l'elenco delle tabelle di FROM.
const QSet<QString> &fromEnd()
{
    static const QSet<QString> words{QStringLiteral("WHERE"),  QStringLiteral("GROUP"),     QStringLiteral("ORDER"),  QStringLiteral("HAVING"),
                                     QStringLiteral("LIMIT"),  QStringLiteral("UNION"),     QStringLiteral("EXCEPT"), QStringLiteral("INTERSECT"),
                                     QStringLiteral("SET"),    QStringLiteral("VALUES"),    QStringLiteral("SELECT"), QStringLiteral("RETURNING"),
                                     QStringLiteral("WINDOW"), QStringLiteral("OFFSET"),    QStringLiteral("FOR"),    QStringLiteral("ON"),
                                     QStringLiteral("USING"),  QStringLiteral("LEFT"),      QStringLiteral("RIGHT"),  QStringLiteral("INNER"),
                                     QStringLiteral("FULL"),   QStringLiteral("CROSS"),     QStringLiteral("NATURAL"), QStringLiteral("JOIN"),
                                     QStringLiteral("OUTER"),  QStringLiteral("STRAIGHT_JOIN")};
    return words;
}
} // namespace

SqlCompletionModel::SqlCompletionModel(QObject *parent)
    : KTextEditor::CodeCompletionModel(parent)
{
    setHasGroups(false);
}

QString SqlCompletionModel::key(const QString &name) const
{
    return unquote(name).toLower();
}

void SqlCompletionModel::setEngine(Engine engine)
{
    m_engine = engine;
}

void SqlCompletionModel::setObjects(const QList<ObjectInfo> &objects)
{
    m_objects.clear();
    m_objectNames.clear();
    for (const ObjectInfo &o : objects) {
        if (o.ref.kind == ObjectKind::Table || o.ref.kind == ObjectKind::View || o.ref.kind == ObjectKind::MaterializedView) {
            m_objects.append(o);
            m_objectNames.insert(key(o.ref.name), o.ref.name);
        }
    }
}

void SqlCompletionModel::setColumns(const QString &table, const QList<ColumnInfo> &columns)
{
    m_columns.insert(key(table), columns);
}

bool SqlCompletionModel::hasColumns(const QString &table) const
{
    return m_columns.contains(key(table));
}

void SqlCompletionModel::clearColumns()
{
    m_columns.clear();
}

QHash<QString, QString> SqlCompletionModel::referencedTables(const QString &statement) const
{
    QHash<QString, QString> out;
    const QList<SqlToken> all = tokenizeSql(statement, m_engine);
    QList<SqlToken> tokens;
    for (const SqlToken &t : all) {
        if (t.type != Type::Whitespace && t.type != Type::Comment) {
            tokens.append(t);
        }
    }
    const auto text = [&](int i) {
        return i < tokens.size() ? statement.mid(tokens.at(i).start, tokens.at(i).length) : QString();
    };
    const auto upper = [&](int i) {
        return i < tokens.size() && tokens.at(i).type == Type::Word ? text(i).toUpper() : QString();
    };
    const auto isName = [&](int i) {
        return i < tokens.size() && (tokens.at(i).type == Type::Word || tokens.at(i).type == Type::QuotedIdentifier);
    };
    const QStringList &keywords = sqlKeywords(m_engine);

    bool inFrom = false;
    bool expectTable = false;
    for (int i = 0; i < tokens.size(); ++i) {
        const QString u = upper(i);
        if (u == QLatin1String("FROM") || u == QLatin1String("JOIN") || u == QLatin1String("UPDATE") || u == QLatin1String("INTO")
            || u == QLatin1String("STRAIGHT_JOIN")) {
            expectTable = true;
            inFrom = u == QLatin1String("FROM") || u == QLatin1String("JOIN");
            continue;
        }
        if (inFrom && text(i) == QLatin1String(",")) {
            expectTable = true;
            continue;
        }
        if (!u.isEmpty() && fromEnd().contains(u)) {
            inFrom = inFrom && u != QLatin1String("WHERE") && u != QLatin1String("GROUP") && u != QLatin1String("ORDER") && u != QLatin1String("HAVING")
                && u != QLatin1String("LIMIT") && u != QLatin1String("UNION") && u != QLatin1String("SET") && u != QLatin1String("SELECT");
            expectTable = false;
            continue;
        }
        if (!expectTable || !isName(i)) {
            expectTable = false;
            continue;
        }
        // nome o schema.nome (o database.nome): conta l'ultima parte.
        int last = i;
        while (text(last + 1) == QLatin1String(".") && isName(last + 2)) {
            last += 2;
        }
        const QString table = unquote(text(last));
        i = last;
        expectTable = false;
        if (!m_objectNames.contains(key(table))) {
            continue;
        }
        const QString real = m_objectNames.value(key(table));
        out.insert(key(table), real);
        // alias: [AS] nome (non una parola chiave)
        int a = i + 1;
        if (upper(a) == QLatin1String("AS")) {
            ++a;
        }
        if (isName(a) && !(tokens.at(a).type == Type::Word && keywords.contains(upper(a)))) {
            out.insert(key(text(a)), real);
            i = a;
        }
    }
    return out;
}

QList<SqlCompletionModel::Item> SqlCompletionModel::itemsFor(const QString &before, const QString &statement) const
{
    QList<Item> items;
    const QHash<QString, QString> tables = referencedTables(statement);
    const auto addColumns = [&](const QString &table) {
        for (const ColumnInfo &c : m_columns.value(key(table))) {
            items.append({c.name, Item::Kind::Column, c.type.isEmpty() ? table : QStringLiteral("%1 — %2").arg(c.type, table)});
        }
    };

    // "alias." o "tabella." subito prima della parola in corso: solo colonne.
    static const QRegularExpression qualified(QStringLiteral("([\\w$]+|\"[^\"]+\"|`[^`]+`|\\[[^\\]]+\\])\\.([\\w$]*)$"),
                                              QRegularExpression::UseUnicodePropertiesOption);
    const auto match = qualified.match(before);
    if (match.hasMatch()) {
        const QString qualifier = key(match.captured(1));
        const QString table = tables.value(qualifier, m_objectNames.value(qualifier));
        if (!table.isEmpty()) {
            addColumns(table);
        }
        return items;
    }

    QSet<QString> seen;
    for (const QString &table : tables) {
        if (!seen.contains(key(table))) {
            seen.insert(key(table));
            addColumns(table);
        }
    }
    for (const ObjectInfo &o : m_objects) {
        items.append({o.ref.name, o.ref.kind == ObjectKind::Table ? Item::Kind::Table : Item::Kind::View, o.ref.schema});
    }
    for (const QString &f : sqlFunctions(m_engine)) {
        items.append({f, Item::Kind::Function, QString()});
    }
    for (const QString &k : sqlKeywords(m_engine)) {
        items.append({k, Item::Kind::Keyword, QString()});
    }
    return items;
}

void SqlCompletionModel::completionInvoked(KTextEditor::View *view, const KTextEditor::Range &range, InvocationType invocationType)
{
    Q_UNUSED(range)
    Q_UNUSED(invocationType)
    beginResetModel();
    const KTextEditor::Document *doc = view->document();
    const KTextEditor::Cursor cursor = view->cursorPosition();
    const QString text = doc->text();
    // Posizione del cursore come indice nel testo.
    int offset = 0;
    for (int line = 0; line < cursor.line(); ++line) {
        offset += doc->lineLength(line) + 1;
    }
    offset = qMin<int>(offset + cursor.column(), int(text.size()));
    const QList<SqlStatement> statements = splitSql(text, m_engine);
    const int index = statementIndexAt(statements, offset);
    QString statement;
    QString before;
    if (index >= 0 && offset >= statements.at(index).start) {
        const SqlStatement &st = statements.at(index);
        statement = st.text;
        before = text.mid(st.start, offset - st.start);
    } else {
        before = text.left(offset);
    }
    m_items = itemsFor(before, statement);
    endResetModel();

    QStringList missing;
    for (const QString &table : referencedTables(statement)) {
        if (!hasColumns(table) && !missing.contains(table)) {
            missing.append(table);
        }
    }
    if (!missing.isEmpty()) {
        Q_EMIT columnsNeeded(missing);
    }
}

bool SqlCompletionModel::shouldStartCompletion(KTextEditor::View *view, const QString &insertedText, bool userInsertion, const KTextEditor::Cursor &position)
{
    if (userInsertion && insertedText.endsWith(QLatin1Char('.'))) {
        return true;
    }
    return KTextEditor::CodeCompletionModelControllerInterface::shouldStartCompletion(view, insertedText, userInsertion, position);
}

int SqlCompletionModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_items.size());
}

QModelIndex SqlCompletionModel::index(int row, int column, const QModelIndex &parent) const
{
    if (parent.isValid() || row < 0 || row >= m_items.size() || column < 0 || column >= ColumnCount) {
        return {};
    }
    return createIndex(row, column);
}

QModelIndex SqlCompletionModel::parent(const QModelIndex &index) const
{
    Q_UNUSED(index)
    return {};
}

QVariant SqlCompletionModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= m_items.size()) {
        return {};
    }
    const Item &item = m_items.at(index.row());
    switch (role) {
    case Qt::DisplayRole:
        if (index.column() == Name) {
            return item.name;
        }
        if (index.column() == Postfix && !item.detail.isEmpty()) {
            return item.detail;
        }
        if (index.column() == Arguments && item.kind == Item::Kind::Function) {
            return QStringLiteral("()");
        }
        return {};
    case Qt::DecorationRole:
        if (index.column() != Icon) {
            return {};
        }
        switch (item.kind) {
        case Item::Kind::Table:
            return icon(QStringLiteral("sqlnav-table"));
        case Item::Kind::View:
            return icon(QStringLiteral("sqlnav-view"));
        case Item::Kind::Function:
            return icon(QStringLiteral("sqlnav-function"));
        case Item::Kind::Column:
            return QIcon::fromTheme(QStringLiteral("code-variable"));
        case Item::Kind::Keyword:
            return QIcon::fromTheme(QStringLiteral("code-context"));
        }
        return {};
    case CompletionRole:
        switch (item.kind) {
        case Item::Kind::Table:
        case Item::Kind::View:
            return int(Class | GlobalScope);
        case Item::Kind::Function:
            return int(Function | GlobalScope);
        case Item::Kind::Column:
            return int(Variable | LocalScope);
        case Item::Kind::Keyword:
            return int(GlobalScope);
        }
        return {};
    case InheritanceDepth:
        // Ordine: colonne, tabelle, funzioni, parole chiave.
        switch (item.kind) {
        case Item::Kind::Column:
            return 0;
        case Item::Kind::Table:
        case Item::Kind::View:
            return 1;
        case Item::Kind::Function:
            return 2;
        case Item::Kind::Keyword:
            return 3;
        }
        return {};
    default:
        return {};
    }
}

} // namespace SQLNav::Ui
