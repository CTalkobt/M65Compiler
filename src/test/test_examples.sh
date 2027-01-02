#!/bin/bash
# test_examples.sh — Build and validate all examples via xemu-xmega65
#   Text examples: -dumpscreen, grep for expected output
#   Visual examples: -screenshot, compare against reference PNGs

XEMU="xemu-xmega65"
EXAMPLES="examples"
REFDIR="examples/test/reference"
BUILDDIR="build/test/examples"

mkdir -p "$BUILDDIR"
# one xemu run with a disk at a time (instances using disks at once interfere)
DISKLOCK="$BUILDDIR/xemu_disk.lock"

if ! command -v "$XEMU" &>/dev/null; then
    echo "xemu-xmega65 not found — skipping example tests"
    exit 0
fi
# examples/ is a git submodule (CTalkobt/m65compiler-examples, #934): empty in
# a clone made without --recurse-submodules and in a source archive
if [ ! -f "$EXAMPLES/tools.mk" ]; then
    echo "examples/ is empty (a git submodule: git submodule update --init examples) — skipping example tests"
    echo "Example tests: 0 passed, 0 failed, 1 skipped"
    exit 0
fi

passed=0
failed=0
skipped=0

pass() { echo "  PASS: $1"; passed=$((passed + 1)); }
fail() { echo "  FAIL: $1 — $2"; failed=$((failed + 1)); }
skip() { echo "  SKIP: $1 — $2"; skipped=$((skipped + 1)); }

build_example() {
    local dir="$1"
    make -C "$dir" clean >/dev/null 2>&1
    make -C "$dir" >/dev/null 2>&1
}

# Run and check text output contains expected string
test_text() {
    local name="$1" prg="$2" expected="$3" timeout_sec="${4:-15}"
    if [ ! -f "$prg" ]; then fail "$name" "PRG not found"; return; fi
    timeout "$timeout_sec" $XEMU -headless -besure -sleepless -prgmode 65 -prgexit \
        -dumpscreen "$BUILDDIR/${name}.screen.txt" \
        -prg "$prg" </dev/null >/dev/null 2>&1
    if [ ! -f "$BUILDDIR/${name}.screen.txt" ]; then
        fail "$name" "no screen dump"
    elif grep -q "$expected" "$BUILDDIR/${name}.screen.txt"; then
        pass "$name"
    else
        fail "$name" "expected '$expected' not found on screen"
    fi
}

# Run with a disk in drive 8 and check text output contains expected string
test_text_disk() {
    local name="$1" prg="$2" disk="$3" expected="$4" timeout_sec="${5:-15}"
    if [ ! -f "$prg" ] || [ ! -f "$disk" ]; then fail "$name" "PRG or disk not found"; return; fi
    flock "$DISKLOCK" timeout "$timeout_sec" $XEMU -headless -besure -sleepless -prgmode 65 -prgexit \
        -dumpscreen "$BUILDDIR/${name}.screen.txt" \
        -8 "$PWD/$disk" -prg "$prg" </dev/null >/dev/null 2>&1
    if [ ! -f "$BUILDDIR/${name}.screen.txt" ]; then
        fail "$name" "no screen dump"
    elif grep -q "$expected" "$BUILDDIR/${name}.screen.txt"; then
        pass "$name"
    else
        fail "$name" "expected '$expected' not found on screen"
    fi
}

# Run and verify screenshot is a valid PNG (program didn't crash)
test_screenshot() {
    local name="$1" prg="$2" timeout_sec="${3:-15}"
    if [ ! -f "$prg" ]; then fail "$name" "PRG not found"; return; fi
    timeout "$timeout_sec" $XEMU -headless -besure -sleepless -prgmode 65 -prgexit \
        -screenshot "$BUILDDIR/${name}.png" \
        -prg "$prg" </dev/null >/dev/null 2>&1
    if [ ! -f "$BUILDDIR/${name}.png" ] || [ ! -s "$BUILDDIR/${name}.png" ]; then
        fail "$name" "no screenshot"
    elif file "$BUILDDIR/${name}.png" 2>/dev/null | grep -q "PNG image"; then
        pass "$name"
    else
        fail "$name" "invalid screenshot"
    fi
}

echo "=== Example Validation Tests ==="

unit_00() {   # hello_world

# ── Text examples ──

build_example "$EXAMPLES/c/hello_world"
test_text "hello_world" "$EXAMPLES/c/hello_world/hello.prg" "HELLO WORLD"

}

unit_01() {   # hello_linked
build_example "$EXAMPLES/c/hello_linked"
test_text "hello_linked" "$EXAMPLES/c/hello_linked/hello.prg" "LINKED HELLO"

}

unit_02() {   # multi_module
build_example "$EXAMPLES/c/multi_module"
test_text "multi_module" "$EXAMPLES/c/multi_module/program.prg" "^6/6 TESTS PASSED"

}

