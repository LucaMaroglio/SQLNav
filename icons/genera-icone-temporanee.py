#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Luca Maroglio
# SPDX-License-Identifier: GPL-3.0-only
"""Genera le icone SVG TEMPORANEE di SQLNav in icons/sqlnav/.

Sono segnaposto geometrici semplici, da sostituire con le icone definitive.
Regola: dove esiste un'icona Breeze adatta si usa quella; qui ci sono solo le
icone specifiche del dominio. Tutti i nomi iniziano con "sqlnav-".

Uso:  python3 icons/genera-icone-temporanee.py
"""

from pathlib import Path

OUT = Path(__file__).resolve().parent / "sqlnav"

# Palette (leggibile sia su tema chiaro sia scuro)
BLUE = "#3daee9"
DBLUE = "#2980b9"
GREEN = "#27ae60"
RED = "#da4453"
ORANGE = "#f67400"
YELLOW = "#fdbc4b"
PURPLE = "#9b59b6"
TEAL = "#16a085"
GRAY = "#7f8c8d"
DARK = "#4d5656"
WHITE = "#fcfcfc"


def svg(body: str) -> str:
    return (
        '<svg xmlns="http://www.w3.org/2000/svg" width="24" height="24" viewBox="0 0 24 24">\n'
        f"{body}\n</svg>\n"
    )


# --- Primitive -------------------------------------------------------------

def cylinder(x=4, y=3, w=16, h=18, fill=BLUE, stroke=DBLUE):
    rx, ry = w / 2, 2.5
    cx = x + rx
    return (
        f'<path d="M{x},{y + ry} v{h - 2 * ry} a{rx},{ry} 0 0 0 {w},0 v-{h - 2 * ry}" '
        f'fill="{fill}" stroke="{stroke}" stroke-width="1"/>'
        f'<ellipse cx="{cx}" cy="{y + ry}" rx="{rx}" ry="{ry}" fill="{WHITE}" stroke="{stroke}" stroke-width="1"/>'
        f'<path d="M{x},{y + h / 2} a{rx},{ry} 0 0 0 {w},0" fill="none" stroke="{stroke}" stroke-width="0.8" opacity="0.6"/>'
    )


def badge(text, fill, x=11, y=11, w=12, h=11, size=7):
    return (
        f'<rect x="{x}" y="{y}" width="{w}" height="{h}" rx="2" fill="{fill}" stroke="{WHITE}" stroke-width="0.8"/>'
        f'<text x="{x + w / 2}" y="{y + h / 2 + size * 0.36}" font-family="sans-serif" font-size="{size}" '
        f'font-weight="bold" text-anchor="middle" fill="{WHITE}">{text}</text>'
    )


def grid(x=3, y=4, w=18, h=16, head=ORANGE, stroke=DARK, cols=3, rows=3):
    s = [f'<rect x="{x}" y="{y}" width="{w}" height="{h}" rx="1.5" fill="{WHITE}" stroke="{stroke}" stroke-width="1"/>',
         f'<rect x="{x}" y="{y}" width="{w}" height="4" rx="1.5" fill="{head}"/>']
    for i in range(1, cols):
        cx = x + w * i / cols
        s.append(f'<line x1="{cx}" y1="{y + 4}" x2="{cx}" y2="{y + h}" stroke="{stroke}" stroke-width="0.7"/>')
    for j in range(1, rows):
        cy = y + 4 + (h - 4) * j / rows
        s.append(f'<line x1="{x}" y1="{cy}" x2="{x + w}" y2="{cy}" stroke="{stroke}" stroke-width="0.7"/>')
    return "".join(s)


def doc(fill=WHITE, stroke=DARK):
    return (f'<path d="M5,2.5 h10 l4,4 v15 h-14 z" fill="{fill}" stroke="{stroke}" stroke-width="1"/>'
            f'<path d="M15,2.5 v4 h4" fill="none" stroke="{stroke}" stroke-width="1"/>')


def lines(x=7, y=9, n=4, w=10, color=GRAY, step=3):
    return "".join(f'<line x1="{x}" y1="{y + i * step}" x2="{x + (w if i % 2 == 0 else w - 3)}" y2="{y + i * step}" '
                   f'stroke="{color}" stroke-width="1.2" stroke-linecap="round"/>' for i in range(n))


def play(x=12, y=11, s=10, fill=GREEN):
    return f'<path d="M{x},{y} l{s},{s / 2} l-{s},{s / 2} z" fill="{fill}" stroke="{WHITE}" stroke-width="0.8"/>'


