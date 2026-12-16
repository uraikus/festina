/* The tls kit (specification.md 3.27 and section 6): TLS 1.2 and 1.3 as a
 * client, over a connection another kit has opened. Mbed TLS does the
 * protocol and the cryptography; this file decides what is trusted and
 * says in Festina's words what went wrong. */
#define _POSIX_C_SOURCE 200809L

#include "festkit_tls.h"

#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include "mbedtls/error.h"
#include "mbedtls/ssl.h"
#include "mbedtls/x509_crt.h"
#include "psa/crypto.h"

/* A server's certificate and key as read at one time. Connections keep
 * the one they began with, so it lasts until the last of them ends. */
typedef struct {
    mbedtls_ssl_config config;
    mbedtls_x509_crt chain;
    mbedtls_pk_context key;
    size_t users;
} Version;

/* One encrypted connection. */
typedef struct {
    mbedtls_ssl_context ssl;
    mbedtls_ssl_config config;
    mbedtls_x509_crt roots; /* the authorities of a file the caller named */
    Version *version;       /* a server's side: what it shows the client */
    int descriptor;
    bool waits; /* a client's side: its descriptor blocks, so one that has
                   nothing to give has waited as long as its owner lets it */
} Connection;

/* A client's side may run on several threads at once, as requests to
 * other servers do (3.21); a server's side runs on the program's own.
 * What clients share is guarded here, and Mbed TLS guards its own. */
static pthread_mutex_t shared = PTHREAD_MUTEX_INITIALIZER;
/* The system's authorities, read when first needed and kept. */
static mbedtls_x509_crt system_roots;
static bool system_read = false;
/* How many clients are being set up or are open, on any thread. */
static atomic_int clients;
/* What went wrong the last time on this thread, for the caller. */
static _Thread_local char said[400];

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
    pthread_mutex_lock(&shared);
    if (system_read) {
        mbedtls_x509_crt_free(&system_roots);
        system_read = false;
    }
    pthread_mutex_unlock(&shared);
}

/* Whether `path` is a file, and not a folder or something else that Mbed
 * TLS would try to read as one. */
static bool is_file(const char *path)
{
    struct stat status;
    return stat(path, &status) == 0 && S_ISREG(status.st_mode);
}

static void at_exit(void)
{
    /* A program that stops while a request is still out leaves what that
     * request's thread is using where it is. */
    if (atomic_load(&clients) == 0) {
        festkit_tls_forget_roots();
        mbedtls_psa_crypto_free();
    }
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
            return errno != EAGAIN && errno != EWOULDBLOCK ? MBEDTLS_ERR_SSL_INTERNAL_ERROR
                   : connection->waits                     ? MBEDTLS_ERR_SSL_TIMEOUT
                                                           : MBEDTLS_ERR_SSL_WANT_WRITE;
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
            return errno != EAGAIN && errno != EWOULDBLOCK ? MBEDTLS_ERR_SSL_INTERNAL_ERROR
                   : connection->waits                     ? MBEDTLS_ERR_SSL_TIMEOUT
                                                           : MBEDTLS_ERR_SSL_WANT_READ;
        }
    }
}

static void release(Version *version)
{
    if (version != NULL && --version->users == 0) {
        mbedtls_ssl_config_free(&version->config);
        mbedtls_x509_crt_free(&version->chain);
        mbedtls_pk_free(&version->key);
        free(version);
    }
}

