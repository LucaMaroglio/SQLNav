#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Luca Maroglio
# SPDX-License-Identifier: GPL-3.0-only
#
# Prepara le immagini della landing page (site/img) a partire dalle schermate
# di sqlnav-snapshots. Le quattro cartelle si generano con:
#   LANGUAGE=en_US:en LANG=en_US.UTF-8 LC_ALL=en_US.UTF-8 build/debug/bin/sqlnav-snapshots <dir>/snap-en [--dark]
#   LANGUAGE=it LANG=it_IT.UTF-8 LC_ALL=it_IT.UTF-8 build/debug/bin/sqlnav-snapshots <dir>/snap-it [--dark]
# (cartelle snap-en, snap-en-dark, snap-it, snap-it-dark; servono i container di prova).
#
# main-window-macos(-dark).webp non passano da qui: sono schermate della finestra
# vera su macOS, riprese a mano (sqlnav-snapshots non include la barra del titolo).
#
# Uso: scripts/site-images.py <dir>
import sys
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parent.parent
SITE = ROOT / "site" / "img"

# schermata di sqlnav-snapshots -> nome nel sito
SCREENS = {
    "01-finestra": "main-window",
    "14-dialogo-ssh": "ssh-tunnel",
    "21-griglia-modifiche": "data-grid",
    "32-query-completamento": "sql-editor",
    "60-designer-campi": "table-designer",
    "72-oggetti-menu": "multi-selection",
    "94-sync-confronto": "structure-sync",
    "97-er-diagramma": "er-diagram",
    "99-query-builder": "query-builder",
    "86-monitor-processi": "server-monitor",
    "30-query-risultati": "sql-results",
    "25-vista-form": "form-view",
    "73-export-formato": "export-wizard",
}

FONT_BOLD = "/usr/share/fonts/truetype/noto/NotoSans-Bold.ttf"
FONT_REG = "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf"

OG_TEXT = {
    "en": ("Native database client for Linux and macOS",
           "MySQL · MariaDB · PostgreSQL · SQLite  —  free and open source"),
    "it": ("Client database nativo per Linux e macOS",
           "MySQL · MariaDB · PostgreSQL · SQLite  —  libero e open source"),
}


def screens(src: Path):
    for lang in ("en", "it"):
        out = SITE / "screens" / lang
        out.mkdir(parents=True, exist_ok=True)
        for suffix, folder in (("", f"snap-{lang}"), ("-dark", f"snap-{lang}-dark")):
            for snap, name in SCREENS.items():
                im = Image.open(src / folder / f"{snap}.png").convert("RGB")
                im.save(out / f"{name}{suffix}.webp", "WEBP", quality=84, method=6)


def icons():
    icon = Image.open(ROOT / "icons" / "icon.png").convert("RGBA")
    for size, name in ((32, "favicon-32.png"), (180, "apple-touch-icon.png"), (192, "icon-192.png")):
        icon.resize((size, size), Image.LANCZOS).save(SITE / name, optimize=True)
    (SITE / "icon.svg").write_bytes((ROOT / "icons" / "icon.svg").read_bytes())
    for src, name in (("logo.png", "logo.webp"), ("logoDark.png", "logo-dark.webp")):
        im = Image.open(ROOT / "icons" / src).convert("RGBA")
        im.resize((520, 520), Image.LANCZOS).save(SITE / name, "WEBP", quality=90, method=6)


def gradient(w, h):
    """Sfondo come l'icona: dal verde acqua in alto a sinistra al blu notte."""
    img = Image.new("RGB", (w, h))
    px = img.load()
    c0, c1, c2 = (0, 150, 170), (3, 71, 119), (10, 20, 100)
    for y in range(h):
        for x in range(w):
            t = min(1.0, (x / w * 0.6 + y / h * 0.4) * 1.15)
            a, b, u = (c0, c1, t / 0.5) if t < 0.5 else (c1, c2, (t - 0.5) / 0.5)
            px[x, y] = tuple(int(a[i] + (b[i] - a[i]) * u) for i in range(3))
    return img


def og(src: Path):
    for lang, (title, sub) in OG_TEXT.items():
        w, h = 1200, 630
        img = gradient(w, h)
        d = ImageDraw.Draw(img)
        # onda ciano, come nel logo
        d.ellipse((-200, h - 90, w + 200, h + 260), fill=(25, 227, 255))
        d.ellipse((-260, h - 70, w + 140, h + 300), fill=(10, 20, 100))
        icon = Image.open(ROOT / "icons" / "icon.png").convert("RGBA").resize((120, 120), Image.LANCZOS)
        img.paste(icon, (70, 64), icon)
        f_name = ImageFont.truetype(FONT_BOLD, 76)
        d.text((212, 70), "SQL", font=f_name, fill="white")
        d.text((212 + d.textlength("SQL", font=f_name), 70), "Nav", font=f_name, fill=(255, 117, 0))
        d.text((72, 210), title, font=ImageFont.truetype(FONT_BOLD, 46), fill="white")
        d.text((72, 276), sub, font=ImageFont.truetype(FONT_REG, 26), fill=(205, 232, 245))
        shot = Image.open(src / f"snap-{lang}" / "01-finestra.png").convert("RGB")
        shot = shot.resize((760, int(760 * shot.height / shot.width)), Image.LANCZOS)
        img.paste(shot, (400, 340))
        d.rectangle((400, 340, 400 + shot.width - 1, 340 + shot.height - 1), outline=(25, 227, 255), width=2)
        img.save(SITE / f"og-{lang}.png", optimize=True)


def main():
    if len(sys.argv) != 2:
        sys.exit("uso: scripts/site-images.py <cartella con snap-en, snap-en-dark, snap-it, snap-it-dark>")
    src = Path(sys.argv[1])
    SITE.mkdir(parents=True, exist_ok=True)
    screens(src)
    icons()
    og(src)


if __name__ == "__main__":
    main()