def key(fill=YELLOW, stroke="#b9770e"):
    return (f'<circle cx="7.5" cy="12" r="4.5" fill="{fill}" stroke="{stroke}" stroke-width="1"/>'
            f'<circle cx="7.5" cy="12" r="1.5" fill="{WHITE}"/>'
            f'<path d="M12,11 h9 v2.5 h-2 v2.5 h-2.5 v-2.5 h-4.5 z" fill="{fill}" stroke="{stroke}" stroke-width="1"/>')


def plus(x=17, y=17, r=5, fill=GREEN):
    return (f'<circle cx="{x}" cy="{y}" r="{r}" fill="{fill}" stroke="{WHITE}" stroke-width="0.8"/>'
            f'<path d="M{x - r / 2},{y} h{r} M{x},{y - r / 2} v{r}" stroke="{WHITE}" stroke-width="1.6"/>')


def text(t, x=12, y=16, size=9, fill=DARK, weight="bold"):
    return (f'<text x="{x}" y="{y}" font-family="monospace" font-size="{size}" font-weight="{weight}" '
            f'text-anchor="middle" fill="{fill}">{t}</text>')


# --- Icone -----------------------------------------------------------------

ICONS = {
    # Applicazione
    "sqlnav": cylinder(3, 2, 15, 19) + '<path d="M13,13 l9,4.5 l-9,4.5 l2.2,-4.5 z" fill="' + ORANGE + '" stroke="' + WHITE + '" stroke-width="0.8"/>',

    # Tipi di connessione (lo stato "chiuso" si ottiene con QIcon::Disabled)
    "sqlnav-conn-mysql": cylinder(2, 2, 13, 17) + badge("My", ORANGE),
    "sqlnav-conn-mariadb": cylinder(2, 2, 13, 17) + badge("Ma", "#a0522d"),
    "sqlnav-conn-postgresql": cylinder(2, 2, 13, 17) + badge("Pg", "#336791"),
    "sqlnav-conn-sqlite": cylinder(2, 2, 13, 17) + badge("Lt", TEAL),

    # Sovrapposizioni (angolo in basso a destra, 10x10)
    "sqlnav-overlay-ssh": '<rect x="12" y="12" width="11" height="11" rx="2" fill="' + DARK + '"/>' + text(">_", 17.5, 20.5, 6.5, WHITE),
    "sqlnav-overlay-ssl": ('<path d="M14.5,17 v-2.5 a3,3 0 0 1 6,0 v2.5" fill="none" stroke="' + DARK + '" stroke-width="1.4"/>'
                           '<rect x="13" y="17" width="9" height="6" rx="1" fill="' + YELLOW + '" stroke="' + DARK + '" stroke-width="0.8"/>'),

    # Albero degli oggetti
    "sqlnav-database": cylinder(),
    "sqlnav-schema": ('<rect x="3" y="3" width="18" height="18" rx="2" fill="none" stroke="' + PURPLE + '" stroke-width="1.4" stroke-dasharray="3,1.5"/>'
                      + text("S", 12, 16.5, 11, PURPLE)),
    "sqlnav-table": grid(),
    "sqlnav-view": grid(head=BLUE) + '<circle cx="17" cy="17" r="4.5" fill="' + WHITE + '" stroke="' + DBLUE + '" stroke-width="1.2"/><circle cx="17" cy="17" r="1.8" fill="' + DBLUE + '"/>',
    "sqlnav-materialized-view": grid(head=PURPLE) + '<circle cx="17" cy="17" r="4.5" fill="' + PURPLE + '" stroke="' + WHITE + '" stroke-width="0.8"/><circle cx="17" cy="17" r="1.8" fill="' + WHITE + '"/>',
    "sqlnav-function": '<rect x="2.5" y="3" width="19" height="18" rx="3" fill="' + GREEN + '"/>' + text("fx", 12, 16.5, 10, WHITE),
    "sqlnav-procedure": '<rect x="2.5" y="3" width="19" height="18" rx="3" fill="' + DBLUE + '"/>' + text("P()", 12, 16, 8, WHITE),
    "sqlnav-trigger": '<path d="M13.5,2 L5,13.5 h6 l-1.5,8.5 L19,10 h-6 z" fill="' + YELLOW + '" stroke="#b9770e" stroke-width="1" stroke-linejoin="round"/>',
    "sqlnav-index": ('<rect x="4" y="3" width="16" height="18" rx="1.5" fill="' + WHITE + '" stroke="' + DARK + '" stroke-width="1"/>'
                     '<path d="M4,7 h3 M4,11 h3 M4,15 h3" stroke="' + DARK + '" stroke-width="1"/>'
                     + text("A", 13.5, 11, 6, ORANGE) + text("Z", 13.5, 18.5, 6, ORANGE)),
    "sqlnav-sequence": '<rect x="2.5" y="6" width="19" height="12" rx="2" fill="' + WHITE + '" stroke="' + DARK + '" stroke-width="1"/>' + text("123", 12, 14.8, 7.5, TEAL),
    "sqlnav-query": doc() + text("SQL", 12, 17, 5.5, DBLUE),
    "sqlnav-user": ('<circle cx="12" cy="8" r="4.5" fill="' + BLUE + '" stroke="' + DBLUE + '" stroke-width="1"/>'
                    '<path d="M3.5,21 a8.5,7 0 0 1 17,0 z" fill="' + BLUE + '" stroke="' + DBLUE + '" stroke-width="1"/>'),

    # Toolbar principale
    "sqlnav-new-connection": cylinder(2, 2, 13, 17) + plus(),
    "sqlnav-new-database": cylinder(2, 2, 13, 17, "#95a5a6", DARK) + plus(),
    "sqlnav-new-query": doc() + text("SQL", 11, 14, 5, DBLUE) + plus(),

    # Griglia dati
    "sqlnav-transaction-begin": '<circle cx="12" cy="12" r="9" fill="' + WHITE + '" stroke="' + DBLUE + '" stroke-width="1.4"/>' + text("T", 12, 16, 11, DBLUE),
    "sqlnav-commit": '<circle cx="12" cy="12" r="9" fill="' + GREEN + '"/><path d="M7.5,12.5 l3,3 l6,-7" fill="none" stroke="' + WHITE + '" stroke-width="2.2" stroke-linecap="round" stroke-linejoin="round"/>',
    "sqlnav-rollback": '<circle cx="12" cy="12" r="9" fill="' + RED + '"/><path d="M16,15.5 a4.5,4.5 0 1 0 -8,-3 m0,0 l-1.5,-3 m1.5,3 l3,-1" fill="none" stroke="' + WHITE + '" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round"/>',
    "sqlnav-null": '<rect x="1.5" y="6" width="21" height="12" rx="3" fill="none" stroke="' + GRAY + '" stroke-width="1.2"/>' + text("NULL", 12, 14.6, 6.5, GRAY),
    "sqlnav-form-view": ('<rect x="3" y="3" width="18" height="18" rx="1.5" fill="' + WHITE + '" stroke="' + DARK + '" stroke-width="1"/>'
                         + "".join(f'<rect x="5" y="{y}" width="4" height="2" fill="{GRAY}"/><rect x="10.5" y="{y - 0.5}" width="8.5" height="3" fill="none" stroke="{DBLUE}" stroke-width="0.8"/>' for y in (6, 11, 16))),

    # Designer
    "sqlnav-primary-key": key(),
    "sqlnav-foreign-key": key(BLUE, DBLUE),
    "sqlnav-unique": '<rect x="3" y="3" width="18" height="18" rx="3" fill="' + PURPLE + '"/>' + text("U", 12, 16.5, 11, WHITE),
    "sqlnav-check": '<rect x="3" y="3" width="18" height="18" rx="3" fill="none" stroke="' + TEAL + '" stroke-width="1.4"/><path d="M7,12.5 l3.5,3.5 l6.5,-8" fill="none" stroke="' + TEAL + '" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"/>',

    # Editor SQL
    "sqlnav-run": play(5, 3, 16),
    "sqlnav-run-selected": lines(3, 5, 4, 9, GRAY, 4) + '<rect x="2" y="7.5" width="12" height="3" fill="' + BLUE + '" opacity="0.45"/>' + play(13, 10, 10),
    "sqlnav-run-statement": lines(3, 5, 4, 9, GRAY, 4) + '<path d="M1.5,8 h1.5 v5 h-1.5" fill="none" stroke="' + ORANGE + '" stroke-width="1.4"/>' + play(13, 10, 10),
    "sqlnav-explain": doc() + lines(7, 9, 2, 8) + '<circle cx="15" cy="16" r="3.5" fill="' + WHITE + '" stroke="' + DBLUE + '" stroke-width="1.5"/><path d="M17.5,18.5 l3.5,3.5" stroke="' + DBLUE + '" stroke-width="2" stroke-linecap="round"/>',
    "sqlnav-beautify": lines(3, 5, 1, 14, DARK) + lines(6, 9, 1, 12, BLUE) + lines(6, 13, 1, 12, BLUE) + lines(3, 17, 1, 14, DARK) + '<path d="M19,2 l0.8,2 l2,0.8 l-2,0.8 l-0.8,2 l-0.8,-2 l-2,-0.8 l2,-0.8 z" fill="' + YELLOW + '"/>',
    "sqlnav-snippet": ('<path d="M4,3 h16 v18 l-3,-2 l-3,2 l-3,-2 l-3,2 l-4,-2 z" fill="' + WHITE + '" stroke="' + DARK + '" stroke-width="1"/>'
                       + text("{ }", 12, 14.5, 7.5, PURPLE)),

    # Strumenti
    "sqlnav-dump-sql": cylinder(2, 2, 12, 15) + '<path d="M18,9 v10 m-3.5,-3.5 l3.5,3.5 l3.5,-3.5" fill="none" stroke="' + GREEN + '" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"/>',
    "sqlnav-execute-sql-file": doc() + text("SQL", 11, 12, 5, DBLUE) + play(12, 12, 10),
    "sqlnav-find-in-database": cylinder(2, 2, 13, 17) + '<circle cx="16" cy="15" r="4" fill="' + WHITE + '" stroke="' + DARK + '" stroke-width="1.6"/><path d="M19,18 l3.5,3.5" stroke="' + DARK + '" stroke-width="2.2" stroke-linecap="round"/>',
    "sqlnav-server-monitor": '<rect x="2" y="4" width="20" height="14" rx="1.5" fill="' + DARK + '"/><path d="M4,13 h3.5 l2,-5 l3,8 l2,-4 h5.5" fill="none" stroke="' + GREEN + '" stroke-width="1.5" stroke-linejoin="round"/><path d="M8,21 h8" stroke="' + DARK + '" stroke-width="1.6"/>',
    "sqlnav-console": '<rect x="2" y="4" width="20" height="16" rx="1.5" fill="' + DARK + '"/>' + text(">_", 9, 15, 8, WHITE),
    "sqlnav-history": doc() + '<circle cx="15.5" cy="15.5" r="5" fill="' + WHITE + '" stroke="' + DBLUE + '" stroke-width="1.4"/><path d="M15.5,12.5 v3 l2,1.5" fill="none" stroke="' + DBLUE + '" stroke-width="1.3" stroke-linecap="round"/>',
    # Fase 9
    "sqlnav-structure-sync": (cylinder(1, 2, 9, 13, GREEN, "#1e8449") + cylinder(14, 9, 9, 13)
                              + '<path d="M8,18.5 h5 m-2,-2 l2,2 l-2,2" fill="none" stroke="' + DARK + '" stroke-width="1.5" stroke-linecap="round" stroke-linejoin="round"/>'),
    "sqlnav-er-diagram": ('<rect x="1.5" y="2.5" width="9" height="8" rx="1" fill="' + WHITE + '" stroke="' + DBLUE + '" stroke-width="1.2"/><rect x="1.5" y="2.5" width="9" height="2.5" fill="' + DBLUE + '"/>'
                          + '<rect x="13.5" y="13.5" width="9" height="8" rx="1" fill="' + WHITE + '" stroke="' + DBLUE + '" stroke-width="1.2"/><rect x="13.5" y="13.5" width="9" height="2.5" fill="' + DBLUE + '"/>'
                          + '<path d="M10.5,7 h4 v6.5" fill="none" stroke="' + ORANGE + '" stroke-width="1.5"/><path d="M12.5,13.5 l2,0 m-1,0 l0,-1.5" stroke="' + ORANGE + '" stroke-width="1.2"/>'),
    "sqlnav-query-builder": ('<rect x="1.5" y="2.5" width="8" height="9" rx="1" fill="' + WHITE + '" stroke="' + DARK + '" stroke-width="1.1"/><rect x="1.5" y="2.5" width="8" height="2.5" fill="' + ORANGE + '"/>'
                             + '<rect x="12.5" y="2.5" width="8" height="9" rx="1" fill="' + WHITE + '" stroke="' + DARK + '" stroke-width="1.1"/><rect x="12.5" y="2.5" width="8" height="2.5" fill="' + ORANGE + '"/>'
                             + '<path d="M9.5,8 h3" stroke="' + DBLUE + '" stroke-width="1.5"/>'
                             + text("SQL", 11.5, 20.5, 6.5, DBLUE)),

}


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    for old in OUT.glob("*.svg"):
        old.unlink()
    for name, body in sorted(ICONS.items()):
        (OUT / f"{name}.svg").write_text(svg(body), encoding="utf-8")
    print(f"{len(ICONS)} icone scritte in {OUT}")


if __name__ == "__main__":
    main()
