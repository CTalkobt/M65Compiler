// SPDX-License-Identifier: GPL-3.0-or-later
// test_c64_reu.c - <reu.h> and the far memory API on a C64 with an REU (#1305)
//
// -DBANKS=n: the REU's 64 KB banks (run_c64_cases.py's machine column fits
// mmemu's: "expansion port reu 2M" is 32); without -DBANKS, no REU (reu_init
// 0, far_malloc NULL). The far heap (banks 4 and 5) is tested with 6 banks
// or more; with fewer, far_malloc gives NULL.
#include <reu.h>
#include <far_ptr.h>
#include <far_ops.h>
#include <far_string.h>
#include <string.h>

#ifndef BANKS
#define BANKS 0
#endif

#define OUT ((volatile unsigned char *)0xC0C0)

#if BANKS
static unsigned char a[300], b[300];

static unsigned char same(const unsigned char *p, const unsigned char *q, unsigned int n) {
    unsigned int i;
    for (i = 0; i < n; i++)
        if (p[i] != q[i]) return 0;
    return 1;
}

#endif

int main(void) {
    unsigned int k;
#if BANKS
    unsigned int i;
#endif
#if BANKS >= 6
    unsigned char ok;
    far_ptr_t p, q;
#endif
    k = reu_init();
    OUT[0] = k == BANKS && reu_banks() == BANKS;
#if BANKS
    for (i = 0; i < 300; i++) a[i] = (unsigned char)(i * 7 + 3);
    /* reu_stash / reu_fetch, across a bank's end */
    reu_stash(0x1FF80UL, a, 300);
    memset(b, 0, 300);
    reu_fetch(b, 0x1FF80UL, 300);
    OUT[1] = same(a, b, 300);
#if BANKS >= 6
    /* far_malloc in bank 4, far_memcpy_from_local / to_local, read / write */
    p = far_malloc(300, BANK4);
    ok = far_bank(p) == BANK4;
    far_memcpy_from_local(p, a, 300);
    memset(b, 0, 300);
    far_memcpy_to_local(b, p, 300);
    ok &= same(a, b, 300);
    far_write_uint16(p, 10, 0xBEEF);
    ok &= far_read_uint16(p, 10) == 0xBEEF && far_read_uint8(p, 9) == a[9];
    far_write_uint32(p, 290, 0x12345678UL);
    ok &= far_read_uint32(p, 290) == 0x12345678UL;
    OUT[2] = ok;
    /* far_memset, far_memcpy REU to REU (overlapping, both ways) */
    q = far_malloc(400, BANK5);
    far_memset(q, 0x55, 400);
    far_memcpy_to_local(b, q, 300);
    ok = b[0] == 0x55 && b[299] == 0x55;
    far_memcpy_from_local(q, a, 300);
    far_memcpy(far_add(q, 50), q, 300);       /* up: from the end down */
    far_memcpy_to_local(b, far_add(q, 50), 300);
    ok &= same(a, b, 300);
    far_memcpy(q, far_add(q, 50), 300);       /* down */
    far_memcpy_to_local(b, q, 300);
    ok &= same(a, b, 300);
    OUT[3] = ok;
    /* far strings; far_free and the space again */
    far_strcpy_from_local(p, "HELLO REU", 20);
    ok = far_strlen(p) == 9;
    far_strcpy_to_local((char *)b, p, 20);
    ok &= strcmp((char *)b, "HELLO REU") == 0;
    far_free(q);
    q = far_malloc(400, BANK5);
    ok &= far_bank(q) == BANK5 && !far_is_null(q);
    /* bank 0: the C64's own RAM */
    far_memcpy_to_local(b, far_make(BANK0, (unsigned int)a), 300);
    ok &= same(a, b, 300);
    OUT[4] = ok;
    OUT[5] = 1;
#else
    /* (the heap's banks 4 and 5 past the REU's end: none) */
    OUT[2] = OUT[3] = OUT[4] = 1;
    OUT[5] = far_is_null(far_malloc(10, BANK4));
#endif
#else
    OUT[1] = OUT[2] = OUT[3] = OUT[4] = 1;
    OUT[5] = far_is_null(far_malloc(10, BANK4));
#endif
    OUT[6] = 0xAA;
    return 0;
}