unit_03() {   # ext_tour
build_example "$EXAMPLES/c/ext_tour"
test_text "ext_tour" "$EXAMPLES/c/ext_tour/ext_tour.prg" "^21/21 EXTENSIONS WORK"
# the tour built with both calling conventions (-fno-zpcall: __CC45_STACK__)
if make -C "$EXAMPLES/c/ext_tour" check >"$BUILDDIR/ext_tour_check.txt" 2>&1; then
    pass "ext_tour both conventions"
else
    fail "ext_tour both conventions" "$(tail -1 "$BUILDDIR/ext_tour_check.txt")"
fi

}

unit_04() {   # overlays
build_example "$EXAMPLES/mega65/c/overlays"
test_text_disk "overlays" "$EXAMPLES/mega65/c/overlays/ovldemo.prg" "$EXAMPLES/mega65/c/overlays/ovldemo.d81" "^3/3 OVERLAYS RAN"

}

unit_05() {   # mapped_overlays
build_example "$EXAMPLES/mega65/c/mapped_overlays"
test_text_disk "mapped_overlays" "$EXAMPLES/mega65/c/mapped_overlays/mapdemo.prg" "$EXAMPLES/mega65/c/mapped_overlays/mapdemo.d81" "^MAPPED OVERLAYS: 6/6 PROVEN"

}

unit_06() {   # far_functions
build_example "$EXAMPLES/mega65/c/far_functions"
test_text_disk "far_functions" "$EXAMPLES/mega65/c/far_functions/fardemo.prg" "$EXAMPLES/mega65/c/far_functions/fardemo.d81" "^6/6 FAR FUNCTIONS RAN"

}

unit_07() {   # unit_convert
build_example "$EXAMPLES/c/unit_convert"
test_text "unit_convert" "$EXAMPLES/c/unit_convert/convert.prg" "26 MILES = 41 KM"

# ── Visual examples ──

}

unit_08() {   # memset_screen
build_example "$EXAMPLES/c/memset_screen"
test_screenshot "memset_screen" "$EXAMPLES/c/memset_screen/memset_screen.prg"

}

unit_09() {   # vic4_colors
build_example "$EXAMPLES/c/vic4_colors"
test_screenshot "vic4_colors" "$EXAMPLES/c/vic4_colors/vic4_colors.prg"

}

unit_10() {   # bitfield_registers
build_example "$EXAMPLES/mega65/c/bitfield_registers"
test_screenshot "bitfield_regs" "$EXAMPLES/mega65/c/bitfield_registers/bitfield_demo.prg"

}

unit_11() {   # game_of_life
build_example "$EXAMPLES/c/game_of_life"
test_screenshot "game_of_life" "$EXAMPLES/c/game_of_life/life.prg" 60

}

unit_12() {   # palette_fade
build_example "$EXAMPLES/mega65/c/palette_fade"
test_screenshot "palette_fade" "$EXAMPLES/mega65/c/palette_fade/palette_fade.prg" 30

}

unit_13() {   # text_scroller
build_example "$EXAMPLES/c/text_scroller"
test_screenshot "text_scroller" "$EXAMPLES/c/text_scroller/scroller.prg" 15

}

unit_14() {   # far_scroller
build_example "$EXAMPLES/mega65/c/far_scroller"
test_screenshot "far_scroller" "$EXAMPLES/mega65/c/far_scroller/far_scroller.prg" 15

}

unit_15() {   # invaders
build_example "$EXAMPLES/mega65/c/invaders"
test_screenshot "invaders" "$EXAMPLES/mega65/c/invaders/invaders.prg" 15

}

unit_16() {   # mandelbrot
build_example "$EXAMPLES/mega65/c/mandelbrot"
test_screenshot "mandelbrot" "$EXAMPLES/mega65/c/mandelbrot/mandelbrot.prg" 15
# two views rendered whole (the C side in __fixed(4, 28)): the sums of their
# pixels and status lines
if make -C "$EXAMPLES/mega65/c/mandelbrot" check >"$BUILDDIR/mandelbrot_check.txt" 2>&1; then
    pass "mandelbrot views"
else
    fail "mandelbrot views" "$(tail -1 "$BUILDDIR/mandelbrot_check.txt")"
fi

}

unit_17() {   # musicgen
build_example "$EXAMPLES/mega65/c/musicgen"
test_screenshot "musicgen" "$EXAMPLES/mega65/c/musicgen/musicgen.prg" 10
# the generator test: songs of every style checked against chords and scales
if make -C "$EXAMPLES/mega65/c/musicgen" check >"$BUILDDIR/musicgen_check.txt" 2>&1; then
    pass "musicgen songs"
else
    fail "musicgen songs" "$(tail -1 "$BUILDDIR/musicgen_check.txt")"
fi

}

unit_18() {   # calc_graph
build_example "$EXAMPLES/mega65/c/calc_graph"
test_screenshot "calc_graph" "$EXAMPLES/mega65/c/calc_graph/calc_graph.prg" 10
# the expression compiler and evaluator, the raster interrupt during floats
if make -C "$EXAMPLES/mega65/c/calc_graph" check >"$BUILDDIR/calc_graph_check.txt" 2>&1; then
    pass "calc_graph check"
else
    fail "calc_graph check" "$(tail -1 "$BUILDDIR/calc_graph_check.txt")"
fi

}

