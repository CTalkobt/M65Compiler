#!/bin/bash
# test_c64u_dos.sh — files on a C64 Ultimate (#1241; stdlib/c64u_dos.c):
# test_c64u_dos.c on mmemu's c64u with the Command Interface on and the
# Ultimate's /Usb0 a fresh host directory; the directory checked afterwards.
# Skipped without mmemu-cli.
cd "$(dirname "$0")/../.." || exit 1
MMEMU=$(command -v mmemu-cli || echo "$HOME/.local/bin/mmemu-cli")
if [ ! -x "$MMEMU" ]; then
    echo "SKIP: files on a C64 Ultimate (mmemu-cli not installed)"
    exit 0
fi
make -s -C lib c64 >/dev/null || { echo "FAIL: the C64 libraries did not build"; exit 1; }
T=build/test/c64u_dos
pass=0; fail=0
check() {   # name got want
    if [ "$2" = "$3" ]; then echo "PASS: $1"; pass=$((pass + 1)); else echo "FAIL: $1: got '$2', want '$3'"; fail=$((fail + 1)); fi
}
run() {   # prg uci(on/off) root: the result bytes at $C0C0
    printf 'uci %s\nuci root %s\nready\nload %s\ntype RUN\\n\nrun ready 100000000\nm $c0c0 8\nquit\n' "$2" "$3" "$1" |
        timeout 180 "$MMEMU" -m c64u 2>&1 | grep -o 'C0C0: .*' | sed 's/^C0C0: //; s/ *$//'
}
want="01 01 01 01 01 01 01 AA"
for conv in "" -fno-zpcall; do
    rm -rf $T/usb; mkdir -p $T/usb
    printf 'hello from the host' > $T/usb/hello.txt
    if ./bin/cc45 --target=c64 $conv src/test-resources/test_c64u_dos.c -o $T/d.prg > $T/d.log 2>&1; then
        check "udos_* $conv" "$(run $T/d.prg on "$PWD/$T/usb")" "$want"
        check "the host directory after it $conv" \
            "$(cd $T/usb && ls -p | tr '\n' ' '; cat out.txt)" "hello.txt out.txt sub/ written by the c64"
    else
        check "udos_* $conv: build" "$(grep -m1 error $T/d.log)" ok
    fi
    if ./bin/cc45 --target=c64 $conv -DNOUCI src/test-resources/test_c64u_dos.c -o $T/n.prg > $T/n.log 2>&1; then
        check "udos_* without the interface $conv" "$(run $T/n.prg off "$PWD/$T/usb")" "$want"
    else
        check "udos_* without the interface $conv: build" "$(grep -m1 error $T/n.log)" ok
    fi
done
echo "C64 Ultimate DOS tests: $pass passed, $fail failed"
[ $fail -eq 0 ]
