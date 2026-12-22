#!/usr/bin/env bash
# Build a self-contained Linux x86_64 zip that a friend can run without
# installing Qt.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD="${BUILD_DIR:-$ROOT/build}"
VERSION="0.7.3"
NAME="KBE-Studio-${VERSION}-linux-x86_64"
DIST="$ROOT/dist/$NAME"
QTPLUGINS="${QTPLUGINS:-/usr/lib/x86_64-linux-gnu/qt5/plugins}"
QTLIB="$(cd "$(dirname "$(dirname "$QTPLUGINS")")" && pwd)"
QT_PREFIX="${QT_PREFIX:-$ROOT/.qt5/usr}"

if [ ! -x "$BUILD/bin/kbe" ]; then
    echo "Build KBE first: $ROOT/scripts/build.sh" >&2
    exit 1
fi

rm -rf "$DIST"
mkdir -p "$DIST/plugins" "$DIST/lib" "$DIST/qtplugins"
mkdir -p "$DIST/qtplugins/platforms" "$DIST/qtplugins/imageformats"
mkdir -p "$DIST/qtplugins/iconengines" "$DIST/qtplugins/platforminputcontexts"
mkdir -p "$DIST/qtplugins/platformthemes"
mkdir -p "$DIST/qtplugins/wayland-shell-integration"
mkdir -p "$DIST/qtplugins/wayland-graphics-integration-client"
mkdir -p "$DIST/example/ru/space"
mkdir -p "$DIST/tools" "$DIST/docs"

cp "$BUILD/bin/kbe" "$DIST/kbe"

# Make the ELF binary runnable directly (./kbe) on machines without the
# build-time Qt: use $ORIGIN-relative RPATHs instead of the build tree path.
# Old-style DT_RPATH is inherited by dlopen'ed Qt/KBE plugins.
PATCHELF="${PATCHELF:-patchelf}"
if ! command -v "$PATCHELF" >/dev/null 2>&1; then
    echo "patchelf is required to package a portable Linux build" >&2
    exit 1
fi
"$PATCHELF" --force-rpath --set-rpath '$ORIGIN/lib' "$DIST/kbe"

cp "$ROOT/tools/kbe_mcp.py" "$DIST/tools/kbe_mcp.py"
cp "$ROOT/tools/kbe_update.py" "$DIST/tools/kbe_update.py"
cp "$ROOT/docs/MCP.md" "$DIST/docs/MCP.md"
cp "$ROOT/docs/UPDATE.md" "$DIST/docs/UPDATE.md"
cp "$ROOT/docs/SCS.md" "$DIST/docs/SCS.md"
cp "$ROOT/docs/COLLABORATION.md" "$DIST/docs/COLLABORATION.md"
cp "$BUILD/bin/plugins/scg.so" "$DIST/plugins/"
if [ -f "$BUILD/bin/plugins/scs.so" ]; then
    cp "$BUILD/bin/plugins/scs.so" "$DIST/plugins/"
