/* The tls kit (specification.md 3.27): encryption, with the Mbed TLS
 * library, for the kits that reach other machines. A program that uses it
 * calls festkit_tls_use once; the other kits then find it through
 * festrt_tls (festrt.h), and a program built without it has none. */
#ifndef FESTKIT_TLS_H
#define FESTKIT_TLS_H

#include <stdbool.h>
#include <stddef.h>

#include "festrt.h"

/* Makes the kit known to the runtime. Calling it again changes nothing. */
void festkit_tls_use(void);

/* ---- What follows is the kit's own, declared for its tests. ---- */

/* The file that lists the certificate authorities this machine trusts:
 * the one the environment variable SSL_CERT_FILE names, or the one the
 * system keeps. NULL when none of the places systems keep one has it. */
const char *festkit_tls_system_roots(void);
/* The list is read once and kept; this lets go of it, so that the next
 * connection reads it again. */
void festkit_tls_forget_roots(void);

#endif
