/* test_inet6_xemu.c — <net.h>'s IPv6 addresses (#889 step 1): inet_pton,
 * inet_ntop, in6addr_any / in6addr_loopback, the IN6_IS_ADDR_* tests
 *
 * No network: the functions only convert. Results at $C0C0 (01 = pass):
 *   [0] inet_pton AF_INET: good addresses; leading zeros, a part over 255,
 *       too few / many parts, stray characters, "" rejected; dst untouched
 *   [1] inet_pton AF_INET6: "::", "::1", compressed at the start, middle and
 *       end, the full form, one group of "::", an IPv4 tail; hex letters in
 *       PETSCII (both cases) and ASCII (both cases)
 *   [2] inet_pton AF_INET6 rejects: ":::", two "::", nine groups, a group of
 *       five digits, a ':' at either end, "::" standing for nothing, a bad
 *       or misplaced IPv4 tail, a non-hex letter, ""; dst untouched
 *   [3] inet_ntop AF_INET6 (RFC 5952): lower case, no leading zeros, the
 *       longest zero run as "::" (the first of two as long; one zero group
 *       "0"), "::", "::1", "1::", "::ffff:a.b.c.d"; round trips
 *   [4] inet_ntop AF_INET; ENOSPC (a buffer one byte short, dst untouched;
 *       exactly the size fits); EAFNOSUPPORT from both functions
 *   [5] in6addr_any, in6addr_loopback, IN6_IS_ADDR_*, IN6_ARE_ADDR_EQUAL,
 *       the structures' sizes
 *   [6] $AA sentinel
 */
#include <net.h>
#include <errno.h>
#include <string.h>

#define OUT ((volatile unsigned char *)0xC0C0)

static unsigned char b[16];

/* inet_pton AF_INET6 of s is 1 and gives the 16 bytes e */
static int p6(const char *s, const unsigned char *e) {
    memset(b, 0x5A, 16);
    return inet_pton(AF_INET6, s, b) == 1 && memcmp(b, e, 16) == 0;
}

/* inet_pton of s is 0 and leaves the buffer alone */
static int bad(unsigned char af, const char *s) {
    unsigned char i;
    memset(b, 0x5A, 16);
    if (inet_pton(af, s, b) != 0) return 0;
    for (i = 0; i < 16; ++i)
        if (b[i] != 0x5A) return 0;
    return 1;
}

/* s parsed and written back gives e */
static int rt(const char *s, const char *e) {
    char t[INET6_ADDRSTRLEN];
    unsigned char a[16];
    return inet_pton(AF_INET6, s, a) == 1 && inet_ntop(AF_INET6, a, t, sizeof t) == t && strcmp(t, e) == 0;
}

static int t_pton4(void) {
    static const unsigned char e1[4] = { 192, 168, 1, 50 };
    static const unsigned char e2[4] = { 0, 0, 0, 0 };
    static const unsigned char e3[4] = { 255, 255, 255, 255 };
    memset(b, 0x5A, 16);
    if (inet_pton(AF_INET, "192.168.1.50", b) != 1 || memcmp(b, e1, 4) || b[4] != 0x5A) return 0;
    if (inet_pton(AF_INET, "0.0.0.0", b) != 1 || memcmp(b, e2, 4)) return 0;
    if (inet_pton(AF_INET, "255.255.255.255", b) != 1 || memcmp(b, e3, 4)) return 0;
    return bad(AF_INET, "01.2.3.4") && bad(AF_INET, "1.2.3.256") && bad(AF_INET, "1.2.3") &&
           bad(AF_INET, "1.2.3.4.5") && bad(AF_INET, "1.2.3.4 ") && bad(AF_INET, "1..2.3") &&
           bad(AF_INET, ".1.2.3") && bad(AF_INET, "1.2.3.") && bad(AF_INET, "") && bad(AF_INET, "a.b.c.d") &&
           bad(AF_INET, "1000.2.3.4");
}

