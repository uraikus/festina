/* The tls kit (specification.md 3.27 and section 6): TLS 1.2 and 1.3 as a
 * client, over a connection another kit has opened. Mbed TLS does the
 * protocol and the cryptography; this file decides what is trusted and
 * says in Festina's words what went wrong. */
#define _POSIX_C_SOURCE 200809L

#include "festkit_tls.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>

#include "mbedtls/error.h"
#include "mbedtls/ssl.h"
#include "mbedtls/x509_crt.h"
#include "psa/crypto.h"

/* One encrypted connection. */
typedef struct {
    mbedtls_ssl_context ssl;
    mbedtls_ssl_config config;
    mbedtls_x509_crt roots; /* the authorities of a file the caller named */
    int descriptor;
} Connection;

/* The system's authorities, read when first needed and kept. */
static mbedtls_x509_crt system_roots;
static bool system_read = false;
static char said[400]; /* what went wrong the last time, for the caller */

const char *festkit_tls_system_roots(void)
{
    /* Where Debian and Ubuntu, Fedora and RHEL, openSUSE, and Alpine and
     * the BSDs keep the list, as one PEM file. */
    static const char *const places[] = {
        "/etc/ssl/certs/ca-certificates.crt",
        "/etc/pki/tls/certs/ca-bundle.crt",
        "/etc/pki/ca-trust/extracted/pem/tls-ca-bundle.pem",
        "/etc/ssl/ca-bundle.pem",
        "/etc/ssl/cert.pem",
    };
    /* SSL_CERT_FILE names another list, as it does for most programs that
     * check certificates: a container or a company may have its own. */
    const char *named = getenv("SSL_CERT_FILE");
    if (named != NULL && named[0] != '\0') {
        return named;
    }
    for (size_t i = 0; i < sizeof places / sizeof places[0]; i++) {
        if (access(places[i], R_OK) == 0) {
            return places[i];
        }
    }
    return NULL;
}

void festkit_tls_forget_roots(void)
{
    if (system_read) {
        mbedtls_x509_crt_free(&system_roots);
        system_read = false;
    }
}

static void at_exit(void)
{
    festkit_tls_forget_roots();
    mbedtls_psa_crypto_free();
}

/* Mbed TLS takes its random bytes from the runtime's secure source. */
static int random_for(void *unused, unsigned char *into, size_t length)
{
    (void)unused;
    festrt_random_bytes(into, length);
    return 0;
}

/* What Mbed TLS sends and receives goes over the caller's connection. */
static int send_some(void *context, const unsigned char *data, size_t length)
{
    const Connection *connection = context;
    for (;;) {
        ssize_t sent = send(connection->descriptor, data, length, MSG_NOSIGNAL);
        if (sent >= 0) {
            return (int)sent;
        }
        if (errno != EINTR) {
            return errno == EAGAIN || errno == EWOULDBLOCK ? MBEDTLS_ERR_SSL_WANT_WRITE
                                                           : MBEDTLS_ERR_SSL_INTERNAL_ERROR;
        }
    }
}

static int receive_some(void *context, unsigned char *into, size_t size)
{
    const Connection *connection = context;
    for (;;) {
        ssize_t got = recv(connection->descriptor, into, size, 0);
        if (got >= 0) {
            return (int)got; /* 0: the other end closed */
        }
        if (errno != EINTR) {
            return errno == EAGAIN || errno == EWOULDBLOCK ? MBEDTLS_ERR_SSL_WANT_READ
                                                           : MBEDTLS_ERR_SSL_INTERNAL_ERROR;
        }
    }
}

static void end(void *handle)
{
    Connection *connection = handle;
    if (connection == NULL) {
        return;
    }
    mbedtls_ssl_free(&connection->ssl);
    mbedtls_ssl_config_free(&connection->config);
    mbedtls_x509_crt_free(&connection->roots);
    free(connection);
}

/* Why a certificate was refused, from the flags its check left. */
static const char *refusal(uint32_t flags, bool named)
{
    if (flags & MBEDTLS_X509_BADCERT_NOT_TRUSTED) {
        return named ? "its certificate isn't signed by an authority in the sslrootcert file"
                     : "its certificate isn't signed by an authority this machine trusts";
    }
    if (flags & MBEDTLS_X509_BADCERT_EXPIRED) {
        return "its certificate has expired";
    }
    if (flags & MBEDTLS_X509_BADCERT_FUTURE) {
        return "its certificate isn't valid yet";
    }
    if (flags & MBEDTLS_X509_BADCERT_CN_MISMATCH) {
        return "its certificate is for another host";
    }
    return "its certificate was refused";
}

