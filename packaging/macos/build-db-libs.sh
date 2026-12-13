#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Luca Maroglio
# SPDX-License-Identifier: GPL-3.0-only
#
# SQLNav — compila per macOS le librerie client che KDE Craft non fornisce:
# MariaDB Connector/C e libpq. Versioni allineate al manifest Flatpak.
#
#   packaging/macos/build-db-libs.sh arm64|x86_64
#
# Richiede la radice Craft della stessa architettura (OpenSSL e zlib).
#   CRAFT_ROOT   predefinita: ~/CraftRoot-<arch>
#   DBLIBS_ROOT  predefinita: ~/CraftExtra-<arch> (destinazione)
#   WORK_DIR     predefinita: ~/CraftPin/dblibs   (sorgenti e build; senza spazi)

set -euo pipefail

ARCH=${1:-}
case "$ARCH" in arm64|x86_64) ;; *) sed -n '5,14p' "$0"; exit 2 ;; esac

CRAFT_ROOT=${CRAFT_ROOT:-$HOME/CraftRoot-$ARCH}
DBLIBS_ROOT=${DBLIBS_ROOT:-$HOME/CraftExtra-$ARCH}
WORK_DIR=${WORK_DIR:-$HOME/CraftPin/dblibs}
MIN_MACOS=13.3 # come MacDeploymentTarget di Craft

MARIADB_TAG=v3.4.11
MARIADB_COMMIT=be67a4fc1e0493913732df90e562f122bff9dfe3
PG_VERSION=17.12
PG_SHA256=9cf136a703d8ee2f83465c43be4e9e8e7930c82b0bfba13be7e2537be769ac55

step() { printf '\n==> %s\n' "$*"; }
[[ -f $CRAFT_ROOT/lib/libssl.dylib ]] || { echo "OpenSSL non trovato in $CRAFT_ROOT" >&2; exit 1; }
[[ "$WORK_DIR$DBLIBS_ROOT$CRAFT_ROOT" != *" "* ]] || { echo "I percorsi non devono contenere spazi" >&2; exit 1; }

CMAKE=$(command -v cmake)
NINJA=$(command -v ninja)
# Homebrew resta fuori: le sue librerie non sono ridistribuibili.
export PATH=/usr/bin:/bin:/usr/sbin:/sbin
export MACOSX_DEPLOYMENT_TARGET=$MIN_MACOS
unset CPATH LIBRARY_PATH PKG_CONFIG_PATH CFLAGS CPPFLAGS LDFLAGS || true
SDKROOT=$(xcrun --sdk macosx --show-sdk-path)
export SDKROOT
mkdir -p "$WORK_DIR" "$DBLIBS_ROOT"
JOBS=$(sysctl -n hw.ncpu)

step "MariaDB Connector/C $MARIADB_TAG ($ARCH)"
SRC=$WORK_DIR/mariadb-connector-c
[[ -d $SRC ]] || git clone -q --depth 1 --branch "$MARIADB_TAG" https://github.com/mariadb-corporation/mariadb-connector-c.git "$SRC"
[[ $(git -C "$SRC" rev-parse HEAD) == "$MARIADB_COMMIT" ]] || { echo "Commit di mariadb-connector-c inatteso" >&2; exit 1; }
"$CMAKE" -S "$SRC" -B "$WORK_DIR/mariadb-$ARCH" -G Ninja -DCMAKE_MAKE_PROGRAM="$NINJA" \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_POLICY_VERSION_MINIMUM=3.5 \
    -DCMAKE_OSX_ARCHITECTURES="$ARCH" -DCMAKE_OSX_DEPLOYMENT_TARGET="$MIN_MACOS" \
    -DCMAKE_INSTALL_PREFIX="$DBLIBS_ROOT" -DCMAKE_PREFIX_PATH="$CRAFT_ROOT" \
    "-DCMAKE_IGNORE_PREFIX_PATH=/opt/homebrew;/usr/local" \
    -DCMAKE_INSTALL_NAME_DIR=@rpath -DCMAKE_MACOSX_RPATH=ON -DCMAKE_INSTALL_RPATH="$CRAFT_ROOT/lib" \
    -DOPENSSL_ROOT_DIR="$CRAFT_ROOT" \
    -DWITH_UNIT_TESTS=OFF -DWITH_EXTERNAL_ZLIB=ON -DWITH_SSL=OPENSSL -DCLIENT_PLUGIN_REMOTE_IO=OFF \
    -DINSTALL_LIBDIR=lib -DINSTALL_INCLUDEDIR=include/mariadb \
    -DINSTALL_PLUGINDIR=lib/mariadb/plugin -DINSTALL_PCDIR=lib/pkgconfig
"$CMAKE" --build "$WORK_DIR/mariadb-$ARCH"
"$CMAKE" --install "$WORK_DIR/mariadb-$ARCH" >/dev/null

step "libpq $PG_VERSION ($ARCH)"
TARBALL=$WORK_DIR/postgresql-$PG_VERSION.tar.bz2
[[ -f $TARBALL ]] || curl -fsSL -o "$TARBALL" "https://ftp.postgresql.org/pub/source/v$PG_VERSION/postgresql-$PG_VERSION.tar.bz2"
echo "$PG_SHA256  $TARBALL" | shasum -a 256 -c -
BUILD=$WORK_DIR/postgresql-$ARCH
rm -rf -- "$BUILD"
mkdir -p "$BUILD"
tar xjf "$TARBALL" -C "$BUILD" --strip-components 1
cd "$BUILD"
HOST=$ARCH-apple-darwin
[[ $ARCH == arm64 ]] && HOST=aarch64-apple-darwin
./configure --host="$HOST" --prefix="$DBLIBS_ROOT" --libdir="$DBLIBS_ROOT/lib" \
    --with-openssl --without-readline --without-icu \
    CC="clang -arch $ARCH" CPPFLAGS="-I$CRAFT_ROOT/include" LDFLAGS="-L$CRAFT_ROOT/lib -Wl,-rpath,$CRAFT_ROOT/lib" \
    PKG_CONFIG=false
make -s -C src/include install
make -s -C src/interfaces/libpq -j "$JOBS" install
make -s -C src/bin/pg_config install
install_name_tool -id @rpath/libpq.5.dylib "$DBLIBS_ROOT/lib/libpq.5.dylib"
codesign --force -s - "$DBLIBS_ROOT/lib/libpq.5.dylib"

step "Fatto: $DBLIBS_ROOT"
