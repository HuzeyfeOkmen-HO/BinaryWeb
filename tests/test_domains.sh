#!/bin/sh
set -eu
REG="$BUILD/domain-test.bwreg"
PKG="$BUILD/domain-test.bwsite"
printf '# test registry\n' > "$REG"
"$BWCC" "$ROOT/examples/binary-web.bw" -o "$PKG" >/dev/null
"$BWRESOLVE" --register "$PKG" "$REG" >/dev/null
"$BWRESOLVE" --check "$REG" >/dev/null
"$BWRESOLVE" bw://bw.binaryweb.com/ "$REG" >/dev/null
"$BWRESOLVE" bw://binaryweb.local/ "$REG" >/dev/null
if "$BWRESOLVE" --register "$PKG" "$REG" >/dev/null 2>&1; then
  echo 'resolver accepted already-registered domains' >&2; exit 1
fi
cp "$REG" "$BUILD/domain-duplicate.bwreg"
printf 'bw.binaryweb.com | another-package.bwsite | UNSET\n' >> "$BUILD/domain-duplicate.bwreg"
if "$BWRESOLVE" --check "$BUILD/domain-duplicate.bwreg" >/dev/null 2>&1; then
  echo 'registry checker accepted a duplicate domain' >&2; exit 1
fi
if "$BWRESOLVE" bw://bw.binaryweb.com/ "$BUILD/domain-duplicate.bwreg" >/dev/null 2>&1; then
  echo 'resolver accepted an ambiguous domain' >&2; exit 1
fi
printf 'Domain uniqueness and multi-domain registration test passed\n'
