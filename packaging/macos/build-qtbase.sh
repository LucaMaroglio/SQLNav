#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Luca Maroglio
# SPDX-License-Identifier: GPL-3.0-only
#
# SQLNav — corregge QtGui 6.11.1 di KDE Craft con la patch ufficiale di
# QTBUG-147602 (crash con i macOS usciti dal 26 ottobre 2026). Serve finché Qt
# resta alla 6.11.1: la correzione è inclusa dalla 6.11.2.
#
#   packaging/macos/build-qtbase.sh arm64|x86_64
#   packaging/macos/build-qtbase.sh arm64|x86_64 --no-build   usa la build già fatta
#
# Compila qtbase con la ricetta di Craft e sostituisce solo QtGui e la sua
# intestazione privata: il resto di Qt rimane quello distribuito da KDE.
# L'originale resta in lib/QtGui-6.11.1-<arch>.kde. Va rieseguito se Craft
# reinstalla qtbase.
#   CRAFT_ROOT  predefinita: ~/CraftRoot-<arch>
#   CRAFT_PIN   predefinita: ~/CraftPin (pin-env.sh, versioni bloccate)

set -euo pipefail

ARCH=${1:-}
case "$ARCH" in arm64|x86_64) ;; *) sed -n '5,18p' "$0"; exit 2 ;; esac
BUILD=1
case "${2:-}" in '') ;; --no-build) BUILD=0 ;; *) echo "Opzione sconosciuta: $2" >&2; exit 2 ;; esac

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
CRAFT_ROOT=${CRAFT_ROOT:-$HOME/CraftRoot-$ARCH}
CRAFT_PIN=${CRAFT_PIN:-$HOME/CraftPin}
VERSION=6.11.1
PATCH=$HERE/qt-patches/qtbase-$VERSION-QTBUG-147602.patch
RECIPE=$CRAFT_ROOT/etc/blueprints/locations/craft-blueprints-kde/libs/qt6/qtbase/.$VERSION
IMAGE=$CRAFT_ROOT/build/libs/qt6/qtbase/image-RelWithDebInfo-$VERSION
FRAMEWORK=lib/QtGui.framework/Versions/A
HEADER=$FRAMEWORK/Headers/$VERSION/QtGui/private/qcoregraphics_p.h

[[ -d $RECIPE && -f $CRAFT_ROOT/$HEADER ]] || { echo "Qt $VERSION di Craft non trovato in $CRAFT_ROOT" >&2; exit 1; }

if [[ $BUILD == 1 ]]; then
    # shellcheck disable=SC1091
    source "$CRAFT_PIN/pin-env.sh"
    cp "$PATCH" "$RECIPE/"
    LOG=$(mktemp)
    trap 'rm -f -- "$LOG"' EXIT
    # Craft usa urllib.parse senza importarlo, e in caso di errore può uscire con 0.
    RUN='import urllib.parse, urllib.request, runpy, sys, os; sys.argv = sys.argv[1:]; sys.path.insert(0, os.path.dirname(sys.argv[0])); runpy.run_path(sys.argv[0], run_name="__main__")'
    for action in fetch unpack configure make install; do
        PATH=/opt/homebrew/bin:/usr/bin:/bin:/usr/sbin:/sbin \
            python3 -c "$RUN" "$CRAFT_ROOT/craft/bin/craft.py" --no-cache -i "--$action" libs/qt6/qtbase 2>&1 | tee "$LOG"
        grep -q "$action succeeded: libs/qt6/qtbase" "$LOG" || { echo "Craft: $action non riuscito" >&2; exit 1; }
    done
fi

grep -q QCGImageFormat "$IMAGE/$HEADER" || { echo "La build in $IMAGE non contiene la correzione" >&2; exit 1; }
# Stessi simboli esportati: gli altri moduli di Qt non si accorgono dello scambio.
symbols() { nm -gU "$1" | awk '{print $3}' | sort; }
cmp -s <(symbols "$IMAGE/$FRAMEWORK/QtGui") <(symbols "$CRAFT_ROOT/$FRAMEWORK/QtGui") \
    || { echo "QtGui esporta simboli diversi: non sostituito" >&2; exit 1; }
codesign --verify "$IMAGE/$FRAMEWORK/QtGui"

grep -q QCGImageFormat "$CRAFT_ROOT/$HEADER" || cp -p "$CRAFT_ROOT/$FRAMEWORK/QtGui" "$CRAFT_ROOT/lib/QtGui-$VERSION-$ARCH.kde"
for f in "$FRAMEWORK/QtGui" "$HEADER"; do
    # File nuovo e poi scambio: Craft usa collegamenti fisici, l'originale non va riscritto.
    cp -p "$IMAGE/$f" "$CRAFT_ROOT/$f.new"
    mv -f "$CRAFT_ROOT/$f.new" "$CRAFT_ROOT/$f"
done
echo "QtGui $VERSION corretto in $CRAFT_ROOT"
