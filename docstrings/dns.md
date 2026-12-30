# DNS

Name resolution (the `dns` module). Granted by the host with
`lisp_register_dns(L, policy)`; the `ditty` CLI grants it by default.
With the host policy `LISP_NET_PUBLIC_ONLY`, `dns:resolve` lists only
public addresses; scripts cannot relax that floor.

Answers are cached per interpreter: a fixed table of 8 entries with up to
16 addresses each, keyed by host (case-insensitive) and port, expiring after
60 seconds. A failed resolve is not cached. The resolver order is preserved;
connect policy (`PUBLIC_ONLY`, family filters) is applied to every answer.

## `dns:resolve`

Resolve a host name to numeric address strings.

### Parameters

- `host` - Host name or numeric address (string). Non-ASCII names are
  converted to their ASCII A-label (punycode) form first.
- `:family` (optional) - `:v4`, `:v6`, or `:any` (the default).
- `:fresh` (optional) - When truthy, skip the cached answer and ask the
  resolver again.

### Returns

A list of numeric address strings (`"93.184.215.14"`,
`"2606:2800:..."`) in resolver order. Returns `nil` when the name resolved
but had no addresses of the requested family.

### Errors

Signals `network-error` with `error-data` set to `:dns` when the name cannot
be encoded or resolved.

### Examples

```lisp
(dns:resolve "example.com")
; => ("93.184.215.14" "2606:2800:...")

(dns:resolve "bücher.example" :family :v4)
(dns:resolve "example.com" :fresh #t)
```

## `dns:flush`

Drop every cached DNS answer for this interpreter.

### Returns

`nil`.

### Examples

```lisp
(dns:flush)
```

## `dns:public?`

Test whether a numeric address is globally routable unicast.

### Parameters

- `address` - Numeric IPv4 or IPv6 address string (bracketed IPv6 accepted).

### Returns

`#t` when the address is public (not loopback, private, link-local, CGNAT,
documentation, benchmarking, multicast or reserved), `#f` otherwise. Invalid
address text is not public.

### Examples

```lisp
(dns:public? "10.0.0.1")      ; => nil
(dns:public? "127.0.0.1")    ; => nil
(dns:public? "8.8.8.8")      ; => #t
(dns:public? "::1")          ; => nil
(dns:public? "2606:4700::1111") ; => #t
```
