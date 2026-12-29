#!/usr/bin/env bash
# Build a portable, self-contained macOS .app bundle and zip it.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD="${BUILD_DIR:-$ROOT/build}"
VERSION="0.7.4"
ARCH="${MACOS_ARCH:-$(uname -m)}"
case "$ARCH" in
    arm64|aarch64) ARCH="arm64" ;;
    x86_64|amd64)  ARCH="x86_64" ;;
    *) echo "Unsupported macOS architecture: $ARCH" >&2; exit 1 ;;
esac

NAME="KBE-Studio-${VERSION}-macos-${ARCH}"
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
MACDEPLOYQT="${MACDEPLOYQT:-$QTDIR/bin/macdeployqt}"
if [ -z "$QTDIR" ] || [ ! -x "$MACDEPLOYQT" ]; then
    echo "macdeployqt not found. Set QTDIR to the Qt 5 prefix (or MACDEPLOYQT)." >&2
    exit 1
fi
KBE_BREW_PREFIX="${KBE_BREW_PREFIX:-$(brew --prefix 2>/dev/null || true)}"

rm -rf "$DIST"
mkdir -p "$DIST/docs" "$DIST/tools" "$DIST/example/ru/space"

cp -R "$SOURCE_APP" "$APP"
mkdir -p "$APP/Contents/MacOS/plugins"
cp "$PLUGIN" "$APP/Contents/MacOS/plugins/scg.dylib"

# Bundle Qt frameworks and plugins, including the dependencies of scg.dylib.
"$MACDEPLOYQT" "$APP" -always-overwrite \
    -executable="$APP/Contents/MacOS/plugins/scg.dylib"

# macdeployqt only deploys the Cocoa platform by default.  Keep the offscreen
# and minimal platforms for headless smoke tests and CI.  They are copied from
# the Homebrew tree, so rewrite their dependencies to the bundle as well.
rewrite_plugin_deps() {
    local binary="$1"
    otool -L "$binary" | tail -n +2 | awk '{print $1}' | while IFS= read -r dep; do
        case "$dep" in
            @rpath/Qt*.framework/*)
                rel="${dep#@rpath/}"
                install_name_tool -change "$dep" \
                    "@loader_path/../../Frameworks/$rel" "$binary"
                ;;
            @rpath/*)
                base="${dep#@rpath/}"
                if [ -f "$APP/Contents/Frameworks/$base" ]; then
                    install_name_tool -change "$dep" \
                        "@loader_path/../../Frameworks/$base" "$binary"
                fi
                ;;
            *"/lib/Qt"*.framework/*)
                rel="${dep#*/lib/}"
                install_name_tool -change "$dep" \
                    "@loader_path/../../Frameworks/$rel" "$binary"
                ;;
            /opt/homebrew/*|/usr/local/*)
                base="$(basename "$dep")"
                if [ -f "$APP/Contents/Frameworks/$base" ]; then
                    install_name_tool -change "$dep" \
                        "@loader_path/../../Frameworks/$base" "$binary"
                fi
                ;;
        esac
    done

    otool -l "$binary" | awk '/LC_RPATH/{found=1; next} found && /path /{print $2; found=0}' |
    while IFS= read -r rpath; do
        case "$rpath" in
            /opt/homebrew/*|/usr/local/*)
                install_name_tool -delete_rpath "$rpath" "$binary" 2>/dev/null || true
                ;;
        esac
    done
}

mkdir -p "$APP/Contents/PlugIns/platforms"
for plugin in libqoffscreen.dylib libqminimal.dylib; do
    if [ -f "$QTDIR/plugins/platforms/$plugin" ]; then
        cp "$QTDIR/plugins/platforms/$plugin" \
            "$APP/Contents/PlugIns/platforms/$plugin"
        rewrite_plugin_deps "$APP/Contents/PlugIns/platforms/$plugin"
    fi
done

# macdeployqt does not always follow @rpath dependencies of non-Qt dylibs
# (for example libbrotlidec -> libbrotlicommon).  Walk the bundle and copy any
# missing Homebrew library into Contents/Frameworks, recursively.
find_homebrew_lib() {
    local base="$1" dir
    for dir in "$QTDIR/lib" "$KBE_BREW_PREFIX/lib" /opt/homebrew/lib /usr/local/lib \
               /opt/homebrew/opt/*/lib /usr/local/opt/*/lib \
               /opt/homebrew/Cellar/*/*/lib /usr/local/Cellar/*/*/lib; do
        if [ -f "$dir/$base" ]; then
            printf '%s\n' "$dir/$base"
            return 0
        fi
    done
    return 1
}

