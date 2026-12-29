/* inflate.h - gzip/deflate body decoder (RFC 1950/1951/1952), pure and
 * incremental.
 *
 * Why hand-rolled: the transport asks for compressed bodies and must be
 * able to read them, and the house rule is zero dependencies — zlib stays
 * out unless the tree already links it, and it does not. Pure module: no
 * I/O, no globals, no thread state; every failure names its reason through
 * a borrowed static string (the one exception is the OOM reason, exported
 * as HTTP_INFLATE_E_OOM so the transport can map it to ERR_NOMEM).
 *
 * Three framings are spoken, the DEFLATE block machine underneath them
 * being shared:
 *
 *   gzip    RFC 1952 members, CRC32+ISIZE per member, concatenated
 *           members (http_inflate_new);
 *   deflate `Content-Encoding: deflate`, ONE RFC 1951 stream whose framing
 *           is sniffed from its first two bytes (http_inflate_new_deflate):
 *           a valid RFC 1950 zlib header selects the zlib framing (header
 *           consumed, Adler-32 verified at the end; the FDICT flag is
 *           refused), anything else is raw DEFLATE starting on those two
 *           bytes. HTTP's `deflate` means zlib but the wild sends both;
 *           a raw stream that happens to satisfy the zlib header check is
 *           decoded as zlib and its checksum then names the mismatch.
 *           One stream: bytes past the end are a named error.
 *
 * Streaming shape — the connection pulls:
 *
 *   inf = http_inflate_new(max_out);           (or http_inflate_new_deflate)
 *   while (wire bytes pending)      http_inflate_feed(inf, chunk, n, &err);
 *   while (caller wants output)     http_inflate_drain(inf, buf, cap, &err);
 *   at the wire body's framing end  http_inflate_finish(inf, &err);
 *
 * feed() decodes greedily whatever the input allows; drain() moves decoded
 * bytes to the caller (what is produced but undrained is held internally,
 * bounded by max_out); finish() runs when the FRAMING of the compressed
 * stream ended — it verifies the stream truly ended where it should (every
 * gzip member complete, the deflate stream whole and nothing trailing) and
 * flips done. A sticky error repeats its reason on every later call and
 * poisons finish().
 *
 * The bomb backstop: max_out bounds TOTAL decoded bytes of the stream;
 * exceeding it mid-decode is a named error, never an allocation blowup.
 * Production callers keep their tighter budgets anyway (the fetch's body
 * cap counts DECODED bytes and trips first); http_inflate_new takes the
 * ceiling the transport itself imposes.
 */

#ifndef HTTP_INFLATE_H
#define HTTP_INFLATE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The OOM reason, exported for the transport's status mapping. */
#define HTTP_INFLATE_E_OOM "out of memory"

typedef struct HttpInflate HttpInflate;

/* Create a gzip decoder bounded at max_out total decoded bytes. NULL on
 * OOM. */
HttpInflate *http_inflate_new(size_t max_out);

/* Create a `Content-Encoding: deflate` decoder bounded at max_out total
 * decoded bytes: one RFC 1951 stream, zlib-framed (RFC 1950) when the
 * first two bytes are a valid zlib header, otherwise raw. NULL on OOM. */
HttpInflate *http_inflate_new_deflate(size_t max_out);

/* Push compressed bytes in (any chunking). Returns 0, or -1 with *err
 * naming the reason (a truncated input is NOT an error here — it is the
 * normal mid-stream stall; only corruption, caps and memory are). */
int http_inflate_feed(HttpInflate *, const uint8_t *in, size_t len,
                      const char **err);

/* Drain up to cap decoded bytes into out. >0 = produced, 0 = nothing
 * available now (need more input, or done), -1 = fatal (*err names it). */
long http_inflate_drain(HttpInflate *, uint8_t *out, size_t cap,
                        const char **err);

/* The wire body reached its framing end: verify the stream ended cleanly
 * (gzip: all fed members complete; deflate: the single stream whole and
 * nothing trailing) and flip done. Returns 0, or -1 with *err ("truncated
 * gzip stream", trailing garbage, an empty stream…). Call exactly once, at
 * the framing end. */
int http_inflate_finish(HttpInflate *, const char **err);

/* Bytes currently allocated for decode history (tests assert the bound). */
size_t http_inflate_history_cap(const HttpInflate *);

/* 1 once finish() has verified the stream. */
int http_inflate_done(const HttpInflate *);

void http_inflate_free(HttpInflate *);

#ifdef __cplusplus
}
#endif

#endif /* HTTP_INFLATE_H */
