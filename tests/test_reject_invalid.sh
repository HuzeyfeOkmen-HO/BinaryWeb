#!/bin/sh
set -eu
if "$BWCC" "$SRC" -o "$OUT" >/dev/null 2>&1; then
  echo "compiler accepted an unknown statement" >&2
  exit 1
fi
printf 'Unknown-statement rejection test passed\n'
