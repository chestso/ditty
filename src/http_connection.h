/* http_connection.h - HttpConnection struct, shared between http_transport.c
 * and http_socket.c
 *
 * http_transport.c owns the connection lifecycle and the keep-alive pool;
 * http_socket.c owns sockets and framing and needs field access. Keep this
 * in sync if fields change — it is included by both files (each defines
 * HTTP_TRANSPORT_LAYOUT_HERE before the include).
 *
 * Memory model (memory-reuse principle): every buffer here is
 * allocated once per connection (or is a fixed field) and reused
 * across reads. Nothing is allocated per read, per chunk, or per
 * SSE event.
 */

#ifndef HTTP_CONNECTION_LAYOUT_H
#define HTTP_CONNECTION_LAYOUT_H

#ifdef HTTP_TRANSPORT_LAYOUT_HERE

#include "http_internal.h" /* HTTP_ERR_DETAIL_MAX */

/* The armed gzip decoder (opaque here; inflate.h defines it in the two
 * translation units that create/free/drive it). */
struct HttpInflate;

/* sockaddr_storage for the async-connect target (guarded: the
 * includer's platform headers define it; MSVC/MinGW via winsock2,
 * POSIX via sys/socket.h — both already included by the two .c
 * files before this header). */
#ifndef _WIN32
#include <sys/socket.h>
#else
#include <winsock2.h>
#endif

/* Connection phase: HttpConnPhase is the internal enum (http_internal.h);
 * the connection's `phase` field is one of its values (IDLE -> CONNECTING
 * -> HANDSHAKE -> SENDING -> READING). */

/* How many addresses of one hostname the connect walk will hold. A
 * name resolving to more than this is walked up to the cap (the tail
 * is unreachable anyway once an earlier address answers). Fixed, in
 * the connection — no per-connect allocation (memory-reuse). */
#define HTTP_CONNECT_MAX_ADDRS 8

/* Response-head protocol bound (status line + headers). The growable
 * head buffer is capped here; a peer past it is refused by name. */
#define HTTP_RESPONSE_HEAD_MAX (64u * 1024u)

struct HttpConnection
{
    int fd;
    /* Opaque backend context, or NULL for plain HTTP — and NOT a
     * completion flag: the handshake phase creates it on its first
     * attempt, so it is non-NULL while the handshake is still in flight.
     * `phase` is what says whether the handshake finished, and the phase
     * machine is the only path into SENDING, so the read/write dispatch
     * below (which routes on this field) is never reached early. */
    void *tls_ctx;
    const HttpTlsBackend *tls;
    HttpResponse resp;
    int http_minor; /* the response head's real minor: "1.1" was
                       hard-coded into the wire tap before the head
                       parser learned to keep it; the reuse verdict
                       needs it too (an HTTP/1.0 answer needs an
                       explicit keep-alive) */

    /* The response's Content-Encoding, captured inline in parse_head
     * (raw value trimmed, "" = absent). Same reason the reuse verdict
     * below is inline and never read back from the retained-header
     * store: the store is capped, and a negotiation verdict that read
     * there could miss the header past the cap. A second Content-Encoding
     * header is refused at capture — two claims are one claim this client
     * cannot honour truthfully. Reset per exchange. */
    char content_encoding[HTTP_RESPONSE_HEADER_VALUE_MAX + 1];

    /* Gzip-exchange state: when the head's verdict armed one, `gz` is
     * THIS exchange's decoder — http_read_body feeds the untouched inner
     * reader's wire bytes into it and hands decoded bytes to the caller,
     * so every consumer above stays unaware. gz_stage is that pull's
     * fixed buffer (memory-reuse: nothing allocated per read);
     * gz_end_checked records that finish() ran and verified the stream
     * at the framing end. Reset per exchange; freed at close. */
    struct HttpInflate *gz;
    unsigned char gz_stage[4096];
    size_t gz_stage_len, gz_stage_off; /* wire bytes not yet fed */
    int gz_end_checked;
    /* The reuse verdict, computed INLINE in parse_head's header loop
     * next to Transfer-Encoding / Content-Length — never read back
     * from the retained-header store, which keeps only the first 24
     * headers, so a `Connection: close` past the cap would silently
     * read as "reuse" (the unsafe direction) if the verdict looked
     * there. reuse_ok: the response allows a second exchange. The
     * framing end is NOT a flag here — http_socket_body_framing_end
     * derives it from the body state, so no reset or error path can
     * forget to clear it. ka_hint_s: the optional `Keep-Alive:
     * timeout=N` hint, 0 = none; it tightens the pool's idle window
     * per connection. Both reset per exchange. */
    int reuse_ok;
    int ka_hint_s;

    /* Set when the connection came OUT of the pool (an acquire that
     * found a matching key inside the window): the stale-reuse
     * redial's trigger is REUSED-and-failed-before-a-response-byte,
     * and this is its "reused" half. Cleared by the redial itself (a
     * second failure is final) and by the first response byte
     * landing. */
    int redial_ok;
    int port;                  /* connect port (the failure detail's target) */
    unsigned connect_policy;   /* HTTP_CONNECT_POLICY_* bits: resolved addresses
                                * are filtered per connection before the
                                * walk (address cache stays unfiltered) */
    int connect_timeout_ms;    /* per-address connect budget (ms) */
    int handshake_timeout_ms;  /* TLS handshake budget (ms); 0 = off */
    int keepalive;             /* 1 = omit Connection: close, allow pooling */
    HttpConnection *free_next; /* client free list link */
    char host[256];            /* Host header value of the serialized request
                                   (http_host_header_value, set at queue time
                                   when the scheme — tls != NULL — is known). */
    char tls_host[256];        /* bare hostname (no port): TLS SNI + cert
                                   verification target. The async handshake
                                   path must NOT feed a ported value to the
                                   TLS backend (SNI/cert name mismatch fails
                                   it). */
    int body_started;          /* response head fully parsed */
    int phase;                 /* HTTP_CONN_* — see the enum above */