static void *begin(int descriptor, const char *host, const char *roots, int check,
                   const char **problem)
{
    static bool started = false;
    *problem = NULL;
    if (!started) {
        if (psa_crypto_init() != PSA_SUCCESS) {
            *problem = "the encryption library couldn't start";
            return NULL;
        }
        started = true;
        atexit(at_exit);
    }
    Connection *connection = calloc(1, sizeof *connection);
    if (connection == NULL) {
        festrt_fatal(0, "out of memory.");
    }
    connection->descriptor = descriptor;
    mbedtls_ssl_init(&connection->ssl);
    mbedtls_ssl_config_init(&connection->config);
    mbedtls_x509_crt_init(&connection->roots);
    if (mbedtls_ssl_config_defaults(&connection->config, MBEDTLS_SSL_IS_CLIENT,
                                    MBEDTLS_SSL_TRANSPORT_STREAM,
                                    MBEDTLS_SSL_PRESET_DEFAULT) != 0) {
        *problem = "the encryption library couldn't start";
        end(connection);
        return NULL;
    }
    mbedtls_ssl_conf_rng(&connection->config, random_for, NULL);
    if (check == FESTRT_TLS_UNCHECKED) {
        mbedtls_ssl_conf_authmode(&connection->config, MBEDTLS_SSL_VERIFY_NONE);
    } else {
        /* The handshake goes through whatever the certificate, and the
         * check's result is read after it, so that the reason can be said. */
        mbedtls_ssl_conf_authmode(&connection->config, MBEDTLS_SSL_VERIFY_OPTIONAL);
        mbedtls_x509_crt *trusted = &connection->roots;
        if (roots != NULL) {
            if (mbedtls_x509_crt_parse_file(&connection->roots, roots) != 0) {
                snprintf(said, sizeof said, "can't read the certificates in %.300s", roots);
                *problem = said;
                end(connection);
                return NULL;
            }
        } else {
            if (!system_read) {
                const char *list = festkit_tls_system_roots();
                mbedtls_x509_crt_init(&system_roots);
                /* A list with a certificate Mbed TLS can't read still
                 * gives the rest, which is a count above 0. */
                if (list == NULL || mbedtls_x509_crt_parse_file(&system_roots, list) < 0) {
                    mbedtls_x509_crt_free(&system_roots);
                    *problem = "this machine has no list of certificate authorities to trust";
                    end(connection);
                    return NULL;
                }
                system_read = true;
            }
            trusted = &system_roots;
        }
        mbedtls_ssl_conf_ca_chain(&connection->config, trusted, NULL);
    }
    int result = mbedtls_ssl_setup(&connection->ssl, &connection->config);
    if (result == 0) {
        result = mbedtls_ssl_set_hostname(&connection->ssl, host);
    }
    if (result != 0) {
        *problem = "the encryption library couldn't start";
        end(connection);
        return NULL;
    }
    mbedtls_ssl_set_bio(&connection->ssl, connection, send_some, receive_some, NULL);
    do {
        result = mbedtls_ssl_handshake(&connection->ssl);
    } while (result == MBEDTLS_ERR_SSL_WANT_READ || result == MBEDTLS_ERR_SSL_WANT_WRITE);
    if (result != 0) {
        char why[160];
        mbedtls_strerror(result, why, sizeof why);
        snprintf(said, sizeof said, "the encrypted connection couldn't be set up (%s)", why);
        *problem = said;
        end(connection);
        return NULL;
    }
    if (check != FESTRT_TLS_UNCHECKED) {
        uint32_t flags = mbedtls_ssl_get_verify_result(&connection->ssl);
        if (check == FESTRT_TLS_AUTHORITY) {
            flags &= ~(uint32_t)MBEDTLS_X509_BADCERT_CN_MISMATCH;
        }
        if (flags != 0) {
            *problem = refusal(flags, roots != NULL);
            (void)mbedtls_ssl_close_notify(&connection->ssl);
            end(connection);
            return NULL;
        }
    }
    return connection;
}

static long read_some(void *handle, void *into, size_t size)
{
    Connection *connection = handle;
    for (;;) {
        int got = mbedtls_ssl_read(&connection->ssl, into, size);
        if (got > 0) {
            return got;
        }
        if (got == 0 || got == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY) {
            return 0;
        }
        /* TLS 1.3 sends tickets for later sessions among the data. */
        if (got != MBEDTLS_ERR_SSL_WANT_READ && got != MBEDTLS_ERR_SSL_WANT_WRITE &&
            got != MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET) {
            return -1;
        }
    }
}

static bool write_all(void *handle, const void *data, size_t length)
{
    Connection *connection = handle;
    size_t sent = 0;
    while (sent < length) {
        int wrote = mbedtls_ssl_write(&connection->ssl, (const unsigned char *)data + sent,
                                      length - sent);
        if (wrote > 0) {
            sent += (size_t)wrote;
        } else if (wrote != MBEDTLS_ERR_SSL_WANT_READ && wrote != MBEDTLS_ERR_SSL_WANT_WRITE) {
            return false;
        }
    }
    return true;
}

static void finish(void *handle)
{
    Connection *connection = handle;
    if (connection != NULL) {
        (void)mbedtls_ssl_close_notify(&connection->ssl);
    }
    end(connection);
}

void festkit_tls_use(void)
{
    static const FestTls kit = {begin, read_some, write_all, finish};
    festrt_tls_set(&kit);
}
