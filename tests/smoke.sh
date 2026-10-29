#!/bin/sh
# Copyright (C) 2026 Binary Web Compiler contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# This file is part of Binary Web Compiler (BWC) and is licensed under the
# GNU General Public License, version 3 or (at your option) any later version.

set -eu

BWC=${1:?path to bwc is required}
EXAMPLE=${2:?example source path is required}
WORK=${3:?test work directory is required}

rm -rf "$WORK"
mkdir -p "$WORK"
cp "$EXAMPLE" "$WORK/hello.bw"

"$BWC" --version | grep -q '^bwc 0\.2\.0 '
"$BWC" --help >/dev/null

# Direct source-to-native AOT build.
"$BWC" "$WORK/hello.bw" -o "$WORK/hello-native" >"$WORK/compile.stdout"
"$WORK/hello-native" >"$WORK/native.stdout"
grep -Fq '[BW OUTPUT] Binary Web üzerinden çalıştı.' "$WORK/native.stdout"

# Source-to-BWPkg, then validated BWIR-to-native execution.
"$BWC" --package "$WORK/hello.bw" -o "$WORK/hello.bwpkg" >"$WORK/package.stdout"
"$BWC" run "$WORK/hello.bwpkg" >"$WORK/run.stdout" 2>"$WORK/run.stderr"
grep -Fq '[BW OUTPUT] Binary Web üzerinden çalıştı.' "$WORK/run.stdout"
grep -Fq 'program finished successfully' "$WORK/run.stderr"

# Debug stays distinct from normal output and is retained after FinishBW.
cat > "$WORK/debug.bw" <<'BW'
InitBW();
Console.Print("normal");
FinishBW();
Console.Debug("diagnostic-after-finish");
BW
"$BWC" --debug "$WORK/debug.bw" -o "$WORK/debug-native" >/dev/null
"$WORK/debug-native" >"$WORK/debug.stdout" 2>"$WORK/debug.stderr"
grep -Fq '[BW OUTPUT] normal' "$WORK/debug.stdout"
grep -Fq '[BW DEBUG] diagnostic-after-finish' "$WORK/debug.stderr"

"$BWC" --package --debug "$WORK/debug.bw" -o "$WORK/debug.bwpkg" >/dev/null
"$BWC" run "$WORK/debug.bwpkg" >"$WORK/debug-package.stdout" 2>"$WORK/debug-package.stderr"
grep -Fq '[BW DEBUG] diagnostic-after-finish' "$WORK/debug-package.stderr"

# Corrupt data must be rejected via the package integrity check.
cp "$WORK/hello.bwpkg" "$WORK/corrupt.bwpkg"
printf '\377' | dd of="$WORK/corrupt.bwpkg" bs=1 seek=40 conv=notrunc status=none
if "$BWC" run "$WORK/corrupt.bwpkg" >"$WORK/corrupt.stdout" 2>"$WORK/corrupt.stderr"; then
    echo "corrupt package unexpectedly passed validation" >&2
    exit 1
fi

# Invalid source must fail without publishing a runnable output.
cat > "$WORK/invalid.bw" <<'BW'
InitBW();
Console.Unknown("nope");
FinishBW();
BW
if "$BWC" "$WORK/invalid.bw" -o "$WORK/invalid-output" >"$WORK/invalid.stdout" 2>"$WORK/invalid.stderr"; then
    echo "invalid source unexpectedly compiled" >&2
    exit 1
fi
test ! -e "$WORK/invalid-output"

# Unencrypted downloads are rejected before the network request by default.
if "$BWC" run http://127.0.0.1:1/not-used.bwpkg >"$WORK/http.stdout" 2>"$WORK/http.stderr"; then
    echo "plain HTTP unexpectedly passed without explicit opt-in" >&2
    exit 1
fi
grep -Fq 'plain HTTP is disabled' "$WORK/http.stderr"

echo "BWC smoke tests passed"
