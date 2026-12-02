/* net_inet.c — <net.h>'s byte order and address text (#855) */

#include <net.h>

unsigned int htons(unsigned int v) {
    return (unsigned int)((v << 8) | (v >> 8));
}

unsigned int ntohs(unsigned int v) {
    return (unsigned int)((v << 8) | (v >> 8));
}

unsigned long htonl(unsigned long v) {
    return ((v & 0xFFUL) << 24) | ((v & 0xFF00UL) << 8) | ((v >> 8) & 0xFF00UL) | (v >> 24);
}

unsigned long ntohl(unsigned long v) {
    return htonl(v);
}

/* "a.b.c.d", each 0-255: the address (network order); INADDR_NONE otherwise */
in_addr_t inet_addr(const char *cp) {
    unsigned char b[4], i;
    in_addr_t a;
    for (i = 0; i < 4; i++) {
        unsigned int v = 0;
        unsigned char digits = 0;
        while (*cp >= '0' && *cp <= '9') {
            v = v * 10 + (unsigned int)(*cp++ - '0');
            if (v > 255 || ++digits > 3) return INADDR_NONE;
        }
        if (!digits) return INADDR_NONE;
        b[i] = (unsigned char)v;
        if (i < 3) {
            if (*cp != '.') return INADDR_NONE;
            cp++;
        }
    }
    if (*cp) return INADDR_NONE;
    a = b[0] | ((unsigned long)b[1] << 8) | ((unsigned long)b[2] << 16) | ((unsigned long)b[3] << 24);
    return a;
}

/* the address as "a.b.c.d" (a static buffer, overwritten by the next call) */
char *inet_ntoa(struct in_addr in) {
    static char s[16];
    unsigned char i, *b = (unsigned char *)&in.s_addr;
    char *p = s;
    for (i = 0; i < 4; i++) {
        unsigned char v = b[i];
        if (v >= 100) *p++ = (char)('0' + v / 100);
        if (v >= 10) *p++ = (char)('0' + (v / 10) % 10);
        *p++ = (char)('0' + v % 10);
        if (i < 3) *p++ = '.';
    }
    *p = 0;
    return s;
}
