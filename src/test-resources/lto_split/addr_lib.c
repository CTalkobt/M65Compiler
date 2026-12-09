/* lto_split/addr_lib.c — compound assignments through a pointer at a
 * constant address (the IR's `store i8 %4, @$A0D2`), inlined into
 * addr_main.c at link time: no .extern for the address (#1095) */
void compound(void) { unsigned char *p = (unsigned char *)0xA0D2; *p ^= 0x0F; *p |= 0x80; }
