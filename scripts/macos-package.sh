#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Luca Maroglio
# SPDX-License-Identifier: GPL-3.0-only
#
# SQLNav — pacchetto per macOS: SQLNav.app autosufficiente e immagine .dmg.
#
#   scripts/macos-package.sh            Apple Silicon (macOS 26 o successivo)
#   scripts/macos-package.sh --intel    Intel (macOS 13.3 o successivo)
#   scripts/macos-package.sh --no-build usa la build già presente
#
# Risultato: out/SQLNav-<versione>-<architettura>.dmg e, accanto, la cartella
# out/<architettura>/ con SQLNav.app. Entrambi vengono sostituiti a ogni
# esecuzione; il resto del sistema non viene toccato.
#
# Firma ad hoc: nessun certificato Apple, quindi al primo avvio macOS chiede una
# conferma (docs/packaging.md). SQLNAV_SIGN_IDENTITY usa un'altra identità.

set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"
[[ $(uname -s) == Darwin ]] || { echo "Questo script funziona solo su macOS." >&2; exit 2; }

ARCH=arm64
BUILD=1
for arg in "$@"; do
    case "$arg" in
        --intel) ARCH=x86_64 ;;
        --no-build) BUILD=0 ;;
        -h|--help) sed -n '5,17p' "$0"; exit 0 ;;
        *) echo "Opzione sconosciuta: $arg" >&2; exit 2 ;;
    esac
done

IDENTITY=${SQLNAV_SIGN_IDENTITY:--}
CRAFT=$HOME/CraftRoot-$ARCH
EXTRA=$HOME/CraftExtra-$ARCH
BUILD_DIR=build/macos-$ARCH
VERSION=$(sed -n 's/^project(SQLNav VERSION \([0-9.]*\).*/\1/p' CMakeLists.txt)
STAGE=out/$ARCH
APP=$STAGE/SQLNav.app
DMG=out/SQLNav-$VERSION-$ARCH.dmg

step() { printf '\n\033[1;34m==> %s\033[0m\n' "$*"; }
# File Mach-O del bundle (programmi, librerie, plugin), senza i collegamenti simbolici.
binaries() {
    find "$APP/Contents" -type f | while IFS= read -r f; do
        file -b "$f" | grep -q '^Mach-O' && printf '%s\n' "$f"
    done
    return 0
}

if [[ $BUILD == 1 ]]; then
    options=(--release --no-tests)
    [[ $ARCH == x86_64 ]] && options+=(--intel)
    scripts/build.sh "${options[@]}"
fi

step "Bundle"
rm -rf -- "$STAGE"
mkdir -p "$STAGE"
ditto "$BUILD_DIR/bin/sqlnav.app" "$APP"
PLUGINS=$APP/Contents/PlugIns
RESOURCES=$APP/Contents/Resources

