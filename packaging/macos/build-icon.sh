#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Luca Maroglio
# SPDX-License-Identifier: GPL-3.0-only
#
# Compila l'icona di SQLNav (icons/macos/SQLNav.icon) nel bundle dell'app:
#
#   packaging/macos/build-icon.sh <App.app/Contents/Resources> <macOS minimo>
#
# Produce Assets.car (icona con varianti chiara, scura e monocromatica) e
# SQLNav.icns (formato classico). Richiede Xcode 26. Lo chiama CMake a ogni
# collegamento dell'app; Info.plist contiene già CFBundleIconName e
# CFBundleIconFile, entrambe con valore SQLNav.

set -euo pipefail

[[ $# == 2 ]] || { sed -n '5,13p' "$0" >&2; exit 2; }
RESOURCES=$1
MIN_MACOS=$2
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
ICON=$ROOT/icons/macos/SQLNav.icon
ICTOOL="$(xcode-select -p)/../Applications/Icon Composer.app/Contents/Executables/ictool"

WORK=$(mktemp -d)
trap 'rm -rf -- "$WORK"' EXIT
mkdir -p "$RESOURCES"

# Con i percorsi relativi actool può non trovare i file: qui sono assoluti.
RESOURCES="$(cd "$RESOURCES" && pwd)"
if ! xcrun actool "$ICON" --compile "$RESOURCES" --platform macosx \
    --minimum-deployment-target "$MIN_MACOS" --app-icon SQLNav \
    --output-partial-info-plist "$WORK/partial.plist" \
    --output-format human-readable-text --errors --warnings > "$WORK/actool.log" 2>&1; then
    cat "$WORK/actool.log" >&2
    exit 1
fi
[[ -s $RESOURCES/Assets.car ]] || { cat "$WORK/actool.log" >&2; echo "Assets.car non creato" >&2; exit 1; }

# Il file .icns di actool arriva solo a 256 px: si ricrea con tutte le misure.
# Nelle icone classiche il disegno occupa 824 px su 1024, il resto è margine.
ICONSET=$WORK/SQLNav.iconset
mkdir "$ICONSET"
for size in 16 32 64 128 256 512 1024; do
    inner=$((size * 824 / 1024))
    inner=$((inner + inner % 2))
    "$ICTOOL" "$ICON" --export-image --output-file "$WORK/$size.png" --platform macOS \
        --rendition Default --width $inner --height $inner --scale 1 > /dev/null
    sips --padToHeightWidth $size $size "$WORK/$size.png" > /dev/null
done
for size in 16 32 128 256 512; do
    cp "$WORK/$size.png" "$ICONSET/icon_${size}x${size}.png"
    cp "$WORK/$((size * 2)).png" "$ICONSET/icon_${size}x${size}@2x.png"
done
iconutil -c icns "$ICONSET" -o "$RESOURCES/SQLNav.icns"
