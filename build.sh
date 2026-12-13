#!/bin/sh
# Native Inkwell Files build for Linux (X11/GL) and macOS (Cocoa/Metal) with clang++ 23+.
# No CMake, no STL, no third-party dependencies.
#   ./build.sh                       debug: build/debug/files (ASan + UBSan, IW_DEBUG=1, IW_DEV=1)
#   ./build.sh debug                 same as ./build.sh
#   ./build.sh release               lean stripped shipping build/release/files (IW_DEBUG=0, IW_DEV=0)
#   ./build.sh tests [filter...]     build and run build/tests/debug/files_tests
#   ./build.sh debug tests [...]     same as ./build.sh tests
#   ./build.sh release tests [...]   build and run build/tests/release/files_tests
#
# Environment:
#   INKWELL_DIR      path to inkwell checkout (default: deps/inkwell)
#   CXX / IW_LLVM    optional clang++ 23+ path or LLVM bin directory
#   IW_APP_VERSION   optional version string baked into IW_APP_VERSION (default: 0.1.0-dev)
set -eu
cd "$(dirname "$0")"

CONFIG=debug
case "${1:-}" in
  release) CONFIG=release ;;
esac

TESTS_ONLY=
case "${1:-}:${2:-}" in
  tests:*) TESTS_ONLY=1; shift ;;
  debug:tests|release:tests) TESTS_ONLY=1; shift 2 ;;
esac

INKWELL_DIR=${INKWELL_DIR:-deps/inkwell}
if [ ! -f "$INKWELL_DIR/src/inkwell.cpp" ]; then
  echo "error: Inkwell library not found at $INKWELL_DIR/src/inkwell.cpp" >&2
  echo "Set INKWELL_DIR to an inkwell checkout or place it at deps/inkwell." >&2
  exit 1
fi

CXX_SKIPPED=
cxx_candidate() {
  v=$("$1" --version 2>/dev/null | sed -n 's/.*clang version \([0-9][0-9.]*\).*/\1/p' | head -n 1)
  case "${v%%.*}" in
    ''|*[!0-9]*) CXX_SKIPPED="$CXX_SKIPPED, no clang version from $1" ;;
    *) if [ "${v%%.*}" -ge 23 ]; then CXX=$1; else CXX_SKIPPED="$CXX_SKIPPED, clang $v from $1"; fi ;;
  esac
}
if [ -n "${CXX:-}" ]; then
  c=$CXX
  CXX=
  cxx_candidate "$c"
else
  CXX=
  if [ -n "${IW_LLVM:-}" ]; then cxx_candidate "$IW_LLVM/clang++"; fi
  for c in clang++-26 clang++-25 clang++-24 clang++-23 clang++; do
    if [ -z "$CXX" ] && command -v "$c" >/dev/null 2>&1; then cxx_candidate "$c"; fi
  done
fi
if [ -z "$CXX" ]; then
  if [ -n "$CXX_SKIPPED" ]; then echo "error: clang++ 23 or newer not found (skipped ${CXX_SKIPPED#, })." >&2
  else echo "error: clang++ not found." >&2
  fi
  echo "Set CXX to clang++ 23+, or IW_LLVM to the LLVM 23.1.7 bin directory." >&2
  exit 1
fi

if [ -n "$TESTS_ONLY" ]; then
  OUT=build/tests/$CONFIG
else
  OUT=build/$CONFIG
fi
mkdir -p "$OUT/gen" "$OUT/obj"

OS=$(uname -s)
LIBS="-lpthread -lm"
OBJ_EXTRA=""
LANG_FLAGS=""

if [ "$OS" = Darwin ]; then
  if [ ! -f "$OUT/gen/quad_metallib.h" ] || [ -n "$(find "$INKWELL_DIR/src/gpu/shaders" -newer "$OUT/gen/quad_metallib.h")" ]; then
    xcrun -sdk macosx metal -c "$INKWELL_DIR/src/gpu/shaders/quad.metal" -I "$INKWELL_DIR/src/gpu/shaders" -o "$OUT/gen/quad.air"
    xcrun -sdk macosx metallib "$OUT/gen/quad.air" -o "$OUT/gen/quad.metallib"
    {
      echo "static const unsigned char kQuadMetallib[] = {"
      od -An -tx1 -v "$OUT/gen/quad.metallib" | sed -e 's/[0-9a-f][0-9a-f]/0x&,/g'
      echo "};"
    } > "$OUT/gen/quad_metallib.h"
  fi
  LANG_FLAGS="-x objective-c++ -fobjc-arc"
  LIBS="$LIBS -framework Cocoa -framework CoreText -framework Metal -framework QuartzCore -framework UniformTypeIdentifiers"
elif [ "$OS" = Linux ]; then
  LIBS="$LIBS -lX11 -ldl"
fi

"$CXX" --version | head -n 1

VERSION_DEFINE=""
if [ -n "${IW_APP_VERSION:-}" ]; then
  VERSION_DEFINE="-DIW_APP_VERSION=\"$IW_APP_VERSION\""
fi

COMMON_FLAGS="-std=c++20 -Wall -Wextra -Werror -Wno-missing-field-initializers -fno-exceptions -fno-rtti"

