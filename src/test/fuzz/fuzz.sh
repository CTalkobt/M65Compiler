#!/bin/bash
# Fuzzing the readers of untrusted files (#1099): the .o45 reader, the .lib
# reader, the IR record (IRSerializer), ln45's link-time code generation from
# it, pack45's decoder, the overlay description, and objdump45 / nm45 as a
# whole (PRGs, binaries, --ir...).
# The targets are src/test/fuzz/targets/fuzz_*.cpp (libFuzzer's
# LLVMFuzzerTestOneInput).
#
#   fuzz.sh build            the targets in build/fuzz/<flavor>/: with clang's
#                            libFuzzer when clang++ has it (FUZZ_CXX), else with
#                            fuzz_main.cpp's blind mutator; ASan and UBSan both
#   fuzz.sh run [-t SECONDS] [TARGET...]
#                            each target for SECONDS (60) from a seed corpus of
#                            the toolchain's own output (build/fuzz/seeds/,
#                            made with bin/'s tools); what crashes is written to
#                            build/fuzz/crashes/<target>/
#   fuzz.sh replay           make test's step: each target (plain, or with
#                            make SANITIZE=1's flags) on the files of
#                            src/test-resources/fuzz/<target>/, inputs that once
#                            crashed it; fails on a crash
#
# Targets: o45 lib ir lto unpack overlay objdump45 nm45. A crash found becomes a
# regression file: copy it to src/test-resources/fuzz/<target>/ with a name
# saying what it was (the fix's issue).
set -u
cd "$(dirname "$0")/../../.." || exit 1
F=build/fuzz
ALL_TARGETS="o45 lib ir lto unpack overlay objdump45 nm45"
ARCHIVES="libcc45cg.a lib45-opt.a lib45-ir.a lib45-codegen.a libca45-int.a lib45-basic.a lib45-common.a"
LTO_OBJS="LtoRegen.o"
OD_OBJS="objdump45_html.o objdump45_tree.o objdump45_analysis.o"
CXX=${CXX:-g++}

# compile_targets CXX FLAGS LINKFLAGS OBJDIR LIBDIR OUTDIR DRIVER(0/1)
compile_targets() {
    local cxx=$1 flags=$2 lflags=$3 objdir=$4 libdir=$5 out=$6 driver=$7 t extra libs="" a
    mkdir -p "$out"
    for a in $ARCHIVES; do
        [ -f "$libdir/$a" ] || { echo "fuzz.sh: $libdir/$a missing (make all first)" >&2; return 1; }
        libs="$libs $libdir/$a"
    done
    local common="-std=c++17 -Iinclude -DGIT_HASH=\"fuzz\" -w $flags"
    if [ "$driver" = 1 ] && { [ ! -f "$out/fuzz_main.o" ] || [ src/test/fuzz/fuzz_main.cpp -nt "$out/fuzz_main.o" ]; }; then
        $cxx $common -c src/test/fuzz/fuzz_main.cpp -o "$out/fuzz_main.o" || return 1
    fi
    for t in $TARGETS; do
        extra=""
        [ "$t" = objdump45 ] && for a in $OD_OBJS; do
            [ -f "$objdir/$a" ] || { echo "fuzz.sh: $objdir/$a missing (make all first)" >&2; return 1; }
            extra="$extra $objdir/$a"
        done
        # (ln45's code generation: its archives again, as ln45 links them)
        [ "$t" = lto ] && { for a in $LTO_OBJS; do
            [ -f "$objdir/$a" ] || { echo "fuzz.sh: $objdir/$a missing (make all first)" >&2; return 1; }
            extra="$extra $objdir/$a"
        done; extra="$extra $libs"; }
        local src=src/test/fuzz/targets/fuzz_$t.cpp bin=$out/fuzz_$t
        if [ -f "$bin" ] && [ "$bin" -nt "$src" ] && [ "$bin" -nt src/test/fuzz/targets/fuzz_common.hpp ] &&
           [ "$bin" -nt "$libdir/lib45-common.a" ] && [ "$bin" -nt "$libdir/libcc45cg.a" ] &&
           { [ "$driver" = 0 ] || [ "$bin" -nt "$out/fuzz_main.o" ]; } &&
           { [ "$t" != objdump45 ] || [ "$bin" -nt src/main/objdump45_main.cpp ]; } &&
           { [ "$t" != nm45 ] || [ "$bin" -nt src/main/nm45_main.cpp ]; } &&
           { [ "$t" != lto ] || [ "$bin" -nt "$objdir/LtoRegen.o" ]; }; then
            continue
        fi
        echo "fuzz.sh: building $bin"
        $cxx $common -c "$src" -o "$out/fuzz_$t.o" || return 1
        # shellcheck disable=SC2086
        $cxx $common $lflags -o "$bin" "$out/fuzz_$t.o" $([ "$driver" = 1 ] && echo "$out/fuzz_main.o") $extra $libs || return 1
    done
}

