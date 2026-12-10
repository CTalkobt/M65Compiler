#!/usr/bin/env bash
# test_reproducible.sh — the same inputs give the same bytes (#1100). Link-time
# code generation decides at link time (the base-page plan, inlining across
# objects, frames for call cycles, -Os size trials): a pass that iterates an
# unordered container, or reads the time, the locale or a temporary file's
# name, would make two links of the same objects differ.
#   - multi-file programs (each of the lto_* tests' and an overlay program,
#     both conventions where they build in both), compiled twice and linked
#     twice: the objects, the PRG, the map, the overlay files and the
#     --lto-report (less its time lines) the same. The second time in another
#     directory, with another TZ, locale and TMPDIR, and the link's code
#     generated one object after another instead of in 4 worker processes
#   - the library (lib/Makefile) built twice into directories of its own,
#     with -j1 and with a job per core (the second with the environment
#     changed too): every library and object the same
cd "$(dirname "$0")/../.." || exit 1
ROOT=$PWD
BIN=$ROOT/bin
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
passed=0
failed=0
ok() { echo "SUCCESS: $1"; passed=$((passed + 1)); }
bad() { echo "FAIL: $1"; failed=$((failed + 1)); }

# the environment of the second run: another time zone, locale and temporary
# directory (a locale that exists here, else one that does not: both must
# give the same output)
LOC=$(locale -a 2>/dev/null | grep -m1 -i '^de_DE\.utf-\?8$\|^fr_FR\.utf-\?8$\|^C\.utf-\?8$')
mkdir -p "$TMP/tmp1" "$TMP/tmp2"
# (#1110: the first run's link generates the objects in 4 worker processes,
# the second's one after another: the same bytes)
first()  { env TZ=UTC LC_ALL=C TMPDIR="$TMP/tmp1" CC45_LTO_JOBS=4 "$@"; }
second() { env CC45_LTO_JOBS=1 TZ=Pacific/Kiritimati LC_ALL="${LOC:-de_DE.UTF-8}" LANG="${LOC:-de_DE.UTF-8}" TMPDIR="$TMP/tmp2" "$@"; }

# compare FILE1 FILE2 WHAT: the same bytes (both missing: the same too)
same() {
    if [ ! -e "$1" ] && [ ! -e "$2" ]; then return 0; fi
    cmp -s "$1" "$2" || { echo "  $3 differs: $1 $2"; return 1; }
}

# --- multi-file programs, compiled and linked twice --------------------------
# name|sources (under src/test-resources)|cc45 options|library|ln45 options
PROGRAMS=(
    "cycle|lto_cycle/a.c lto_cycle/b.c||c45.lib|"
    "cycle_stack|lto_cycle/a.c lto_cycle/b.c|-fno-zpcall|c45_stack.lib|"
    "inline|lto_inline/main.c lto_inline/lib.c||c45.lib|"
    "inline_os|lto_inline_os/main.c lto_inline_os/lib.c|-Os|c45.lib|"
    "isr|lto_isr/a.c lto_isr/b.c||c45.lib|"
    "isr_stack|lto_isr/a.c lto_isr/b.c|-fno-zpcall|c45_stack.lib|"
    "overlay|overlay/main.c overlay/ovl_a.c overlay/ovl_b.c||c45.lib|"
    "overlay_map|overlay/main.c overlay/ovl_a.c overlay/ovl_b.c||c45.lib|--overlay-map"
)
build() {   # run (1, 2), name, sources, options, library, ln45 options: objects and a link in $TMP/<name>.<run>
    local run=$1 name=$2 srcs=$3 opts=$4 lib=$5 lopts=$6 d="$TMP/$2.$1" objs=() s
    mkdir -p "$d"
    # (the second run from another directory, the sources by absolute paths)
    local wrap=first; [ "$run" = 2 ] && wrap=second
    for s in $srcs; do
        local o; o="$d/$(basename "$s" .c).o45"
        (cd "$d" && $wrap "$BIN/cc45" -O2 $opts -c "$ROOT/src/test-resources/$s" -o "$o") >/dev/null 2>&1 || return 1
        objs+=("$o")
    done
    (cd "$d" && $wrap "$BIN/ln45" -basic $lopts --lto-report="$d/lto.rep" -M "$d/p.map" -o "$d/p.prg" \
        "${objs[@]}" "$ROOT/lib/build/$lib") >/dev/null 2>&1 || return 1
    # (the report's last line, the time, changes from link to link; the
    # report and the map name the objects by path: the directories differ)
    grep -v '^time: ' "$d/lto.rep" | sed "s|$d/||g" > "$d/lto.rep.notime"
    sed "s|$d/||g" "$d/p.map" > "$d/p.map.rel"
}
for p in "${PROGRAMS[@]}"; do
    IFS='|' read -r name srcs opts lib lopts <<< "$p"
    if ! build 1 "$name" "$srcs" "$opts" "$lib" "$lopts" || ! build 2 "$name" "$srcs" "$opts" "$lib" "$lopts"; then
        bad "$name: does not build"
        continue
    fi
    a="$TMP/$name.1" b="$TMP/$name.2" good=1
    for s in $srcs; do
        o=$(basename "$s" .c).o45
        same "$a/$o" "$b/$o" "the object $o" || good=0
    done
    same "$a/p.prg" "$b/p.prg" "the program" || good=0
    same "$a/p.map.rel" "$b/p.map.rel" "the map" || good=0
    same "$a/lto.rep.notime" "$b/lto.rep.notime" "the --lto-report" || good=0
    for ov in "$a"/p.ov[0-9]; do
        [ -e "$ov" ] || continue
        same "$ov" "$b/$(basename "$ov")" "the overlay file $(basename "$ov")" || good=0
    done
    same "$a/p.ovd" "$b/p.ovd" "the overlay description" || good=0
    grep -q '^# work: [1-9]' "$a/lto.rep" || { echo "  no object regenerated (no LTO?)"; good=0; }
    [ $good = 1 ] && ok "$name: compiled and linked twice, the same bytes" || bad "$name: compiled and linked twice, different bytes"
done

# --- the library, -j1 and a job per core --------------------------------------
# (into directories of its own: the live lib/build is the other steps'; the
# outer make's flags left out, -j and -s among them)
J=$(nproc 2>/dev/null || echo 4)
if first env -u MAKEFLAGS -u MFLAGS -u MAKELEVEL make -C lib BUILD="$TMP/lib1" -j1 >"$TMP/lib1.log" 2>&1 &&
   second env -u MAKEFLAGS -u MFLAGS -u MAKELEVEL make -C lib BUILD="$TMP/lib2" -j"$J" >"$TMP/lib2.log" 2>&1; then
    good=1 n=0
    for f in "$TMP/lib1"/*.lib "$TMP/lib1"/*.o45; do
        n=$((n + 1))
        same "$f" "$TMP/lib2/$(basename "$f")" "$(basename "$f")" || good=0
    done
    [ $n -gt 100 ] || { echo "  only $n files built"; good=0; }
    [ $good = 1 ] && ok "the library built with -j1 and -j$J: $n files, the same bytes" ||
        bad "the library built with -j1 and -j$J: different bytes"
else
    bad "the library does not build into a directory of its own"
    tail -5 "$TMP/lib1.log" "$TMP/lib2.log"
fi

echo ""
echo "Reproducible builds: $passed passed, $failed failed"
[ $failed -eq 0 ]