    /* Connect walk (the bounded address walk in http_socket.c). A
     * hostname resolves to a list; the connect dials them one at a
     * time and moves on when one goes silent for the per-address
     * budget (connect_timeout_ms), so a dead IPv6 address on an
     * IPv4-only network costs a second instead of the OS's two-minute
     * timeout. addr_len is the current attempt's sockaddr length and
     * doubles as the "connect in progress / completion probe target"
     * flag the step reads (0 = not connecting). */
    struct sockaddr_storage conn_addrs[HTTP_CONNECT_MAX_ADDRS];
    unsigned conn_addr_lens[HTTP_CONNECT_MAX_ADDRS];
    int conn_n_addrs;
    int conn_addr_idx;      /* current attempt index */
    unsigned addr_len;      /* current attempt's sockaddr length; 0 = none */
    double conn_attempt_t0; /* monotonic start of the current attempt */
    /* One failure line per walk address, filled as the walk abandons that
     * attempt (slot = the address index), so the exhaustion summary names
     * EVERY attempt and its address. The per-attempt notices reach the UI
     * wire tap only; a tool worker's error text is just the summary, so
     * "all 2 attempts failed" has to say what each one said. Reset with
     * the rest of the walk state at resolve. */
    char conn_attempt_reason[HTTP_CONNECT_MAX_ADDRS][96];

    /* Owned request buffer (memory-reuse principle: one allocation
     * per connection, grown geometrically, reused across request
     * rounds — the request rides here instead of a per-request
     * malloc/free). req_off = bytes already on the wire. */
    char *req_buf;
    size_t req_len; /* serialized bytes of the current request */
    size_t req_off; /* bytes sent so far */
    size_t req_cap;

    /* The handshake phase (HTTP_CONN_HANDSHAKE): the budget's start stamp,
     * armed when the phase is entered, and the direction the backend last
     * asked for — the interest the loop waits on. Both are the
     * connection's, not a backend's: the deadline has one author
     * (http_handshake_left over hs_t0) and the interest one reader
     * (http_connection_source). */
    double hs_t0;
    int hs_want_write;

    unsigned want;     /* HTTP_IO_*: what the last blocked I/O needs */
    uint64_t progress; /* bytes moved; never reset while connected */

    /* Response-head accumulation: the head lands in a growable,
     * connection-owned buffer (geometric growth, capacity reused across
     * exchanges on a pooled connection, capped at HTTP_RESPONSE_HEAD_MAX).
     * Modern CSP-heavy heads routinely pass 4 KB; the cap is a protocol
     * bound, not a buffer size. scratch stays the fixed body staging /
     * pending window: once the terminating blank line is found, any body
     * bytes that arrived with it are moved here. head_pump reads at most
     * sizeof(scratch) bytes per round, so those pending bytes always fit
     * scratch. */
    char *head;
    size_t head_len; /* bytes accumulated (before parse) */
    size_t head_cap; /* allocated capacity, kept across exchanges */
    char scratch[4096];
    size_t scratch_len; /* bytes in scratch (pending body after the head) */
    size_t pending_len; /* body bytes buffered in scratch (after) */

    /* Wire-tap correlation ids: conn_id is
     * monotonic per process, never reused (assigned at allocation);
     * xchg counts requests queued on this connection, 1-based,
     * bumped at http_request_queue time (1 today — one exchange per
     * connection — but the field exists now so correlation never
     * depends on the one-exchange pattern). */
    long conn_id;
    long xchg;

    /* Body accounting */
    long long body_read; /* decoded body bytes delivered so far */
    HttpStatus err;      /* last error, for diagnostics */

    /* Human-readable reason for the most recent failure (the
     * always-set contract: every ERR_* path fills this before
     * returning; see http_connection_last_error). Fixed size —
     * diagnostics are never heap on the transport (memory-reuse
     * principle). Cleared by reset_response_state (a new exchange
     * clears the old failure). */
    char err_detail[HTTP_ERR_DETAIL_MAX];

    /* chunked-transfer dechunk state machine (byte-at-a-time so the
     * phase-4 event loop can feed it the same way tests do) */
    int chunk_remaining; /* bytes left in the current chunk */
    int chunk_state;
    /* Trailer scan state: whether the current trailer line has been
     * empty so far (only CRLF so far). The final CRLF of the chunked
     * body is an empty trailer line. */
    int trailer_line_empty;

    /* Retained response headers (head + chunked trailers) for
     * http_response_header. resp_head_hdr_n is how many were captured
     * from the HEAD — the wire recorder logs the head and the trailer
     * groups separately (trailers are the ones after that index).
     * Fixed-size, in the connection (memory-reuse: nothing allocated
     * per header). */
    HttpResponseHeader resp_hdrs[HTTP_RESPONSE_HEADERS_MAX];
    size_t resp_hdr_n;
    size_t resp_head_hdr_n;

    /* Trailer-line assembly: the de-chunker's CHUNK_TRAILER state
     * accumulates one trailer line here (bounded) and stores it as a
     * response header when the line ends. */
    char trailer_line[HTTP_RESPONSE_HEADER_NAME_MAX + HTTP_RESPONSE_HEADER_VALUE_MAX + 4];
    size_t trailer_len;
};

#endif /* HTTP_TRANSPORT_LAYOUT_HERE */
#endif /* HTTP_CONNECTION_LAYOUT_H */