# the fuzzing build: libFuzzer when FUZZ_CXX (clang++) has it, else the driver
FLAVOR="" FBIN=""
build() {
    local fcxx=${FUZZ_CXX:-clang++} san="-fsanitize=address,undefined -fno-omit-frame-pointer -g -O1"
    if echo 'extern "C" int LLVMFuzzerTestOneInput(const unsigned char*, unsigned long){return 0;}' |
       "$fcxx" -x c++ -fsanitize=fuzzer - -o /dev/null >/dev/null 2>&1; then
        FLAVOR=libfuzzer
    else
        FLAVOR=driver fcxx=$CXX
        echo "fuzz.sh: no libFuzzer ($fcxx: FUZZ_CXX=clang++ with it); the targets with fuzz_main.cpp's mutator"
    fi
    local o=$F/obj-$FLAVOR l=$F/lib-$FLAVOR aflags=$san
    [ "$FLAVOR" = libfuzzer ] && aflags="$san -fsanitize=fuzzer-no-link"
    # the toolchain's archives compiled for it (the Makefile's rules, another
    # compiler and directories)
    make --no-print-directory CXX="$fcxx" EXTRA_CXXFLAGS="$aflags" OBJ_DIR="$o" LIB_DIR="$l" \
        $(for a in $ARCHIVES; do echo "$l/$a"; done) $(for a in $OD_OBJS $LTO_OBJS; do echo "$o/$a"; done) >/dev/null || return 1
    FBIN=$F/$FLAVOR
    if [ "$FLAVOR" = libfuzzer ]; then
        compile_targets "$fcxx" "$aflags" "-fsanitize=fuzzer" "$o" "$l" "$FBIN" 0
    else
        compile_targets "$fcxx" "$san" "" "$o" "$l" "$FBIN" 1
    fi
}

# kind-prefixed copies for objdump45 / nm45 (the first byte chooses: see the target)
prefixed() {   # dir index file
    { printf "\\x$(printf %02x "$2")"; cat "$3"; } > "$1/$2_$(basename "$3")"
}

