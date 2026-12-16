/* Certificates for the tests, made with Mbed TLS: an authority of the
 * tests' own, and what it signs. Nothing here is trusted by anything but
 * the tests that name these files. */
#ifndef TESTS_CERTS_H
#define TESTS_CERTS_H

#include <stdbool.h>

/* Writes into `folder`, which exists:
 *   ca.pem                    the tests' authority
 *   other-ca.pem              an authority that signed none of the rest
 *   server.pem, server.key    for localhost and 127.0.0.1
 *   expired.pem, expired.key  the same, valid only in the year 2001
 *   future.pem, future.key    the same, valid only from the year 2090
 *   renewed.pem, renewed.key  for the same names, with a key of its own,
 *                             signed by the other authority
 * False when a file could not be made. */
bool certs_write(const char *folder);

#endif
