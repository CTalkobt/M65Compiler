/* test_tls_xemu.c — <tls.h> as far as xemu goes without a network (TLS
 * itself is tested on a MEGA65: src/test/hw/tls_hw.c, examples/mega65/c/https_get)
 *   1 tls_close frees the record buffer (far memory back as it was)
 *   2 ... every time: 10 connections' buffers taken and given back
 *   3 tls_close on a closed tls_t: 0, nothing freed
 * Results at $C0C0 (01 pass), $AA after the last.
 */
#include <tls.h>
#include <far_ptr.h>
#include <string.h>

#define R ((volatile unsigned char *)0xC0C0)

static tls_t t;

/* a tls_t as tls_connect leaves it in the handshake (state 1: tls_close
 * sends nothing), with its record buffer */
static unsigned char take(void) {
    memset(&t, 0, sizeof t);
    t.s = -1;
    t.state = 1;
    t.buf = far_malloc(16640, BANK5);
    return t.buf.bytes[0] != 0 || t.buf.bytes[1] != 0 || t.buf.bytes[2] != 0;
}

int main(void) {
    size_t a5 = bank_available(BANK5);
    unsigned char i, ok;
    for (i = 0; i < 4; i++) R[i] = 0;

    ok = take() && bank_available(BANK5) != a5;
    tls_close(&t);
    R[0] = ok && bank_available(BANK5) == a5 && t.state == 0;

    for (ok = 1, i = 0; i < 10; i++) {
        if (!take()) ok = 0;
        tls_close(&t);
    }
    R[1] = ok && bank_available(BANK5) == a5;

    memset(&t, 0, sizeof t);
    R[2] = tls_close(&t) == 0 && bank_available(BANK5) == a5;
    R[3] = 0xAA;
    return 0;
}
