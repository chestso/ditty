/* sse.h - Server-Sent Events incremental parser
 *
 * Character-level state machine over the transport's body stream —
 * the mudlark no-regex principle. Feed it bytes as they arrive from
 * http_read_body(); it emits complete events (event:, data:, id:) with
 * zero allocation in steady state.
 */

#ifndef HTTP_SSE_H
#define HTTP_SSE_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stddef.h>

typedef struct HttpSseParser HttpSseParser;

typedef struct HttpSseEvent
{
    const char *event; /* "event:" field or NULL (default "message") */
    const char *data;  /* joined "data:" fields (newline-joined) */
    const char *id;    /* "id:" field or NULL */
} HttpSseEvent;

/* Resettable parser; one instance per streaming connection. */
HttpSseParser *http_sse_new(void);
void http_sse_free(HttpSseParser *p);
void http_sse_reset(HttpSseParser *p);

/* Feed raw bytes. Returns 1 when a complete event was emitted (copied
 * into *out, valid until the next http_sse_feed call), 0 = need more
 * bytes, -1 = malformed stream. */
int http_sse_feed(HttpSseParser *p, const char *buf, size_t len, HttpSseEvent *out);

#ifdef __cplusplus
}
#endif

#endif // HTTP_SSE_H
