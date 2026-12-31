_Static_assert(1, "this should pass");

/* a char operand is promoted: the sum is an int (#1345: 300 + (unsigned
   char)200 folded to 244, the char's type kept) */
_Static_assert(300 + (unsigned char)200 == 500, "char promoted in +");
_Static_assert(65 + (unsigned char)(64 * 3) == 257, "char cast of a product promoted");
_Static_assert((unsigned char)200 + (unsigned char)100 == 300, "two chars: an int");
_Static_assert((signed char)-3 * 100 == -300, "signed char promoted in *");
_Static_assert(((unsigned char)250 << 2) == 1000, "char promoted in <<");

int main() {
    _Static_assert(2 + 2 == 4, "math works");
    return 0;
}
