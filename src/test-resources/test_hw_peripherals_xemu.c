/* test_hw_peripherals_xemu.c — <hw_peripherals.h> and <input.h>'s joystick
 * port functions (#645)
 *
 * Results at $C0C0 (01 = pass):
 *   [0] hw_get_revision ($D629's; xemu: MEGA65 R3), has_sdram (an R6's
 *       only), vic_version 4 (checked against the hardware, so on a MEGA65
 *       too: xemu's own values when its ID reads "Xemu", #954)
 *   [1] hw_get_cpu_speed (crt0: 40); hw_set_cpu_speed to 3, 2, 1 and back
 *       to 40: the speed read back and the bits ($D031 bit 6, $D054 bit 6,
 *       $D030 bit 0), the hot register bit as it was; 7: 0
 *   [2] hw_debug_print: the characters sent ('\n' two); off: 0; on again
 *   [3] hw_sleep(100): 5 frames (PAL) gone; hw_wake, battery -1,
 *       breakpoints 0; hw_get_cycles (BASIC 65's TI counter, CIA 2's
 *       timers at ~0.98 MHz, #983): 100 ms of ticks across it (as the
 *       frames say), never back over 2000 reads, timers stopped by the
 *       program started again
 *   [4] hw_get_sysinfo: the parts above, ram_size 384, + 8192 with attic
 *       RAM (xemu has it), the attic byte probed left as it was
 *   [5] input_joyport_detect: ports 1 and 2 empty (xemu: no paddles, no
 *       joystick pressed), port 3 unknown; input_set_mouse_mode (port 3,
 *       mode 9: 0); input_joyport_name
 *   [6] $AA sentinel
 */
#include <hw_peripherals.h>
#include <mega65_version.h>
#include <input.h>
#include <dma.h>
#include <string.h>
#include <time.h>

#define OUT ((volatile unsigned char *)0xC0C0)
#define REG(a) (*(volatile unsigned char *)(a))

int main(void) {
    mega65_sysinfo_t si;
    unsigned char hot = REG(0xD05D) & 0x80, a0 = 0x3C, a1;
    clock_t t0;
    unsigned long c0, c1, f0, f1;
    unsigned int i;
    int ok;
    /* xemu ($D632-$D635 "Xemu"): its own values too; a MEGA65's are its own (#954) */
    int xemu = REG(0xD632) == 0x58 && REG(0xD633) == 0x65 && REG(0xD634) == 0x6D && REG(0xD635) == 0x75;
    OUT[6] = 0;

    ok = hw_get_revision() == mega65_get_revision() && hw_has_sdram() == (hw_get_revision() == MEGA65_R6) &&
         hw_get_vic_version() == 4;
    if (xemu) ok = ok && hw_get_revision() == MEGA65_R3 && !hw_has_sdram();
    OUT[0] = ok;

    ok = hw_get_cpu_speed() == 40;
    ok = ok && hw_set_cpu_speed(3) && hw_get_cpu_speed() == 3 && (REG(0xD031) & 0x40) && !(REG(0xD054) & 0x40);
    ok = ok && hw_set_cpu_speed(2) && hw_get_cpu_speed() == 2 && !(REG(0xD031) & 0x40) && (REG(0xD030) & 0x01);
    ok = ok && hw_set_cpu_speed(1) && hw_get_cpu_speed() == 1 && !(REG(0xD030) & 0x01);
    ok = ok && hw_set_cpu_speed(40) && hw_get_cpu_speed() == 40 && (REG(0xD054) & 0x40) && !(REG(0xD030) & 0x01);
    ok = ok && hw_set_cpu_speed(7) == 0 && hw_get_cpu_speed() == 40 && (REG(0xD05D) & 0x80) == hot;
    OUT[1] = ok;

    ok = hw_debug_print("cc45 ok\n") == 9;
    hw_debug_enable(0);
    ok = ok && hw_debug_print("off") == 0;
    hw_debug_enable(1);
    ok = ok && hw_debug_print("") == 0 && hw_debug_print(0) == 0;
    OUT[2] = ok;

    t0 = clock();
    c0 = hw_get_cycles();
    hw_sleep(100);
    c1 = hw_get_cycles();
    ok = (unsigned long)(clock() - t0) >= 5 && (unsigned long)(clock() - t0) <= 7;
    hw_wake();
    ok = ok && hw_battery_percent() == -1 && hw_set_breakpoint(0x2000) == 0 && hw_clear_breakpoint(0x2000) == 0;
    /* the ticks: about 0.98 a microsecond, so the frames' time (19661 ticks
       a frame on a PAL machine, 16521 NTSC), give or take a frame (the
       frames are counted whole) and 5% */
    f0 = (unsigned long)(clock() - t0);
    f1 = CLOCKS_PER_SEC == 50 ? 19661UL : 16521UL;
    f0 = (f0 - 1) * f1;
    f1 = f0 + 2 * f1;
    f0 -= f0 / 20;
    f1 += f1 / 20;
    ok = ok && c1 - c0 >= f0 && c1 - c0 <= f1;
    /* (each read after the last: a torn read would go back) */
    for (i = 0, c0 = hw_get_cycles(); ok && i < 2000; i++, c0 = c1) ok = (c1 = hw_get_cycles()) >= c0;
    /* timers stopped: started again, moving on */
    REG(0xDD0E) &= 0xFE;
    REG(0xDD0F) &= 0xFE;
    c0 = hw_get_cycles();
    ok = ok && (REG(0xDD0E) & 1) && (REG(0xDD0F) & 0x41) == 0x41;
    hw_sleep(20);
    ok = ok && hw_get_cycles() > c0;
    OUT[3] = ok;

    dma_copy_far(0x8000000UL, (unsigned long)(unsigned int)&a0, 1);
    si = hw_get_sysinfo();
    dma_copy_far((unsigned long)(unsigned int)&a1, 0x8000000UL, 1);
    ok = si.revision == hw_get_revision() && si.cpu_speed == 40 && si.has_sdram == hw_has_sdram() &&
         si.vic_version == 4 && (si.ram_size == 384 || si.ram_size == 384 + 8192) && a1 == 0x3C;
    if (xemu) ok = ok && si.ram_size == 384 + 8192;       /* (xemu has attic RAM) */
    OUT[4] = ok;

    ok = input_joyport_detect(1) == JOYPORT_EMPTY && input_joyport_detect(2) == JOYPORT_EMPTY &&
         input_joyport_detect(3) == JOYPORT_UNKNOWN;
    ok = ok && input_set_mouse_mode(1, INPUT_MOUSE_AUTO) && input_set_mouse_mode(1, INPUT_MOUSE_1351) &&
         input_set_mouse_mode(3, INPUT_MOUSE_AMIGA) == 0 && input_set_mouse_mode(2, 9) == 0;
    ok = ok && strcmp(input_joyport_name(JOYPORT_MOUSE_1351), "1351 mouse") == 0 &&
         strcmp(input_joyport_name(JOYPORT_EMPTY), "empty") == 0 &&
         strcmp(input_joyport_name((joyport_device_t)9), "unknown") == 0;
    OUT[5] = ok;
    OUT[6] = 0xAA;
    return 0;
}
