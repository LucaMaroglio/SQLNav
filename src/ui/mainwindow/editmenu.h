// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <functional>

class KXmlGuiWindow;
class QWidget;

/// Menu Modifica che agisce sul controllo con il fuoco: campi di testo, editor
/// SQL, griglie. Le scorciatoie restano ai controlli; il menu le mostra soltanto.
namespace SQLNav::Ui
{

enum class EditCommand {
    Undo,
    Redo,
    Cut,
    Copy,
    Paste,
    SelectAll,
    Find,
};

/// Vero se il comando ha effetto sul controllo focus (o su un suo contenitore).
bool editCommandAvailable(EditCommand command, QWidget *focus);

/// Esegue il comando sul controllo focus; falso se nessun controllo lo gestisce.
bool sendEditCommand(EditCommand command, QWidget *focus);

/// Collega le voci standard del menu Modifica di window, da chiamare dopo setupGUI().
/// copyFallback copia quando il controllo con il fuoco non sa copiare;
/// canCopyFallback dice se in quel caso c'è qualcosa da copiare.
void setupEditMenu(KXmlGuiWindow *window, const std::function<void()> &copyFallback, const std::function<bool()> &canCopyFallback);

} // namespace SQLNav::Ui
