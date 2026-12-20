// Test: __regs (#770): a struct or union result of 1, 2 or 4 bytes in A, X,
// Y, Z, not through __sret: its returns (a local, a global, through a
// pointer, another __regs call, a branch, a stack frame, hand-written
// assembly) and its callers (a variable, a global, through a pointer, an
// array element, a member, a by-value argument) agree on it.
//
// Expected at $C0C0: 01 x 15, AA

#define RESULT(i) (*(volatile unsigned char *)(0xC0C0 + (i)))
struct pt { unsigned char x, y; };
typedef struct { unsigned int lo, hi; } pair16;
union u2 { unsigned int w; unsigned char b[2]; };
struct one { signed char v; };

__regs struct pt mk(unsigned char a, unsigned char b) { struct pt p; p.x = a; p.y = b; return p; }
__regs pair16 mkp(unsigned int a) { pair16 p = { a, a + 1000 }; return p; }
__regs union u2 mku(unsigned int w) { union u2 u; u.w = w; return u; }
__regs struct one neg(signed char a) { struct one o = { -a }; return o; }
__regs struct pt swap(struct pt p) { return mk(p.y, p.x); }          /* another's result, by-value arg */
__regs struct pt pick(unsigned char c) { struct pt a = {1, 2}, b = {3, 4}; if (c) return a; return b; }
struct pt gp = { 9, 8 };
__regs struct pt fromGlobal(void) { return gp; }
__regs struct pt viaPtr(const struct pt* q) { return *q; }
/* a stack frame (recursion) */
#pragma cc45 recurse
__regs struct pt rec(unsigned char n) {
    unsigned char t[3]; t[0] = n; t[1] = n + 1; t[2] = n + 2;
    if (n == 0) return mk(t[1], t[2]);
    struct pt r = rec(n - 1); r.x += t[0]; return r;
}
/* hand-written: A = x, X = y */
__naked __regs struct pt asmPt(void) { __asm__("lda #$21\n ldx #$43\n rts"); }
unsigned char sum(struct pt p) { return p.x + p.y; }

struct pt arr[3];
void main(void) {
    struct pt p, *pp = &arr[1];
    unsigned char i = 2;
    p = mk(3, 4);                       RESULT(0) = p.x == 3 && p.y == 4;
    pair16 q = mkp(500);                RESULT(1) = q.lo == 500 && q.hi == 1500;
    union u2 u = mku(0x1234);           RESULT(2) = u.b[0] == 0x34 && u.b[1] == 0x12;
    RESULT(3) = neg(5).v == -5;
    p = swap(mk(1, 2));                 RESULT(4) = p.x == 2 && p.y == 1;
    RESULT(5) = pick(1).y == 2 && pick(0).x == 3;
    RESULT(6) = fromGlobal().x == 9;
    RESULT(7) = viaPtr(&gp).y == 8;
    p = rec(3);                         RESULT(8) = p.x == 1 + 6 && p.y == 2;
    p = asmPt();                        RESULT(9) = p.x == 0x21 && p.y == 0x43;
    *pp = mk(5, 6);                     RESULT(10) = arr[1].x == 5 && arr[1].y == 6;
    arr[i] = mk(7, 8);                  RESULT(11) = arr[2].y == 8 && arr[1].y == 6;
    RESULT(12) = sum(mk(10, 20)) == 30;
    RESULT(13) = mk(1, 2).x + mk(3, 4).y == 5;
    RESULT(14) = mkp(1).hi == 1001;
    RESULT(15) = 0xAA;
}
