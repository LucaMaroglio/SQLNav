#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Luca Maroglio
# SPDX-License-Identifier: GPL-3.0-only
#
# SQLNav — kit di prova per un Mac senza ambiente di sviluppo (es. Intel con
# Ventura): i test automatici e lo strumento delle schermate dentro una copia
# dell'app già impacchettata, così si provano le librerie davvero distribuite.
#
#   packaging/macos/build-test-kit.sh            Apple Silicon
#   packaging/macos/build-test-kit.sh --intel    Intel
#
# Prima servono scripts/macos-package.sh e la build dei test. Risultato:
# out/SQLNav-<versione>-<architettura>-prove.zip (contiene solo dati di prova).

set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
cd "$ROOT"
ARCH=arm64
case "${1:-}" in
    '') ;;
    --intel) ARCH=x86_64 ;;
    *) sed -n '5,14p' "$0"; exit 2 ;;
esac
VERSION=$(sed -n 's/^project(SQLNav VERSION \([0-9.]*\).*/\1/p' CMakeLists.txt)
CRAFT=$HOME/CraftRoot-$ARCH
BIN=build/macos-$ARCH/bin
NAME=SQLNav-$VERSION-$ARCH-prove
DMG=out/SQLNav-$VERSION-$ARCH.dmg
ZIP=out/$NAME.zip
[[ -d out/$ARCH/SQLNav.app && -f $DMG && -f $BIN/drivertest ]] || { echo "Mancano il pacchetto o i test per $ARCH." >&2; exit 1; }

WORK=$(mktemp -d)
trap 'rm -rf -- "$WORK"' EXIT
KIT=$WORK/$NAME
APP=$KIT/Prove.app
mkdir -p "$KIT/dev/data" "$KIT/dev/init/sqlite"
ditto "out/$ARCH/SQLNav.app" "$APP"
MACOS=$APP/Contents/MacOS

# Aggiunte rispetto all'app distribuita: solo ciò che serve ai test.
ditto "$CRAFT/lib/QtTest.framework" "$APP/Contents/Frameworks/QtTest.framework"
cp "$CRAFT/plugins/platforms/libqoffscreen.dylib" "$APP/Contents/PlugIns/platforms/"
for t in "$BIN"/*test; do cp "$t" "$MACOS/"; done
cp "$BIN/sqlnav-snapshots.app/Contents/MacOS/sqlnav-snapshots" "$MACOS/"
MIN=$(/usr/libexec/PlistBuddy -c 'Print :LSMinimumSystemVersion' "$APP/Contents/Info.plist")
MACOSX_DEPLOYMENT_TARGET=$MIN xcrun clang -arch "$ARCH" -O1 -o "$MACOS/carica" -x c - <<'C'
/* Carica una libreria risolvendo subito tutti i simboli. */
#include <dlfcn.h>
#include <stdio.h>
int main(int argc, char **argv)
{
    if (argc == 2 && dlopen(argv[1], RTLD_NOW | RTLD_LOCAL))
        return 0;
    fprintf(stderr, "%s\n", argc == 2 ? dlerror() : "uso: carica <file>");
    return 1;
}
C

for f in "$MACOS"/* "$APP"/Contents/Frameworks/QtTest.framework/Versions/A/QtTest "$APP/Contents/PlugIns/platforms/libqoffscreen.dylib"; do
    otool -L "$f" | sed 1d | awk '{print $1}' | { grep "^$HOME/" || true; } | while IFS= read -r lib; do
        install_name_tool -change "$lib" "@rpath/$(basename "$lib")" "$f" 2>/dev/null
    done
    otool -l "$f" | awk '/LC_RPATH/{r=1} r&&/ path /{print $2; r=0}' | { grep '^/' || true; } | while IFS= read -r rpath; do
        install_name_tool -delete_rpath "$rpath" "$f" 2>/dev/null
    done
    otool -l "$f" | grep -qE ' path @executable_path/../Frameworks ' \
        || install_name_tool -add_rpath @executable_path/../Frameworks "$f" 2>/dev/null
done

# I test contengono il percorso del progetto su questo Mac: lo si sostituisce con
# "./././…", lungo uguale, cioè la cartella da cui li avvia prova.sh.
python3 - "$ROOT" "$MACOS" <<'PY'
import pathlib, sys
root, macos = sys.argv[1], pathlib.Path(sys.argv[2])
dots = ('./' * len(root))[:len(root) - 1] + ('.' if len(root) % 2 else '/')
for f in macos.iterdir():
    if f.name == 'sqlnav':
        continue
    data = new = f.read_bytes()
    for enc in ('utf-8', 'utf-16-le'):
        new = new.replace((root + '/dev/').encode(enc), (dots + '/dev/').encode(enc))
    if new != data:
        f.write_bytes(new)
PY
cp dev/init/sqlite/01-schema-dati.sql "$KIT/dev/init/sqlite/"
cp dev/data/sqlnav_test.sqlite "$KIT/dev/data/"
cp "$DMG" "$KIT/"

xattr -cr "$KIT"
codesign --force --sign - "$APP/Contents/Frameworks/QtTest.framework" 2>/dev/null
codesign --force --sign - "$APP/Contents/PlugIns/platforms/libqoffscreen.dylib" 2>/dev/null
for f in "$MACOS"/*; do [[ $f == */sqlnav ]] || codesign --force --sign - "$f" 2>/dev/null; done
codesign --force --sign - "$APP" 2>/dev/null
codesign --verify --deep --strict "$APP"

cp packaging/macos/test-kit/prova.sh packaging/macos/test-kit/LEGGIMI.md "$KIT/"
chmod +x "$KIT/prova.sh"
rm -f -- "$ZIP"
ditto -c -k --keepParent "$KIT" "$ZIP"
du -h "$ZIP"
