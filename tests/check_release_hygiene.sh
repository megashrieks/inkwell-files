#!/bin/sh
# Verify that the shipping Linux/macOS Release binary (build/release/files) is strictly lean:
# no debug/dev/bench/capture flags or test harness symbols, no test binaries alongside it,
# and clean CLI behavior on --version, --help, and unknown options.
set -eu

ROOT=$(cd "$(dirname "$0")/.." && pwd)
BIN=${1:-"$ROOT/build/release/files"}

if [ ! -f "$BIN" ]; then
  echo "error: Release binary not found: $BIN" >&2
  exit 1
fi
SIZE=$(wc -c < "$BIN" | tr -d ' ')
if [ "$SIZE" -le 0 ]; then
  echo "error: Release binary is empty: $BIN" >&2
  exit 1
fi

REL_DIR=$(dirname "$BIN")
for f in "$REL_DIR"/*test*; do
  if [ -f "$f" ]; then
    echo "error: Release directory contains test file: $f" >&2
    exit 1
  fi
done

FORBIDDEN_FOUND=""
check_forbidden() {
  if LC_ALL=C grep -aFq -- "$1" "$BIN"; then
    FORBIDDEN_FOUND="$FORBIDDEN_FOUND $1"
  fi
}

check_forbidden '--screenshot'
check_forbidden '--bench'
check_forbidden '--bench-folder'
check_forbidden '--fresh'
check_forbidden '--cpu'
check_forbidden '--theme'
check_forbidden '--mode'
check_forbidden 'IW_FILES_CAPTURE_ONLY_V1'
check_forbidden 'capture-only'
check_forbidden 'build\debug\'
check_forbidden 'get_by_test_id'
check_forbidden 'query_all_by_role'
check_forbidden 'test_files'

if [ -n "$FORBIDDEN_FOUND" ]; then
  echo "error: Release binary contains forbidden string(s):$FORBIDDEN_FOUND" >&2
  exit 1
fi

WORK="$ROOT/build/hygiene-$$"
mkdir -p "$WORK"
trap 'rm -rf "$WORK"' EXIT

# 1. --screenshot must exit 2, create no file, and never mention debug or build\debug.
OUT_PNG="$WORK/out.png"
RC=0
HOME="$WORK/unused-profile" "$BIN" --screenshot list "$OUT_PNG" >"$WORK/shot.out" 2>"$WORK/shot.err" || RC=$?
if [ "$RC" -ne 2 ]; then
  echo "error: --screenshot exited $RC, expected 2" >&2
  cat "$WORK/shot.err" >&2
  exit 1
fi
if [ -e "$OUT_PNG" ]; then
  echo "error: Release binary created $OUT_PNG for --screenshot" >&2
  exit 1
fi
if grep -qiE 'debug|build\\debug' "$WORK/shot.err"; then
  echo "error: --screenshot stderr leaked debug guidance:" >&2
  cat "$WORK/shot.err" >&2
  exit 1
fi
if ! grep -q 'unknown option: --screenshot' "$WORK/shot.err"; then
  echo "error: --screenshot stderr missing unknown option message:" >&2
  cat "$WORK/shot.err" >&2
  exit 1
fi

# 2. --bench must exit 2 and usage must not mention --bench or --screenshot.
RC=0
HOME="$WORK/unused-profile" "$BIN" --bench >"$WORK/bench.out" 2>"$WORK/bench.err" || RC=$?
if [ "$RC" -ne 2 ]; then
  echo "error: --bench exited $RC, expected 2" >&2
  cat "$WORK/bench.err" >&2
  exit 1
fi
if ! grep -q 'unknown option: --bench' "$WORK/bench.err"; then
  echo "error: --bench stderr missing unknown option message:" >&2
  cat "$WORK/bench.err" >&2
  exit 1
fi
if tail -n +2 "$WORK/bench.err" | grep -qiE 'bench|screenshot|theme|mode'; then
  echo "error: --bench usage leaked dev/debug flags:" >&2
  cat "$WORK/bench.err" >&2
  exit 1
fi

# 3. --version must exit 0 and print version.
RC=0
HOME="$WORK/unused-profile" "$BIN" --version >"$WORK/ver.out" 2>"$WORK/ver.err" || RC=$?
if [ "$RC" -ne 0 ]; then
  echo "error: --version exited $RC, expected 0" >&2
  cat "$WORK/ver.err" >&2
  exit 1
fi
VER=$(cat "$WORK/ver.out" "$WORK/ver.err" | tr -d '\r\n')
case "$VER" in
  'Inkwell Files '*) ;;
  *)
    echo "error: --version output unexpected: '$VER'" >&2
    exit 1
    ;;
esac

# 4. --help must exit 0, list --system-title-bar, and never mention dev/debug flags.
RC=0
HOME="$WORK/unused-profile" "$BIN" --help >"$WORK/help.out" 2>"$WORK/help.err" || RC=$?
if [ "$RC" -ne 0 ]; then
  echo "error: --help exited $RC, expected 0" >&2
  cat "$WORK/help.err" >&2
  exit 1
fi
cat "$WORK/help.out" "$WORK/help.err" > "$WORK/help.all"
if ! grep -q -- '--system-title-bar' "$WORK/help.all"; then
  echo "error: --help output missing --system-title-bar:" >&2
  cat "$WORK/help.all" >&2
  exit 1
fi
if grep -qE -- '--theme|--mode|--screenshot|--bench|capture-only' "$WORK/help.all"; then
  echo "error: --help output leaked dev/debug flags:" >&2
  cat "$WORK/help.all" >&2
  exit 1
fi

# 5. --theme and --mode must exit 2 as unknown options in Release.
for flag in --theme --mode; do
  RC=0
  HOME="$WORK/unused-profile" "$BIN" "$flag" blue >"$WORK/flag.out" 2>"$WORK/flag.err" || RC=$?
  if [ "$RC" -ne 2 ]; then
    echo "error: $flag exited $RC, expected 2" >&2
    cat "$WORK/flag.err" >&2
    exit 1
  fi
  if ! grep -q "unknown option: $flag" "$WORK/flag.err"; then
    echo "error: $flag stderr missing unknown option message:" >&2
    cat "$WORK/flag.err" >&2
    exit 1
  fi
done

echo "Release hygiene PASSED: $BIN ($SIZE bytes, version: $VER)"
