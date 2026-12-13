// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "platform/uiplatform.h"

#include <KActionCollection>
#include <KIconTheme>
#include <KLocalizedString>
#include <KPageDialog>
#include <KPageWidget>
#include <KXmlGuiWindow>

#include <QAbstractItemView>
#include <QAction>
#include <QApplication>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileInfo>
#include <QFileOpenEvent>
#include <QLineEdit>
#include <QListView>
#include <QMenu>
#include <QMetaMethod>
#include <QPainter>
#include <QPalette>
#include <QProxyStyle>
#include <QStyleHints>
#include <QStyleOption>
#include <QTabBar>
#include <QTabWidget>
#include <QTranslator>

namespace SQLNav::Platform
{

namespace
{
/// I campi con questa proprietà hanno un bordo più visibile di quello nativo.
constexpr char kOutlinedField[] = "sqlnavOutlinedField";

/// Stile nativo con poche correzioni: griglie leggibili, titoli delle schede
/// interi, bordo visibile per i campi che lo chiedono.
class MacStyle : public QProxyStyle
{
public:
    using QProxyStyle::QProxyStyle;

    int styleHint(StyleHint hint, const QStyleOption *option, const QWidget *widget, QStyleHintReturn *data) const override
    {
        switch (hint) {
        case SH_Table_GridLineColor: {
            // Il colore di sistema è semitrasparente e QTableView ne perde
            // l'opacità: le righe diventerebbero nere.
            return int(lineColor(option ? option->palette : QApplication::palette(), 18).rgb());
        }
        default:
            return QProxyStyle::styleHint(hint, option, widget, data);
        }
    }

    void drawPrimitive(PrimitiveElement element, const QStyleOption *option, QPainter *painter, const QWidget *widget) const override
    {
        if (element == PE_PanelLineEdit && widget && widget->property(kOutlinedField).toBool()) {
            const bool focus = option->state & State_HasFocus;
            const qreal width = focus ? 2 : 1;
            const qreal inset = width / 2;
            painter->save();
            painter->setRenderHint(QPainter::Antialiasing);
            painter->setPen(QPen(focus ? option->palette.color(QPalette::Highlight) : lineColor(option->palette, 35), width));
            painter->setBrush(option->palette.brush(QPalette::Base));
            painter->drawRoundedRect(QRectF(option->rect).adjusted(inset, inset, -inset, -inset), 6, 6);
            painter->restore();
            return;
        }
        QProxyStyle::drawPrimitive(element, option, painter, widget);
    }

    QSize sizeFromContents(ContentsType type, const QStyleOption *option, const QSize &size, const QWidget *widget) const override
    {
        QSize result = QProxyStyle::sizeFromContents(type, option, size, widget);
        const auto *tab = qstyleoption_cast<const QStyleOptionTab *>(option);
        if (type == CT_TabBarTab && tab && !tab->icon.isNull() && closableTabs(widget)) {
            // Lo stile nativo non conta lo spazio fra icona, testo e pulsante di chiusura.
            result.rwidth() += 14;
        }
        return result;
    }

private:
    /// Colore di una linea: lo sfondo dei campi con una percentuale del colore del testo.
    static QColor lineColor(const QPalette &palette, int percent)
    {
        const QColor base = palette.color(QPalette::Base);
        const QColor text = palette.color(QPalette::Text);
        const auto mix = [percent](int a, int b) {
            return (a * (100 - percent) + b * percent) / 100;
        };
        return QColor(mix(base.red(), text.red()), mix(base.green(), text.green()), mix(base.blue(), text.blue()));
    }

    static bool closableTabs(const QWidget *widget)
    {
        const auto *bar = qobject_cast<const QTabBar *>(widget);
        return bar && bar->tabsClosable();
    }
};

/// Da macOS 13 la voce si chiama "Impostazioni…"; Qt usa ancora "Preferenze…".
class SystemTexts : public QTranslator
{
public:
    using QTranslator::QTranslator;

