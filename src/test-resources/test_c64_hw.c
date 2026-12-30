/* test_c64_hw.c — <c64.h> and <sprites.h> on the C64 (cc45 --target=c64)
 *
 * Results at $C0C0 (01 = pass):
 *   [0] <c64.h>: the VIC-II's, SID's and the CIAs' registers where they are
 *   [1] VIC_ADDR, the KERNAL's screen page, a colour written and read back
 *   [2] sprite_init: every sprite off; sprite_pos: $D000/$D001 and $D010
 *   [3] sprite_image: the pointer at $07F8 + n (the address's bits 6-13)
 *   [4] sprite_show / sprite_hide: $D015
 *   [5] sprite_mode / sprite_size / sprite_behind / sprite_color
 *   [6] sprite_move, sprite_x / sprite_y, sprite_overlap
 *   [7] sprite_done: the registers back
 *   [8] <audio_sid.h>: one chip, three voices; writes kept in the shadow; a
 *       PAL frequency
 *   [9] $AA sentinel
 */
#include <c64.h>
#include <sprites.h>
#include <audio_sid.h>

#define OUT ((volatile unsigned char *)0xC0C0)
#define PTR ((volatile unsigned char *)0x07F8)

int main(void) {
    unsigned char ok;
    VIC.spr_exp_x = 0x5A;   /* (sprite_done puts it back) */
    OUT[0] = (unsigned int)&VIC.spr_x8 == 0xD010 && (unsigned int)&VIC.border == 0xD020 &&
             (unsigned int)&VIC.spr_color[7] == 0xD02E && (unsigned int)&SID.voice[2].sr == 0xD414 &&
             (unsigned int)&SID.env3 == 0xD41C && (unsigned int)&CIA2.crb == 0xDD0F &&
             (unsigned int)&CIA1.tod_hr == 0xDC0B;
    VIC.border = COLOR_RED;
    OUT[1] = VIC_ADDR(0x0400, 0x1000) == 0x14 && C64_SCREEN_PAGE == 4 && (VIC.border & 15) == COLOR_RED;
    sprite_init();
    ok = VIC.spr_ena == 0 && VIC.spr_exp_x == 0;
    sprite_pos(3, 300, 100);
    OUT[2] = ok && VIC.spr[3].x == (300 & 255) && VIC.spr[3].y == 100 && (VIC.spr_x8 & 0x08);
    sprite_image(2, 0x3FC0);
    sprite_image(5, 0x2000);
    OUT[3] = PTR[2] == 0xFF && PTR[5] == 0x80;
    sprite_show(3);
    sprite_show(5);
    ok = VIC.spr_ena == 0x28;
    sprite_hide(3);
    OUT[4] = ok && VIC.spr_ena == 0x20;
    sprite_mode(5, SPRITE_MULTICOLOR);
    sprite_size(5, SPRITE_EXPAND_X | SPRITE_EXPAND_Y);
    sprite_behind(5, 1);
    sprite_color(5, COLOR_YELLOW);
    OUT[5] = (VIC.spr_mcolor & 0x20) && (VIC.spr_exp_x & 0x20) && (VIC.spr_exp_y & 0x20) &&
             (VIC.spr_bg_prio & 0x20) && (VIC.spr_color[5] & 15) == COLOR_YELLOW;
    sprite_pos(1, 100, 100);
    sprite_pos(2, 110, 110);
    sprite_move(1, 5, -3);
    ok = sprite_x(1) == 105 && sprite_y(1) == 97 && sprite_overlap(1, 2);
    sprite_pos(2, 200, 110);
    OUT[6] = ok && !sprite_overlap(1, 2);
    sprite_done();
    OUT[7] = VIC.spr_ena == 0 && VIC.spr_exp_x == 0x5A;
    sid_init();
    sid_set_adsr(1, 2, 3, 4, 5);
    sid_set_waveform(1, SID_PULSE);
    sid_note_on(1, 69);
    sid_write(5, SID_REG_AD, 0x77);     /* (no voice 5: ignored) */
    OUT[8] = SID_CHIPS == 1 && SID_VOICES == 3 && sid_get_reg(0, 7 + SID_REG_AD) == 0x23 &&
             sid_get_reg(0, 7 + SID_REG_SR) == 0x45 && (sid_get_reg(0, 7 + SID_REG_CTRL) & 0x41) == 0x41 &&
             sid_get_reg(0, 0x18) == 15 && sid_get_reg(1, 5) == 0 &&
             (C64_PAL ? sid_hz_to_reg(1000) == 17028 : sid_hz_to_reg(1000) == 16404);
    OUT[9] = 0xAA;
    return 0;
}
