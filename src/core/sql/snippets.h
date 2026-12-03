// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "core/driver/engine.h"

#include <QList>
#include <QString>

namespace SQLNav::Core
{

/// Modello di codice per l'editor SQL. Il testo usa la sintassi dei modelli di
/// KTextEditor: ${nome} è un campo da compilare, ${cursor} la posizione finale.
struct Snippet {
    QString name;
    QString label; // etichetta per il filtro (DML, DDL, TCL o scelta dall'utente)
    QString text;
    bool builtin = false;
};

/// Modelli predefiniti per il dialetto.
QList<Snippet> builtinSnippets(Engine engine);

/// Modelli dell'utente in un file JSON.
class SnippetStore
{
public:
    explicit SnippetStore(QString path);
    /// $XDG_DATA_HOME/sqlnav/snippets.json
    static QString defaultPath();

    QList<Snippet> load() const;
    bool save(const QList<Snippet> &snippets, QString *error = nullptr) const;

private:
    QString m_path;
};

/// Testo del modello senza i segnaposto: ${nome} diventa nome, ${cursor} sparisce.
QString snippetPlainText(const QString &text);

} // namespace SQLNav::Core
