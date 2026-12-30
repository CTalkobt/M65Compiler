#!/usr/bin/env bash
# bench_lto.sh — what link-time code generation does to program size (#1096;
# `make bench-lto`). #1086 was LTO making a program larger (a function
# inlined across files into 17 call sites at -Os): this builds programs at
# -Os and -O2, each with and without LTO, and compares their sizes.
#
#   - every example (examples/, the submodule), built by its own Makefile in a
#     copy of the tree whose bin/ are wrappers putting the level after the
#     Makefile's own flags (the last -O wins), and -fno-lto / ln45 --no-lto
#     for the builds without LTO (the library's members linked as compiled)
#   - the xemu test programs (src/test-resources/*_xemu.c), both conventions,
#     a one-step cc45 build each
#   - external programs whose Makefile takes M65=<toolchain tree>: each entry
#     of BENCH_LTO_EXTERNAL, DIR:TARGET (built in a copy of DIR; default
#     ../astrocrash:m65 when there is one beside this tree)
#
# A program's size is its PRG and overlay files (.ov1, .ov2, ...) together.
# A program that does not build in all four ways is left out (and counted).
#
#   - at -Os, a program LTO makes larger: a failure (exit 1)
#   - at -O2, growth over BENCH_LTO_O2_THRESHOLD bytes (default 64): reported
#
# Prints the totals and the five largest changes either way at each level;
# the per-program table is build/bench-lto/sizes.tsv (BENCH_LTO_OUT).
#   --quick      the examples and every fourth test program (one convention)
#   --no-tests / --no-examples / --no-external   leave a group out
cd "$(dirname "$0")/../.." || exit 1
ROOT=$(pwd)
OUT=${BENCH_LTO_OUT:-build/bench-lto}
THRESH=${BENCH_LTO_O2_THRESHOLD:-64}
JOBS=${TEST_JOBS:-$(nproc)}
quick=0 tests=1 examples=1 external=1
for a in "$@"; do
    case $a in
        --quick) quick=1 ;;
        --no-tests) tests=0 ;;
        --no-examples) examples=0 ;;
        --no-external) external=0 ;;
        *) echo "bench_lto.sh: unknown option $a" >&2; exit 2 ;;
    esac
done
[ -x bin/cc45 ] && [ -f lib/build/c45.lib ] || { echo "bench_lto.sh: build the tools and the library first (make all)" >&2; exit 2; }
if [ -z "${BENCH_LTO_EXTERNAL+x}" ]; then
    BENCH_LTO_EXTERNAL=""
    [ -f ../astrocrash/Makefile ] && BENCH_LTO_EXTERNAL="../astrocrash:m65"
fi

mkdir -p "$OUT"
OUT=$(cd "$OUT" && pwd)
W=$(mktemp -d)
trap 'rm -rf "$W"' EXIT
CONFIGS="Os_nolto Os_lto O2_nolto O2_lto"