static int t_pton6(void) {
    static const unsigned char any[16] = { 0 };
    static const unsigned char lo[16] = { 0,0,0,0, 0,0,0,0, 0,0,0,0, 0,0,0,1 };
    static const unsigned char ll[16] = { 0xfe,0x80,0,0, 0,0,0,0, 0,0,0,0, 0,0,0,1 };
    static const unsigned char doc[16] = { 0x20,0x01,0x0d,0xb8, 0,0,0,0, 0,0,0xff,0x00, 0x00,0x42,0x83,0x29 };
    static const unsigned char full[16] = { 0x20,0x01,0x0d,0xb8, 0x85,0xa3,0x00,0x00, 0x00,0x00,0x8a,0x2e, 0x03,0x70,0x73,0x34 };
    static const unsigned char end[16] = { 0,1,0,2, 0,3,0,4, 0,5,0,6, 0,7,0,0 };
    static const unsigned char one[16] = { 0,1,0,0, 0,0,0,0, 0,0,0,0, 0,0,0,0 };
    static const unsigned char map[16] = { 0,0,0,0, 0,0,0,0, 0,0,0xff,0xff, 192,0,2,1 };
    static const unsigned char tail[16] = { 0,1,0,2, 0,3,0,4, 0,5,0,6, 10,1,2,3 };
    static const unsigned char abc[16] = { 0xab,0xcd,0xef,0x00, 0,0,0,0, 0,0,0,0, 0xfe,0xdc,0xba,0x00 };
    return p6("::", any) && p6("::1", lo) && p6("fe80::1", ll) && p6("2001:db8::ff00:42:8329", doc) &&
           p6("2001:0db8:85a3:0000:0000:8a2e:0370:7334", full) && p6("2001:db8:85a3::8a2e:370:7334", full) &&
           p6("1:2:3:4:5:6:7::", end) && p6("1:2:3:4:5:6:7:0", end) && p6("1::", one) &&
           p6("::ffff:192.0.2.1", map) && p6("1:2:3:4:5:6:10.1.2.3", tail) && p6("0:0:0:0:0:0:0:1", lo) &&
           p6("abcd:ef00::fedc:ba00", abc) && p6("ABCD:EF00::FEDC:BA00", abc) &&
           p6(a"abcd:ef00::fedc:ba00", abc) && p6(a"ABCD:EF00::FEDC:BA00", abc) &&
           p6("FE80::1", ll) && p6("fE80:0:0::0:1", ll);
}

static int t_pton6_bad(void) {
    return bad(AF_INET6, ":::") && bad(AF_INET6, "1::2::3") && bad(AF_INET6, "1:2:3:4:5:6:7:8:9") &&
           bad(AF_INET6, "12345::") && bad(AF_INET6, "1:2:3:4:5:6:7:") && bad(AF_INET6, ":1:2:3:4:5:6:7") &&
           bad(AF_INET6, "1:2:3:4:5:6:7:8::") && bad(AF_INET6, "::1:2:3:4:5:6:7:8") &&
           bad(AF_INET6, "1:2:3:4:5:6:7") && bad(AF_INET6, "::1.2.3") && bad(AF_INET6, "::256.1.1.1") &&
           bad(AF_INET6, "1.2.3.4::") && bad(AF_INET6, "1:2:3:4:5:6:7:1.2.3.4") &&
           bad(AF_INET6, "::1.2.3.4:5") && bad(AF_INET6, "fe80::g") && bad(AF_INET6, "") &&
           bad(AF_INET6, ":") && bad(AF_INET6, "1:2") && bad(AF_INET6, "::1 ");
}

static int t_ntop6(void) {
    return rt("2001:DB8::1", "2001:db8::1") && rt("2001:0db8:0000:0000:0000:0000:0000:0001", "2001:db8::1") &&
           rt("2001:db8:0:1:1:1:1:1", "2001:db8:0:1:1:1:1:1") && rt("2001:0:0:1:0:0:0:1", "2001:0:0:1::1") &&
           rt("2001:db8:0:0:1:0:0:1", "2001:db8::1:0:0:1") && rt("::", "::") && rt("::1", "::1") &&
           rt("1::", "1::") && rt("1:0:0:0:0:0:0:0", "1::") && rt("0:0:0:0:0:0:0:1", "::1") &&
           rt("::ffff:192.0.2.1", "::ffff:192.0.2.1") && rt("0:0:0:0:0:ffff:c000:0201", "::ffff:192.0.2.1") &&
           rt("fe80::0a:00ff:fe00:1", "fe80::a:ff:fe00:1") && rt("ffff:ffff:ffff:ffff:ffff:ffff:ffff:ffff",
           "ffff:ffff:ffff:ffff:ffff:ffff:ffff:ffff") && rt("1:2:3:4:5:6:7:8", "1:2:3:4:5:6:7:8") &&
           rt("0:1:0:1:0:1:0:1", "0:1:0:1:0:1:0:1") && rt("1:0:0:2:0:0:0:3", "1:0:0:2::3") &&
           rt("0:0:0:2:0:0:0:3", "::2:0:0:0:3") && rt("0:0:2:0:0:0:3:4", "0:0:2::3:4") && rt("::fffe:192.0.2.1", "::fffe:c000:201");
}