unit_19() {   # keyboard_viewer
build_example "$EXAMPLES/mega65/c/keyboard_viewer"
test_screenshot "keyboard_viewer" "$EXAMPLES/mega65/c/keyboard_viewer/keyboard_viewer.prg" 10

}

unit_20() {   # sample_player
build_example "$EXAMPLES/mega65/c/sample_player"
test_screenshot "sample_player" "$EXAMPLES/mega65/c/sample_player/sample_player.prg" 10
# the synthesized samples and the audio DMA channels
if make -C "$EXAMPLES/mega65/c/sample_player" check >"$BUILDDIR/sample_player_check.txt" 2>&1; then
    pass "sample_player check"
else
    fail "sample_player check" "$(tail -1 "$BUILDDIR/sample_player_check.txt")"
fi

}

unit_21() {   # rtc_clock
build_example "$EXAMPLES/mega65/c/rtc_clock"
test_screenshot "rtc_clock" "$EXAMPLES/mega65/c/rtc_clock/rtc_clock.prg" 10
# the RTC read twice, a second apart: valid BCD values in range
if make -C "$EXAMPLES/mega65/c/rtc_clock" check >"$BUILDDIR/rtc_clock_check.txt" 2>&1; then
    pass "rtc_clock read"
else
    fail "rtc_clock read" "$(tail -1 "$BUILDDIR/rtc_clock_check.txt")"
fi

}

unit_22() {   # rogue
build_example "$EXAMPLES/mega65/c/rogue"
test_screenshot "rogue" "$EXAMPLES/mega65/c/rogue/rogue.prg" 10
# levels from fixed seeds (reachability, placement), scripted moves, a fight, a random walk
if make -C "$EXAMPLES/mega65/c/rogue" check >"$BUILDDIR/rogue_check.txt" 2>&1; then
    pass "rogue levels"
else
    fail "rogue levels" "$(tail -1 "$BUILDDIR/rogue_check.txt")"
fi

}

unit_23() {   # hanger
build_example "$EXAMPLES/mega65/c/hanger"
test_text "hanger" "$EXAMPLES/mega65/c/hanger/hanger.prg" "HANGMAN FOR THE MEGA65" 10
# the self-playing build guesses its way through the levels; xemu runs
# -sleepless, so in 20 s it may have lost the game and be back at the title,
# which then shows the best score (only after a game)
make -C "$EXAMPLES/mega65/c/hanger" demo >/dev/null 2>&1
test_text "hanger demo" "$EXAMPLES/mega65/c/hanger/hangerdemo.prg" "LEVEL [1-6] OF 6\|BEST SCORE [1-9]" 20

}

unit_24() {   # fcm_graphics
build_example "$EXAMPLES/mega65/c/fcm_graphics"
# the test build: 100 frames of palette cycling, then fcm_disable and a report
make -C "$EXAMPLES/mega65/c/fcm_graphics" check >/dev/null 2>&1
test_text "fcm_graphics" "$EXAMPLES/mega65/c/fcm_graphics/fcmcheck.prg" "FCM CHECK OK, 100 FRAMES" 20

}

unit_25() {   # tunes
build_example "$EXAMPLES/mega65/c/tunes"
# the test build: the music from the raster interrupt for 150 frames, then
# the sick tempo for 100
make -C "$EXAMPLES/mega65/c/tunes" check >/dev/null 2>&1
test_text "tunes" "$EXAMPLES/mega65/c/tunes/tunescheck.prg" "TUNES CHECK OK: 30 TICKS" 20

}

