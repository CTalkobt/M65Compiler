/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* http_call.c — <http.h>'s calls of the program's functions (#880): http.s45
 * (the ZP convention in either library) calls these, and they call the
 * program's in the program's convention (ZP or stack, as this file is built) */
#include <http.h>

void (*http_header)(void *ctx, const char *line);
http_body_fn __http_body;               /* http_get's body and ctx */
void *__http_ctx;

__fastcall__ void __http_call_header(const char *line) {
    if (http_header) http_header(__http_ctx, line);
}

__fastcall__ signed int __http_call_body(const unsigned char *data, unsigned int len) {
    return __http_body ? __http_body(__http_ctx, data, len) : 0;
}