seeds() {
    local s=$F/seeds w=$F/seeds/work
    [ -f "$s/.done" ] && [ -d "$s/lto" ] && return 0
    rm -rf "${s:?}"; mkdir -p "$w"
    for t in $ALL_TARGETS; do mkdir -p "$s/$t"; done
    local cc="bin/cc45 -O2" n=0 f
    for f in test_csmith_found_xemu test_selfcall_loop_xemu test_iropt_xemu; do
        $cc -c "src/test-resources/$f.c" -o "$w/${f}_zp.o45" >/dev/null 2>&1
        $cc -fno-zpcall -c "src/test-resources/$f.c" -o "$w/${f}_stack.o45" >/dev/null 2>&1
        $cc -fno-lto -c "src/test-resources/$f.c" -o "$w/${f}_nolto.o45" >/dev/null 2>&1
        $cc "src/test-resources/$f.c" -o "$w/$f.prg" >/dev/null 2>&1
    done
    cp lib/build/crt0*.o45 "$w/" 2>/dev/null
    bin/ar45 c "$w/small.lib" "$w"/test_selfcall_loop_xemu_*.o45 lib/build/crt0.o45 >/dev/null 2>&1
    for f in main ovl_a ovl_b; do $cc -c "src/test-resources/overlay/$f.c" -o "$w/ovl_$f.o45" >/dev/null 2>&1; done
    bin/ln45 -basic -o "$w/ovl.prg" "$w/ovl_main.o45" "$w/ovl_ovl_a.o45" "$w/ovl_ovl_b.o45" lib/build/c45.lib >/dev/null 2>&1
    bin/ln45 -basic --pack-overlays -o "$w/ovlp.prg" "$w/ovl_main.o45" "$w/ovl_ovl_a.o45" "$w/ovl_ovl_b.o45" \
        lib/build/c45.lib >/dev/null 2>&1
    bin/pack45 "$w/test_iropt_xemu_zp.o45" "$w/packed.p45" >/dev/null 2>&1 && tail -c +3 "$w/packed.p45" > "$w/packed.raw"
    head -c 2048 "$w/test_iropt_xemu.prg" | tail -c +3 > "$w/code.bin"

    cp "$w"/*.o45 "$s/o45/"
    cp "$w/small.lib" "$s/lib/"
    cp "$w"/*.ovd "$s/overlay/" 2>/dev/null
    cp "$w"/packed.raw "$s/unpack/" 2>/dev/null; cp "$w"/ovlp.ov1 "$s/unpack/" 2>/dev/null
    $F/seed_ir "$s/ir" "$w"/*.o45 >/dev/null
    cp "$s"/ir/* "$s/lto/"
    # objdump45: .o45 -a, --ir, --json; .lib -a; .prg -a, --source, -bas; .ovd -a; .bin -d; .o45 -d --cycles
    for f in "$w"/test_*_zp.o45 "$w"/test_*_stack.o45; do
        for i in 0 1 2 9; do prefixed "$s/objdump45" $i "$f"; done
    done
    prefixed "$s/objdump45" 3 "$w/small.lib"
    for f in "$w"/test_*.prg "$w/ovl.prg"; do for i in 4 5 6; do prefixed "$s/objdump45" $i "$f"; done; done
    for f in "$w"/*.ovd; do prefixed "$s/objdump45" 7 "$f"; done
    prefixed "$s/objdump45" 8 "$w/code.bin"
    # nm45: .o45 -a -x -S, --ir; .lib -a; .ovd -a
    for f in "$w"/test_*_zp.o45 "$w"/test_*_stack.o45; do prefixed "$s/nm45" 0 "$f"; prefixed "$s/nm45" 1 "$f"; done
    prefixed "$s/nm45" 2 "$w/small.lib"
    for f in "$w"/*.ovd; do prefixed "$s/nm45" 3 "$f"; done
    for t in $ALL_TARGETS; do n=$(find "$s/$t" -type f | wc -l); echo "fuzz.sh: seeds for $t: $n"; done
    touch "$s/.done"
}

mode=${1:-}; [ $# -gt 0 ] && shift
TARGETS=$ALL_TARGETS
case $mode in
build)
    build ;;
run)
    secs=60
    if [ "${1:-}" = -t ]; then secs=$2; shift 2; fi
    [ $# -gt 0 ] && TARGETS=$*
    build || exit 1
    # the IR seed extractor, with the build's archives
    if [ ! -x "$F/seed_ir" ] || [ src/test/fuzz/fuzz_seed_ir.cpp -nt "$F/seed_ir" ]; then
        $CXX -std=c++17 -Iinclude -w src/test/fuzz/fuzz_seed_ir.cpp lib45/lib45-common.a -o "$F/seed_ir" || exit 1
    fi
    seeds
    status=0
    for t in $TARGETS; do
        c=$F/crashes/$t; mkdir -p "$c" "$F/corpus/$t"
        before=$(find "$c" -type f | wc -l)
        echo "fuzz.sh: $t for $secs s ($FLAVOR)"
        if [ "$FLAVOR" = libfuzzer ]; then
            ASAN_OPTIONS=detect_leaks=0:allocator_may_return_null=1 "$FBIN/fuzz_$t" -max_total_time="$secs" \
                -timeout=10 -rss_limit_mb=2048 -artifact_prefix="$c/" -print_final_stats=1 \
                "$F/corpus/$t" "$F/seeds/$t" > "$F/$t.log" 2>&1
        else
            "$FBIN/fuzz_$t" -seconds="$secs" -out="$c" "$F/seeds/$t" > "$F/$t.log" 2>&1
        fi
        after=$(find "$c" -type f | wc -l)
        if [ "$after" -gt "$before" ]; then
            echo "fuzz.sh: $t: $((after - before)) new in $c (log $F/$t.log)"; status=1
        else
            echo "fuzz.sh: $t: nothing found ($(grep -aE 'fuzz: [0-9]+ runs|stat::number_of_executed_units' "$F/$t.log" | tail -1))"
        fi
    done
    exit $status ;;
replay)
    if [ -n "${SANITIZE_FLAGS:-}" ]; then
        out=$F/replay-san; objdir=obj-san; libdir=lib45-san; flags=$SANITIZE_FLAGS
    else
        out=$F/replay; objdir=obj; libdir=lib45; flags="-O1"
    fi
    any=0
    for t in $TARGETS; do [ -n "$(ls -A "src/test-resources/fuzz/$t" 2>/dev/null)" ] && any=1; done
    [ $any = 1 ] || { echo "fuzz.sh: no regression files"; exit 0; }
    compile_targets "$CXX" "$flags" "" "$objdir" "$libdir" "$out" 1 || exit 1
    fail=0
    for t in $TARGETS; do
        d=src/test-resources/fuzz/$t
        [ -n "$(ls -A "$d" 2>/dev/null)" ] || continue
        mkdir -p "$out/crashes"
        if "$out/fuzz_$t" -out="$out/crashes" "$d" > "$out/$t.log" 2>&1; then
            echo "PASS: fuzz regression files: $t ($(find "$d" -type f | wc -l))"
        else
            echo "FAIL: fuzz regression files: $t: $(grep -a 'fuzz:\|ERROR' "$out/$t.log" | head -2 | tr '\n' ' ')"
            fail=1
        fi
    done
    exit $fail ;;
*)
    sed -n '2,/^set -u/p' "$0" | sed '$d; s/^# \{0,1\}//'; exit 2 ;;
esac