unit_26() {   # glamlambs
build_example "$EXAMPLES/mega65/c/glamlambs"
# (the title is up within 2 s; after IDLE_T seconds the attract mode plays a
# season and comes back: a later screen dump may show the field instead)
test_text_disk "glamlambs" "$EXAMPLES/mega65/c/glamlambs/glamlambs.prg" "$EXAMPLES/mega65/c/glamlambs/glamlambs.d81" "SHEEP MAKEOVER GAME" 5
# the self-playing build: a season in the field; its music loaded from the
# disk into bank 5 and playing (the demo writes its state to $C0F0-$C0F3)
make -C "$EXAMPLES/mega65/c/glamlambs" demo >/dev/null 2>&1
# (the score line, on the field's screen or the salon's: two bytes a cell,
# which xemu's screen dump shows as S@C@O@R@E@)
test_text_disk "glamlambs demo" "$EXAMPLES/mega65/c/glamlambs/glamdemo.prg" "$EXAMPLES/mega65/c/glamlambs/glamdemo.d81" "SCORE\|S@C@O@R@E@" 15
rm -f "$BUILDDIR/glamdemo.mem"
flock "$DISKLOCK" timeout 15 $XEMU -headless -besure -sleepless -prgmode 65 -prgexit -dumpmem "$BUILDDIR/glamdemo.mem" \
    -8 "$PWD/$EXAMPLES/mega65/c/glamlambs/glamdemo.d81" -prg "$EXAMPLES/mega65/c/glamlambs/glamdemo.prg" </dev/null >/dev/null 2>&1
if [ -f "$BUILDDIR/glamdemo.mem" ] && python3 - "$BUILDDIR/glamdemo.mem" <<'PY'
import sys
m = open(sys.argv[1], 'rb').read()
sys.exit(0 if m[0xC0F0] == 1 and m[0xC0F1] in (1, 2) and m[0xC0F2] | m[0xC0F3] else 1)
PY
then pass "glamlambs music"; else fail "glamlambs music" "the music did not load or play"; fi
# its salon: GLAMSALON and GLAMSALON2 loaded (into banks 4 and 5), the room
# shown in full-colour characters on a two-byte cell screen (CHR16, FCLRHI)
if [ -f "$BUILDDIR/glamdemo.mem" ] && python3 - "$BUILDDIR/glamdemo.mem" <<'PY'
import sys
m = open(sys.argv[1], 'rb').read()
sys.exit(0 if m[0xC0FA] == 1 and m[0xC0FB] & 0x05 == 0x05 and m[0x52800:0x52802] != b"\0\0" else 1)
PY
then pass "glamlambs salon"; else fail "glamlambs salon" "the salon's files did not load or the room was not shown"; fi
# the styling studio (the demo choosing it on the title): no season, the
# salon shown (the demo writes the studio's flag to $C0FC)
make -C "$EXAMPLES/mega65/c/glamlambs" demo-studio >/dev/null 2>&1
rm -f "$BUILDDIR/glamstudio.mem"
flock "$DISKLOCK" timeout 15 $XEMU -headless -besure -sleepless -prgmode 65 -prgexit -dumpmem "$BUILDDIR/glamstudio.mem" \
    -8 "$PWD/$EXAMPLES/mega65/c/glamlambs/glamstudio.d81" -prg "$EXAMPLES/mega65/c/glamlambs/glamstudio.prg" </dev/null >/dev/null 2>&1
if [ -f "$BUILDDIR/glamstudio.mem" ] && python3 - "$BUILDDIR/glamstudio.mem" <<'PY'
import sys
m = open(sys.argv[1], 'rb').read()
sys.exit(0 if m[0xC0FC] == 1 and m[0xC0FB] & 0x05 == 0x05 and m[0xC0F4] == 0 else 1)
PY
then pass "glamlambs styling studio"; else fail "glamlambs styling studio" "the studio did not start or show the salon"; fi

}

unit_27() {   # forth
build_example "$EXAMPLES/c/forth"
test_text "forth" "$EXAMPLES/c/forth/forth.prg" "COUNT 0 1 2 3 4" 10
# the Forth test build: 21 lines of Forth and their output
if make -C "$EXAMPLES/c/forth" check >"$BUILDDIR/forth_check.txt" 2>&1; then
    pass "forth checks"
else
    fail "forth checks" "$(tail -1 "$BUILDDIR/forth_check.txt")"
fi

}

# Each example's build and checks run as a job of their own (up to
# EXAMPLE_JOBS at once, one per core: most of the time is xemu running a
# program that never returns until its timeout); their output is shown in
# order and their PASS / FAIL / SKIP lines counted. The examples disks
# (made of the examples' programs) come after them.
EXAMPLE_JOBS=${EXAMPLE_JOBS:-$(nproc 2>/dev/null || echo 2)}
unit_28() {   # tgi_demo
build_example "$EXAMPLES/mega65/c/tgi_demo"
# the test build: both modes (320x200 and 640x200), the drawing and 50 frames
# on two pages each, then tgi_unload and a
# report on the text screen
make -C "$EXAMPLES/mega65/c/tgi_demo" check >/dev/null 2>&1
test_text "tgi_demo" "$EXAMPLES/mega65/c/tgi_demo/tgicheck.prg" "TGI CHECK OK, 50 FRAMES" 20

}
unit_48() {   # vector_fonts
build_example "$EXAMPLES/c/vector_fonts"
# the test build: four of the toolchain's vector fonts loaded from the disk and drawn, then the count reported
make -C "$EXAMPLES/c/vector_fonts" check >/dev/null 2>&1
test_text_disk "vector_fonts" "$EXAMPLES/c/vector_fonts/vfcheck.prg" "$EXAMPLES/c/vector_fonts/vfcheck.d81" "4/4 VECTOR FONTS DRAWN" 30

}
unit_30() {   # drums
build_example "$EXAMPLES/mega65/c/drums"
# the test build: 240 frames; the drum channels programmed (their samples'
# addresses read back from the audio DMA, within the samples) as the music
# says, the tune 40 ticks in
make -C "$EXAMPLES/mega65/c/drums" check >/dev/null 2>&1
test_text "drums" "$EXAMPLES/mega65/c/drums/drumscheck.prg" "DRUMS CHECK OK: 40 TICKS, THE SAMPLES CHANGED 9 AND 4 TIMES" 20

}