static int t_ntop_misc(void) {
    static const unsigned char v4[4] = { 255, 255, 255, 255 };
    static const unsigned char v4b[4] = { 10, 0, 100, 9 };
    char t[INET6_ADDRSTRLEN];
    unsigned char a[16];
    int ok = inet_ntop(AF_INET, v4, t, INET_ADDRSTRLEN) == t && strcmp(t, "255.255.255.255") == 0 &&
             inet_ntop(AF_INET, v4b, t, sizeof t) == t && strcmp(t, "10.0.100.9") == 0;
    /* "10.0.100.9" is 11 bytes with its NUL */
    memset(t, 'x', sizeof t);
    errno = 0;
    ok = ok && inet_ntop(AF_INET, v4b, t, 10) == 0 && errno == ENOSPC && t[0] == 'x';
    ok = ok && inet_ntop(AF_INET, v4b, t, 11) == t && strcmp(t, "10.0.100.9") == 0;
    /* the longest IPv6 text fits INET6_ADDRSTRLEN exactly */
    ok = ok && inet_pton(AF_INET6, "ffff:ffff:ffff:ffff:ffff:ffff:255.255.255.255", a) == 1 &&
         inet_ntop(AF_INET6, a, t, INET6_ADDRSTRLEN) == t && strlen(t) == 39;
    ok = ok && inet_pton(AF_INET6, "::ffff:255.255.255.255", a) == 1 &&
         inet_ntop(AF_INET6, a, t, 23) == t && strcmp(t, "::ffff:255.255.255.255") == 0;
    errno = 0;
    ok = ok && inet_ntop(AF_INET6, a, t, 22) == 0 && errno == ENOSPC;
    errno = 0;
    ok = ok && inet_ntop(99, a, t, sizeof t) == 0 && errno == EAFNOSUPPORT;
    errno = 0;
    ok = ok && inet_pton(99, "1.2.3.4", a) == -1 && errno == EAFNOSUPPORT;
    errno = 0;
    ok = ok && inet_pton(AF_INET6, "::1", a) == 1 && errno == 0;
    return ok;
}

static int t_macros(void) {
    struct in6_addr a, c;
    static const struct in6_addr mine = IN6ADDR_LOOPBACK_INIT;
    int ok = IN6_IS_ADDR_UNSPECIFIED(&in6addr_any) && !IN6_IS_ADDR_LOOPBACK(&in6addr_any) &&
             IN6_IS_ADDR_LOOPBACK(&in6addr_loopback) && !IN6_IS_ADDR_UNSPECIFIED(&in6addr_loopback) &&
             IN6_ARE_ADDR_EQUAL(&mine, &in6addr_loopback) && !IN6_ARE_ADDR_EQUAL(&in6addr_any, &in6addr_loopback);
    inet_pton(AF_INET6, "fe80::1", &a);
    ok = ok && IN6_IS_ADDR_LINKLOCAL(&a) && !IN6_IS_ADDR_MULTICAST(&a) && !IN6_IS_ADDR_SITELOCAL(&a) &&
         !IN6_IS_ADDR_LOOPBACK(&a) && !IN6_IS_ADDR_V4MAPPED(&a);
    inet_pton(AF_INET6, "febf:ffff::", &a);
    ok = ok && IN6_IS_ADDR_LINKLOCAL(&a);
    inet_pton(AF_INET6, "fec0::1", &a);
    ok = ok && !IN6_IS_ADDR_LINKLOCAL(&a) && IN6_IS_ADDR_SITELOCAL(&a);
    inet_pton(AF_INET6, "ff02::1", &a);
    ok = ok && IN6_IS_ADDR_MULTICAST(&a) && !IN6_IS_ADDR_LINKLOCAL(&a);
    inet_pton(AF_INET6, "::ffff:10.0.0.1", &a);
    ok = ok && IN6_IS_ADDR_V4MAPPED(&a) && !IN6_IS_ADDR_UNSPECIFIED(&a);
    inet_pton(AF_INET6, "::fffe:10.0.0.1", &a);
    ok = ok && !IN6_IS_ADDR_V4MAPPED(&a);
    inet_pton(AF_INET6, "1::1", &a);
    ok = ok && !IN6_IS_ADDR_LOOPBACK(&a) && !IN6_IS_ADDR_UNSPECIFIED(&a);
    inet_pton(AF_INET6, "0:0:0:0:0:0:0:1", &c);
    ok = ok && IN6_ARE_ADDR_EQUAL(&c, &in6addr_loopback);
    return ok && sizeof(struct in6_addr) == 16 && sizeof(struct sockaddr_in6) == 28 &&
           sizeof(struct sockaddr_storage) == 28 && sizeof(struct sockaddr_storage) >= sizeof(struct sockaddr_in) &&
           INET6_ADDRSTRLEN == 46 && INET_ADDRSTRLEN == 16;
}

int main(void) {
    OUT[0] = t_pton4();
    OUT[1] = t_pton6();
    OUT[2] = t_pton6_bad();
    OUT[3] = t_ntop6();
    OUT[4] = t_ntop_misc();
    OUT[5] = t_macros();
    OUT[6] = 0xAA;
    return 0;
}