    QString translate(const char *context, const char *source, const char *, int) const override
    {
        if (qstrcmp(context, "MAC_APPLICATION_MENU") == 0 && QByteArrayView(source).startsWith("Preferences")) {
            return i18nc("@item:inmenu macOS application menu", "Settings…");
        }
        return {};
    }

    bool isEmpty() const override
    {
        return false;
    }
};

/// Intercetta i file che macOS chiede all'app di aprire.
class FileOpenFilter : public QObject
{
public:
    FileOpenFilter(QObject *owner, std::function<void(const QString &)> open)
        : QObject(owner)
        , m_open(std::move(open))
    {
        qApp->installEventFilter(this);
    }

    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (event->type() == QEvent::FileOpen) {
            const QString path = static_cast<QFileOpenEvent *>(event)->file();
            if (!path.isEmpty()) {
                // Fuori dal gestore dell'evento: l'apertura può mostrare finestre modali.
                QMetaObject::invokeMethod(
                    this,
                    [this, path] {
                        m_open(path);
                    },
                    Qt::QueuedConnection);
                return true;
            }
        }
        return QObject::eventFilter(watched, event);
    }

private:
    std::function<void(const QString &)> m_open;
};

/// In modalità scura il colore degli elenchi è quasi nero: una barra laterale usa
/// quello della finestra, come il Pannello informazioni. Segue i cambi di tema.
class SidebarBackground : public QObject
{
public:
    explicit SidebarBackground(QAbstractItemView *view)
        : QObject(view)
        , m_view(view)
    {
        view->installEventFilter(this);
        update();
    }

    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (event->type() == QEvent::PaletteChange) {
            update();
        }
        return QObject::eventFilter(watched, event);
    }

private:
    void update()
    {
        const bool dark = m_view->palette().color(QPalette::Window).lightness() < 128;
        m_view->viewport()->setBackgroundRole(dark ? QPalette::Window : QPalette::Base);
    }

    QAbstractItemView *m_view;
};

/// Esegue un comando standard sul controllo che ha il fuoco: prima fra le sue
/// azioni (editor di Kate, griglie), poi fra i suoi slot (campi di testo).
/// Si risale fino alla finestra, esclusa.
bool sendToFocus(QKeySequence::StandardKey key, const char *slot, const QAction *sender)
{
    const QList<QKeySequence> keys = QKeySequence::keyBindings(key);
    for (QWidget *w = QApplication::focusWidget(); w && !w->isWindow(); w = w->parentWidget()) {
        const auto actions = w->actions();
        for (QAction *action : actions) {
            if (action == sender || !action->isEnabled()) {
                continue;
            }
            const auto shortcuts = action->shortcuts();
            for (const QKeySequence &shortcut : shortcuts) {
                if (keys.contains(shortcut)) {
                    action->trigger();
                    return true;
                }
            }
        }
        const int index = slot ? w->metaObject()->indexOfMethod(slot) : -1;
        if (index >= 0) {
            return w->metaObject()->method(index).invoke(w, Qt::DirectConnection);
        }
    }
    return false;
}

void setupEditMenu(KActionCollection *ac, const std::function<void()> &copyFallback)
{
    // Una voce di menu disattivata blocca la sua scorciatoia in tutta l'app,
    // campi di testo compresi: qui le voci restano sempre attive.
    const struct {
        const char *name;
        QKeySequence::StandardKey key;
        const char *slot;
    } commands[] = {
        {"edit_undo", QKeySequence::Undo, "undo()"},
        {"edit_redo", QKeySequence::Redo, "redo()"},
        {"edit_cut", QKeySequence::Cut, "cut()"},
        {"edit_copy", QKeySequence::Copy, "copy()"},
        {"edit_paste", QKeySequence::Paste, "paste()"},
        {"edit_select_all", QKeySequence::SelectAll, "selectAll()"},
        {"edit_find", QKeySequence::Find, nullptr},
    };
    for (const auto &c : commands) {
        QAction *action = ac->action(QString::fromLatin1(c.name));
        if (!action) {
            continue;
        }
        QObject::disconnect(action, &QAction::triggered, nullptr, nullptr);
        action->setEnabled(true);
        // Il menu nativo risponde comunque al tasto; Qt invece non deve vedere
        // due azioni con la stessa scorciatoia (questa e quella dell'editor).
        action->setShortcutContext(Qt::WidgetShortcut);
        QObject::connect(action, &QAction::triggered, action, [action, c, copyFallback] {
            if (!sendToFocus(c.key, c.slot, action) && c.key == QKeySequence::Copy) {
                copyFallback();
            }
        });
    }
}

