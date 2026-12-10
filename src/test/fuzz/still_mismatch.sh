#!/usr/bin/env bash
# still_mismatch.sh — creduce's / cvise's test for run_csmith.sh --reduce
# (#1097): exit 0 while reduced.c (in the current directory) still builds
# and runs at -O0 and still gives another checksum with the configuration
# that differed (results.txt). ROOT, CSMITH_INC_W from run_csmith.sh.
ROOT=${ROOT:?}
INC=${CSMITH_INC_W:?}
f=reduced.c
# (no undefined behaviour the host sees: a reduction must not trade the
# miscompile for a program that is wrong)
gcc -w -O1 -fsanitize=undefined -fno-sanitize-recover=all -DNO_LONGLONG -DCSMITH_HOST -I"$INC" "$f" -o host 2>/dev/null || exit 1
timeout 10 ./host >/dev/null 2>&1 || exit 1
run() {   # flags -> the checksum
    "$ROOT/bin/cc45" $1 -fsigned-default -w -DNO_LONGLONG -I"$INC" "$f" -o t.prg >/dev/null 2>&1 || return 1
    rm -f t.mem
    timeout 30 xemu-xmega65 -headless -besure -sleepless -prgmode 65 -prgexit -dumpmem t.mem -prg t.prg \
        </dev/null >/dev/null 2>&1
    od -An -tx1 -j $((0xC0C0)) -N 5 t.mem 2>/dev/null | tr -d ' \n'
}
ref=$(run -O0) || exit 1
[ "${ref:8:2}" = aa ] || exit 1
# the first configuration that differed in results.txt (" O2=1234ABCD ...")
cfg=$(tr ' ' '\n' < results.txt | grep '=' | grep -v "^O0=" | while IFS== read -r n v; do
        [ "$v" != "$(tr ' ' '\n' < results.txt | sed -n 's/^O0=//p')" ] && { echo "$n"; break; }; done)
case $cfg in
    O2) fl=-O2 ;; Os) fl=-Os ;; O2nolto) fl="-O2 -fno-lto" ;; O2stack) fl="-O2 -fno-zpcall" ;; *) exit 1 ;;
esac
got=$(run "$fl") || exit 1
[ "$got" != "$ref" ]
