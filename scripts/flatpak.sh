#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Luca Maroglio
# SPDX-License-Identifier: GPL-3.0-only
#
# SQLNav — build del Flatpak (runtime KDE 6) per l'utente corrente.
#
#   scripts/flatpak.sh               compila e installa per l'utente (--user)
#   scripts/flatpak.sh --bundle      crea anche sqlnav-<versione>.flatpak
#                                    (file unico da copiare sulla VM Plasma 5)
#   scripts/flatpak.sh --deps        installa prima SDK e runtime da Flathub
#                                    (--user; circa 1,6 GB da scaricare)
#   scripts/flatpak.sh --clean       ricompila da zero (cancella flatpak-build/)
#
# Usa flatpak-builder se installato, altrimenti org.flatpak.Builder da Flathub.
# Scrive solo in flatpak-build/, flatpak-repo/, .flatpak-builder/ e
# nell'installazione Flatpak dell'utente.

set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"
unset LD_PRELOAD # shim di KDE neon: nella sandbox manca e genera solo avvisi

APP_ID=it.lucamaroglio.sqlnav
MANIFEST=packaging/flatpak/$APP_ID.yml
RUNTIME_VERSION=$(sed -n "s/^runtime-version: *'\(.*\)'/\1/p" "$MANIFEST")
VERSION=$(sed -n 's/^project(SQLNav VERSION \([0-9.]*\).*/\1/p' CMakeLists.txt)

BUNDLE=0
DEPS=0
CLEAN=()
for arg in "$@"; do
    case $arg in
        --bundle) BUNDLE=1 ;;
        --deps) DEPS=1 ;;
        --clean) CLEAN=(--force-clean) ;;
        -h|--help) sed -n '5,16p' "$0"; exit 0 ;;
        *) echo "Opzione sconosciuta: $arg" >&2; exit 2 ;;
    esac
done

if ((DEPS)); then
    flatpak remote-add --user --if-not-exists flathub https://dl.flathub.org/repo/flathub.flatpakrepo
    flatpak install --user -y --noninteractive flathub \
        "org.kde.Sdk//$RUNTIME_VERSION" "org.kde.Platform//$RUNTIME_VERSION"
    command -v flatpak-builder >/dev/null || flatpak install --user -y --noninteractive flathub org.flatpak.Builder
fi

if command -v flatpak-builder >/dev/null; then
    BUILDER=(flatpak-builder)
else
    # Il Builder passa il suo XDG_DATA_HOME ai comandi eseguiti sul sistema
    # (flatpak info/install): senza questa variabile non trova
    # l'installazione dell'utente in ~/.local/share/flatpak. flatpak run
    # reimposta XDG_DATA_HOME anche con --env, quindi si passa da env.
    BUILDER=(flatpak run --command=env org.flatpak.Builder "XDG_DATA_HOME=$HOME/.local/share" flatpak-builder)
fi

# Senza --force-clean flatpak-builder rifiuta una cartella di build esistente.
[[ -d flatpak-build && ${#CLEAN[@]} -eq 0 ]] && CLEAN=(--force-clean)

"${BUILDER[@]}" --user --install --repo=flatpak-repo "${CLEAN[@]}" \
    --ccache flatpak-build "$MANIFEST"

if ((BUNDLE)); then
    flatpak build-bundle --runtime-repo=https://dl.flathub.org/repo/flathub.flatpakrepo \
        flatpak-repo "sqlnav-$VERSION.flatpak" "$APP_ID"
    echo "Pacchetto: $ROOT/sqlnav-$VERSION.flatpak"
fi

echo "Avvio: flatpak run $APP_ID"