/// Toglie la scorciatoia dalla voce di menu e la lascia agli elenchi a cui
/// l'azione è associata: nel menu, quando la voce è disattivata, bloccherebbe
/// ⌘⌫ anche negli editor e nei campi di testo.
void keepShortcutOffMenu(QAction *action)
{
    const QList<QKeySequence> shortcuts = action->shortcuts();
    action->setShortcuts(QList<QKeySequence>());
    const auto objects = action->associatedObjects();
    for (QObject *object : objects) {
        auto *view = qobject_cast<QAbstractItemView *>(object);
        if (!view) {
            continue;
        }
        auto *local = new QAction(view);
        local->setShortcuts(shortcuts);
        local->setShortcutContext(Qt::WidgetWithChildrenShortcut);
        QObject::connect(local, &QAction::triggered, action, &QAction::trigger); // ignorata se è disattivata
        view->addAction(local);
    }
}
} // namespace

void beforeApplication()
{
    // Icone Breeze incluse nella libreria, ricolorate secondo la palette.
    KIconTheme::initTheme();
}

void setupApplication()
{
    QApplication::setStyle(new MacStyle(QStringLiteral("macos")));
}

QStringList frameworkLocaleDirs()
{
    // Nel bundle distribuito; in alternativa, quelli di Craft durante lo sviluppo.
    const QString appDir = QCoreApplication::applicationDirPath();
    const QString bundled = QDir::cleanPath(appDir + QStringLiteral("/../Resources/locale"));
    if (QFileInfo(bundled).isDir()) {
        return {bundled};
    }
    const QString development = QStringLiteral(SQLNAV_FRAMEWORK_LOCALE_DIR);
    if (appDir.startsWith(QStringLiteral(SQLNAV_BUILD_DIR "/")) && QFileInfo(development).isDir()) {
        return {development};
    }
    return {};
}

void installSystemTexts()
{
    auto *translator = new SystemTexts(qApp);
    QCoreApplication::installTranslator(translator);
}

void setNativeColorScheme(Qt::ColorScheme scheme)
{
    // Lo stile nativo disegna i controlli con l'aspetto della finestra, non con
    // la palette: senza questa scelta resterebbero scuri in modalità chiara.
    QGuiApplication::styleHints()->setColorScheme(scheme);
}

