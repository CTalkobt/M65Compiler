/* test_builtin_nodecl_xemu.c — the __builtin_ library functions with no
 * #include (#891): each needs no declaration, as in GCC
 *
 * Results at $C0C0 (01 = pass):
 *   [0] __builtin_memcpy, __builtin_memcmp (sign of the result)
 *   [1] __builtin_strlen, __builtin_strcpy, __builtin_strcmp
 *   [2] __builtin_strncpy, __builtin_strcat, __builtin_strchr, __builtin_strstr
 *   [3] __builtin_malloc, __builtin_calloc, __builtin_realloc, __builtin_free
 *   [4] __builtin_alloca, __builtin_memset, __builtin_memmove
 *   [5] $AA sentinel
 */
#define OUT ((volatile unsigned char *)0xC0C0)

char a[16], b[16];

static int test_mem(void) {
    int i;
    for (i = 0; i < 8; i++) b[i] = (char)(i + 1);
    if (__builtin_memcpy(a, b, 8) != a) return 0;
    for (i = 0; i < 8; i++) if (a[i] != i + 1) return 0;
    if (__builtin_memcmp(a, b, 8) != 0) return 0;
    a[3] = 0;
    if (__builtin_memcmp(a, b, 8) >= 0) return 0;
    if (__builtin_memcmp(b, a, 8) <= 0) return 0;
    return 1;
}

static int test_str(void) {
    if (__builtin_strcpy(a, "HELLO") != a) return 0;
    if (__builtin_strlen(a) != 5) return 0;
    if (__builtin_strcmp(a, "HELLO") != 0) return 0;
    if (__builtin_strcmp(a, "HELP") >= 0) return 0;
    if (__builtin_strcmp("HELP", a) <= 0) return 0;
    return 1;
}

static int test_str2(void) {
    char *p;
    __builtin_strncpy(b, "ABCDEF", 3);
    b[3] = 0;
    if (__builtin_strcmp(b, "ABC") != 0) return 0;
    __builtin_strcat(b, "XYZ");
    if (__builtin_strcmp(b, "ABCXYZ") != 0) return 0;
    p = __builtin_strchr(b, 'X');
    if (p != b + 3) return 0;
    if (__builtin_strchr(b, 'Q') != 0) return 0;
    if (__builtin_strstr(b, "CX") != b + 2) return 0;
    if (__builtin_strstr(b, "XA") != 0) return 0;
    return 1;
}

static int test_heap(void) {
    char *p = __builtin_malloc(10);
    char *q;
    int i, ok = 1;
    if (!p) return 0;
    for (i = 0; i < 10; i++) p[i] = (char)i;
    p = __builtin_realloc(p, 40);
    if (!p) return 0;
    for (i = 0; i < 10; i++) if (p[i] != i) ok = 0;
    q = __builtin_calloc(4, 5);
    if (!q) return 0;
    for (i = 0; i < 20; i++) if (q[i]) ok = 0;
    __builtin_free(q);
    __builtin_free(p);
    return ok;
}

static int test_misc(void) {
    char *s = __builtin_alloca(8);
    int i;
    __builtin_memset(s, 'Z', 7);
    s[7] = 0;
    if (__builtin_strlen(s) != 7) return 0;
    __builtin_memmove(s + 1, s, 3);
    s[0] = 'A';
    if (__builtin_strcmp(s, "AZZZZZZ") != 0) return 0;
    for (i = 0; i < 7; i++) if (s[i] != (i ? 'Z' : 'A')) return 0;
    return 1;
}

int main(void) {
    OUT[0] = test_mem();
    OUT[1] = test_str();
    OUT[2] = test_str2();
    OUT[3] = test_heap();
    OUT[4] = test_misc();
    OUT[5] = 0xAA;
    return 0;
}
