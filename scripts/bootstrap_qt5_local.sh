#!/usr/bin/env bash
# ---------------------------------------------------------------------------
# Install a self-contained Qt 5 + ANTLR 3 development kit without root access.
#
# Ubuntu/Debian packages are downloaded and extracted into .qt5/ in the
# project root.  The application still uses the system Qt 5 *runtime* (which
# is normally present on a desktop system); only headers/tools are local.
#
# Usage:
#   ./scripts/bootstrap_qt5_local.sh
#   CMAKE_PREFIX_PATH="$PWD/.qt5/usr" cmake -S sources -B build
# ---------------------------------------------------------------------------
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
PREFIX="${1:-$ROOT/.qt5}"
DEBS="$PREFIX/debs"
mkdir -p "$DEBS" "$PREFIX/usr"

echo "==> Downloading Qt 5 development packages into $DEBS"
cd "$DEBS"

PACKAGES=(
    qtbase5-dev
    qtbase5-dev-tools
    qt5-qmake
    qt5-qmake-bin
    libqt5svg5-dev
    libantlr3c-dev
    libantlr3c-3.4-0
)

# Runtime packages are needed on minimal systems; on a desktop they are
# already installed and apt will simply download them again.
RUNTIME_PACKAGES=(
    libqt5concurrent5t64
    libqt5core5t64
    libqt5gui5t64
    libqt5widgets5t64
    libqt5xml5t64
    libqt5network5t64
    libqt5test5t64
)

for pkg in "${PACKAGES[@]}" "${RUNTIME_PACKAGES[@]}"; do
    apt-get download "$pkg" >/dev/null 2>&1 || echo "   (skipped $pkg)"
done

echo "==> Extracting packages"
for deb in *.deb; do
    [ -e "$deb" ] || continue
    dpkg -x "$deb" "$PREFIX"
done

# Qt's CMake package files reference the runtime shared objects by exact
# version.  Link the system copies into the local prefix when they are not in
# the extracted packages.
echo "==> Linking Qt runtime libraries"
for lib in /usr/lib/x86_64-linux-gnu/libQt5*.so.5.*; do
    [ -e "$lib" ] || continue
    base="$(basename "$lib")"
    if [ ! -e "$PREFIX/usr/lib/x86_64-linux-gnu/$base" ]; then
        ln -s "$lib" "$PREFIX/usr/lib/x86_64-linux-gnu/$base"
    fi
done

if [ -d /usr/lib/x86_64-linux-gnu/qt5/plugins ] && \
   [ ! -e "$PREFIX/usr/lib/x86_64-linux-gnu/qt5/plugins" ]; then
    ln -s /usr/lib/x86_64-linux-gnu/qt5/plugins \
          "$PREFIX/usr/lib/x86_64-linux-gnu/qt5/plugins"
fi

cat <<EOF

Qt 5 development kit is ready in:
  $PREFIX/usr

Configure the project with:
  cmake -S sources -B build -G Ninja \\
        -DCMAKE_PREFIX_PATH="$PREFIX/usr" \\
        -DANTLR3C_LIBRARY="$PREFIX/usr/lib/x86_64-linux-gnu/libantlr3c.so" \\
        -DANTLR3C_INCLUDE_DIR="$PREFIX/usr/include"

Then build:
  cmake --build build
EOF
