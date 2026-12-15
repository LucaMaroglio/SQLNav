// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QAbstractScrollArea>
#include <QPoint>

#include <deque>
#include <memory>
#include <vector>

#include <vterm.h>

namespace SQLNav::Platform
{
struct TerminalCommand;
}

namespace SQLNav::Ui
{

class ShellProcess;

/// Terminale con una shell. L'emulazione (sequenze di controllo, schermo) è di
/// libvterm; qui ci sono disegno, righe scorse, tastiera, mouse e appunti.
class TerminalWidget : public QAbstractScrollArea
{
    Q_OBJECT

public:
    explicit TerminalWidget(QWidget *parent = nullptr);
    ~TerminalWidget() override;

    /// Avvia il programma; gli errori compaiono nel terminale stesso.
    bool start(const Platform::TerminalCommand &command);
    bool isBusy() const;
    QString selectedText() const;
    /// Testo dello schermo e delle righe scorse.
    QString text() const;
    QSize gridSize() const;

public Q_SLOTS: // copy, paste e selectAll sono usati anche dal menu Modifica
    void copy();
    void paste();
    void selectAll();

Q_SIGNALS:
    void finished();

protected:
    bool event(QEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void changeEvent(QEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void inputMethodEvent(QInputMethodEvent *event) override;
    QVariant inputMethodQuery(Qt::InputMethodQuery query) const override;
    void focusInEvent(QFocusEvent *event) override;
    void focusOutEvent(QFocusEvent *event) override;
    bool focusNextPrevChild(bool next) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;

private:
    using Line = std::vector<VTermScreenCell>;
    struct Callbacks;

    void updateFont();
    void updateGrid();
    void updateScrollBar(bool toBottom);
    void feed(const QByteArray &data);
    void send(const QByteArray &data);
    void pasteText(const QString &text);
    int historySize() const;
    int totalLines() const;
    /// Celle di una riga: prima quelle scorse, poi lo schermo.
    Line line(int index) const;
    QString lineText(const Line &cells, int from, int to) const;
    QString textBetween(QPoint from, QPoint to) const;
    /// Colonna e riga (assoluta) sotto un punto.
    QPoint cellAt(const QPointF &pos) const;
    bool isSelected(int lineIndex, int column) const;
    void clearSelection();
    QColor color(const VTermColor &c, bool foreground) const;
    QRect cursorRect() const;
    /// Passa l'evento del mouse al programma, se lo ha chiesto (Maiusc lo esclude).
    bool sendMouse(const QPointF &pos, int button, bool pressed, Qt::KeyboardModifiers modifiers);

    VTerm *m_vterm = nullptr;
    VTermScreen *m_screen = nullptr;
    ShellProcess *m_shell = nullptr;
    std::deque<Line> m_history;

    int m_cellWidth = 8;
    int m_cellHeight = 16;
    int m_ascent = 12;
    VTermPos m_cursor{0, 0};
    bool m_cursorVisible = true;
    int m_cursorShape = VTERM_PROP_CURSORSHAPE_BLOCK;
    bool m_altScreen = false;
    int m_mouseMode = VTERM_PROP_MOUSE_NONE;
    QString m_preedit;

    // Selezione: x = colonna, y = riga assoluta; l'estremo finale è escluso.
    QPoint m_anchor;
    QPoint m_selectionStart;
    QPoint m_selectionEnd;
    bool m_selecting = false;
    int m_wheelDelta = 0;
};

} // namespace SQLNav::Ui
