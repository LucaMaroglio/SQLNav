// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QKeySequence>
#include <QList>
#include <QStringList>

#include <functional>

class KPageDialog;
class KXmlGuiWindow;
class QAbstractItemView;
class QObject;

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
/// copyFallback: copia quando il fuoco non è su un controllo che sa copiare.
void setupMainWindow(KXmlGuiWindow *window, const std::function<void()> &copyFallback);

/// Aspetto di una finestra a pagine (Impostazioni); da chiamare dopo aver aggiunto le pagine.
void setupPageDialog(KPageDialog *dialog);

/// Sfondo di un elenco usato come barra laterale (Pannello di navigazione).
void setupSidebar(QAbstractItemView *view);

/// Vero se le voci del menu Modifica restano attive e agiscono sul controllo
/// che ha il fuoco (macOS); falso se si abilitano con i componenti.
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

} // namespace SQLNav::Platform