collect_deps() {
    local queue=() seen=() binary dep base src
    while IFS= read -r binary; do
        queue+=("$binary")
    done < <(find "$APP/Contents" -type f -print)

    local index=0
    while [ "$index" -lt "${#queue[@]}" ]; do
        binary="${queue[$index]}"
        index=$((index + 1))
        [ -f "$binary" ] || continue

        while IFS= read -r dep; do
            case "$dep" in
                @rpath/*)       base="${dep#@rpath/}" ;;
                @loader_path/*) base="${dep##*/}" ;;
                @executable_path/*) base="${dep##*/}" ;;
                /opt/homebrew/*|/usr/local/*) base="${dep##*/}" ;;
                *) continue ;;
            esac
            case "$base" in */*) continue ;; esac   # frameworks are already bundled

            if [ ! -e "$APP/Contents/Frameworks/$base" ]; then
                src="$(find_homebrew_lib "$base" || true)"
                if [ -n "$src" ]; then
                    echo "Bundling macOS dependency: $base"
                    cp -L "$src" "$APP/Contents/Frameworks/$base"
                    queue+=("$APP/Contents/Frameworks/$base")
                else
                    echo "warning: cannot locate macOS dependency $base" >&2
                fi
            fi

            case "$dep" in
                /opt/homebrew/*|/usr/local/*)
                    install_name_tool -change "$dep" "@rpath/$base" "$binary"
                    ;;
            esac
        done < <(otool -L "$binary" 2>/dev/null | tail -n +2 | awk '{print $1}')
    done
}

collect_deps

cp "$ROOT/tools/kbe_mcp.py" "$DIST/tools/kbe_mcp.py"
cp "$ROOT/tools/kbe_update.py" "$DIST/tools/kbe_update.py"
cp "$ROOT/docs/MCP.md" "$DIST/docs/MCP.md"
cp "$ROOT/docs/UPDATE.md" "$DIST/docs/UPDATE.md"
cp "$ROOT/docs/SCS.md" "$DIST/docs/SCS.md"
cp "$ROOT/docs/COLLABORATION.md" "$DIST/docs/COLLABORATION.md"
cp "$ROOT/example/ru/space/"*.gwf "$DIST/example/ru/space/"

COMMIT="$(git -C "$ROOT" rev-parse --short HEAD 2>/dev/null || echo unknown)"
cat > "$DIST/build-info.json" <<EOF
{
  "product": "KBE Studio",
  "version": "$VERSION",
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
KBE Studio $VERSION — macOS $ARCH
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

SCS + SCG:
  File → New → "SCG + SCS project (two files)".
  Панель SCS справа включается кнопкой SCS / View → SCS code panel
  (Ctrl+Shift+S). Проект сохраняет рядом name.gwf и name.scs.

Автообновление:
  ./update.sh --check   — проверить новую сборку
  ./update.sh --yes     — скачать и установить (KBE должен быть закрыт)
  Нужен Python 3.8+. Подробности: docs/UPDATE.md

MCP для агентов: tools/kbe_mcp.py, документация в docs/MCP.md.
SCS-плагин в macOS-сборку не включён (нужен ANTLR3 C runtime); SCg работает.
EOF

# Verify that the bundle contains the architecture requested by the CI matrix.
for binary in "$APP/Contents/MacOS/kbe" "$APP/Contents/MacOS/plugins/scg.dylib"; do
    if ! lipo -archs "$binary" | tr ' ' '\n' | grep -qx "$ARCH"; then
        echo "macOS bundle (${ARCH}) contains a wrong architecture in $binary:" >&2
        lipo -archs "$binary" >&2 || true
        exit 1
    fi
done

# Ad-hoc signature: keeps Gatekeeper from calling the bundle "damaged" while
# still not claiming a Developer ID identity.
codesign --force --deep --sign - "$APP"
codesign --verify --deep --strict "$APP"

# Fail the package if macdeployqt left absolute Homebrew Qt paths behind.
deployed_binaries=("$APP/Contents/MacOS/kbe" "$APP/Contents/MacOS/plugins/scg.dylib")
for plugin in libqoffscreen.dylib libqminimal.dylib; do
    [ -f "$APP/Contents/PlugIns/platforms/$plugin" ] && \
        deployed_binaries+=("$APP/Contents/PlugIns/platforms/$plugin")
done
for binary in "${deployed_binaries[@]}"; do
    own="$(basename "$binary")"
    # Skip the LC_ID_DYLIB line (the plugin's own install name); only
    # dependencies must point into the bundle.
    bad_deps="$(otool -L "$binary" | tail -n +2 \
        | grep -E '/opt/homebrew|/usr/local/opt|/usr/local/Cellar' \
        | grep -v "/$own " || true)"
    bad_rpaths="$(otool -l "$binary" \
        | awk '/LC_RPATH/{found=1; next} found && /path /{print $2; found=0}' \
        | grep -E '/opt/homebrew|/usr/local/opt|/usr/local/Cellar' || true)"
    if [ -n "$bad_deps$bad_rpaths" ]; then
        echo "macOS bundle still references Homebrew paths in $binary" >&2
        printf '%s\n%s\n' "$bad_deps" "$bad_rpaths" >&2
        otool -L "$binary" >&2
        exit 1
    fi
done

cd "$ROOT/dist"
rm -f "$NAME.zip" "$NAME.zip.sha256"
# -y stores Qt framework symlinks as symlinks; the updater recreates them.
zip -qry -9 "$NAME.zip" "$NAME"
shasum -a 256 "$NAME.zip" > "$NAME.zip.sha256"
echo "Package: $ROOT/dist/$NAME.zip"
du -h "$ROOT/dist/$NAME.zip"
cat "$ROOT/dist/$NAME.zip.sha256"