# --- a toolchain tree per configuration: wrappers for cc45 and ln45 --------
for c in $CONFIGS; do
    t=$W/$c
    mkdir -p "$t/bin"
    ln -s "$ROOT/lib" "$t/lib"
    for tool in "$ROOT"/bin/*; do
        n=$(basename "$tool")
        [ -f "$tool" ] && [ -x "$tool" ] && ln -s "$tool" "$t/bin/$n"
    done
    lvl=${c%%_*}
    flags="-$lvl"
    lnflags=""
    [ "${c#*_}" = nolto ] && { flags="$flags -fno-lto"; lnflags="--no-lto"; }
    rm -f "$t/bin/cc45" "$t/bin/ln45"
    printf '#!/bin/sh\nexec "%s/bin/cc45" "$@" %s\n' "$ROOT" "$flags" > "$t/bin/cc45"
    printf '#!/bin/sh\nexec "%s/bin/ln45" %s "$@"\n' "$ROOT" "$lnflags" > "$t/bin/ln45"
    chmod +x "$t/bin/cc45" "$t/bin/ln45"
done

# a program's size: its PRG and overlay files (the PRG's name without .prg,
# then .ov1, .ov2...)
progsize() {
    local p=$1 s=0 f
    [ -f "$p" ] || { echo -; return; }
    for f in "$p" "${p%.prg}".ov[0-9]*; do
        [ -f "$f" ] && s=$((s + $(stat -c %s "$f")))
    done
    echo $s
}
export -f progsize

# a copy of a source tree: its tracked files (git), so no build output
# of another build is taken (make would not build it again); else all of it
copytree() {   # from, to
    mkdir -p "$2"
    if git -C "$1" rev-parse --is-inside-work-tree >/dev/null 2>&1; then
        (cd "$1" && git ls-files -z | tar --null -T - -cf -) | tar -C "$2" -xf -
    else
        cp -r "$1/." "$2"
    fi
}

# results: lines "config<TAB>program<TAB>size" in $W/results.txt
: > "$W/results.txt"

# --- the examples -------------------------------------------------------------
ex_one() {   # config, example directory (examples/c/NAME, examples/mega65/c/NAME)
    local c=$1 d=$2 t=$W/$1 before after f
    local rel=${d#examples/}
    ( cd "$t/examples/$rel" &&
      find . -type f | sort > "$W/ex.$c.${rel//\//_}.before" &&
      make >/dev/null 2>&1 ) || { echo -e "$c\texample:$rel\tFAIL"; return; }
    ( cd "$t/examples/$rel" && find . -type f \( -name '*.prg' \) | sort ) |
        comm -13 "$W/ex.$c.${rel//\//_}.before" - |
        while read -r f; do
            echo -e "$c\texample:$rel/${f#./}\t$(progsize "$t/examples/$rel/$f")"
        done
}
export -f ex_one
export W
if [ $examples = 1 ]; then
    if [ -f examples/tools.mk ]; then
        echo "bench-lto: the examples..."
        for c in $CONFIGS; do
            copytree examples "$W/$c/examples"
        done
        for c in $CONFIGS; do
            # (the MEGA65's builds: the portable c/ and mega65/'s C and BASIC)
            for m in examples/c/*/Makefile examples/mega65/c/*/Makefile examples/mega65/basic/*/Makefile; do
                echo "$c $(dirname "$m")"
            done
        done | xargs -P "$JOBS" -L1 bash -c 'ex_one "$0" "$1"' >> "$W/results.txt"
    else
        echo "bench-lto: examples/ is empty (the submodule: git submodule update --init examples): left out"
    fi
fi

