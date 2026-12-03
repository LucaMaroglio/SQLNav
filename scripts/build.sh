#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Luca Maroglio
# SPDX-License-Identifier: GPL-3.0-only
#
# SQLNav — build locale: configura, compila ed esegue i test.
#
#   scripts/build.sh                 build debug (ASan/UBSan) + test
#   scripts/build.sh --release       build RelWithDebInfo + test
#   scripts/build.sh --clean         cancella prima la cartella di build del preset
#   scripts/build.sh --no-tests      salta i test
#   scripts/build.sh --db-tests      esegue anche i test che usano i DB di prova
#                                    (avvia i container con dev/testdb.sh up)
#   scripts/build.sh --run           al termine avvia l'app
#   scripts/build.sh --check         controlla prima la presenza delle dipendenze
#
# Le opzioni si possono combinare. Codice di uscita != 0 al primo errore.

set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"

PRESET=debug
CLEAN=0
TESTS=1
DB_TESTS=0
RUN=0
CHECK=0

for arg in "$@"; do
    case "$arg" in
        --release) PRESET=release ;;
        --debug) PRESET=debug ;;
        --clean) CLEAN=1 ;;
        --no-tests) TESTS=0 ;;
        --db-tests) DB_TESTS=1 ;;
        --run) RUN=1 ;;
        --check) CHECK=1 ;;
        -h|--help) sed -n '5,17p' "$0"; exit 0 ;;
        *) echo "Opzione sconosciuta: $arg" >&2; exit 2 ;;
    esac
done

step() { printf '\n\033[1;34m==> %s\033[0m\n' "$*"; }

if [[ $CHECK == 1 ]]; then
    step "Controllo dipendenze"
    missing=()
    for pkg in build-essential cmake ninja-build kf6-extra-cmake-modules qt6-base-dev \
               kf6-kxmlgui-dev kf6-ktexteditor-dev kf6-syntax-highlighting-dev kf6-ki18n-dev \
               kf6-kconfig-dev kf6-kiconthemes-dev kf6-kcoreaddons-dev \
               libmariadb-dev libpq-dev libsqlite3-dev libssh-dev qtkeychain-qt6-dev zlib1g-dev; do
        dpkg-query -W -f='${Status}' "$pkg" 2>/dev/null | grep -q "install ok installed" || missing+=("$pkg")
    done
    if ((${#missing[@]})); then
        echo "Pacchetti mancanti: ${missing[*]}" >&2
        echo "Installa con: sudo apt install ${missing[*]}" >&2
        exit 1
    fi
    echo "Dipendenze presenti."
fi

BUILD_DIR="build/$PRESET"

# KDE neon (pacchetto neon-settings-2) imposta per tutta la sessione Plasma
# LD_PRELOAD=neon_qtwebengine_shim.so, utile solo alle app QtWebEngine. Con
# ASan la libreria precaricata finisce prima del runtime ASan e i programmi
# di debug si fermano subito ("ASan runtime does not come first"). SQLNav non
# usa QtWebEngine: per test e avvio la variabile si toglie.
if [[ $PRESET == debug && -n ${LD_PRELOAD:-} ]]; then
    echo "Nota: LD_PRELOAD ($LD_PRELOAD) ignorato per la build con ASan." >&2
    unset LD_PRELOAD
fi
if [[ $CLEAN == 1 && -d $BUILD_DIR ]]; then
    step "Pulizia di $BUILD_DIR"
    rm -rf -- "$BUILD_DIR"
fi

step "Configurazione (preset $PRESET)"
cmake --preset "$PRESET" >/dev/null

step "Compilazione"
cmake --build --preset "$PRESET"

if [[ $TESTS == 1 ]]; then
    if [[ $DB_TESTS == 1 ]]; then
        step "Avvio dei DB di prova"
        dev/testdb.sh up
        dev/testdb.sh check >/dev/null
        export SQLNAV_TEST_DB=1
    fi
    step "Test"
    QT_QPA_PLATFORM=offscreen ctest --test-dir "$BUILD_DIR" --output-on-failure
fi

if [[ $RUN == 1 ]]; then
    step "Avvio di SQLNav"
    exec "$BUILD_DIR/bin/sqlnav"
fi

step "Fatto"