unit_31() {   # sprite_demo
build_example "$EXAMPLES/mega65/c/sprite_demo"
# the test build: the movie once (2100 frames: the fish caught, the
# registers back after sprite_done), then a report on the text screen
make -C "$EXAMPLES/mega65/c/sprite_demo" check >/dev/null 2>&1
test_text "sprite_demo" "$EXAMPLES/mega65/c/sprite_demo/spritecheck.prg" "SPRITE CHECK OK, 2100 FRAMES" 60

}

unit_32() {   # fonts
build_example "$EXAMPLES/mega65/c/fonts"
# the test build: 50 frames of the counter, then the title's cells and the
# segment font read back, a report on the text screen
make -C "$EXAMPLES/mega65/c/fonts" check >/dev/null 2>&1
test_text "fonts" "$EXAMPLES/mega65/c/fonts/fontscheck.prg" "FONTS CHECK OK, 000050 FRAMES" 20

}

unit_33() {   # tgi_images
build_example "$EXAMPLES/mega65/c/tgi_images"
# the test build: 200 frames of the bouncing ball (save-under), then the
# ball taken away and the backdrop compared, a stamp read back; a report on
# the text screen
make -C "$EXAMPLES/mega65/c/tgi_images" check >/dev/null 2>&1
test_text "tgi_images" "$EXAMPLES/mega65/c/tgi_images/imgcheck.prg" "TGI IMAGES CHECK OK, 200 FRAMES" 20

}

unit_34() {   # bob_demo
build_example "$EXAMPLES/mega65/c/bob_demo"
# the test build: 150 frames of the balls (save-under, depth, animation,
# collisions) and the star, then bob_done and the picture compared; a report
# on the text screen
make -C "$EXAMPLES/mega65/c/bob_demo" check >/dev/null 2>&1
test_text "bob_demo" "$EXAMPLES/mega65/c/bob_demo/bobcheck.prg" "BOB DEMO CHECK OK, 150 FRAMES" 20

}

unit_35() {   # bob_rrb
build_example "$EXAMPLES/mega65/c/bob_rrb"
# the test build: 150 frames of two sets of balls on the raster rewrite
# buffer, then bob_done: the picture untouched, every RRB cell a token again
make -C "$EXAMPLES/mega65/c/bob_rrb" check >/dev/null 2>&1
test_text "bob_rrb" "$EXAMPLES/mega65/c/bob_rrb/rrbcheck.prg" "BOB RRB CHECK OK, 150 FRAMES" 20

}

unit_37() {   # particles
build_example "$EXAMPLES/mega65/c/particles"
# the test build: 300 frames of the fire, the torches and the fireworks,
# then the emitters cleared: the picture as it was
make -C "$EXAMPLES/mega65/c/particles" check >/dev/null 2>&1
test_text "particles" "$EXAMPLES/mega65/c/particles/pcheck.prg" "PARTICLES CHECK OK, 300 FRAMES" 20

}

unit_36() {   # ping
build_example "$EXAMPLES/mega65/c/ping"
# run without a host (no RUN line: argc 1): the usage, no network used (the
# network itself is tested on a MEGA65: xemu's Ethernet is not relied on)
test_text "ping" "$EXAMPLES/mega65/c/ping/ping.prg" "USAGE:" 10

}

unit_38() {   # ntptime
build_example "$EXAMPLES/mega65/c/ntptime"
# the check build: a fixed network time (no network, no RTC) shown in a time
# zone beside an RTC's, the difference; net_sntp itself is test_net_xemu.c's
make -C "$EXAMPLES/mega65/c/ntptime" check >/dev/null 2>&1
test_text "ntptime" "$EXAMPLES/mega65/c/ntptime/ntpcheck.prg" "NTPTIME CHECK OK" 15

}

unit_40() {   # comets
build_example "$EXAMPLES/mega65/c/comets"
# the test build: 300 frames of balls (bobs, save-under) with tails and
# explosions (particles) sharing the frame, then all taken away: the
# picture as it was, and balls blew up
make -C "$EXAMPLES/mega65/c/comets" check >/dev/null 2>&1
test_text "comets" "$EXAMPLES/mega65/c/comets/ccheck.prg" "COMETS CHECK OK, 300 FRAMES" 20

}

unit_39() {   # traceroute
build_example "$EXAMPLES/mega65/c/traceroute"
# run without a host: the usage, no network used (as ping's; traceroute
# itself is tested on a MEGA65)
test_text "traceroute" "$EXAMPLES/mega65/c/traceroute/traceroute.prg" "USAGE:" 10

}

unit_45() {   # chat
build_example "$EXAMPLES/mega65/c/chat"
# without a host: the usage only (on a MEGA65: its demo.sh, UDP both ways with
# this PC); its demo build must build too
test_text "chat" "$EXAMPLES/mega65/c/chat/chat.prg" "USAGE:" 10
make -C "$EXAMPLES/mega65/c/chat" demo-prg PC_IP=10.0.0.1 >/dev/null 2>&1
[ -f "$EXAMPLES/mega65/c/chat/chat_demo.prg" ] && pass "chat demo (built)" || fail "chat demo" "build failed"
make -C "$EXAMPLES/mega65/c/chat" clean >/dev/null 2>&1
}

