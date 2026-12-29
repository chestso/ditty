/* http_buf.c - the shared growable byte buffer (see include/ditty/http.h). */

#include "../include/ditty/http.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

void http_buf_free(HttpBuf *b)
{
    if (!b)
        return;
    free(b->p);
    b->p = NULL;
    b->len = 0;
    b->cap = 0;
    b->failed = 0;
}

void http_buf_reset(HttpBuf *b)
{
    if (!b)
        return;
    b->len = 0;
    b->failed = 0;
    if (b->p)
        b->p[0] = '\0';
}

int http_buf_grow(HttpBuf *b, size_t extra)
{
    if (!b || b->failed)
        return -1;
    if (extra > SIZE_MAX - b->len - 1) {
        b->failed = 1;
        return -1;
    }
    size_t need = b->len + extra + 1;
    if (need <= b->cap)
        return 0;
    size_t ncap = b->cap ? b->cap : 256;
    while (ncap < need) {
        if (ncap > SIZE_MAX / 2) {
            ncap = need;
            break;
        }
        ncap *= 2;
    }
    char *np = realloc(b->p, ncap);
    if (!np) {
        b->failed = 1;
        return -1;
    }
    b->p = np;
    b->cap = ncap;
    np[b->len] = '\0';
    return 0;
}

void http_buf_add(HttpBuf *b, const char *s, size_t n)
{
    if (!b || !s || n == 0)
        return;
    if (http_buf_grow(b, n) != 0)
        return;
    memcpy(b->p + b->len, s, n);
    b->len += n;
    b->p[b->len] = '\0';
}

void http_buf_puts(HttpBuf *b, const char *s)
{
    if (s)
        http_buf_add(b, s, strlen(s));
}

void http_buf_putc(HttpBuf *b, char c)
{
    if (!b || b->failed)
        return;
    if (http_buf_grow(b, 1) != 0)
        return;
    b->p[b->len++] = c;
    b->p[b->len] = '\0';
}

int http_buf_ok(const HttpBuf *b)
{
    return !b || !b->failed;
}

char *http_buf_detach(HttpBuf *b)
{
    if (!b)
        return NULL;
    char *p = b->p;
    if (p)
        p[b->len] = '\0';
    b->p = NULL;
    b->len = 0;
    b->cap = 0;
    b->failed = 0;
    return p;
}
