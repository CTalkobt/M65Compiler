/* lto_inline/main.c: calls lib.c's functions (#1056, link-time inlining, B7)
 * Results at $C0C0: 01 each, $AA after */
#define OUT ((volatile unsigned char *)0xC0C0)
unsigned char clampc(unsigned char v);
int twice(int x);
void count(void);
unsigned char pick(unsigned char *p, unsigned char i);
long widen(unsigned char hi);
unsigned char get_hidden(void);
unsigned char next_id(void);
unsigned char weak_one(void);
unsigned char get_hidden_field(void);
unsigned char get_shelf_x(void);
extern unsigned int calls;

unsigned char lim = 50;
volatile unsigned char in[4] = {10, 70, 50, 51};
unsigned char tab[5] = {5, 6, 7, 8, 9};

int main(void) {
    unsigned char k, s = 0;
    for (k = 0; k < 9; k++) OUT[k] = 0;
    for (k = 0; k < 4; k++) { s += clampc(in[k]); count(); }
    OUT[0] = s == 10 + 50 + 50 + 50 ? 1 : 2;
    OUT[1] = twice(s) == 320 && calls == 4 ? 1 : 2;
    OUT[2] = pick(tab, 3) + pick(tab, in[0] - 10) == 8 + 5 ? 1 : 2;
    OUT[3] = widen(in[1]) == 0x460000L ? 1 : 2;
    OUT[4] = get_hidden() == 9 ? 1 : 2;
    OUT[5] = next_id() == 1 && next_id() == 2 ? 1 : 2;
    OUT[6] = weak_one() == 1 ? 1 : 2;
    OUT[7] = get_hidden_field() == 4 && get_shelf_x() == 7 ? 1 : 2;
    OUT[8] = 0xAA;
    return 0;
}
