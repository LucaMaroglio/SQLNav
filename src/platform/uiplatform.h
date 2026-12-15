// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QKeySequence>
#include <QList>
#include <QString>
#include <QStringList>

#include <functional>

class KPageDialog;
class KXmlGuiWindow;
class QAbstractItemView;
class QObject;

namespace KTextEditor
{
class View;
}

/// Differenze dell'interfaccia fra Linux (Plasma) e macOS, raccolte qui per non
/// spargere condizioni sul sistema nel resto dell'app.
namespace SQLNav::Platform
{

/// Da chiamare prima di creare la QApplication.
void beforeApplication();

/// Da chiamare subito dopo aver creato la QApplication.
void setupApplication();

/// Cartelle "locale" con i cataloghi di KDE Frameworks, se le librerie non li trovano da sé.
QStringList frameworkLocaleDirs();

/// Testi di sistema da correggere; da chiamare dopo aver caricato i cataloghi.
void installSystemTexts();

/// Aspetto chiaro o scuro dei controlli nativi (Unknown = quello del sistema).
void setNativeColorScheme(Qt::ColorScheme scheme);

/// Menu, barra del titolo e Dock; da chiamare dopo setupGUI().
void setupMainWindow(KXmlGuiWindow *window);

/// Aspetto di una finestra a pagine (Impostazioni); da chiamare dopo aver aggiunto le pagine.
void setupPageDialog(KPageDialog *dialog);

/// Sfondo di un elenco usato come barra laterale (Pannello di navigazione).
void setupSidebar(QAbstractItemView *view);

/// Vero se le voci del menu Modifica restano sempre attive (macOS, dove una voce
/// disattivata blocca la scorciatoia anche nei campi di testo); falso se si
/// abilitano secondo il controllo con il fuoco, all'apertura del menu.
bool editMenuFollowsFocus();

/// Chiama open per ogni file aperto dal sistema (doppio clic, trascinamento sul Dock).
void onFileOpened(QObject *owner, const std::function<void(const QString &)> &open);

/// Nome del tasto dei comandi, per i suggerimenti: "Ctrl" o "⌘".
QString commandKeyName();

QList<QKeySequence> deleteObjectShortcuts();
QList<QKeySequence> addRecordShortcuts();
QList<QKeySequence> deleteRecordShortcuts();

/// Scorciatoie del sistema che l'editor non deve usare per sé.
QList<QKeySequence> reservedShortcuts();

/// Programma del pannello Console: la shell dell'utente.
struct TerminalCommand {
    QString program;
    QStringList arguments;
    /// Falso se il terminale di controllo lo assegna un altro processo (Flatpak).
    bool controllingTerminal = true;
    QString notice; // avviso mostrato prima della shell
};
TerminalCommand terminalCommand();

/// Uso dei modificatori nel pannello Console.
struct TerminalKeys {
    Qt::KeyboardModifier control; // il tasto Ctrl, per come lo vede Qt
    Qt::KeyboardModifiers command; // copia e incolla, e scorciatoie che restano alla finestra
    bool altTypesText; // Alt (⌥) scrive caratteri come @ e # invece di valere Meta
};
TerminalKeys terminalKeys();

/// Comandi del sistema che mancano all'editor di testo (macOS: ⌘⌫ cancella fino a inizio riga).
void setupTextEditor(KTextEditor::View *view);

} // namespace SQLNav::Platform
