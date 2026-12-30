#!/usr/bin/env bash
# Courage Reborn for Linux ARM64 (AYN Thor on ArmadaOS): a self-contained folder from a CMake
# build folder, without AppImage tools. Every library the game needs is copied in and found
# through RPATH ($ORIGIN), except the ones every Linux desktop has and that must match the machine
# (glibc, the graphics, display and sound stacks: exclude-libs.txt). libc++ is bundled, since the
# game is built against it and ArmadaOS does not ship it.
#
#   thor/make-bundle.sh <build folder> <output folder>
#
# Result: <output>/CourageReborn-aarch64/ (start it with its CourageReborn script) and
# <output>/CourageReborn-aarch64.tar.gz. Needs ldd and patchelf.
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
BUILD=$(cd "$1" && pwd)
mkdir -p "$2"; OUT=$(cd "$2" && pwd)
command -v patchelf >/dev/null || { echo "make-bundle: needs patchelf" >&2; exit 1; }
[[ -x "$BUILD/CourageReborn" ]] || { echo "make-bundle: no CourageReborn in $BUILD" >&2; exit 1; }
ARCH=$(uname -m)
NAME="CourageReborn-$ARCH"
B="$OUT/$NAME"
rm -rf "$B"
mkdir -p "$B/usr/bin" "$B/usr/lib"
BIN="$B/usr/bin"
LIB="$B/usr/lib"

# Same layout as the project's AppImage (pc/scripts/package.sh): the program, augment.bin and the
# UI side by side, shared libraries from the build's dependencies in usr/lib.
objcopy --only-keep-debug --compress-debug-sections=zstd "$BUILD/CourageReborn" "$OUT/CourageReborn.debug"
objcopy --strip-debug --add-gnu-debuglink="$OUT/CourageReborn.debug" "$BUILD/CourageReborn" "$BIN/CourageReborn"
chmod +x "$BIN/CourageReborn"
[[ -f "$BUILD/augment.bin" ]] && cp "$BUILD/augment.bin" "$BIN/" || echo "make-bundle: note: no augment.bin (mod hooks unavailable)" >&2
# The bottom-screen window for dual-screen handhelds (looked for next to the game).
[[ -x "$BUILD/courage-bottom" ]] && cp "$BUILD/courage-bottom" "$BIN/" || echo "make-bundle: note: no courage-bottom (no bottom screen)" >&2
[[ -d "$BUILD/ui" ]] && cp -r "$BUILD/ui" "$BIN/ui" || echo "make-bundle: note: no ui/ folder" >&2
if [[ -d "$BUILD/_deps" ]]; then
  find "$BUILD/_deps" \( -name "*.so" -o -name "*.so.*" \) -type f | while read -r so; do cp -Ln "$so" "$LIB/" 2>/dev/null || true; done
fi
# Runtime libraries the build copied next to the program (DXC for the Vulkan renderer).
find "$BUILD" -maxdepth 1 \( -name "*.so" -o -name "*.so.*" \) | while read -r so; do cp -Ln "$so" "$LIB/" 2>/dev/null || true; done

elves() {
  find "$BIN" "$LIB" -type f | while read -r f; do
    [[ "$(head -c4 "$f" | od -An -c | tr -d ' ')" == '177ELF' ]] && echo "$f"
  done
}
mapfile -t EXCLUDE < <(grep -v '^\s*#' "$HERE/exclude-libs.txt" | grep -v '^\s*$')
excluded() { local n=$1 p; for p in "${EXCLUDE[@]}"; do [[ "$n" == $p ]] && return 0; done; return 1; }

for round in 1 2 3 4; do
  added=0
  while read -r f; do
    while read -r soname path; do
      excluded "$soname" && continue
      [[ -e "$LIB/$soname" ]] && continue
      cp -L "$path" "$LIB/$soname"; chmod u+w "$LIB/$soname"
      added=$((added + 1))
    done < <(LD_LIBRARY_PATH="$LIB" ldd "$f" 2>/dev/null | awk '$2 == "=>" && $3 ~ /^\// {print $1, $3}')
  done < <(elves)
  echo "make-bundle: round $round: $added libraries added"
  [[ $added -eq 0 ]] && break
done

while read -r f; do
  rel=$(realpath --relative-to="$(dirname "$f")" "$LIB")
  patchelf --set-rpath "\$ORIGIN/$rel" "$f" 2>/dev/null || echo "make-bundle: note: no RPATH on ${f#$B/}" >&2
done < <(elves)

cat > "$B/CourageReborn" <<'EOF'
#!/bin/sh
# Courage Reborn (Linux ARM64 build). Arguments go to the game, e.g. --backend opengl.
HERE=$(dirname "$(readlink -f "$0")")
exec "$HERE/usr/bin/CourageReborn" "$@"
EOF
chmod +x "$B/CourageReborn"
cp "$HERE/../pc/assets/WolfSymbol.png" "$B/courage-reborn.png" 2>/dev/null || true
echo "make-bundle: $(ls "$LIB" | wc -l) libraries; $(du -sh "$B" | cut -f1)"
tar -C "$OUT" -czf "$OUT/$NAME.tar.gz" "$NAME"
echo "make-bundle: $OUT/$NAME.tar.gz ($(du -h "$OUT/$NAME.tar.gz" | cut -f1))"
