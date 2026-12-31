#!/usr/bin/env bash
# Build the vendored original TinyASR Rust library (CPU SIMD/C API) for the host.
# Output: libs/hex_host/vendor/tinyasr/{lib/libtinyasr.a,include/tinyasr.h,include/tinylid.h}
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
SRC="$ROOT/vendor/tinyasr"
DEST="$ROOT/libs/hex_host/vendor/tinyasr"
TARGET_DIR="${TINYASR_TARGET_DIR:-$ROOT/.build/tinyasr-target}"
DO_INSTALL=0
for arg in "$@"; do
  case "$arg" in
    --install) DO_INSTALL=1 ;;
    -h|--help)
      echo "Usage: scripts/build-tinyasr.sh [--install]"
      exit 0
      ;;
    *) echo "build-tinyasr.sh: unknown argument: $arg" >&2; exit 2 ;;
  esac
done
command -v cargo >/dev/null 2>&1 || { echo "build-tinyasr.sh: cargo is required (rustc 1.85+ for edition 2024)" >&2; exit 1; }
[ -f "$SRC/Cargo.toml" ] || { echo "build-tinyasr.sh: missing vendored TinyASR source at $SRC" >&2; exit 1; }
(cd "$SRC" && CARGO_TARGET_DIR="$TARGET_DIR" cargo build --release --features c-api)
LIB="$TARGET_DIR/release/libtinyasr.a"
OUT_LIB="libtinyasr.a"
if [ ! -f "$LIB" ] && [ -f "$TARGET_DIR/release/tinyasr.lib" ]; then
  LIB="$TARGET_DIR/release/tinyasr.lib"
  OUT_LIB="tinyasr.lib"
fi
[ -f "$LIB" ] || { echo "build-tinyasr.sh: build produced no libtinyasr.a or tinyasr.lib in $TARGET_DIR/release" >&2; exit 1; }
if [ "$DO_INSTALL" -eq 1 ]; then
  mkdir -p "$DEST/lib" "$DEST/include"
  cp -f "$LIB" "$DEST/lib/$OUT_LIB"
  cp -f "$SRC/include/tinyasr.h" "$SRC/include/tinylid.h" "$DEST/include/"
  echo "Installed TinyASR static library ($OUT_LIB) into $DEST"
else
  echo "Built TinyASR static library at $LIB"
fi
