#!/bin/bash
# test_lsp_data.sh — the language server's generated tables (tools/ide/lsp-server/data: the library's functions,
# ca45's instructions and directives, cc45's pragmas) are what the sources give now, and dist/data is the same
# copy: IDE Tooling's "LSP Server Data Up to Date" check, run before a push. A function added to a header with
# the tables not made again (#1282 turned main red) fails here. Needs Node.js (scripts/gen-data.mjs uses no npm
# packages); skipped, saying so, without it. Run after make and make lib (make test's own order).
cd "$(dirname "$0")/../.." || exit 1
L=tools/ide/lsp-server
FIX="run 'npm run gen-data' and 'npm run build' in $L (after make && make lib) and commit data/ and dist/data/"
if ! command -v node >/dev/null 2>&1; then
    echo "  SKIP: no node (Node.js 18+): the language server's tables not checked"
    exit 0
fi
OUT=build/test/lsp_data
rm -rf "$OUT"; mkdir -p "$OUT"
if ! GEN_DATA_OUT="$OUT" node $L/scripts/gen-data.mjs >"$OUT/gen.log" 2>&1; then
    echo "  FAIL: gen-data.mjs failed:"; sed 's/^/    /' "$OUT/gen.log"
    exit 1
fi
failed=0
for f in "$OUT"/*.json; do
    n=$(basename "$f")
    if ! cmp -s "$f" "$L/data/$n"; then
        echo "  FAIL: $L/data/$n is out of date: $FIX"
        diff -u "$L/data/$n" "$f" | grep '^[-+] *"name"' | head -10 | sed 's/^/    /'
        failed=1
    fi
done
if ! diff -rq "$L/data" "$L/dist/data" >/dev/null; then
    echo "  FAIL: $L/dist/data differs from data/: run 'npm run build' in $L and commit dist/data/"
    failed=1
fi
[ $failed = 0 ] && echo "language server tables: $(ls "$OUT"/*.json | wc -l) generated, the committed ones match"
exit $failed