static void end(void *handle)
{
    Connection *connection = handle;
    if (connection == NULL) {
        return;
    }
    mbedtls_ssl_free(&connection->ssl);
    release(connection->version);
    mbedtls_ssl_config_free(&connection->config);
    mbedtls_x509_crt_free(&connection->roots);
    if (connection->waits) {
        atomic_fetch_sub(&clients, 1);
    }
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

/* Starts the library the first time it is needed. */
static bool start(const char **problem)
{
    static bool started = false;
    pthread_mutex_lock(&shared);
    if (!started) {
        if (psa_crypto_init() != PSA_SUCCESS) {
            pthread_mutex_unlock(&shared);
            *problem = "the encryption library couldn't start";
            return false;
        }
        started = true;
        atexit(at_exit);
    }
    pthread_mutex_unlock(&shared);
    return true;
}

/* The system's authorities, read the first time; NULL when the machine
 * has no list of them that can be read. */
static mbedtls_x509_crt *trusted_by_system(void)
{
    pthread_mutex_lock(&shared);
    if (!system_read) {
        const char *list = festkit_tls_system_roots();
        mbedtls_x509_crt_init(&system_roots);
        /* A list with a certificate Mbed TLS can't read still gives the
         * rest, which is a count above 0. */
        if (list == NULL || !is_file(list) ||
            mbedtls_x509_crt_parse_file(&system_roots, list) < 0) {
            mbedtls_x509_crt_free(&system_roots);
        } else {
            system_read = true;
        }
    }
    bool read = system_read;
    pthread_mutex_unlock(&shared);
    return read ? &system_roots : NULL;
}

static void *begin(int descriptor, const char *host, const char *roots, int check,
                   const char **problem)
{
    *problem = NULL;
    if (!start(problem)) {
        return NULL;
    }
    Connection *connection = calloc(1, sizeof *connection);
    if (connection == NULL) {
        festrt_fatal(0, "out of memory.");
    }
    connection->descriptor = descriptor;
    connection->waits = true;
    atomic_fetch_add(&clients, 1);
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
            if (!is_file(roots) || mbedtls_x509_crt_parse_file(&connection->roots, roots) != 0) {
                snprintf(said, sizeof said, "can't read the certificates in %.300s", roots);
                *problem = said;
                end(connection);
                return NULL;
            }
        } else {
            trusted = trusted_by_system();
            if (trusted == NULL) {
                *problem = "this machine has no list of certificate authorities to trust";
                end(connection);
                return NULL;
            }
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
    if (result == MBEDTLS_ERR_SSL_TIMEOUT) {
        *problem = "it took too long to set up the encrypted connection";
        end(connection);
        return NULL;
    }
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

/* ---- A server's side ---- */

/* What tells one state of a file from another. */
typedef struct {
    dev_t device;
    ino_t file;
    off_t size;
    struct timespec changed;
    bool there;
} Stamp;

typedef struct {
    char *certificate, *key; /* the two files' paths */
    Stamp seen[2];           /* the files as they were when last read, or tried */
    Version *version;
} Identity;

static Stamp stamp_of(const char *path)
{
    struct stat status;
    Stamp stamp;
    memset(&stamp, 0, sizeof stamp);
    if (stat(path, &status) == 0) {
        stamp.device = status.st_dev;
        stamp.file = status.st_ino;
        stamp.size = status.st_size;
        stamp.changed = status.st_mtim;
        stamp.there = true;
    }
    return stamp;
}

static bool same_stamp(const Stamp *a, const Stamp *b)
{
    return a->there == b->there && a->device == b->device && a->file == b->file &&
           a->size == b->size && a->changed.tv_sec == b->changed.tv_sec &&
           a->changed.tv_nsec == b->changed.tv_nsec;
}

/* Reads a certificate and its key. NULL, with why, when either can't be
 * read or they don't belong together. */
static Version *read_version(const char *certificate, const char *key, const char **problem)
{
    /* The one version of HTTP the server speaks, said in the handshake so
     * that a client offering others settles on it. */
    static const char *protocols[] = {"http/1.1", NULL};
    Version *version = calloc(1, sizeof *version);
    if (version == NULL) {
        festrt_fatal(0, "out of memory.");
    }
    version->users = 1;
    mbedtls_ssl_config_init(&version->config);
    mbedtls_x509_crt_init(&version->chain);
    mbedtls_pk_init(&version->key);
    if (certificate[0] == '\0' || key[0] == '\0') {
        snprintf(said, sizeof said, "the %s's path is empty",
                 certificate[0] == '\0' ? "certificate" : "key");
    } else if (!is_file(certificate) ||
               mbedtls_x509_crt_parse_file(&version->chain, certificate) != 0) {
        snprintf(said, sizeof said, "can't read the certificate in %.300s", certificate);
    } else if (!is_file(key) ||
               mbedtls_pk_parse_keyfile(&version->key, key, NULL, random_for, NULL) != 0) {
        snprintf(said, sizeof said, "can't read the key in %.300s", key);
    } else if (mbedtls_pk_check_pair(&version->chain.pk, &version->key, random_for, NULL) != 0) {
        snprintf(said, sizeof said,
                 "the key in %.170s doesn't belong to the certificate in %.170s", key,
                 certificate);
    } else if (mbedtls_ssl_config_defaults(&version->config, MBEDTLS_SSL_IS_SERVER,
                                           MBEDTLS_SSL_TRANSPORT_STREAM,
                                           MBEDTLS_SSL_PRESET_DEFAULT) != 0 ||
               mbedtls_ssl_conf_own_cert(&version->config, &version->chain, &version->key) !=
                   0 ||
               mbedtls_ssl_conf_alpn_protocols(&version->config, protocols) != 0) {
        snprintf(said, sizeof said, "the encryption library couldn't start");
    } else {
        mbedtls_ssl_conf_rng(&version->config, random_for, NULL);
        return version;
    }
    *problem = said;
    release(version);
    return NULL;
}

static void identity_end(void *handle)
{
    Identity *identity = handle;
    if (identity != NULL) {
        release(identity->version);
        free(identity->certificate);
        free(identity->key);
        free(identity);
    }
}

static char *copy_text(const char *text)
{
    size_t size = strlen(text) + 1;
    char *copy = malloc(size);
    if (copy == NULL) {
        festrt_fatal(0, "out of memory.");
    }
    memcpy(copy, text, size);
    return copy;
}

static void *identity_of(const char *certificate, const char *key, const char **problem)
{
    *problem = NULL;
    if (!start(problem)) {
        return NULL;
    }
    Stamp seen[2] = {stamp_of(certificate), stamp_of(key)};
    Version *version = read_version(certificate, key, problem);
    if (version == NULL) {
        return NULL;
    }
    Identity *identity = calloc(1, sizeof *identity);
    if (identity == NULL) {
        festrt_fatal(0, "out of memory.");
    }
    identity->certificate = copy_text(certificate);
    identity->key = copy_text(key);
    identity->seen[0] = seen[0];
    identity->seen[1] = seen[1];
    identity->version = version;
    return identity;
}

static void *accept_as(void *handle, int descriptor)
{
    Identity *identity = handle;
    /* A renewed certificate is taken up here: when either file has
     * changed, both are read again. Until they can be read and belong
     * together, as halfway through a renewal they may not, the ones in
     * use stay, and the files are tried again only once they change again. */
    Stamp now[2] = {stamp_of(identity->certificate), stamp_of(identity->key)};
    if (!same_stamp(&now[0], &identity->seen[0]) || !same_stamp(&now[1], &identity->seen[1])) {
        const char *problem = NULL;
        Version *renewed = read_version(identity->certificate, identity->key, &problem);
        identity->seen[0] = now[0];
        identity->seen[1] = now[1];
        if (renewed != NULL) {
            release(identity->version);
            identity->version = renewed;
        }
    }
    Connection *connection = calloc(1, sizeof *connection);
    if (connection == NULL) {
        festrt_fatal(0, "out of memory.");
    }
    connection->descriptor = descriptor;
    connection->version = identity->version;
    connection->version->users++;
    mbedtls_ssl_init(&connection->ssl);
    mbedtls_ssl_config_init(&connection->config);
    mbedtls_x509_crt_init(&connection->roots);
    if (mbedtls_ssl_setup(&connection->ssl, &connection->version->config) != 0) {
        end(connection);
        return NULL;
    }
    mbedtls_ssl_set_bio(&connection->ssl, connection, send_some, receive_some, NULL);
    return connection;
}

/* What Mbed TLS answered, as the runtime's callers know it. */
static long outcome(int result)
{
    if (result > 0) {
        return result;
    }
    if (result == 0 || result == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY) {
        return 0;
    }
    if (result == MBEDTLS_ERR_SSL_WANT_READ) {
        return FESTRT_TLS_WANTS_READ;
    }
    if (result == MBEDTLS_ERR_SSL_WANT_WRITE) {
        return FESTRT_TLS_WANTS_WRITE;
    }
    return FESTRT_TLS_BROKEN;
}

static long take(void *handle, void *into, size_t size)
{
    Connection *connection = handle;
    return outcome(mbedtls_ssl_read(&connection->ssl, into, size));
}

static long give(void *handle, const void *data, size_t length)
{
    Connection *connection = handle;
    long gave = outcome(mbedtls_ssl_write(&connection->ssl, data, length));
    return gave == 0 ? FESTRT_TLS_BROKEN : gave; /* the client is gone, so nothing went */
}

void festkit_tls_use(void)
{
    static const FestTls kit = {begin,       read_some, write_all, finish, identity_of,
                                identity_end, accept_as, take,      give};
    /* Set once: the threads that carry requests out read it, and they
     * start only after a first call has set it. */
    if (festrt_tls() != &kit) {
        festrt_tls_set(&kit);
    }
}
