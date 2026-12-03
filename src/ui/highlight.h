// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "core/driver/engine.h"

class QPlainTextEdit;

namespace SQLNav::Ui
{

/// Evidenzia la sintassi SQL del dialetto in un QPlainTextEdit (con il tema
/// adatto alla tavolozza). L'evidenziatore è figlio del documento.
void highlightSql(QPlainTextEdit *edit, Core::Engine engine);
/// Evidenzia la sintassi JSON.
void highlightJson(QPlainTextEdit *edit);

} // namespace SQLNav::Ui
