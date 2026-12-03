// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QList>
#include <QString>

namespace SQLNav::Ui
{

class TableDataModel;

/// Celle come testo separato da tabulazioni (NULL vuoto, binari in esadecimale).
/// names/data: intestazione con i nomi delle colonne e/o righe dei valori.
QString gridToTsv(const TableDataModel *model, const QList<int> &rows, const QList<int> &columns, bool names, bool data);
/// Righe come array JSON di oggetti (binari in base64, numeri come numeri).
QString gridToJson(const TableDataModel *model, const QList<int> &rows, const QList<int> &columns);

} // namespace SQLNav::Ui
