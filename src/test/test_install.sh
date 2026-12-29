#!/bin/bash
# An installed toolchain finds its headers and libraries: `make install` into
# a temporary prefix, then the installed cc45 builds a program that includes
# system headers (PREFIX/include/cc45) and links the standard library of each
# calling convention (PREFIX/lib/cc45), with CC45_INCLUDE and CC45_LIB unset.

ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
WORK="$ROOT/build/tmp/test_install"
PREFIX="$WORK/prefix"

passed=0
failed=0
pass() { echo "  PASS: $1"; passed=$((passed + 1)); }
fail() { echo "  FAIL: $1"; failed=$((failed + 1)); }

unset CC45_INCLUDE CC45_LIB
rm -rf "$WORK"
mkdir -p "$WORK/src"

echo "--- Test: installed toolchain (make install PREFIX=build/tmp/test_install/prefix) ---"

if make -C "$ROOT" --no-print-directory install PREFIX="$PREFIX" >"$WORK/install.log" 2>&1; then
    pass "make install"
else
    fail "make install (see $WORK/install.log)"
    echo "Install tests: $passed passed, $failed failed"
    exit 1
fi

for f in bin/cc45 bin/cp45 bin/ln45 bin/ca45 include/cc45/stdio.h include/cc45/sys/types.h \
         lib/cc45/c45.lib lib/cc45/c45_stack.lib lib/cc45/crt0.o45 lib/cc45/crt0_zp.o45 \
         lib/cc45/symbols/c64.sym lib/cc45/symbols/mega65.sym share/cc45/lsp-server/server.js \
         share/cc45/lsp-server/data/opcodes.json share/doc/m65compiler/LICENSE \
         share/doc/m65compiler/COPYING.RUNTIME lib/cc45/fonts/futural.vfn lib/cc45/fonts/COPYING; do
    if [ -e "$PREFIX/$f" ]; then pass "installed $f"; else fail "missing $f"; fi
done
# the runtime library exception (#1213): the installed headers say they are under it
if head -1 "$PREFIX/include/cc45/stdio.h" | grep -q 'SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception'; then
    pass "installed headers carry the runtime library exception's SPDX line"
else
    fail "include/cc45/stdio.h has no SPDX line for the runtime library exception"
fi

cat > "$WORK/src/hello.c" <<'EOF'
#include <stdio.h>
#include <string.h>
#include <sys/types.h>
int main(void) {
    char buf[16];
    strcpy(buf, "hello");
    printf("%s %d\n", buf, (int)strlen(buf));
    return 0;
}
EOF

# Build from a directory with no lib/ or include/ next to it, so only the
# installed tree can supply the headers and libraries
cd "$WORK/src" || exit 1

# build <name> <flags...>: the installed cc45 builds hello.c into <name>.prg
build() {
    local name=$1; shift
    "$PREFIX/bin/cc45" -O2 "$@" hello.c -o "$name.prg" >"$name.log" 2>&1 && [ -s "$name.prg" ]
}

if "$PREFIX/bin/cp45" -O2 hello.c -o hello.i >cp45.log 2>&1 && grep -q 'printf' hello.i; then
    pass "cp45 finds <stdio.h>"
else
    fail "cp45 finds <stdio.h> (see $WORK/src/cp45.log)"
fi

# font45 path (#1289): an installed font45 finds the installed fonts
if [ "$("$PREFIX/bin/font45" path futural 2>&1)" = "$(cd "$PREFIX/lib/cc45/fonts" && pwd -P)/futural.vfn" ]; then
    pass "font45 path futural: the installed lib/cc45/fonts"
else
    fail "font45 path futural: $("$PREFIX/bin/font45" path futural 2>&1)"
fi

if build zp; then pass "cc45 -O2 hello.c (ZP)"; else fail "cc45 -O2 hello.c (ZP): $(head -3 zp.log)"; fi
if build stack -fno-zpcall; then pass "cc45 -O2 -fno-zpcall hello.c"; else fail "cc45 -O2 -fno-zpcall hello.c: $(head -3 stack.log)"; fi

# The installed ln45 finds a library by name in PREFIX/lib/cc45
if "$PREFIX/bin/cc45" -O2 -c hello.c -o hello.o45 >c.log 2>&1 \
   && "$PREFIX/bin/ln45" -basic -m -o ln.prg hello.o45 -l c45.lib >ln.map 2>&1 \
   && grep -q '_printf' ln.map && grep -q '_main' ln.map; then
    pass "ln45 -l c45.lib (map has _main and _printf)"
else
    fail "ln45 -l c45.lib (see $WORK/src/ln.map)"
fi

# Each convention picks its own library: with c45.lib gone only the stack
# build links, with c45_stack.lib gone only the ZP build
mv "$PREFIX/lib/cc45/c45.lib" "$WORK/c45.lib"
if build stack2 -fno-zpcall; then pass "-fno-zpcall links c45_stack.lib"; else fail "-fno-zpcall without c45.lib: $(head -3 stack2.log)"; fi
if build zp2; then fail "ZP build linked without c45.lib"; else pass "ZP build needs c45.lib"; fi
mv "$WORK/c45.lib" "$PREFIX/lib/cc45/c45.lib"
mv "$PREFIX/lib/cc45/c45_stack.lib" "$WORK/c45_stack.lib"
if build zp3; then pass "ZP build links c45.lib"; else fail "ZP build without c45_stack.lib: $(head -3 zp3.log)"; fi
if build stack3 -fno-zpcall; then fail "-fno-zpcall linked without c45_stack.lib"; else pass "-fno-zpcall needs c45_stack.lib"; fi
mv "$WORK/c45_stack.lib" "$PREFIX/lib/cc45/c45_stack.lib"

