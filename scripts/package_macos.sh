#!/usr/bin/env bash
# Build a portable, self-contained macOS .app bundle and zip it.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD="${BUILD_DIR:-$ROOT/build}"
VERSION="0.5.0"
REVISION="r13"
ARCH="${MACOS_ARCH:-$(uname -m)}"
case "$ARCH" in
    arm64|aarch64) ARCH="arm64" ;;
    x86_64|amd64)  ARCH="x86_64" ;;
    *) echo "Unsupported macOS architecture: $ARCH" >&2; exit 1 ;;
esac

NAME="KBE-Studio-${VERSION}-${REVISION}-macos-${ARCH}"
DIST="$ROOT/dist/$NAME"
APP="$DIST/KBE Studio.app"
SOURCE_APP="$BUILD/bin/kbe.app"
PLUGIN="$BUILD/bin/plugins/scg.dylib"

if [ ! -d "$SOURCE_APP" ]; then
    echo "Build KBE first: $ROOT/scripts/build.sh (missing $SOURCE_APP)" >&2
    exit 1
fi
if [ ! -f "$PLUGIN" ]; then
    echo "Missing SCg plugin: $PLUGIN" >&2
    exit 1
fi

QTDIR="${QTDIR:-$(brew --prefix qt@5 2>/dev/null || true)}"
if [ -z "$QTDIR" ] || [ ! -x "$QTDIR/bin/macdeployqt" ]; then
    echo "macdeployqt not found. Set QTDIR to the Qt 5 prefix." >&2
    exit 1
fi

rm -rf "$DIST"
mkdir -p "$DIST/docs" "$DIST/tools" "$DIST/example/ru/space"

cp -R "$SOURCE_APP" "$APP"
mkdir -p "$APP/Contents/MacOS/plugins"
cp "$PLUGIN" "$APP/Contents/MacOS/plugins/scg.dylib"

# Bundle Qt frameworks and plugins, including the dependencies of scg.dylib.
"$QTDIR/bin/macdeployqt" "$APP" -always-overwrite \
    -executable="$APP/Contents/MacOS/plugins/scg.dylib"

# macdeployqt only deploys the Cocoa platform by default.  Keep the offscreen
# and minimal platforms for headless smoke tests and CI.
for plugin in libqoffscreen.dylib libqminimal.dylib; do
    if [ -f "$QTDIR/plugins/platforms/$plugin" ]; then
        cp "$QTDIR/plugins/platforms/$plugin" \
            "$APP/Contents/PlugIns/platforms/$plugin"
    fi
done

cp "$ROOT/tools/kbe_mcp.py" "$DIST/tools/kbe_mcp.py"
cp "$ROOT/tools/kbe_update.py" "$DIST/tools/kbe_update.py"
cp "$ROOT/docs/MCP.md" "$DIST/docs/MCP.md"
cp "$ROOT/docs/UPDATE.md" "$DIST/docs/UPDATE.md"
cp "$ROOT/docs/COLLABORATION.md" "$DIST/docs/COLLABORATION.md"
cp "$ROOT/example/ru/space/"*.gwf "$DIST/example/ru/space/"

COMMIT="$(git -C "$ROOT" rev-parse --short HEAD 2>/dev/null || echo unknown)"
cat > "$DIST/build-info.json" <<EOF
{
  "product": "KBE Studio",
  "version": "$VERSION",
  "revision": "$REVISION",
  "platform": "macos-$ARCH",
  "commit": "$COMMIT",
  "repository": "BlackPymer/kbe-updated"
}
EOF

cat > "$DIST/update.sh" <<'EOF'
#!/usr/bin/env bash
set -euo pipefail
DIR="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
PY=python3
if ! command -v python3 >/dev/null 2>&1; then
    PY=python
fi
if ! command -v "$PY" >/dev/null 2>&1; then
    echo "Python 3 is required for the updater." >&2
    echo "Download the latest build manually:" >&2
    echo "  https://github.com/BlackPymer/kbe-updated/releases/latest" >&2
    exit 1
fi
exec "$PY" "$DIR/tools/kbe_update.py" --install-dir "$DIR" "$@"
EOF
cp "$DIST/update.sh" "$DIST/update.command"
chmod +x "$DIST/update.sh" "$DIST/update.command"

cat > "$DIST/README-macOS.txt" <<EOF
KBE Studio $VERSION (build $REVISION) — macOS $ARCH
====================================================

Запуск:
  Откройте "KBE Studio.app" (двойной клик).

Если macOS пишет, что приложение повреждено или отказывается запускать
неподписанную сборку:
  xattr -dr com.apple.quarantine "$DIST/KBE Studio.app"
  open "$DIST/KBE Studio.app"

Или: правый клик по "KBE Studio.app" → Открыть → Открыть.

Live-сессии:
  1. Откройте .gwf.
  2. Live → Start / join live session → Start hosting.
  3. Дайте коллеге ссылку http://<IP>:47654/join?code=XXXXXX.
  4. Для интернета используйте Tailscale/VPN или проброс TCP 47654.
     Сторонние облачные серверы не используются.

Автообновление:
  ./update.sh --check   — проверить новую сборку
  ./update.sh --yes     — скачать и установить (KBE должен быть закрыт)
  Нужен Python 3.8+. Подробности: docs/UPDATE.md

MCP для агентов: tools/kbe_mcp.py, документация в docs/MCP.md.
SCS-плагин в macOS-сборку не включён (нужен ANTLR3 C runtime); SCg работает.
EOF

# Ad-hoc signature: keeps Gatekeeper from calling the bundle "damaged" while
# still not claiming a Developer ID identity.
codesign --force --deep --sign - "$APP"
codesign --verify --deep --strict "$APP"

# Fail the package if macdeployqt left absolute Homebrew Qt paths behind.
if otool -L "$APP/Contents/MacOS/kbe" "$APP/Contents/MacOS/plugins/scg.dylib" \
        | grep -E '/(opt|usr/local)/homebrew|/opt/homebrew|/usr/local/opt/qt' >/dev/null; then
    echo "macOS bundle still references Homebrew Qt paths" >&2
    otool -L "$APP/Contents/MacOS/kbe" "$APP/Contents/MacOS/plugins/scg.dylib" >&2
    exit 1
fi

cd "$ROOT/dist"
rm -f "$NAME.zip" "$NAME.zip.sha256"
# -y stores Qt framework symlinks as symlinks; the updater recreates them.
zip -qry -9 "$NAME.zip" "$NAME"
shasum -a 256 "$NAME.zip" > "$NAME.zip.sha256"
echo "Package: $ROOT/dist/$NAME.zip"
du -h "$ROOT/dist/$NAME.zip"
cat "$ROOT/dist/$NAME.zip.sha256"