void setupMainWindow(KXmlGuiWindow *window, const std::function<void()> &copyFallback)
{
    KActionCollection *ac = window->actionCollection();
    // Qt sposta nel menu dell'app le voci che dal testo sembrano Informazioni o
    // Impostazioni: i ruoli si assegnano solo a quelle vere.
    const auto actions = ac->actions();
    for (QAction *action : actions) {
        action->setMenuRole(QAction::NoRole);
    }
    const struct {
        const char *name;
        QAction::MenuRole role;
    } roles[] = {
        {"help_about_app", QAction::AboutRole},
        {"options_configure", QAction::PreferencesRole},
        {"file_quit", QAction::QuitRole},
    };
    for (const auto &r : roles) {
        if (QAction *action = ac->action(QString::fromLatin1(r.name))) {
            action->setMenuRole(r.role);
        }
    }
    // La lingua si sceglie nelle Impostazioni di Sistema; manuale e donazioni
    // aprono pagine di KDE; le librerie sono già nella finestra Informazioni.
    for (const char *name : {"help_about_kde", "switch_application_language", "help_contents", "help_donate"}) {
        if (QAction *action = ac->action(QString::fromLatin1(name))) {
            action->setVisible(false);
        }
    }

    setupEditMenu(ac, copyFallback);
    if (QAction *action = ac->action(QStringLiteral("delete_object"))) {
        keepShortcutOffMenu(action);
    }

    window->setUnifiedTitleAndToolBarOnMac(true);
    if (window->windowTitle().isEmpty()) {
        window->setWindowTitle(QGuiApplication::applicationDisplayName());
    }

    // Schede dei documenti: titoli interi e frecce per scorrerle.
    const auto tabWidgets = window->findChildren<QTabWidget *>();
    for (QTabWidget *tabs : tabWidgets) {
        if (tabs->tabsClosable()) {
            tabs->setElideMode(Qt::ElideNone);
            tabs->setUsesScrollButtons(true);
        }
    }

    auto *dock = new QMenu(window);
    for (const char *name : {"new_connection", "new_query"}) {
        if (QAction *action = ac->action(QString::fromLatin1(name))) {
            dock->addAction(action);
        }
    }
    dock->setAsDockMenu();
}

void setupPageDialog(KPageDialog *dialog)
{
    // I margini predefiniti di KPageView sono pensati per lo stile Breeze.
    auto *pages = dialog->findChild<KPageWidget *>();
    auto *buttons = dialog->findChild<QDialogButtonBox *>(QStringLiteral("buttonbox"));
    if (!pages || !buttons) {
        return;
    }
    buttons->setContentsMargins(12, 10, 16, 16);

    if (auto *search = pages->findChild<QWidget *>(QStringLiteral("KPageView::Search"))) {
        search->setContentsMargins(8, 8, 8, 8);
        if (auto *field = search->findChild<QLineEdit *>()) {
            field->setProperty(kOutlinedField, true);
            field->setAttribute(Qt::WA_MacShowFocusRect, false); // il fuoco lo indica il bordo
            field->setMinimumHeight(28);
        }
    }
    // Nomi delle sezioni con il carattere del resto della finestra (KPageView usa il grassetto).
    const auto lists = pages->findChildren<QListView *>();
    for (QListView *list : lists) {
        if (list->parentWidget() != pages) {
            continue; // elenco interno a una pagina
        }
        list->setFont(QApplication::font());
        list->setFixedWidth(qMax(list->width(), 150));
        setupSidebar(list);
    }
}

void setupSidebar(QAbstractItemView *view)
{
    new SidebarBackground(view);
}

bool editMenuFollowsFocus()
{
    return true;
}

void onFileOpened(QObject *owner, const std::function<void(const QString &)> &open)
{
    new FileOpenFilter(owner, open);
}

QString commandKeyName()
{
    return QStringLiteral("⌘");
}

// Le tastiere Mac non hanno Ins e il tasto ⌫ è Backspace: si usa ⌘⌫, come nel Finder.
QList<QKeySequence> deleteObjectShortcuts()
{
    return {QKeySequence(Qt::CTRL | Qt::Key_Backspace), QKeySequence(Qt::Key_Delete)};
}

QList<QKeySequence> addRecordShortcuts()
{
    return {QKeySequence(Qt::CTRL | Qt::Key_I)};
}

QList<QKeySequence> deleteRecordShortcuts()
{
    return {QKeySequence(Qt::CTRL | Qt::Key_Backspace), QKeySequence(Qt::CTRL | Qt::Key_Delete)};
}

QList<QKeySequence> reservedShortcuts()
{
    // Nascondi, Contrai nel Dock, Impostazioni, Esci, Chiudi.
    return {QKeySequence(Qt::CTRL | Qt::Key_H),
            QKeySequence(Qt::CTRL | Qt::Key_M),
            QKeySequence(Qt::CTRL | Qt::Key_Comma),
            QKeySequence(Qt::CTRL | Qt::Key_Q),
            QKeySequence(Qt::CTRL | Qt::Key_W)};
}

} // namespace SQLNav::Platform
