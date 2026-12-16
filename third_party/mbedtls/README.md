# Mbed TLS

The `library` and `include` folders and the `LICENSE` of Mbed TLS 3.6.8,
unchanged, from the release archive `mbedtls-3.6.8.tar.bz2` at
https://github.com/Mbed-TLS/mbedtls/releases/tag/mbedtls-3.6.8
(SHA-256 `bc54b818e87f49c0b3281dd85d24adaede0e63b4e822e3fbd49c005a38b9595b`).
Both folders match the tag `v3.6.8` of the repository file for file. The
archive's tests, programs, documentation and build files are left out, and
this file and `VERSION` are added.

Festina's tls kit is built from it (specification.md 3.27 and section 6),
by `scripts/test.sh`, with the library's default configuration. Mbed TLS
is under the Apache-2.0 or the GPL-2.0-or-later license, at the user's
choice; Festina takes it under Apache-2.0.

To move to a later 3.6 release, replace the two folders and `LICENSE`
from that release's archive and write its number in `VERSION`, which
makes the build compile the library again. Festina stays on the 3.6
line, the long-term support branch; a new major version changes the
interface and is taken on purpose.
