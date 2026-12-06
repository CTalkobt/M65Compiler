#pragma cc45 no_zp_save
/* test_namespace_xemu.c - namespaces (#813): members named a::b::x, mangled
 * a__b__x, looked up in their namespace, the enclosing ones, then the file
 *
 * Expected at $C0C0: 01 x 14, AA
 */
#define R(i) (*(volatile unsigned char *)(0xC0C0 + (i)))
typedef unsigned char u8;

u8 volume = 1;                  /* the file's */
static u8 calls;
u8 helper(void) { return 50; }

namespace snd {
    u8 volume = 7;              /* snd::volume, hides the file's in snd */
    u8 table[3] = {1, 2, 3};
    u8 init(u8 v);              /* a prototype: defined below */
    u8 get(void) { return volume; }   /* snd's */
    u8 file_volume(void) { return ::volume; }
    u8 helper(void) { return 60; }
    u8 twice(void) { return helper() + ::helper(); }
    u8 (*hook)(void) = get;     /* a function pointer to a member */
    namespace mix {             /* nested */
        u8 level = 3;
        u8 get(void) { return level + volume; }   /* mix's level, snd's volume */
        u8 count(u8 n) { calls++; return n ? count(n - 1) + 1 : 0; }   /* recursion */
    }
}

namespace gfx {
    u8 volume = 9;              /* another namespace's volume */
    u8 init(u8 v) { return v * 2; }
}

namespace snd {                 /* reopened */
    u8 init(u8 v) { volume = v; return mix::get(); }
    u8 sum(void) { u8 s = 0, i; for (i = 0; i < 3; i++) s += table[i]; return s; }
}

namespace a::b {                /* a::b at once */
    u8 deep = 11;
}

static void check(u8 i, u8 ok) { R(i) = ok ? 1 : 0x80 | i; }

void main(void) {
    check(0, snd::volume == 7 && gfx::volume == 9 && ::volume == 1);
    check(1, snd::get() == 7);
    check(2, snd::file_volume() == 1);
    check(3, snd::twice() == 110);
    check(4, snd::hook() == 7);
    check(5, snd::mix::level == 3 && snd::mix::get() == 10);
    check(6, snd::init(20) == 23 && snd::volume == 20);
    check(7, gfx::init(4) == 8);
    check(8, snd::sum() == 6);
    check(9, a::b::deep == 11);
    check(10, snd::mix::count(4) == 4 && calls == 5);
    snd::table[1] = 40;          /* an element of a member */
    check(11, snd::sum() == 44);
    {
        u8 volume = 100;        /* a local hides everything */
        check(12, volume == 100);
    }
    u8 *p = &snd::volume;        /* its address */
    *p = 5;
    check(13, snd::get() == 5);
    R(14) = 0xAA;
}
