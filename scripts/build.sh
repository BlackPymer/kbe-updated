#!/usr/bin/env bash
# One-command build for KBE Studio.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD="${BUILD_DIR:-$ROOT/build}"
PREFIX="${QT_PREFIX:-$ROOT/.qt5/usr}"

if [ ! -d "$PREFIX/include" ] || [ ! -d "$PREFIX/lib/x86_64-linux-gnu" ]; then
    echo "==> Local Qt kit not found, bootstrapping into $ROOT/.qt5"
    "$ROOT/scripts/bootstrap_qt5_local.sh" "$ROOT/.qt5"
fi

cmake -S "$ROOT/sources" -B "$BUILD" -G Ninja \
    -DCMAKE_BUILD_TYPE="${BUILD_TYPE:-RelWithDebInfo}" \
    -DCMAKE_PREFIX_PATH="$PREFIX" \
    -DANTLR3C_LIBRARY="$PREFIX/lib/x86_64-linux-gnu/libantlr3c.so" \
    -DANTLR3C_INCLUDE_DIR="$PREFIX/include"

cmake --build "$BUILD" --parallel "$(nproc)"

echo
echo "Built: $BUILD/bin/kbe"
echo "Run:   $BUILD/bin/kbe"