# --- the xemu test programs ---------------------------------------------------
test_one() {   # config, source, convention
    local c=$1 src=$2 conv=$3 fl=""
    local b; b=$(basename "$src" .c)
    [ "$conv" = stack ] && fl="-fno-zpcall"
    mkdir -p "$W/t/$c.$conv"
    if "$W/$c/bin/cc45" $fl "$src" -o "$W/t/$c.$conv/$b.prg" >/dev/null 2>&1; then
        echo -e "$c\ttest:$b.$conv\t$(progsize "$W/t/$c.$conv/$b.prg")"
    else
        echo -e "$c\ttest:$b.$conv\tFAIL"
    fi
    rm -f "$W/t/$c.$conv/$b".*
}
export -f test_one
if [ $tests = 1 ]; then
    echo "bench-lto: the xemu test programs..."
    convs="zp stack"
    [ $quick = 1 ] && convs=zp
    ls src/test-resources/*_xemu.c | awk -v q=$quick '!q || NR % 4 == 0' | while read -r f; do
        for conv in $convs; do for c in $CONFIGS; do echo "$c $f $conv"; done; done
    done | xargs -P "$JOBS" -L1 bash -c 'test_one "$0" "$1" "$2"' >> "$W/results.txt"
fi

# --- external programs -----------------------------------------------------------
if [ $external = 1 ] && [ $quick = 0 ]; then
    for e in $BENCH_LTO_EXTERNAL; do
        dir=${e%%:*} target=${e#*:}
        [ "$target" = "$e" ] && target=""
        if [ ! -f "$dir/Makefile" ]; then echo "bench-lto: $dir: no Makefile, left out"; continue; fi
        name=$(basename "$dir")
        echo "bench-lto: $name ($dir, make $target)..."
        for c in $CONFIGS; do
            (
                copytree "$dir" "$W/$c/ext.$name"
                cd "$W/$c/ext.$name" || exit
                find . -type f | sort > ../ext.$name.before
                if make M65="$W/$c" $target >../ext.$name.log 2>&1; then
                    find . -type f -name '*.prg' | sort | comm -13 ../ext.$name.before - |
                        while read -r f; do echo -e "$c\t$name:${f#./}\t$(progsize "$f")"; done
                else
                    echo -e "$c\t$name\tFAIL"
                fi
            ) &
        done
        wait
    done >> "$W/results.txt"
fi

# --- the table, the totals, the changes -------------------------------------------
python3 - "$W/results.txt" "$OUT" "$THRESH" <<'EOF'
import sys, collections
res, out, thresh = sys.argv[1], sys.argv[2], int(sys.argv[3])
cfgs = ["Os_nolto", "Os_lto", "O2_nolto", "O2_lto"]
sizes = collections.defaultdict(dict)
for line in open(res):
    parts = line.rstrip("\n").split("\t")
    if len(parts) != 3: continue
    c, prog, size = parts
    sizes[prog][c] = size
complete, failed = {}, []
for prog, d in sorted(sizes.items()):
    if all(d.get(c, "FAIL") not in ("FAIL", "-") for c in cfgs):
        complete[prog] = {c: int(d[c]) for c in cfgs}
    else:
        failed.append(prog)
with open(out + "/sizes.tsv", "w") as f:
    f.write("program\tOs_nolto\tOs_lto\tOs_delta\tO2_nolto\tO2_lto\tO2_delta\n")
    for prog, d in complete.items():
        f.write(f"{prog}\t{d['Os_nolto']}\t{d['Os_lto']}\t{d['Os_lto']-d['Os_nolto']}\t"
                f"{d['O2_nolto']}\t{d['O2_lto']}\t{d['O2_lto']-d['O2_nolto']}\n")
    for prog in failed:
        f.write(f"{prog}\t" + "\t".join(sizes[prog].get(c, "-") for c in cfgs[:2]) + "\t-\t"
                + "\t".join(sizes[prog].get(c, "-") for c in cfgs[2:]) + "\t-\n")
groups = collections.Counter(p.split(":")[0] for p in complete)
print(f"bench-lto: {len(complete)} programs (" + ", ".join(f"{n} {g}" for g, n in sorted(groups.items()))
      + f"); {len(failed)} not built in all four ways")
status = 0
for lvl in ("Os", "O2"):
    a = sum(d[lvl + "_nolto"] for d in complete.values())
    b = sum(d[lvl + "_lto"] for d in complete.values())
    deltas = sorted(((d[lvl + "_lto"] - d[lvl + "_nolto"], p) for p, d in complete.items()))
    smaller = sum(1 for x, _ in deltas if x < 0)
    larger = [(x, p) for x, p in deltas if x > 0]
    pct = (b - a) * 100.0 / a if a else 0
    print(f"\n-{lvl}: without LTO {a} bytes, with LTO {b} bytes: {b - a:+d} ({pct:+.2f}%); "
          f"{smaller} smaller, {len(larger)} larger, {len(deltas) - smaller - len(larger)} the same")
    print("  largest savings:")
    for x, p in deltas[:5]:
        if x < 0: print(f"    {x:+7d}  {p}")
    print("  largest growth:")
    for x, p in reversed(deltas[-5:]):
        if x > 0: print(f"    {x:+7d}  {p}")
    if lvl == "Os" and larger:
        status = 1
        print(f"FAIL: -Os: LTO makes {len(larger)} program(s) larger:")
        for x, p in reversed(larger):
            print(f"    {x:+7d}  {p}")
    if lvl == "O2":
        over = [(x, p) for x, p in larger if x > thresh]
        if over:
            print(f"  -O2: {len(over)} program(s) grow by more than {thresh} bytes with LTO:")
            for x, p in reversed(over):
                print(f"    {x:+7d}  {p}")
print(f"\nper-program table: {out}/sizes.tsv")
print("bench-lto: " + ("FAIL" if status else "PASS"))
sys.exit(status)
EOF