unit_46() {   # fortune
build_example "$EXAMPLES/mega65/c/fortune"
# its banner (xemu: no network, so net_init / DHCP fail after it; on a
# MEGA65: its demo.sh, three telnet-like connections from this PC)
test_text "fortune" "$EXAMPLES/mega65/c/fortune/fortune.prg" "SERVER ON PORT 23" 15
make -C "$EXAMPLES/mega65/c/fortune" demo-prg PC_IP=10.0.0.1 >/dev/null 2>&1
[ -f "$EXAMPLES/mega65/c/fortune/fortune_demo.prg" ] && pass "fortune demo (built)" || fail "fortune demo" "build failed"
make -C "$EXAMPLES/mega65/c/fortune" clean >/dev/null 2>&1
}

unit_41() {   # https_get
build_example "$EXAMPLES/mega65/c/https_get"
# without a host: the usage only (TLS and the network are tested on a MEGA65)
test_text "https_get" "$EXAMPLES/mega65/c/https_get/https_get.prg" "USAGE:" 10

}

unit_42() {   # wget
build_example "$EXAMPLES/mega65/c/wget"
# without a URL: the usage only (HTTP and HTTPS are tested on a MEGA65; the
# client itself on a simulated server: test_http_xemu.c)
test_text "wget" "$EXAMPLES/mega65/c/wget/wget.prg" "USAGE:" 10
}

unit_43() {   # weather
build_example "$EXAMPLES/mega65/c/weather"
test_text "weather" "$EXAMPLES/mega65/c/weather/weather.prg" "USAGE:" 10
}

unit_44() {   # sshterm
# built only: it needs a network and an SSH server (on a MEGA65: its demo.sh,
# against OpenSSH in a container); both the terminal and the demo must fit bank 0
build_example "$EXAMPLES/mega65/c/sshterm"
make -C "$EXAMPLES/mega65/c/sshterm" demo-prg PC_IP=10.0.0.1 >/dev/null 2>&1
if [ -f "$EXAMPLES/mega65/c/sshterm/sshterm.prg" ] && [ -f "$EXAMPLES/mega65/c/sshterm/sshterm_demo.prg" ]; then
    pass "sshterm (built)"
else
    fail "sshterm" "build failed"
fi
make -C "$EXAMPLES/mega65/c/sshterm" clean >/dev/null 2>&1
}

unit_47() {   # sshkeys
# sshkeygen's demo in xemu: a key pair written to an empty disk, loaded back
# and shown; OpenSSH's ssh-keygen then reads the files (the public key it
# works out from the private one is the .pub line). sshcopyid built only (a
# network and a server: its demo.sh, on a MEGA65)
local d="$EXAMPLES/mega65/c/sshkeys" disk="$BUILDDIR/sshkeys_test.d81" kx="$BUILDDIR/sshkeys_x"
build_example "$d"
make -C "$d" keygen-demo >/dev/null 2>&1
make -C "$d" demo-prg PC_IP=10.0.0.1 >/dev/null 2>&1
if [ -f "$d/sshkeygen.prg" ] && [ -f "$d/sshcopyid.prg" ] && [ -f "$d/sshcopyid_demo.prg" ]; then
    pass "sshkeys (built)"
else
    fail "sshkeys" "build failed"
fi
rm -f "$disk"; rm -rf "$kx"; mkdir -p "$kx"
if ./bin/disk45 create "$disk" -n KEYS >/dev/null 2>&1; then
    test_text_disk "sshkeygen demo" "$d/sshkeygen_demo.prg" "$disk" "FINGERPRINT" 60
    if ! command -v ssh-keygen >/dev/null; then
        skip "sshkeygen's files" "no ssh-keygen"
    elif ./bin/disk45 extract "$disk" DEMOKEY "$kx/demokey" >/dev/null 2>&1 &&
         ./bin/disk45 extract "$disk" DEMOKEY.PUB "$kx/demokey.pub" >/dev/null 2>&1 &&
         chmod 600 "$kx/demokey" &&
         [ "$(ssh-keygen -y -f "$kx/demokey" 2>/dev/null)" = "$(cat "$kx/demokey.pub")" ] &&
         grep -q "^ssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAI.* mega65-demo$" "$kx/demokey.pub"; then
        pass "sshkeygen's files (ssh-keygen -y)"
    else
        fail "sshkeygen's files" "ssh-keygen does not read them as a pair"
    fi
else
    fail "sshkeygen demo" "disk45 create failed"
fi
make -C "$d" clean >/dev/null 2>&1
}

unit_29() {   # map_decode
build_example "$EXAMPLES/mega65/c/map_decode"
test_screenshot "map_decode" "$EXAMPLES/mega65/c/map_decode/map_decode.prg" 10
# the decoder's cases ($01, MAP, a megabyte, $D030 and I/O above them) and
# the drawing's colours; the editor run by keys pressed through $D615
if make -C "$EXAMPLES/mega65/c/map_decode" check >"$BUILDDIR/map_decode_check.txt" 2>&1; then
    pass "map_decode check"
else
    fail "map_decode check" "$(tail -1 "$BUILDDIR/map_decode_check.txt")"
fi

}