# Metodi di autenticazione di MySQL e MariaDB, caricati a richiesta da libmariadb.
mkdir -p "$PLUGINS/mariadb"
cp "$EXTRA"/lib/mariadb/plugin/*.so "$PLUGINS/mariadb/"
# Plugin di KDE che macdeployqt non conosce: icone ricolorate e controllo ortografico.
for plugin in kiconthemes6/iconengines/KIconEnginePlugin.so kf6/sonnet/sonnet_nsspellchecker.dylib; do
    mkdir -p "$PLUGINS/$(dirname "$plugin")"
    cp "$CRAFT/plugins/$plugin" "$PLUGINS/$plugin"
done

# Cataloghi: quelli di SQLNav e, per le stesse lingue, quelli di KDE e di Qt.
mkdir -p "$RESOURCES/translations"
for dir in "$BUILD_DIR"/locale/*/; do
    language=$(basename "$dir")
    target=$RESOURCES/locale/$language/LC_MESSAGES
    mkdir -p "$target"
    cp "$dir"LC_MESSAGES/sqlnav.mo "$target/"
    cp "$CRAFT/share/locale/$language"/LC_MESSAGES/*6.mo "$CRAFT/share/locale/$language"/LC_MESSAGES/*6_qt.qm "$target/"
    cp "$CRAFT/translations/qtbase_$language.qm" "$RESOURCES/translations/"
done
cp LICENSE "$RESOURCES/LICENSE.txt"
cp third_party/libvterm/LICENSE "$RESOURCES/LICENSE-libvterm.txt"

step "Librerie (macdeployqt)"
extra=()
while IFS= read -r f; do extra+=("-executable=$f"); done < <(find "$PLUGINS" -type f)
"$CRAFT/bin/macdeployqt" "$APP" -verbose=1 -no-codesign "-libpath=$EXTRA/lib" "-libpath=$CRAFT/lib" "${extra[@]}"
printf '[Paths]\nPlugins = PlugIns\nTranslations = Resources/translations\n' > "$RESOURCES/qt.conf"

step "Librerie inutili"
# KTextEditor porta con sé la sintesi vocale e, da questa, i plugin audio/video
# (ffmpeg): SQLNav non li usa. Poi si tolgono le librerie rimaste senza utilizzatori.
rm -rf -- "$PLUGINS/multimedia"
rm -f -- "$PLUGINS/texttospeech/libqtexttospeech_mock.dylib" "$PLUGINS/networkinformation/libqglib.dylib"
removed=1
while [[ $removed != 0 ]]; do
    removed=0
    used=$(binaries | while IFS= read -r f; do
        otool -L "$f" | sed 1d | awk '{print $1}' | sed 's|.*/||' | grep -vxF -- "$(basename "$f")" || true
    done | sort -u)
    for lib in "$APP"/Contents/Frameworks/*; do
        name=$(basename "$lib" .framework)
        if ! grep -qxF -- "$name" <<< "$used"; then
            rm -rf -- "$lib"
            removed=$((removed + 1))
        fi
    done
    echo "Tolte: $removed"
done

step "Percorsi di ricerca"
while IFS= read -r f; do
    otool -l "$f" | awk '/LC_RPATH/{r=1} r&&/ path /{print $2; r=0}' | sort -u | while IFS= read -r rpath; do
        if [[ $rpath == /* ]]; then install_name_tool -delete_rpath "$rpath" "$f" 2>/dev/null; fi
    done
done < <(binaries)
otool -l "$APP/Contents/MacOS/sqlnav" | grep -qE ' path @(loader|executable)_path/../Frameworks ' \
    || install_name_tool -add_rpath @executable_path/../Frameworks "$APP/Contents/MacOS/sqlnav"

if [[ $ARCH == x86_64 ]]; then
    step "Compatibilità con macOS 13"
    # std::pmr manca nella libreria C++ di Ventura: chi lo usa passa da una
    # libreria che lo aggiunge (packaging/macos/libcxx-compat.cpp).
    COMPAT=$APP/Contents/Frameworks/libsqlnavcxx.dylib
    MACOSX_DEPLOYMENT_TARGET=13.3 xcrun clang++ -arch "$ARCH" -std=c++20 -O2 -Wall -Wextra -dynamiclib \
        -install_name @rpath/libsqlnavcxx.dylib -Wl,-reexport-lc++ -o "$COMPAT" packaging/macos/libcxx-compat.cpp
    while IFS= read -r f; do
        [[ $f != "$COMPAT" ]] || continue
        if nm -m -u "$f" 2>/dev/null | grep -qE 'St3__13pmr.*from libc\+\+'; then
            # Il collegamento invalida la firma ad hoc, rifatta più avanti.
            install_name_tool -change /usr/lib/libc++.1.dylib @rpath/libsqlnavcxx.dylib "$f" 2>/dev/null
            echo "Collegata: $(basename "$f")"
        fi
    done < <(binaries)
fi

step "Controlli"
MIN=$(/usr/libexec/PlistBuddy -c 'Print :LSMinimumSystemVersion' "$APP/Contents/Info.plist")
errors=0
fail() { echo "ERRORE: $*" >&2; errors=$((errors + 1)); }
while IFS= read -r f; do
    name=${f#"$APP/Contents/"}
    lipo -archs "$f" | grep -qw "$ARCH" || fail "$name non è per $ARCH"
    # Per le librerie, la prima voce di otool -L è il loro stesso nome.
    while IFS= read -r ref; do
        case "$ref" in
            /System/*|/usr/lib/*) ;;
            @executable_path/*) [[ -e $APP/Contents/MacOS/${ref#@executable_path/} ]] || fail "$name: manca $ref" ;;
            @loader_path/*) [[ -e $(dirname "$f")/${ref#@loader_path/} ]] || fail "$name: manca $ref" ;;
            # Risolto dal percorso di ricerca dell'eseguibile, impostato qui sopra.
            @rpath/*) [[ -e $APP/Contents/Frameworks/${ref#@rpath/} ]] || fail "$name: manca $ref" ;;
            *) fail "$name dipende da $ref" ;;
        esac
    done < <(id=$(otool -D "$f" | sed 1d); otool -L "$f" | sed 1d | awk '{print $1}' | grep -vxF -- "${id:-nessuno}")
    ! otool -l "$f" | grep -A2 LC_RPATH | grep -qE ' path /' || fail "$name: percorso di ricerca assoluto"
    required=$(vtool -show-build "$f" | awk '/minos|^ *version /{print $2; exit}')
    [[ $(printf '%s\n%s\n' "$required" "$MIN" | sort -V | tail -1) == "$MIN" ]] || fail "$name richiede macOS $required"
    # Funzioni C++ di sistema arrivate dopo macOS 13.3: il valore minos qui sopra
    # non le rivela, l'app si fermerebbe all'avvio.
    if [[ $ARCH == x86_64 ]]; then
        recent=$(nm -m -u "$f" 2>/dev/null | grep 'from libc++)' | grep -v ' weak ' \
            | grep -oE '_[^ ]*(3pmr|__init_primary_exception|__is_posix_terminal|__get_ostream_file|__hash_memory|bad_expected_access|from_chars_floating_point|chrono[0-9]+(get_tzdb|__?current_zone))[^ ]*' | head -1) || true
        [[ -z $recent ]] || fail "$name usa $recent, che manca in macOS $MIN"
    fi
done < <(binaries)
for f in Assets.car SQLNav.icns locale/it/LC_MESSAGES/sqlnav.mo translations/qtbase_it.qm; do
    [[ -s $RESOURCES/$f ]] || fail "manca Resources/$f"
done
[[ $errors == 0 ]] || { echo "$errors errori: pacchetto non creato." >&2; exit 1; }
echo "$(binaries | wc -l | tr -d ' ') file binari, nessun riferimento esterno al bundle (macOS $MIN, $ARCH)."

step "Firma"
xattr -cr "$APP"
# Dall'interno verso l'esterno: prima librerie e plugin, poi i framework, infine l'app.
options=(--force --sign "$IDENTITY")
[[ $IDENTITY == - ]] || options+=(--options runtime --timestamp)
while IFS= read -r f; do
    case "$f" in */MacOS/*|*.framework/*) ;; *) codesign "${options[@]}" "$f" 2>/dev/null ;; esac
done < <(binaries)
for f in "$APP"/Contents/Frameworks/*.framework; do codesign "${options[@]}" "$f" 2>/dev/null; done
codesign "${options[@]}" "$APP"
codesign --verify --deep --strict "$APP"

if [[ $IDENTITY == - ]]; then # con il runtime protetto la libreria non si caricherebbe
    step "Spazio colore delle immagini (QTBUG-147602)"
    CHECK=$(mktemp -d)
    xcrun clang -arch "$ARCH" -dynamiclib packaging/macos/qt-colorspace-check.c \
        -framework CoreGraphics -framework CoreFoundation -o "$CHECK/check.dylib"
    # --version imposta l'icona dell'app ed esce senza aprire finestre.
    result=$(DYLD_INSERT_LIBRARIES="$CHECK/check.dylib" "$APP/Contents/MacOS/sqlnav" --version 2>&1 >/dev/null | grep '^colorspace-check:') || true
    rm -rf -- "$CHECK"
    echo "$result"
    [[ $result =~ ^colorspace-check:\ [1-9][0-9]*\ immagini,\ 0\ errori$ ]] \
        || { echo "Qt senza la correzione (packaging/macos/build-qtbase.sh $ARCH): pacchetto non creato." >&2; exit 1; }
fi

step "Immagine disco"
IMAGE=$(mktemp -d)
trap 'rm -rf -- "$IMAGE"' EXIT
ditto "$APP" "$IMAGE/SQLNav.app"
ln -s /Applications "$IMAGE/Applications"
rm -f -- "$DMG"
hdiutil create -quiet -volname "SQLNav $VERSION" -srcfolder "$IMAGE" -fs APFS -format ULFO "$DMG"
hdiutil verify -quiet "$DMG"

step "Fatto"
du -sh "$APP" "$DMG"
shasum -a 256 "$DMG"
