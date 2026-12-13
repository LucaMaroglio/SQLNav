#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Luca Maroglio
# SPDX-License-Identifier: GPL-3.0-only
#
# SQLNav — aggiorna i cataloghi delle traduzioni.
#
#   scripts/update-translations.sh          estrae po/sqlnav.pot e aggiorna po/<lingua>/sqlnav.po
#   scripts/update-translations.sh --stats  mostra solo lo stato delle traduzioni
#
# Flusso:
#   1. estrae le stringhe i18n*/kli18n* dai sorgenti C++ e i <text> del file .rc
#      (KXmlGui) in po/sqlnav.pot;
#   2. unisce il .pot in ogni po/<lingua>/sqlnav.po con msgmerge (le traduzioni
#      esistenti restano; quelle cambiate diventano "fuzzy");
#   3. si traduce il .po (Lokalize, poedit o un editor di testo);
#   4. la build (ki18n_install) compila i .po in .mo.
#
# Non modifica nulla fuori da po/.

set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"

DOMAIN=sqlnav
POT="po/$DOMAIN.pot"

stats() {
    for po in po/*/"$DOMAIN".po; do
        [[ -f $po ]] || continue
        printf '%s: ' "$po"
        msgfmt --statistics -o /dev/null "$po"
    done
}

if [[ ${1:-} == --stats ]]; then
    stats
    exit 0
fi

tmp="$(mktemp -d)"
trap 'rm -rf -- "$tmp"' EXIT

# Stringhe del file .rc: KXmlGui le traduce con il dominio indicato in
# translationDomain; le trasformiamo in chiamate i18n() fittizie.
python3 - "$tmp/rc.cpp" data/*.rc <<'PY'
import re, sys, html
out, files = sys.argv[1], sys.argv[2:]
with open(out, "w", encoding="utf-8") as f:
    for path in files:
        text = open(path, encoding="utf-8").read()
        for m in re.finditer(r'<text(?:\s+context="([^"]*)")?[^>]*>(.*?)</text>', text, re.S):
            ctx, msg = m.group(1), html.unescape(m.group(2).strip())
            msg = msg.replace("\\", "\\\\").replace('"', '\\"')
            line = text.count("\n", 0, m.start()) + 1
            f.write(f"// i18n: file: {path}:{line}\n")
            if ctx:
                f.write(f'i18nc("{ctx}", "{msg}");\n')
            else:
                f.write(f'i18n("{msg}");\n')
PY

mkdir -p po
find src -name '*.cpp' -o -name '*.h' | sort > "$tmp/files"
echo "$tmp/rc.cpp" >> "$tmp/files"

xgettext --from-code=UTF-8 -C --kde \
    -ci18n \
    -ki18n:1 -ki18nc:1c,2 -ki18np:1,2 -ki18ncp:1c,2,3 \
    -kki18n:1 -kki18nc:1c,2 -kki18np:1,2 -kki18ncp:1c,2,3 \
    -kkli18n:1 -kkli18nc:1c,2 -kkli18np:1,2 -kkli18ncp:1c,2,3 \
    -kI18N_NOOP:1 -kI18NC_NOOP:1c,2 \
    --package-name=SQLNav --msgid-bugs-address='https://github.com/LucaMaroglio/SQLNav/issues' \
    --files-from="$tmp/files" -o "$POT"

# Il percorso temporaneo del file .rc non deve finire nel catalogo.
# (-i.bak: forma accettata sia da GNU sed sia da quello di macOS)
sed -i.bak "s|$tmp/rc.cpp|data/sqlnavui.rc|g" "$POT"
rm -f -- "$POT.bak"

echo "Estratte $(grep -c '^msgid ' "$POT") stringhe in $POT"

for po in po/*/"$DOMAIN".po; do
    [[ -f $po ]] || continue
    msgmerge --quiet --update --backup=none --previous "$po" "$POT"
done
stats
