// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "ui/terminal/terminalwidget.h"

#include "platform/uiplatform.h"
#include "ui/terminal/shellprocess.h"

#include <KLocalizedString>

#include <QApplication>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QFontDatabase>
#include <QFontMetricsF>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QMenu>
#include <QPainter>
#include <QScrollBar>

#include <algorithm>
#include <cmath>

namespace SQLNav::Ui
{

namespace
{
constexpr int kMaxHistory = 5000;
constexpr int kMinColumns = 10;
constexpr int kMinRows = 2;
/// Seconda cella di un carattere largo, nella convenzione di libvterm.
constexpr uint32_t kWideTail = static_cast<uint32_t>(-1);

/// I 16 colori ANSI, leggibili sullo sfondo chiaro e su quello scuro.
constexpr QRgb kLightColors[16] = {0xff232629, 0xffc0392b, 0xff1e8449, 0xff9a6700, 0xff2471a3, 0xff8e44ad, 0xff117a8b, 0xff7f8c8d,
                                   0xff5d6d7e, 0xffe74c3c, 0xff229954, 0xffb9770e, 0xff2e86c1, 0xffa569bd, 0xff148f9e, 0xff95a5a6};
constexpr QRgb kDarkColors[16] = {0xff4d5656, 0xffed5a4f, 0xff2ecc71, 0xfff0b429, 0xff5dade2, 0xffbb8fce, 0xff48c9b0, 0xffd5d8dc,
                                  0xff85929e, 0xfff1948a, 0xff82e0aa, 0xfff7dc6f, 0xff85c1e9, 0xffd2b4de, 0xff76d7c4, 0xfffdfefe};

bool sameLook(const VTermScreenCell &a, const VTermScreenCell &b)
{
    return vterm_color_is_equal(&a.fg, &b.fg) && vterm_color_is_equal(&a.bg, &b.bg) && a.attrs.bold == b.attrs.bold
        && a.attrs.underline == b.attrs.underline && a.attrs.italic == b.attrs.italic && a.attrs.reverse == b.attrs.reverse
        && a.attrs.conceal == b.attrs.conceal && a.attrs.strike == b.attrs.strike;
}

bool isBlank(const VTermScreenCell &cell)
{
    return cell.chars[0] == 0;
}

QString cellText(const VTermScreenCell &cell)
{
    int n = 0;
    while (n < VTERM_MAX_CHARS_PER_CELL && cell.chars[n]) {
        ++n;
    }
    return QString::fromUcs4(reinterpret_cast<const char32_t *>(cell.chars), n);
}

bool before(const QPoint &a, const QPoint &b)
{
    return a.y() != b.y() ? a.y() < b.y() : a.x() < b.x();
}

VTermModifier vtermModifiers(Qt::KeyboardModifiers m)
{
    int out = VTERM_MOD_NONE;
    if (m & Qt::ShiftModifier) {
        out |= VTERM_MOD_SHIFT;
    }
    if (m & Qt::AltModifier) {
        out |= VTERM_MOD_ALT;
    }
    if (m & Platform::terminalKeys().control) {
        out |= VTERM_MOD_CTRL;
    }
    return static_cast<VTermModifier>(out);
}

/// Tasti senza testo, tradotti da libvterm secondo il modo attivo.
VTermKey specialKey(int key)
{
    switch (key) {
    case Qt::Key_Up:
        return VTERM_KEY_UP;
    case Qt::Key_Down:
        return VTERM_KEY_DOWN;
    case Qt::Key_Left:
        return VTERM_KEY_LEFT;
    case Qt::Key_Right:
        return VTERM_KEY_RIGHT;
    case Qt::Key_Insert:
        return VTERM_KEY_INS;
    case Qt::Key_Delete:
        return VTERM_KEY_DEL;
    case Qt::Key_Home:
        return VTERM_KEY_HOME;
    case Qt::Key_End:
        return VTERM_KEY_END;
    case Qt::Key_PageUp:
        return VTERM_KEY_PAGEUP;
    case Qt::Key_PageDown:
        return VTERM_KEY_PAGEDOWN;
    default:
        break;
    }
    if (key >= Qt::Key_F1 && key <= Qt::Key_F12) {
        return static_cast<VTermKey>(VTERM_KEY_FUNCTION(key - Qt::Key_F1 + 1));
    }
    return VTERM_KEY_NONE;
}
} // namespace

// --- libvterm ---------------------------------------------------------------

struct TerminalWidget::Callbacks {
    static TerminalWidget *self(void *user)
    {
        return static_cast<TerminalWidget *>(user);
    }
    static void output(const char *bytes, size_t length, void *user)
    {
        self(user)->send(QByteArray(bytes, static_cast<qsizetype>(length)));
    }
    static int moveCursor(VTermPos pos, VTermPos, int, void *user)
    {
        self(user)->m_cursor = pos;
        return 1;
    }
    static int setProperty(VTermProp property, VTermValue *value, void *user)
    {
        TerminalWidget *t = self(user);
        switch (property) {
        case VTERM_PROP_CURSORVISIBLE:
            t->m_cursorVisible = value->boolean;
            return 1;
        case VTERM_PROP_CURSORSHAPE:
            t->m_cursorShape = value->number;
            return 1;
        case VTERM_PROP_ALTSCREEN:
            t->m_altScreen = value->boolean;
            t->clearSelection();
            return 1;
        case VTERM_PROP_MOUSE:
            t->m_mouseMode = value->number;
            t->viewport()->setCursor(t->m_mouseMode == VTERM_PROP_MOUSE_NONE ? Qt::IBeamCursor : Qt::ArrowCursor);
            return 1;
        default:
            return 0;
        }
    }
    static int pushLine(int columns, const VTermScreenCell *cells, void *user)
    {
        TerminalWidget *t = self(user);
        while (columns > 0 && isBlank(cells[columns - 1]) && VTERM_COLOR_IS_DEFAULT_BG(&cells[columns - 1].bg)) {
            --columns;
        }
        t->m_history.emplace_back(cells, cells + columns);
        if (t->historySize() > kMaxHistory) {
            t->m_history.pop_front();
            // Le righe si rinumerano: la selezione e la vista restano sul loro testo.
            t->m_selectionStart.ry() -= 1;
            t->m_selectionEnd.ry() -= 1;
            t->m_anchor.ry() -= 1;
            if (t->m_selectionStart.y() < 0) {
                t->clearSelection();
            }
            QScrollBar *bar = t->verticalScrollBar();
            if (bar->value() < bar->maximum()) {
                bar->setValue(bar->value() - 1);
            }
        }
        return 1;
    }
    static int popLine(int columns, VTermScreenCell *cells, void *user)
    {
        TerminalWidget *t = self(user);
        if (t->m_history.empty()) {
            return 0;
        }
        const Line last = std::move(t->m_history.back());
        t->m_history.pop_back();
        VTermScreenCell blank{};
        blank.width = 1;
        blank.fg.type = VTERM_COLOR_DEFAULT_FG;
        blank.bg.type = VTERM_COLOR_DEFAULT_BG;
        for (int c = 0; c < columns; ++c) {
            cells[c] = c < static_cast<int>(last.size()) ? last[static_cast<size_t>(c)] : blank;
        }
        return 1;
    }
    static int clearHistory(void *user)
    {
        self(user)->m_history.clear();
        self(user)->clearSelection();
        return 1;
    }
};

// --- Creazione ----------------------------------------------------------------

TerminalWidget::TerminalWidget(QWidget *parent)
    : QAbstractScrollArea(parent)
{
    setFrameShape(QFrame::NoFrame);
    setFocusPolicy(Qt::StrongFocus);
    setAttribute(Qt::WA_InputMethodEnabled);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
    viewport()->setCursor(Qt::IBeamCursor);
    setAccessibleName(i18n("Console"));

    m_vterm = vterm_new(24, 80);
    vterm_set_utf8(m_vterm, 1);
    vterm_output_set_callback(m_vterm, &Callbacks::output, this);
    m_screen = vterm_obtain_screen(m_vterm);
    static const VTermScreenCallbacks callbacks = {
        nullptr, // damage: si ridisegna tutto dopo ogni blocco di dati
        nullptr,
        &Callbacks::moveCursor,
        &Callbacks::setProperty,
        nullptr,
        nullptr,
        &Callbacks::pushLine,
        &Callbacks::popLine,
        &Callbacks::clearHistory,
    };
    vterm_screen_set_callbacks(m_screen, &callbacks, this);
    vterm_screen_enable_altscreen(m_screen, 1);
    vterm_screen_reset(m_screen, 1);

    connect(verticalScrollBar(), &QScrollBar::valueChanged, viewport(), qOverload<>(&QWidget::update));
    updateFont();
}

TerminalWidget::~TerminalWidget()
{
    delete m_shell;
    m_shell = nullptr;
    vterm_free(m_vterm);
}

bool TerminalWidget::start(const Platform::TerminalCommand &command)
{
    updateGrid();
    if (!command.notice.isEmpty()) {
        feed(command.notice.toUtf8() + "\r\n");
    }
    m_shell = new ShellProcess(this);
    connect(m_shell, &ShellProcess::received, this, &TerminalWidget::feed);
    connect(m_shell, &ShellProcess::finished, this, &TerminalWidget::finished);
    QString error;
    if (!m_shell->start(command, gridSize(), &error)) {
        delete m_shell;
        m_shell = nullptr;
        feed(i18n("Cannot start the shell: %1", error).toUtf8());
        return false;
    }
    return true;
}

bool TerminalWidget::isBusy() const
{
    return m_shell && m_shell->isBusy();
}

QSize TerminalWidget::gridSize() const
{
    int rows = 0;
    int columns = 0;
    vterm_get_size(m_vterm, &rows, &columns);
    return {columns, rows};
}

void TerminalWidget::updateFont()
{
    QFont font = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    font.setKerning(false);
    const QFontMetricsF metrics(font);
    const qreal advance = metrics.horizontalAdvance(QLatin1Char('M'));
    m_cellWidth = qMax(1, static_cast<int>(std::ceil(advance)));
    m_cellHeight = qMax(1, static_cast<int>(std::ceil(metrics.height())));
    m_ascent = static_cast<int>(std::ceil(metrics.ascent()));
    // Colonne di larghezza intera anche se il carattere non lo è.
    font.setLetterSpacing(QFont::AbsoluteSpacing, m_cellWidth - advance);
    viewport()->setFont(font);
}

void TerminalWidget::updateGrid()
{
    const int columns = qMax(kMinColumns, viewport()->width() / m_cellWidth);
    const int rows = qMax(kMinRows, viewport()->height() / m_cellHeight);
    if (gridSize() == QSize(columns, rows)) {
        return;
    }
    clearSelection();
    vterm_set_size(m_vterm, rows, columns);
    vterm_state_get_cursorpos(vterm_obtain_state(m_vterm), &m_cursor);
    if (m_shell) {
        m_shell->resize({columns, rows});
    }
    updateScrollBar(true);
}

void TerminalWidget::updateScrollBar(bool toBottom)
{
    QScrollBar *bar = verticalScrollBar();
    bar->setPageStep(gridSize().height());
    bar->setRange(0, historySize());
    if (toBottom) {
        bar->setValue(bar->maximum());
    }
    viewport()->update();
}

// --- Dati ---------------------------------------------------------------------

void TerminalWidget::feed(const QByteArray &data)
{
    const bool atBottom = verticalScrollBar()->value() >= verticalScrollBar()->maximum();
    vterm_input_write(m_vterm, data.constData(), static_cast<size_t>(data.size()));
    updateScrollBar(atBottom);
    updateMicroFocus();
}

void TerminalWidget::send(const QByteArray &data)
{
    if (m_shell) {
        m_shell->write(data);
    }
}

int TerminalWidget::historySize() const
{
    return static_cast<int>(m_history.size());
}

int TerminalWidget::totalLines() const
{
    return historySize() + gridSize().height();
}

TerminalWidget::Line TerminalWidget::line(int index) const
{
    if (index < 0 || index >= totalLines()) {
        return {};
    }
    if (index < historySize()) {
        return m_history[static_cast<size_t>(index)];
    }
    const int columns = gridSize().width();
    Line cells(static_cast<size_t>(columns));
    for (int c = 0; c < columns; ++c) {
        vterm_screen_get_cell(m_screen, {index - historySize(), c}, &cells[static_cast<size_t>(c)]);
    }
    return cells;
}

QString TerminalWidget::lineText(const Line &cells, int from, int to) const
{
    int end = qMin(to, static_cast<int>(cells.size()));
    if (to >= static_cast<int>(cells.size())) {
        while (end > from && isBlank(cells[static_cast<size_t>(end - 1)])) {
            --end;
        }
    }
    QString out;
    for (int c = from; c < end; ++c) {
        const VTermScreenCell &cell = cells[static_cast<size_t>(c)];
        if (cell.chars[0] != kWideTail) {
            out += isBlank(cell) ? QStringLiteral(" ") : cellText(cell);
        }
    }
    return out;
}

QString TerminalWidget::textBetween(QPoint from, QPoint to) const
{
    const int columns = gridSize().width();
    QString out;
    for (int y = from.y(); y <= to.y() && y < totalLines(); ++y) {
        const Line cells = line(y);
        out += lineText(cells, y == from.y() ? from.x() : 0, y == to.y() ? to.x() : columns);
        // Una riga piena fino al bordo prosegue nella successiva.
        const bool wrapped = static_cast<int>(cells.size()) >= columns && !isBlank(cells.back());
        if (y < to.y() && !wrapped) {
            out += QLatin1Char('\n');
        }
    }
    return out;
}

QString TerminalWidget::text() const
{
    return textBetween({0, 0}, {gridSize().width(), totalLines() - 1});
}

// --- Selezione e appunti ------------------------------------------------------

QString TerminalWidget::selectedText() const
{
    return before(m_selectionStart, m_selectionEnd) ? textBetween(m_selectionStart, m_selectionEnd) : QString();
}

void TerminalWidget::clearSelection()
{
    m_selectionStart = m_selectionEnd = QPoint();
    m_selecting = false;
    viewport()->update();
}

bool TerminalWidget::isSelected(int lineIndex, int column) const
{
    const QPoint p(column, lineIndex);
    return !before(p, m_selectionStart) && before(p, m_selectionEnd);
}

void TerminalWidget::copy()
{
    const QString selected = selectedText();
    if (!selected.isEmpty()) {
        QApplication::clipboard()->setText(selected);
    }
}

void TerminalWidget::paste()
{
    pasteText(QApplication::clipboard()->text());
}

void TerminalWidget::selectAll()
{
    int last = totalLines() - 1;
    while (last > 0 && lineText(line(last), 0, gridSize().width()).isEmpty()) {
        --last;
    }
    m_selectionStart = {0, 0};
    m_selectionEnd = {gridSize().width(), last};
    viewport()->update();
}

void TerminalWidget::pasteText(const QString &text)
{
    if (text.isEmpty()) {
        return;
    }
    QString clean = text;
    clean.replace(QLatin1String("\r\n"), QLatin1String("\n")).replace(QLatin1Char('\n'), QLatin1Char('\r'));
    // I caratteri di controllo nel testo incollato potrebbero fingere dei tasti
    // (fra cui la fine dell'incolla, che farebbe eseguire il resto).
    clean.removeIf([](QChar c) {
        return (c.unicode() < 0x20 && c != QLatin1Char('\r') && c != QLatin1Char('\t')) || (c.unicode() >= 0x7f && c.unicode() < 0xa0);
    });
    vterm_keyboard_start_paste(m_vterm);
    send(clean.toUtf8());
    vterm_keyboard_end_paste(m_vterm);
    updateScrollBar(true);
}

// --- Disegno --------------------------------------------------------------------

QColor TerminalWidget::color(const VTermColor &c, bool foreground) const
{
    if (foreground ? VTERM_COLOR_IS_DEFAULT_FG(&c) : VTERM_COLOR_IS_DEFAULT_BG(&c)) {
        return palette().color(foreground ? QPalette::Text : QPalette::Base);
    }
    if (VTERM_COLOR_IS_INDEXED(&c) && c.indexed.idx < 16) {
        const bool dark = palette().color(QPalette::Base).lightness() < 128;
        return QColor::fromRgb((dark ? kDarkColors : kLightColors)[c.indexed.idx]);
    }
    VTermColor rgb = c;
    vterm_screen_convert_color_to_rgb(m_screen, &rgb);
    return QColor(rgb.rgb.red, rgb.rgb.green, rgb.rgb.blue);
}

QRect TerminalWidget::cursorRect() const
{
    const int row = historySize() + m_cursor.row - verticalScrollBar()->value();
    return {m_cursor.col * m_cellWidth, row * m_cellHeight, m_cellWidth, m_cellHeight};
}

void TerminalWidget::paintEvent(QPaintEvent *event)
{
    QPainter painter(viewport());
    painter.fillRect(event->rect(), palette().color(QPalette::Base));
    const QFont base = viewport()->font();
    const int first = verticalScrollBar()->value();
    const int columns = gridSize().width();
    const int firstRow = event->rect().top() / m_cellHeight;
    const int lastRow = event->rect().bottom() / m_cellHeight;
    for (int row = firstRow; row <= lastRow; ++row) {
        const int index = first + row;
        const Line cells = line(index);
        const int y = row * m_cellHeight;
        const int count = qMin(columns, static_cast<int>(cells.size()));
        for (int c = 0; c < count;) {
            const VTermScreenCell &cell = cells[static_cast<size_t>(c)];
            const bool selected = isSelected(index, c);
            // Le celle ASCII uguali nell'aspetto si disegnano insieme; le altre
            // una per una, così restano allineate qualunque carattere le disegni.
            const auto simple = [](const VTermScreenCell &x) {
                return x.chars[0] < 0x7f && x.chars[1] == 0;
            };
            int end = c + qMax(1, static_cast<int>(cell.width));
            QString text = isBlank(cell) ? QStringLiteral(" ") : cell.chars[0] == kWideTail ? QString() : cellText(cell);
            if (simple(cell)) {
                while (end < count && simple(cells[static_cast<size_t>(end)]) && sameLook(cell, cells[static_cast<size_t>(end)])
                       && isSelected(index, end) == selected) {
                    const VTermScreenCell &next = cells[static_cast<size_t>(end)];
                    text += isBlank(next) ? QStringLiteral(" ") : cellText(next);
                    ++end;
                }
            }
            QColor fg = color(cell.fg, true);
            QColor bg = color(cell.bg, false);
            if (cell.attrs.reverse) {
                std::swap(fg, bg);
            }
            if (selected) {
                fg = palette().color(QPalette::HighlightedText);
                bg = palette().color(QPalette::Highlight);
            }
            const QRect rect(c * m_cellWidth, y, (end - c) * m_cellWidth, m_cellHeight);
            if (bg != palette().color(QPalette::Base)) {
                painter.fillRect(rect, bg);
            }
            if (!cell.attrs.conceal && !text.trimmed().isEmpty()) {
                QFont font = base;
                font.setBold(cell.attrs.bold);
                font.setItalic(cell.attrs.italic);
                painter.setFont(font);
                painter.setPen(fg);
                painter.drawText(QPoint(rect.left(), y + m_ascent), text);
            }
            if (cell.attrs.underline) {
                painter.fillRect(rect.left(), y + m_ascent + 1, rect.width(), 1, fg);
            }
            if (cell.attrs.strike) {
                painter.fillRect(rect.left(), y + m_cellHeight / 2, rect.width(), 1, fg);
            }
            c = end;
        }
    }

    const QRect cursor = cursorRect();
    painter.setFont(base);
    if (!m_preedit.isEmpty()) {
        const QRect rect(cursor.left(), cursor.top(), painter.fontMetrics().horizontalAdvance(m_preedit), m_cellHeight);
        painter.fillRect(rect, palette().color(QPalette::AlternateBase));
        painter.setPen(palette().color(QPalette::Text));
        painter.drawText(QPoint(rect.left(), rect.top() + m_ascent), m_preedit);
        painter.drawLine(rect.bottomLeft(), rect.bottomRight());
        return;
    }
    if (!m_cursorVisible || !m_shell) {
        return;
    }
    const QColor ink = palette().color(QPalette::Text);
    if (!hasFocus()) {
        painter.setPen(ink);
        painter.drawRect(cursor.adjusted(0, 0, -1, -1));
    } else if (m_cursorShape == VTERM_PROP_CURSORSHAPE_BAR_LEFT) {
        painter.fillRect(cursor.left(), cursor.top(), 2, cursor.height(), ink);
    } else if (m_cursorShape == VTERM_PROP_CURSORSHAPE_UNDERLINE) {
        painter.fillRect(cursor.left(), cursor.bottom() - 1, cursor.width(), 2, ink);
    } else {
        painter.fillRect(cursor, ink);
        VTermScreenCell cell{};
        vterm_screen_get_cell(m_screen, m_cursor, &cell);
        if (!isBlank(cell) && cell.chars[0] != kWideTail) {
            painter.setPen(palette().color(QPalette::Base));
            painter.drawText(QPoint(cursor.left(), cursor.top() + m_ascent), cellText(cell));
        }
    }
}

void TerminalWidget::resizeEvent(QResizeEvent *event)
{
    QAbstractScrollArea::resizeEvent(event);
    // Nascosto o ancora senza misure: la shell non deve vedere una finestra minuscola.
    if (isVisible() || !m_shell) {
        updateGrid();
    }
}

void TerminalWidget::changeEvent(QEvent *event)
{
    QAbstractScrollArea::changeEvent(event);
    if (event->type() == QEvent::ApplicationFontChange || event->type() == QEvent::FontChange) {
        updateFont();
        updateGrid();
    }
}

// --- Tastiera --------------------------------------------------------------------

bool TerminalWidget::event(QEvent *event)
{
    if (event->type() == QEvent::ShortcutOverride) {
        // I tasti vanno alla shell e non alle scorciatoie della finestra
        // (Ctrl+C, Ctrl+R, F5, Canc…), tranne quelle con i modificatori dei comandi.
        auto *key = static_cast<QKeyEvent *>(event);
        const Qt::KeyboardModifiers command = Platform::terminalKeys().command;
        if ((key->modifiers() & command) != command) {
            event->accept();
            return true;
        }
    }
    return QAbstractScrollArea::event(event);
}

bool TerminalWidget::focusNextPrevChild(bool)
{
    return false; // Tab serve alla shell
}

void TerminalWidget::keyPressEvent(QKeyEvent *event)
{
    const Platform::TerminalKeys keys = Platform::terminalKeys();
    const Qt::KeyboardModifiers modifiers = event->modifiers() & ~Qt::KeypadModifier;
    const int key = event->key();
    const bool letter = key >= Qt::Key_A && key <= Qt::Key_Z;
    if ((modifiers & keys.command) == keys.command) {
        if (key == Qt::Key_C) {
            copy();
        } else if (key == Qt::Key_V) {
            paste();
        } else if (key == Qt::Key_A) {
            selectAll();
        } else {
            event->ignore();
        }
        return;
    }

    QScrollBar *bar = verticalScrollBar();
    if (modifiers == Qt::ShiftModifier && !m_altScreen && (key == Qt::Key_PageUp || key == Qt::Key_PageDown)) {
        bar->setValue(bar->value() + (key == Qt::Key_PageUp ? -1 : 1) * qMax(1, bar->pageStep() - 1));
        return;
    }

    const bool control = modifiers & keys.control;
    const bool meta = (modifiers & Qt::AltModifier) && !(keys.altTypesText && !event->text().isEmpty());
    QByteArray bytes;
    switch (key) {
    case Qt::Key_Return:
    case Qt::Key_Enter:
        bytes = "\r";
        break;
    case Qt::Key_Backspace:
        bytes = control ? "\x08" : "\x7f";
        break;
    case Qt::Key_Escape:
        bytes = "\x1b";
        break;
    case Qt::Key_Tab:
        bytes = "\t";
        break;
    case Qt::Key_Backtab:
        bytes = "\x1b[Z";
        break;
    default:
        if (const VTermKey special = specialKey(key); special != VTERM_KEY_NONE) {
            clearSelection();
            vterm_keyboard_key(m_vterm, special, vtermModifiers(modifiers));
            updateScrollBar(true);
            return;
        }
        if (control && letter) {
            bytes = QByteArray(1, static_cast<char>(key - Qt::Key_A + 1));
        } else if (control && key == Qt::Key_Space) {
            bytes = QByteArray(1, '\0');
        } else if (control && key >= Qt::Key_BracketLeft && key <= Qt::Key_Underscore) {
            bytes = QByteArray(1, static_cast<char>(key & 0x1f));
        } else {
            bytes = event->text().toUtf8();
        }
        break;
    }
    if (bytes.isEmpty()) {
        event->ignore(); // solo modificatori, tasti multimediali…
        return;
    }
    clearSelection();
    send(meta ? QByteArray("\x1b") + bytes : bytes);
    updateScrollBar(true);
}

void TerminalWidget::inputMethodEvent(QInputMethodEvent *event)
{
    m_preedit = event->preeditString();
    if (!event->commitString().isEmpty()) {
        clearSelection();
        send(event->commitString().toUtf8());
        updateScrollBar(true);
    }
    viewport()->update();
    event->accept();
}

QVariant TerminalWidget::inputMethodQuery(Qt::InputMethodQuery query) const
{
    switch (query) {
    case Qt::ImEnabled:
        return true;
    case Qt::ImCursorRectangle:
        return cursorRect();
    case Qt::ImHints:
        return static_cast<int>(Qt::ImhNoPredictiveText | Qt::ImhNoAutoUppercase);
    default:
        return QAbstractScrollArea::inputMethodQuery(query);
    }
}

void TerminalWidget::focusInEvent(QFocusEvent *event)
{
    QAbstractScrollArea::focusInEvent(event);
    vterm_state_focus_in(vterm_obtain_state(m_vterm));
    viewport()->update();
}

void TerminalWidget::focusOutEvent(QFocusEvent *event)
{
    QAbstractScrollArea::focusOutEvent(event);
    vterm_state_focus_out(vterm_obtain_state(m_vterm));
    viewport()->update();
}

// --- Mouse -----------------------------------------------------------------------

QPoint TerminalWidget::cellAt(const QPointF &pos) const
{
    const int column = qBound(0, static_cast<int>(std::floor(pos.x() / m_cellWidth)), gridSize().width());
    const int row = static_cast<int>(std::floor(pos.y() / m_cellHeight));
    return {column, qBound(0, verticalScrollBar()->value() + row, totalLines() - 1)};
}

bool TerminalWidget::sendMouse(const QPointF &pos, int button, bool pressed, Qt::KeyboardModifiers modifiers)
{
    if (m_mouseMode == VTERM_PROP_MOUSE_NONE || (modifiers & Qt::ShiftModifier)) {
        return false;
    }
    const QSize grid = gridSize();
    const int row = qBound(0, static_cast<int>(pos.y()) / m_cellHeight, grid.height() - 1);
    const int column = qBound(0, static_cast<int>(pos.x()) / m_cellWidth, grid.width() - 1);
    const VTermModifier mods = vtermModifiers(modifiers);
    vterm_mouse_move(m_vterm, row, column, mods);
    if (button > 0) {
        vterm_mouse_button(m_vterm, button, pressed, mods);
    }
    return true;
}

void TerminalWidget::mousePressEvent(QMouseEvent *event)
{
    const int button = event->button() == Qt::LeftButton ? 1 : event->button() == Qt::MiddleButton ? 2 : event->button() == Qt::RightButton ? 3 : 0;
    if (button && sendMouse(event->position(), button, true, event->modifiers())) {
        return;
    }
    if (event->button() == Qt::LeftButton) {
        clearSelection();
        m_anchor = cellAt(event->position());
        m_selecting = true;
    } else if (event->button() == Qt::MiddleButton && QApplication::clipboard()->supportsSelection()) {
        pasteText(QApplication::clipboard()->text(QClipboard::Selection));
    }
}

void TerminalWidget::mouseMoveEvent(QMouseEvent *event)
{
    if (!m_selecting) {
        sendMouse(event->position(), 0, false, event->modifiers());
        return;
    }
    if (event->position().y() < 0) {
        verticalScrollBar()->triggerAction(QAbstractSlider::SliderSingleStepSub);
    } else if (event->position().y() > viewport()->height()) {
        verticalScrollBar()->triggerAction(QAbstractSlider::SliderSingleStepAdd);
    }
    // L'estremo segue la metà della cella, come in un editor di testo.
    const QPoint p = cellAt(event->position() + QPointF(m_cellWidth / 2.0, 0));
    m_selectionStart = before(p, m_anchor) ? p : m_anchor;
    m_selectionEnd = before(p, m_anchor) ? m_anchor : p;
    viewport()->update();
}

void TerminalWidget::mouseReleaseEvent(QMouseEvent *event)
{
    if (m_selecting) {
        m_selecting = false;
        const QString selected = selectedText();
        if (!selected.isEmpty() && QApplication::clipboard()->supportsSelection()) {
            QApplication::clipboard()->setText(selected, QClipboard::Selection);
        }
        return;
    }
    const int button = event->button() == Qt::LeftButton ? 1 : event->button() == Qt::MiddleButton ? 2 : event->button() == Qt::RightButton ? 3 : 0;
    if (button) {
        sendMouse(event->position(), button, false, event->modifiers());
    }
}

void TerminalWidget::mouseDoubleClickEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton || sendMouse(event->position(), 1, true, event->modifiers())) {
        return;
    }
    const QPoint p = cellAt(event->position());
    const Line cells = line(p.y());
    const auto isWord = [&cells](int c) {
        const uint32_t ch = c >= 0 && c < static_cast<int>(cells.size()) ? cells[static_cast<size_t>(c)].chars[0] : 0;
        return ch == kWideTail || (ch != 0 && (QChar::isLetterOrNumber(ch) || QStringLiteral("_-./~:@").contains(QChar(static_cast<char16_t>(ch)))));
    };
    if (!isWord(p.x())) {
        return;
    }
    int from = p.x();
    int to = p.x() + 1;
    while (isWord(from - 1)) {
        --from;
    }
    while (isWord(to)) {
        ++to;
    }
    m_anchor = m_selectionStart = {from, p.y()};
    m_selectionEnd = {to, p.y()};
    viewport()->update();
}

