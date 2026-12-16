/* What the tls kit changes in Mbed TLS's own configuration, which is
 * otherwise the library's default (specification.md section 6). Whatever
 * is compiled with Mbed TLS's headers names this file as
 * MBEDTLS_USER_CONFIG_FILE, so that all of it agrees.
 *
 * Requests to other servers (3.21) run on the runtime's pool, several at
 * a time and beside the program's own thread, so the library guards what
 * its connections share. */
#ifndef FESTKIT_TLS_CONFIG_H
#define FESTKIT_TLS_CONFIG_H

#define MBEDTLS_THREADING_C
#define MBEDTLS_THREADING_PTHREAD

/* The library's tests of itself, which nothing here runs, keep counts in
 * its arithmetic that every thread would write to with no guard. */
#undef MBEDTLS_SELF_TEST

#endif