if [ -z "$TESTS_ONLY" ]; then
  if [ "$CONFIG" = debug ]; then
    CFLAGS="$COMMON_FLAGS -g -O0 -DIW_DEBUG=1 -DIW_DEV=1 -fsanitize=address,undefined -fsanitize-address-use-after-return=always -fno-sanitize-recover=all"
    LDFLAGS="-fsanitize=address,undefined"
    "$CXX" $CFLAGS $LANG_FLAGS -Isrc -I"$INKWELL_DIR/src" -I"$OUT/gen" ${VERSION_DEFINE:+"$VERSION_DEFINE"} -c src/inkwell_debug.cpp -o "$OUT/obj/inkwell_debug.o"
    "$CXX" $CFLAGS $LANG_FLAGS -Isrc -I"$INKWELL_DIR/src" -I"$OUT/gen" ${VERSION_DEFINE:+"$VERSION_DEFINE"} -c src/files.cpp -o "$OUT/obj/files.o"
    "$CXX" $LDFLAGS "$OUT/obj/files.o" "$OUT/obj/inkwell_debug.o" -o "$OUT/files" $LIBS
  else
    CFLAGS="$COMMON_FLAGS -O2 -DIW_DEBUG=0 -DIW_DEV=0"
    LDFLAGS=""
    case "$OS:$("$CXX" -dumpmachine)" in
      Linux:x86_64-*)
        "$CXX" -std=c++20 -O2 -Wall -Wextra -Werror -march=x86-64 "-ffile-prefix-map=$PWD=." "-ffile-prefix-map=$INKWELL_DIR=deps/inkwell" -c "$INKWELL_DIR/src/platform/x86_64_v2.cpp" -o "$OUT/obj/x86_64_v2.o"
        CFLAGS="$CFLAGS -march=x86-64-v2"
        OBJ_EXTRA="$OUT/obj/x86_64_v2.o"
        ;;
    esac
    if [ "$OS" = Linux ]; then
      CFLAGS="$CFLAGS -ffunction-sections -fdata-sections"
      LDFLAGS="$LDFLAGS -Wl,--gc-sections"
    elif [ "$OS" = Darwin ]; then
      LDFLAGS="$LDFLAGS -Wl,-dead_strip"
    fi
    "$CXX" $CFLAGS $LANG_FLAGS "-ffile-prefix-map=$PWD=." "-ffile-prefix-map=$INKWELL_DIR=deps/inkwell" -Isrc -I"$INKWELL_DIR/src" -I"$OUT/gen" ${VERSION_DEFINE:+"$VERSION_DEFINE"} -c src/inkwell_ship.cpp -o "$OUT/obj/inkwell_ship.o"
    "$CXX" $CFLAGS $LANG_FLAGS "-ffile-prefix-map=$PWD=." "-ffile-prefix-map=$INKWELL_DIR=deps/inkwell" -Isrc -I"$INKWELL_DIR/src" -I"$OUT/gen" ${VERSION_DEFINE:+"$VERSION_DEFINE"} -c src/files.cpp -o "$OUT/obj/files.o"
    "$CXX" $LDFLAGS "$OUT/obj/files.o" "$OUT/obj/inkwell_ship.o" $OBJ_EXTRA -o "$OUT/files" $LIBS
    if [ "$OS" = Linux ]; then
      if command -v llvm-strip-23 >/dev/null 2>&1; then
        llvm-strip-23 --strip-all "$OUT/files"
      elif command -v llvm-strip >/dev/null 2>&1; then
        llvm-strip --strip-all "$OUT/files"
      elif command -v strip >/dev/null 2>&1; then
        strip --strip-all "$OUT/files"
      fi
    elif [ "$OS" = Darwin ]; then
      strip -x "$OUT/files"
    fi
  fi
  SIZE=$(wc -c < "$OUT/files" | tr -d ' ')
  echo "$OUT/files: $SIZE bytes"
  exit 0
fi

# Tests build (never placed in build/release/ or build/debug/).
if [ "$CONFIG" = debug ]; then
  CFLAGS="$COMMON_FLAGS -g -O0 -DIW_DEBUG=1 -DIW_DEV=1 -fsanitize=address,undefined -fsanitize-address-use-after-return=always -fno-sanitize-recover=all"
  LDFLAGS="-fsanitize=address,undefined"
else
  CFLAGS="$COMMON_FLAGS -g -O2 -DIW_DEBUG=0 -DIW_DEV=1"
  LDFLAGS=""
  case "$OS:$("$CXX" -dumpmachine)" in
    Linux:x86_64-*)
      "$CXX" -std=c++20 -O2 -Wall -Wextra -Werror -march=x86-64 -c "$INKWELL_DIR/src/platform/x86_64_v2.cpp" -o "$OUT/obj/x86_64_v2.o"
      CFLAGS="$CFLAGS -march=x86-64-v2"
      OBJ_EXTRA="$OUT/obj/x86_64_v2.o"
      ;;
  esac
fi

"$CXX" $CFLAGS $LANG_FLAGS -Isrc -I"$INKWELL_DIR/src" -I"$OUT/gen" -Itests -I"$INKWELL_DIR/tests" --embed-dir="$INKWELL_DIR/tests" ${VERSION_DEFINE:+"$VERSION_DEFINE"} -c tests/files_tests.cpp -o "$OUT/obj/files_tests.o"
"$CXX" $LDFLAGS "$OUT/obj/files_tests.o" $OBJ_EXTRA -o "$OUT/files_tests" $LIBS
"$OUT/files_tests" "$@"
