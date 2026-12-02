#!/usr/bin/env bash
# Register KBE Studio as a desktop application and as the handler for
# kbe://join?... links (Linux, XDG desktops).
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BIN="${BUILD_DIR:-$ROOT/build}/bin/kbe"
APPS="$HOME/.local/share/applications"
mkdir -p "$APPS"

if [ ! -x "$BIN" ]; then
    echo "Build KBE first: $ROOT/scripts/build.sh" >&2
    exit 1
fi

DESKTOP="$APPS/kbe-studio.desktop"
cat > "$DESKTOP" <<EOF
[Desktop Entry]
Type=Application
Name=KBE Studio
Comment=Semantic knowledge base editor with live sessions
Exec="$BIN" %u
TryExec=$BIN
Icon=$ROOT/sources/kbe/media/splash.png
Terminal=false
Categories=Development;Education;Science;
MimeType=x-scheme-handler/kbe;
StartupWMClass=kbe
EOF

update-desktop-database "$APPS" >/dev/null 2>&1 || true
xdg-mime default kbe-studio.desktop x-scheme-handler/kbe >/dev/null 2>&1 || true

echo "Installed $DESKTOP"
echo "kbe://join?... links will now open KBE Studio."