fi
cp "$ROOT/example/ru/space/sun_system.gwf" "$DIST/example/ru/space/"
for plugin in "$DIST/plugins"/*.so; do
    "$PATCHELF" --force-rpath --set-rpath '$ORIGIN/../lib' "$plugin"
done

copy_qt_plugin() {
    local source="$1"
    local target="$2"
    [ -f "$source" ] && cp "$source" "$target" || true
}

for p in libqxcb.so libqwayland-generic.so libqwayland-egl.so libqoffscreen.so libqminimal.so; do
    copy_qt_plugin "$QTPLUGINS/platforms/$p" "$DIST/qtplugins/platforms/$p"
done
for p in libqjpeg.so libqgif.so libqico.so libqsvg.so libqtiff.so libqwebp.so; do
    copy_qt_plugin "$QTPLUGINS/imageformats/$p" "$DIST/qtplugins/imageformats/$p"
done
copy_qt_plugin "$QTPLUGINS/iconengines/libqsvgicon.so" "$DIST/qtplugins/iconengines/libqsvgicon.so"
copy_qt_plugin "$QTPLUGINS/platformthemes/libqgtk3.so" "$DIST/qtplugins/platformthemes/libqgtk3.so"
copy_qt_plugin "$QTPLUGINS/platforminputcontexts/libcomposeplatforminputcontextplugin.so" \
    "$DIST/qtplugins/platforminputcontexts/libcomposeplatforminputcontextplugin.so"

for dir in wayland-shell-integration wayland-graphics-integration-client; do
    for p in "$QTPLUGINS/$dir"/*.so; do
        [ -f "$p" ] && cp "$p" "$DIST/qtplugins/$dir/"
    done
done

# Resolve dependencies against the same Qt tree as the bundled plugins so
# lib/ and qtplugins/ come from the same Qt build even when the build tree
# was configured against a different copy of Qt.  The local Qt kit stays as
# a fallback for non-Qt libraries (for example antlr3c) that are not
# installed system-wide.
export LD_LIBRARY_PATH="$QTLIB:$QT_PREFIX/lib/x86_64-linux-gnu:${LD_LIBRARY_PATH:-}"

# Optional xcb helper loaded via dlopen rather than DT_NEEDED.
for extra in /usr/lib/x86_64-linux-gnu/libxcb-cursor.so.0; do
    [ -f "$extra" ] && cp -L "$extra" "$DIST/lib/" || true
done

# Recursively collect non-glibc dependencies for the app, KBE plugins and
# the bundled Qt plugins.
queue=("$DIST/kbe" "$DIST/plugins/"*.so)
for root in "$DIST/qtplugins"; do
    while IFS= read -r -d '' file; do queue+=("$file"); done \
        < <(find "$root" -type f -name '*.so*' -print0)
done

declare -A seen
while [ ${#queue[@]} -gt 0 ]; do
    current="${queue[0]}"
    queue=("${queue[@]:1}")

    while IFS= read -r line; do
        # Paths may contain spaces; strip everything up to the path and the
        # trailing "(0x...)" load address instead of splitting on spaces.
        dep="$(printf '%s\n' "$line" | sed -n -E \
            -e 's/^.*=> (\/.*) \(0x[0-9a-f]+\)$/\1/p' \
            -e 's/^[[:space:]]*(\/.*) \(0x[0-9a-f]+\)$/\1/p' | head -n1)"
        [ -n "$dep" ] || continue
        [ -f "$dep" ] || continue
        base="$(basename "$dep")"

        case "$base" in
            libc.so.*|libm.so.*|libmvec.so.*|libdl.so.*|libpthread.so.*|librt.so.*|\
            ld-linux*|linux-vdso*|libnss_*|libnsl*|libresolv*|libutil*|libanl*|libcrypt*)
                continue ;;
        esac

        if [ -z "${seen[$base]:-}" ]; then
            seen[$base]=1
            cp -L "$dep" "$DIST/lib/$base"
            queue+=("$DIST/lib/$base")
        fi
    done < <(ldd "$current" 2>/dev/null || true)
done

cat > "$DIST/qt.conf" <<'EOF'
[Paths]
Prefix=.
Plugins=qtplugins
Libraries=lib
EOF

cat > "$DIST/run-kbe.sh" <<'EOF'
#!/usr/bin/env bash
set -euo pipefail
DIR="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
export LD_LIBRARY_PATH="$DIR/lib:${LD_LIBRARY_PATH:-}"
export QT_PLUGIN_PATH="$DIR/qtplugins"
export QT_QPA_PLATFORM_PLUGIN_PATH="$DIR/qtplugins/platforms"
exec "$DIR/kbe" "$@"
EOF
chmod +x "$DIST/run-kbe.sh" "$DIST/kbe"

COMMIT="$(git -C "$ROOT" rev-parse --short HEAD 2>/dev/null || echo unknown)"
cat > "$DIST/build-info.json" <<EOF
{
  "product": "KBE Studio",
  "version": "$VERSION",
  "platform": "linux-x86_64",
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
chmod +x "$DIST/update.sh"

cat > "$DIST/README.txt" <<'EOF'
KBE Studio 0.7.3 — Linux x86_64
==========================================

Платформа: Linux x86_64 (собрано на Ubuntu 24.04, glibc 2.39).
Нужен обычный графический сеанс X11 или Wayland/XWayland.

Запуск:
  ./kbe
или
  ./run-kbe.sh

Оба варианта используют Qt-библиотеки и плагины, которые лежат рядом
в папках lib/ и qtplugins/; системный Qt устанавливать не нужно.

SCS + SCG:
  File → New → "SCG + SCS project (two files)".
  Панель SCS справа включается кнопкой SCS / View → SCS code panel
  (Ctrl+Shift+S). Проект сохраняет рядом name.gwf и name.scs.

Автообновление:
  ./update.sh --check   — проверить, есть ли новая сборка
  ./update.sh --yes     — скачать и установить её (KBE должен быть закрыт)
  Нужен Python 3.8+. Подробности: docs/UPDATE.md

MCP для агентов:
  tools/kbe_mcp.py — stdio MCP-сервер, подключается к live-сессии как гость.
  Настройка и список tools: docs/MCP.md

Проверка live-сервера (без сторонних серверов):
  1. Откройте example/ru/space/sun_system.gwf.
  2. Live → Start / join live session… → Start hosting.
  3. Порт по умолчанию 47654. Если занят — KBE возьмёт свободный.
  4. Друг в той же сети открывает Live → Join:
       - либо видит сессию в «Sessions on this network»;
       - либо вставляет ссылку http://<ip>:47654/join?code=XXXXXX.
  5. Оба могут создавать и редактировать вершины/стрелки/шины.
  6. Для интернета нужен проброс TCP-порта 47654 на роутере хоста
     или приватный VPN. Облачные серверы не используются.

Если Qt не стартует из-за xcb:
  sudo apt install libxcb-cursor0 libxkbcommon-x11-0
EOF

# Show the expected canvas look next to the instructions.
QT_QPA_PLATFORM=offscreen "$DIST/run-kbe.sh" --theme light \
    --screenshot "$DIST/preview.png" \
    "$DIST/example/ru/space/sun_system.gwf" >/dev/null 2>&1 || true

cd "$ROOT/dist"
rm -f "$NAME.zip"
zip -r -9 "$NAME.zip" "$NAME" >/dev/null
sha256sum "$NAME.zip" > "$NAME.zip.sha256"
echo "Package: $ROOT/dist/$NAME.zip"
du -h "$ROOT/dist/$NAME.zip"
cat "$ROOT/dist/$NAME.zip.sha256"