void TerminalWidget::wheelEvent(QWheelEvent *event)
{
    const bool toProgram = m_mouseMode != VTERM_PROP_MOUSE_NONE && !(event->modifiers() & Qt::ShiftModifier);
    if (!toProgram && !m_altScreen) {
        QAbstractScrollArea::wheelEvent(event);
        return;
    }
    // Un passo ogni 40 unità: tre righe per scatto di una rotella normale.
    m_wheelDelta += event->angleDelta().y();
    const int steps = m_wheelDelta / 40;
    m_wheelDelta -= steps * 40;
    for (int i = 0; i < std::abs(steps); ++i) {
        if (!toProgram) { // less, man…: la rotella vale come le frecce
            vterm_keyboard_key(m_vterm, steps > 0 ? VTERM_KEY_UP : VTERM_KEY_DOWN, VTERM_MOD_NONE);
        } else {
            sendMouse(event->position(), steps > 0 ? 4 : 5, true, event->modifiers());
        }
    }
    event->accept();
}

void TerminalWidget::contextMenuEvent(QContextMenuEvent *event)
{
    if (m_mouseMode != VTERM_PROP_MOUSE_NONE && !(event->modifiers() & Qt::ShiftModifier) && event->reason() == QContextMenuEvent::Mouse) {
        return; // il clic è andato al programma
    }
    QMenu menu(this);
    QAction *copyAction = menu.addAction(QIcon::fromTheme(QStringLiteral("edit-copy")), i18n("Copy"), this, &TerminalWidget::copy);
    copyAction->setEnabled(!selectedText().isEmpty());
    QAction *pasteAction = menu.addAction(QIcon::fromTheme(QStringLiteral("edit-paste")), i18n("Paste"), this, &TerminalWidget::paste);
    pasteAction->setEnabled(!QApplication::clipboard()->text().isEmpty());
    menu.addSeparator();
    menu.addAction(QIcon::fromTheme(QStringLiteral("edit-select-all")), i18n("Select All"), this, &TerminalWidget::selectAll);
    menu.exec(event->globalPos());
}

} // namespace SQLNav::Ui