UNITS=$(declare -F | awk '{print $3}' | grep '^unit_' | sort)
UD="$BUILDDIR/units"
rm -rf "$UD"; mkdir -p "$UD"
# (each job its own xemu preferences directory: src/test/xemu_pref.sh)
source src/test/xemu_pref.sh
xemu_pref_init "$BUILDDIR/xemu_pref_farm"
for u in $UNITS; do
    while [ "$(jobs -rp | wc -l)" -ge "$EXAMPLE_JOBS" ]; do wait -n 2>/dev/null || true; done
    ( xemu_pref "$UD/$u.pref"; export XEMU_PREF_DIR="$PWD/$UD/$u.pref"; $u ) > "$UD/$u.log" 2>&1 &
done
wait
for u in $UNITS; do
    cat "$UD/$u.log"
    passed=$((passed + $(grep -c '^  PASS: ' "$UD/$u.log")))
    failed=$((failed + $(grep -c '^  FAIL: ' "$UD/$u.log")))
    skipped=$((skipped + $(grep -c '^  SKIP: ' "$UD/$u.log")))
done


# The examples disks: the games and the rest on two D81s, each with its
# menu (AUTOBOOT.C65, MENU); the menu shows the disk's title, and a program
# DLOADed from each disk runs (Glam Lambs loading its music into bank 5).
# Made again from the examples built above (not with -B, which every
# example's make inherits: all rebuilt, and the library by palette_fade and
# memset_screen, serially)
make -C "$EXAMPLES/mega65/disk" clean >/dev/null 2>&1
make -C "$EXAMPLES/mega65/disk" disks >"$BUILDDIR/disk.txt" 2>&1
if [ "$(grep -c "Status: OK" "$BUILDDIR/disk.txt")" = 2 ] &&
   ./bin/disk45 list "$EXAMPLES/mega65/disk/games.d81" | grep -q '"CC45 GAMES"' &&
   ./bin/disk45 list "$EXAMPLES/mega65/disk/demos.d81" | grep -q '"CC45 DEMOS"' &&
   ./bin/disk45 list "$EXAMPLES/mega65/disk/games.d81" | grep -q '"AUTOBOOT.C65"' &&
   ./bin/disk45 list "$EXAMPLES/mega65/disk/demos.d81" | grep -q '"AUTOBOOT.C65"'; then
    pass "examples disks"
else
    fail "examples disks" "$(tail -1 "$BUILDDIR/disk.txt")"
fi
test_text_disk "games disk menu" "$EXAMPLES/mega65/disk/games_menu.prg" "$EXAMPLES/mega65/disk/games.d81" "CC45 GAMES FOR THE MEGA65" 10
test_text_disk "demos disk menu" "$EXAMPLES/mega65/disk/demos_menu.prg" "$EXAMPLES/mega65/disk/demos.d81" "CC45 DEMOS FOR THE MEGA65" 10
printf 'start:\n  dload "hello world"\n' > "$BUILDDIR/chain.bas"
./bin/basic45 "$BUILDDIR/chain.bas" -o "$BUILDDIR/chain.prg" >/dev/null 2>&1
test_text_disk "demos disk: DLOAD runs a program" "$BUILDDIR/chain.prg" "$EXAMPLES/mega65/disk/demos.d81" "HELLO WORLD" 25
printf 'start:\n  dload "glamlambs"\n' > "$BUILDDIR/chain2.bas"
./bin/basic45 "$BUILDDIR/chain2.bas" -o "$BUILDDIR/chain2.prg" >/dev/null 2>&1
rm -f "$BUILDDIR/chain2.mem"
flock "$DISKLOCK" timeout 15 $XEMU -headless -besure -sleepless -prgmode 65 -prgexit -8 "$PWD/$EXAMPLES/mega65/disk/games.d81" \
    -dumpmem "$BUILDDIR/chain2.mem" -prg "$BUILDDIR/chain2.prg" </dev/null >/dev/null 2>&1
if [ -f "$BUILDDIR/chain2.mem" ] && python3 - "$BUILDDIR/chain2.mem" <<'PY'
import sys
m = open(sys.argv[1], 'rb').read()
sys.exit(0 if len(m) > 0x50000 and m[0x50000] == 2 else 1)
PY
then pass "games disk: DLOAD runs Glam Lambs, its music loaded"; else fail "games disk: DLOAD runs Glam Lambs" "no music in bank 5"; fi