# The installed objdump45 finds its symbol sets (lib/cc45/symbols, #144)
printf '\x00\x20\x20\xd2\xff\x60' > sym.prg
if "$PREFIX/bin/objdump45" -d sym.prg 2>&1 | grep -q "jsr	CHROUT"; then
    pass "the installed objdump45 names jsr CHROUT"
else
    fail "installed objdump45 -S: $("$PREFIX/bin/objdump45" -d sym.prg 2>&1 | tail -2)"
fi

# libca45.a needs GNU objcopy on ELF (#502): not built or installed on macOS
if [ ! -f "$PREFIX/lib/libca45.a" ] && [ "$(uname -s)" = Darwin ]; then
    echo "  (skipped: libca45.a, not built on macOS)"
else
# libca45 (#117): a C++ program built against only the installed header and
# archive (-I PREFIX/include, PREFIX/lib/libca45.a) assembles a 45GS02 line
cat > ca45lib.cpp <<'EOF'
#include <ca45/ca45.hpp>
#include <cstdio>
int main() {
    unsigned char b[8];
    int n = ca45::assembleLine("LDA [$6C],Z", b, sizeof b, 0x2000);
    std::printf("%d %02X %02X %02X\n", n, b[0], b[1], b[2]);
    return n == 3 && b[0] == 0xEA && b[1] == 0xB2 && b[2] == 0x6C ? 0 : 1;
}
EOF
if ${CXX:-g++} ${SANITIZE_FLAGS:-} -std=c++17 -I"$PREFIX/include" ca45lib.cpp "$PREFIX/lib/libca45.a" -o ca45lib >ca45lib.log 2>&1 \
   && ./ca45lib >>ca45lib.log 2>&1; then
    pass "a program linked with the installed libca45.a"
else
    fail "libca45: $(tail -3 ca45lib.log)"
fi

# ...and into a shared object (mmsim's 45GS02 plugin is one): the archive is
# position-independent
cat > ca45so.cpp <<'EOF'
#include <ca45/ca45.hpp>
extern "C" int ca45so_map(unsigned char* b, int n) { return ca45::assembleLine("map", b, n, 0x2000); }
EOF
if ${CXX:-g++} ${SANITIZE_FLAGS:-} -std=c++17 -fPIC -shared -I"$PREFIX/include" ca45so.cpp "$PREFIX/lib/libca45.a" -o ca45so.so >ca45so.log 2>&1; then
    pass "a shared object linked with the installed libca45.a"
else
    fail "libca45 in a shared object: $(grep -m2 -i 'error\|fPIC' ca45so.log)"
fi

# Only the ca45:: names are global: a program with classes of the names ca45
# uses inside (MachineState, Logger, as mmsim's MCP server has) links, and
# ca45 keeps its own (with them merged, ca45's optimizer ran the program's
# ~MachineState and crashed)
cat > ca45names.cpp <<'EOF'
#include <ca45/ca45.hpp>
#include <cstdio>
#include <cstdlib>
struct MachineState { int pc; ~MachineState(); };
MachineState::~MachineState() { std::puts("the program's ~MachineState ran"); std::abort(); }
struct Logger { static void init(); };
void Logger::init() { std::abort(); }
int main() {
    unsigned char b[8];
    // -O2 runs the optimizer (its MachineState)
    ca45::AssembleOptions o;
    o.origin = 0x2000;
    o.optimizationLevel = 2;
    ca45::AssembleResult r = ca45::assemble("  lda #1\n  sta $d020\n  lda #1\n  rts\n", o);
    int n = ca45::assembleLine("BNE $3000", b, sizeof b, 0x2000);
    std::printf("%d %zu\n", n, r.bytes.size());
    return r.ok() && n == 3 && b[0] == 0xD3 ? 0 : 1;
}
EOF
if ${CXX:-g++} ${SANITIZE_FLAGS:-} -std=c++17 -I"$PREFIX/include" ca45names.cpp "$PREFIX/lib/libca45.a" -o ca45names >ca45names.log 2>&1 \
   && ./ca45names >>ca45names.log 2>&1; then
    pass "a program with its own MachineState and Logger links libca45.a"
else
    fail "libca45 names: $(tail -3 ca45names.log)"
fi
fi

if make -C "$ROOT" --no-print-directory uninstall PREFIX="$PREFIX" >"$WORK/uninstall.log" 2>&1 \
   && [ -z "$(find "$PREFIX" -type f -o -type l)" ]; then
    pass "make uninstall removes every installed file"
else
    fail "make uninstall left: $(find "$PREFIX" -type f -o -type l | head -5 | tr '\n' ' ')"
fi

echo "Install tests: $passed passed, $failed failed"
[ $failed -eq 0 ]
