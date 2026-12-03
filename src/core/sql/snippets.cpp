// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "core/sql/snippets.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>

namespace SQLNav::Core
{

QList<Snippet> builtinSnippets(Engine engine)
{
    const auto s = [](const char *name, const char *label, QString text) {
        return Snippet{QString::fromUtf8(name), QString::fromUtf8(label), std::move(text), true};
    };
    QString createTable;
    QString begin = QStringLiteral("BEGIN;\n${cursor}\nCOMMIT;");
    switch (engine) {
    case Engine::MySQL:
    case Engine::MariaDB:
        createTable = QStringLiteral(
            "CREATE TABLE ${table} (\n"
            "    id INT UNSIGNED NOT NULL AUTO_INCREMENT,\n"
            "    ${column} VARCHAR(255) NOT NULL,\n"
            "    created_at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP,\n"
            "    PRIMARY KEY (id)\n"
            ") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4;");
        begin = QStringLiteral("START TRANSACTION;\n${cursor}\nCOMMIT;");
        break;
    case Engine::PostgreSQL:
        createTable = QStringLiteral(
            "CREATE TABLE ${table} (\n"
            "    id integer GENERATED ALWAYS AS IDENTITY PRIMARY KEY,\n"
            "    ${column} varchar(255) NOT NULL,\n"
            "    created_at timestamptz NOT NULL DEFAULT now()\n"
            ");");
        break;
    case Engine::SQLite:
        createTable = QStringLiteral(
            "CREATE TABLE ${table} (\n"
            "    id INTEGER PRIMARY KEY,\n"
            "    ${column} TEXT NOT NULL,\n"
            "    created_at TEXT NOT NULL DEFAULT CURRENT_TIMESTAMP\n"
            ");");
        break;
    }
    QList<Snippet> list{
        s("SELECT", "DML", QStringLiteral("SELECT ${columns}\nFROM ${table}\nWHERE ${condition}${cursor};")),
        s("SELECT … JOIN", "DML", QStringLiteral("SELECT a.*, b.*\nFROM ${table} a\nJOIN ${other} b ON b.${key} = a.${key}\nWHERE ${condition}${cursor};")),
        s("SELECT … GROUP BY", "DML", QStringLiteral("SELECT ${column}, COUNT(*) AS n\nFROM ${table}\nGROUP BY ${column}\nHAVING COUNT(*) > ${min}${cursor}\nORDER BY n DESC;")),
        s("WITH (CTE)", "DML", QStringLiteral("WITH ${name} AS (\n    SELECT ${columns}\n    FROM ${table}\n)\nSELECT *\nFROM ${name}${cursor};")),
        s("INSERT", "DML", QStringLiteral("INSERT INTO ${table} (${columns})\nVALUES (${values})${cursor};")),
        s("UPDATE", "DML", QStringLiteral("UPDATE ${table}\nSET ${column} = ${value}\nWHERE ${condition}${cursor};")),
        s("DELETE", "DML", QStringLiteral("DELETE FROM ${table}\nWHERE ${condition}${cursor};")),
        s("CASE", "DML", QStringLiteral("CASE\n    WHEN ${condition} THEN ${result}\n    ELSE ${other}\nEND${cursor}")),
        s("CREATE TABLE", "DDL", createTable),
        s("CREATE INDEX", "DDL", QStringLiteral("CREATE INDEX ${name} ON ${table} (${columns})${cursor};")),
        s("CREATE VIEW", "DDL", QStringLiteral("CREATE VIEW ${name} AS\nSELECT ${columns}\nFROM ${table}${cursor};")),
        s("ALTER TABLE … ADD COLUMN", "DDL", QStringLiteral("ALTER TABLE ${table} ADD COLUMN ${column} ${type}${cursor};")),
        s("DROP TABLE", "DDL", QStringLiteral("DROP TABLE IF EXISTS ${table}${cursor};")),
        s("BEGIN … COMMIT", "TCL", begin),
    };
    return list;
}

SnippetStore::SnippetStore(QString path)
    : m_path(std::move(path))
{
}

QString SnippetStore::defaultPath()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/sqlnav/snippets.json");
}

QList<Snippet> SnippetStore::load() const
{
    QList<Snippet> out;
    QFile f(m_path);
    if (!f.open(QIODevice::ReadOnly)) {
        return out;
    }
    const QJsonArray array = QJsonDocument::fromJson(f.readAll()).array();
    for (const QJsonValue &v : array) {
        const QJsonObject o = v.toObject();
        Snippet sn;
        sn.name = o.value(QStringLiteral("name")).toString();
        sn.label = o.value(QStringLiteral("label")).toString();
        sn.text = o.value(QStringLiteral("text")).toString();
        if (!sn.name.isEmpty() && !sn.text.isEmpty()) {
            out.append(sn);
        }
    }
    return out;
}

bool SnippetStore::save(const QList<Snippet> &snippets, QString *error) const
{
    QJsonArray array;
    for (const Snippet &sn : snippets) {
        if (sn.builtin) {
            continue;
        }
        array.append(QJsonObject{{QStringLiteral("name"), sn.name}, {QStringLiteral("label"), sn.label}, {QStringLiteral("text"), sn.text}});
    }
    QDir().mkpath(QFileInfo(m_path).absolutePath());
    QSaveFile f(m_path);
    if (!f.open(QIODevice::WriteOnly)) {
        if (error) {
            *error = f.errorString();
        }
        return false;
    }
    f.write(QJsonDocument(array).toJson(QJsonDocument::Indented));
    if (!f.commit()) {
        if (error) {
            *error = f.errorString();
        }
        return false;
    }
    QFile::setPermissions(m_path, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    return true;
}

QString snippetPlainText(const QString &text)
{
    static const QRegularExpression placeholder(QStringLiteral("\\$\\{([^}]*)\\}"));
    QString out = text;
    out.replace(QStringLiteral("${cursor}"), QString());
    out.replace(placeholder, QStringLiteral("\\1"));
    return out;
}

} // namespace SQLNav::Core