# The C64 (#1310): the portable examples (c/) and c64/'s built for the C64
# (make MACHINE=c64; sid_tunes also for a C64 Ultimate), after the MEGA65's
# tests above (each cleaned first and after: a build is for one machine); a
# few run on mmemu's C64 / C64U when it is installed, their screens read
MMEMU=$(command -v mmemu-cli || echo "$HOME/.local/bin/mmemu-cli")
c64_screen() {   # a dump's text screen (the KERNAL's page at $0288, or $2 = its address), ASCII
    python3 - "$1" "${2:-}" <<'PY'
import sys
d = open(sys.argv[1], "rb").read()
b = int(sys.argv[2], 0) if sys.argv[2] else d[0x288] << 8
def ch(c):
    c &= 0x7F
    if c == 0: return "@"
    if c <= 26: return chr(c + 64)
    if 32 <= c <= 63 or 65 <= c <= 90: return chr(c)
    return "."
print("\n".join("".join(ch(d[b + r * 40 + x]) for x in range(40)) for r in range(25)))
PY
}
c64_run() {   # name, prg, text expected on the screen
    local name="$1" prg="$2" want="$3" dump="$BUILDDIR/c64_$1.dump"
    rm -f "$dump"
    timeout 120 "$MMEMU" -m c64 -i "$prg" --run --speed max --steps 60000000 --dumpmem "$dump" </dev/null >/dev/null 2>&1
    if [ -f "$dump" ] && c64_screen "$dump" | grep -q "$want"; then pass "C64: $name runs"
    else fail "C64: $name runs" "'$want' not on its screen"; fi
}
C64_EXAMPLES=$(make -s -C "$EXAMPLES" -f Makefile -f - c64-list <<'MK' 2>/dev/null
c64-list:
	@echo $(PORTABLE) $(C64)
MK
)
[ -n "$C64_EXAMPLES" ] || fail "C64 examples" "no PORTABLE / C64 lists in examples/Makefile"
for d in $C64_EXAMPLES; do
    make -C "$EXAMPLES/$d" clean >/dev/null 2>&1
    if make -C "$EXAMPLES/$d" MACHINE=c64 >"$BUILDDIR/c64_build.txt" 2>&1; then pass "C64 build: $d"
    else fail "C64 build: $d" "$(grep -m1 -i error "$BUILDDIR/c64_build.txt")"; fi
done
if [ -x "$MMEMU" ]; then
    c64_run hello_world "$EXAMPLES/c/hello_world/hello.prg" "HELLO WORLD"
    c64_run multi_module "$EXAMPLES/c/multi_module/program.prg" "6/6 TESTS PASSED"
    c64_run ext_tour "$EXAMPLES/c/ext_tour/ext_tour.prg" "21/21 EXTENSIONS WORK"
    c64_run sid_tunes "$EXAMPLES/c64/c/sid_tunes/sid_tunes.prg" "SIDS: 1 (3 VOICES)"
    # the game's screen is at $C000 (VIC bank 3): its demo plays and scores
    rm -f "$BUILDDIR/c64_colony_rescue.dump"
    timeout 600 "$MMEMU" -m c64 -i "$EXAMPLES/c64/c/colony_rescue/colony_rescue.prg" --run --speed max \
        --steps 60000000 --dumpmem "$BUILDDIR/c64_colony_rescue.dump" </dev/null >/dev/null 2>&1
    if [ -f "$BUILDDIR/c64_colony_rescue.dump" ] &&
       c64_screen "$BUILDDIR/c64_colony_rescue.dump" 0xC000 | head -1 | grep -q "COLONY RESCUE.*DEMO.*SCORE" &&
       ! c64_screen "$BUILDDIR/c64_colony_rescue.dump" 0xC000 | head -1 | grep -q "SCORE 000000"
    then pass "C64: colony_rescue's demo plays and scores"
    else fail "C64: colony_rescue's demo plays and scores" "$(c64_screen "$BUILDDIR/c64_colony_rescue.dump" 0xC000 2>/dev/null | head -1)"; fi
    # a C64 Ultimate with a second SID at $D420: sid_detect finds it
    make -C "$EXAMPLES/c64/c/sid_tunes" clean >/dev/null 2>&1
    make -C "$EXAMPLES/c64/c/sid_tunes" MACHINE=c64u >/dev/null 2>&1
    rm -f "$BUILDDIR/c64u_sid_tunes.dump"
    printf 'sids ultisid2addr $D420\nready\nload %s\ntype RUN\\n\nrun 30000000\nsave %s $0000 $FFFF\nquit\n' \
        "$PWD/$EXAMPLES/c64/c/sid_tunes/sid_tunes.prg" "$PWD/$BUILDDIR/c64u_sid_tunes.dump" |
        timeout 120 "$MMEMU" -m c64u --speed max >/dev/null 2>&1
    if [ -f "$BUILDDIR/c64u_sid_tunes.dump" ] && c64_screen "$BUILDDIR/c64u_sid_tunes.dump" | grep -q "SIDS: 2 (6 VOICES)"
    then pass "C64U: sid_tunes finds the second SID"; else fail "C64U: sid_tunes finds the second SID" "not 2 SIDs"; fi
else
    skip "C64 runs" "mmemu-cli not installed"
fi
for d in $C64_EXAMPLES; do make -C "$EXAMPLES/$d" clean >/dev/null 2>&1; done

echo ""
echo "Example tests: $passed passed, $failed failed, $skipped skipped"
[ "$failed" -eq 0 ] || exit 1
