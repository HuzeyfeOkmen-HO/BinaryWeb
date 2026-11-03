#!/bin/sh
set -eu
"$BWCC" "$SRC" -o "$OUT"
test -s "$OUT"
magic=$(od -An -tx1 -N6 "$OUT" | tr -d ' \n')
test "$magic" = "425753495445"
size=$(wc -c < "$OUT")
test "$size" -gt 16
printf 'BW site package smoke test passed (%s bytes)\n' "$size"
