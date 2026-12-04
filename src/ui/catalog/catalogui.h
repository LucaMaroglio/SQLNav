// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "core/catalog/catalog.h"

#include <QIcon>
#include <QList>
#include <QString>
#include <QUuid>

class QMimeData;

namespace SQLNav::Ui
{

/// Categorie di oggetti della toolbar e della scheda Oggetti.
enum class ObjectCategory {
    Tables,
    Views,
    Functions,
    Triggers, // solo nel navigatore; nella toolbar sono sotto "Altri"
    Others,
    Users,
    Queries,
};

/// Categoria della toolbar che contiene un tipo di oggetto.
ObjectCategory toolbarCategory(Core::ObjectKind kind);
/// Categoria del navigatore che contiene un tipo di oggetto, se mostrato nell'albero.
bool navigatorCategory(Core::ObjectKind kind, ObjectCategory *category);
/// true se il tipo appartiene alla categoria (Others comprende anche Triggers).
bool categoryContains(ObjectCategory category, Core::ObjectKind kind);

QString categoryName(ObjectCategory category);
QIcon categoryIcon(ObjectCategory category);

QString objectKindName(Core::ObjectKind kind);
QIcon objectKindIcon(Core::ObjectKind kind);

/// Etichetta tradotta di una proprietà di Core::ObjectInfo ("rows" → "Righe").
QString propertyLabel(const QString &key);
/// Valore pronto da mostrare (dimensioni in byte, sì/no, numeri localizzati).
QString formatProperty(const QString &key, const QVariant &value);
/// true se la proprietà è numerica (allineata a destra, ordinata per valore).
bool isNumericProperty(const QString &key);

/// Proprietà da mostrare come colonne nella lista oggetti, in ordine.
QStringList listColumns(ObjectCategory category);

/// Tabelle trascinate (dal navigatore o dalla scheda Oggetti) per copiarle
/// in un altro database: connessione d'origine e tabelle.
QString tablesMimeType();
QMimeData *tablesMimeData(const QUuid &source, const QList<Core::ObjectRef> &tables);
bool decodeTablesMimeData(const QMimeData *data, QUuid *source, QList<Core::ObjectRef> *tables);

} // namespace SQLNav::Ui
