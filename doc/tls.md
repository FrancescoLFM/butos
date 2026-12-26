# TLS on butos

`wget` fetches `https://` URLs with Mbed TLS 4.1.2 (branch 4.1, long term support),
vendored in `ports/mbedtls/src` (see `ports/mbedtls/VERSION`; license Apache-2.0 or
GPL-2.0-or-later).

```
wget https://example.com/
wget --ca-certificate=/root/my-ca.pem https://my.server/
wget --no-check-certificate https://self.signed/      # not authenticated: only for tests
```

## What is supported

* TLS 1.2 and 1.3; key exchange ECDHE (X25519, P-256, P-384, P-521); AES-GCM and
  ChaCha20-Poly1305; certificates RSA and ECDSA with SHA-256 or better.
* The certificate must be valid now (the clock comes from the CMOS), for the name or
  address in the URL, and lead to an authority in `/etc/ssl/cert.pem`. Otherwise `wget`
  sends nothing and exits with status 5.
* If the answer has no length, only the end announced by TLS (`close_notify`) counts as
  its end: a connection simply cut is an error (status 4).

Not there: TLS 1.0/1.1, CBC suites, session resumption, client certificates, and any check
of **revocation** (OCSP, CRL): a certificate revoked by its authority is still accepted.
`httpd` only speaks HTTP.

## Pieces

* `ports/mbedtls/config/`: the two configuration headers used instead of Mbed TLS's own
  (`mbedtls_config.h` for TLS and X.509, `crypto_config.h` for the cryptography).
* `ports/mbedtls/makefile` builds `build/libmbedtls.a`; the sources are not modified.
  Nothing is installed in butos: the library is linked into the programs. To use it from
  another program include `ports/mbedtls/mbedtls.mk` in its makefile, as
  `userland/net/wget/makefile` does.
* `userland/net/wget/tls.c`: handshake, checks, errors; `conn.c`: the buffered connection
  under HTTP, plain or TLS.
* `rootfs/etc/ssl/cert.pem`: Mozilla's authorities as published by
  https://curl.se/docs/caextract.html. They change: download the file again now and then.
* `src/libs/random.c`: the kernel generator behind `/dev/urandom`, which seeds the one of
  the library. ChaCha20, keyed from a BLAKE2s pool that collects RDRAND, the jitter of the
  time stamp counter measured at boot and the time of every interrupt. A line on the
  console warns if at boot there was neither RDRAND nor enough jitter. `make run` turns
  RDRAND on in the CPU of QEMU.

## Tests

`tests/net/https.c` runs TLS servers built with the same library on the loopback: both
versions, redirections, cut connections, and certificates that must be refused. Its keys are
in `tests/net/certs.h`, written by `tests/net/gencerts.sh`.

## Updating Mbed TLS

Get a release of the 4.1 branch, check its sha256, replace in `ports/mbedtls/src` the
directories `library`, `include` and, under `tf-psa-crypto`, `core`, `dispatch`, `extras`,
`include`, `platform`, `utilities` and `drivers/builtin`; update `VERSION`; run `make test`.
Security fixes come out a few times a year.
