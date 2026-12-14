/* The tls kit (specification.md 3.27): a client's side of TLS, against a
 * server the test runs itself with Mbed TLS and the tests' certificates
 * (certs.h). What is checked is what the kit decides: which certificates
 * it takes, what it says of the ones it refuses, and that bytes get
 * through whole. */
#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#include "certs.h"
#include "check.h"
#include "festkit_tls.h"
#include "festrt.h"
#include "mbedtls/ssl.h"
#include "mbedtls/ssl_ticket.h"
#include "mbedtls/x509_crt.h"
#include "psa/crypto.h"

static char folder[] = "/tmp/festina-tls.XXXXXX";

static const char *in_folder(const char *name)
{
    static char paths[4][600];
    static int next = 0;
    char *path = paths[next++ % 4];
    snprintf(path, sizeof paths[0], "%s/%s", folder, name);
    return path;
}

static int random_for(void *unused, unsigned char *into, size_t length)
{
    (void)unused;
    festrt_random_bytes(into, length);
    return 0;
}

static int send_some(void *context, const unsigned char *data, size_t length)
{
    ssize_t sent = send(*(int *)context, data, length, MSG_NOSIGNAL);
    return sent < 0 ? MBEDTLS_ERR_SSL_INTERNAL_ERROR : (int)sent;
}

static int receive_some(void *context, unsigned char *into, size_t size)
{
    ssize_t got = recv(*(int *)context, into, size, 0);
    return got < 0 ? MBEDTLS_ERR_SSL_INTERNAL_ERROR : (int)got;
}

/* What the server at the other end is. */
typedef enum {
    SERVES,       /* TLS, any version the kit speaks */
    SERVES_12,    /* TLS 1.2 and no later */
    SERVES_13,    /* TLS 1.3 and no earlier, with tickets for later sessions */
    SERVES_ONCE,  /* answers the first bytes it gets, then says goodbye */
    SPEAKS_PLAIN, /* answers with a line of text */
    HANGS_UP      /* closes without a word */
} Kind;

/* The server's side, in a process of its own: one connection, on which it
 * sends back every byte it gets, with letters made capitals, until the
 * client is done. */
static void serve(int listener, Kind kind, const char *certificate, const char *key)
{
    int client = accept(listener, NULL, NULL);
    if (client < 0) {
        _exit(2);
    }
    if (kind == HANGS_UP) {
        _exit(0);
    }
    if (kind == SPEAKS_PLAIN) {
        const char *line = "220 this is no TLS at all, and it goes on long enough to be a record\r\n";
        (void)send(client, line, strlen(line), MSG_NOSIGNAL);
        char rest[256];
        while (recv(client, rest, sizeof rest, 0) > 0) {
        }
        _exit(0);
    }
    mbedtls_ssl_context ssl;
    mbedtls_ssl_config config;
    mbedtls_x509_crt chain;
    mbedtls_pk_context secret;
    mbedtls_ssl_ticket_context tickets;
    mbedtls_ssl_ticket_init(&tickets);
    mbedtls_ssl_init(&ssl);
    mbedtls_ssl_config_init(&config);
    mbedtls_x509_crt_init(&chain);
    mbedtls_pk_init(&secret);
    if (psa_crypto_init() != PSA_SUCCESS ||
        mbedtls_x509_crt_parse_file(&chain, certificate) != 0 ||
        mbedtls_pk_parse_keyfile(&secret, key, NULL, random_for, NULL) != 0 ||
        mbedtls_ssl_config_defaults(&config, MBEDTLS_SSL_IS_SERVER, MBEDTLS_SSL_TRANSPORT_STREAM,
                                    MBEDTLS_SSL_PRESET_DEFAULT) != 0) {
        _exit(3);
    }
    mbedtls_ssl_conf_rng(&config, random_for, NULL);
    if (kind == SERVES_12) {
        mbedtls_ssl_conf_max_tls_version(&config, MBEDTLS_SSL_VERSION_TLS1_2);
    } else if (kind == SERVES_13) {
        mbedtls_ssl_conf_min_tls_version(&config, MBEDTLS_SSL_VERSION_TLS1_3);
        /* Tickets arrive among the data, after the handshake. */
        if (mbedtls_ssl_ticket_setup(&tickets, random_for, NULL, MBEDTLS_CIPHER_AES_256_GCM,
                                     3600) != 0) {
            _exit(3);
        }
        mbedtls_ssl_conf_session_tickets_cb(&config, mbedtls_ssl_ticket_write,
                                            mbedtls_ssl_ticket_parse, &tickets);
        mbedtls_ssl_conf_new_session_tickets(&config, 2);
    }
    if (mbedtls_ssl_conf_own_cert(&config, &chain, &secret) != 0 ||
        mbedtls_ssl_setup(&ssl, &config) != 0) {
        _exit(3);
    }
    mbedtls_ssl_set_bio(&ssl, &client, send_some, receive_some, NULL);
    if (mbedtls_ssl_handshake(&ssl) != 0) {
        _exit(0); /* the client turned the certificate down, which some tests are for */
    }
    unsigned char bytes[4096];
    for (;;) {
        int got = mbedtls_ssl_read(&ssl, bytes, sizeof bytes);
        if (got <= 0) {
            break;
        }
        for (int i = 0; i < got; i++) {
            if (bytes[i] >= 'a' && bytes[i] <= 'z') {
                bytes[i] = (unsigned char)(bytes[i] - 'a' + 'A');
            }
        }
        int sent = 0;
        while (sent < got) {
            int wrote = mbedtls_ssl_write(&ssl, bytes + sent, (size_t)(got - sent));
            if (wrote <= 0) {
                _exit(4);
            }
            sent += wrote;
        }
        if (kind == SERVES_ONCE) {
            break;
        }
    }
    (void)mbedtls_ssl_close_notify(&ssl);
    _exit(0);
}

static pid_t server = -1;

/* Starts a server and gives a connection to it. */
static int reach(Kind kind, const char *certificate, const char *key)
{
    struct sockaddr_in address;
    socklen_t length = sizeof address;
    int listener = socket(AF_INET, SOCK_STREAM, 0);
    memset(&address, 0, sizeof address);
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    CHECK(listener >= 0 && bind(listener, (struct sockaddr *)&address, sizeof address) == 0 &&
          listen(listener, 1) == 0 &&
          getsockname(listener, (struct sockaddr *)&address, &length) == 0);
    fflush(NULL);
    server = fork();
    if (server == 0) {
        serve(listener, kind, in_folder(certificate), in_folder(key));
    }
    close(listener);
    int descriptor = socket(AF_INET, SOCK_STREAM, 0);
    CHECK(descriptor >= 0 &&
          connect(descriptor, (struct sockaddr *)&address, sizeof address) == 0);
    return descriptor;
}

/* Closes the connection and waits for the server, which must have ended
 * well. */
static void part(int descriptor)
{
    int status = 0;
    close(descriptor);
    waitpid(server, &status, 0);
    CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0);
}

/* A server with `certificate`, reached as `host` and checked as `check`
 * against `roots`: the kit must take it when `expected` is NULL, and
 * otherwise refuse it with those words. */
static void meets(Kind kind, const char *certificate, const char *key, const char *host,
                  const char *roots, int check, const char *expected)
{
    const FestTls *kit = festrt_tls();
    const char *problem = NULL;
    int descriptor = reach(kind, certificate, key);
    void *connection = kit->begin(descriptor, host, roots, check, &problem);
    if (expected != NULL) {
        CHECK(connection == NULL);
        /* Mbed TLS words some failures itself, so only the start is fixed. */
        CHECK(problem != NULL && strncmp(problem, expected, strlen(expected)) == 0);
        if (problem == NULL || strncmp(problem, expected, strlen(expected)) != 0) {
            fprintf(stderr, "    expected %s\n         got %s\n", expected,
                    problem != NULL ? problem : "(nothing)");
        }
        if (connection != NULL) {
            kit->end(connection);
        }
    } else {
        CHECK(connection != NULL && problem == NULL);
        if (connection == NULL) {
            fprintf(stderr, "    refused: %s\n", problem != NULL ? problem : "(nothing)");
        } else {
            char back[64] = "";
            CHECK(kit->write(connection, "Hello, tls", 10));
            long got = 0, more;
            while (got < 10 && (more = kit->read(connection, back + got, 10 - (size_t)got)) > 0) {
                got += more;
            }
            CHECK(got == 10 && memcmp(back, "HELLO, TLS", 10) == 0);
            if (kind == SERVES_ONCE) {
                /* The server has said goodbye: an end, and no failure. */
                CHECK(kit->read(connection, back, sizeof back) == 0);
                CHECK(kit->read(connection, back, sizeof back) == 0);
            }
            kit->end(connection);
        }
    }
    part(descriptor);
}

static void carries(void)
{
    /* Far more than one record holds, in pieces of odd sizes, and back. */
    enum { TOTAL = 300000 };
    const FestTls *kit = festrt_tls();
    const char *problem = NULL;
    char *sent = malloc(TOTAL), *back = malloc(TOTAL);
    int descriptor = reach(SERVES, "server.pem", "server.key");
    char ours[600];
    snprintf(ours, sizeof ours, "%s", in_folder("ca.pem"));
    void *connection = kit->begin(descriptor, "localhost", ours, FESTRT_TLS_HOST, &problem);
    CHECK(connection != NULL && sent != NULL && back != NULL);
    if (connection != NULL && sent != NULL && back != NULL) {
        festrt_random_bytes(sent, TOTAL);
        size_t wrote = 0, got = 0;
        bool went = true, came = true;
        while (wrote < TOTAL) {
            size_t piece = 1 + (wrote * 7919) % 20000;
            piece = piece > TOTAL - wrote ? TOTAL - wrote : piece;
            went = went && kit->write(connection, sent + wrote, piece);
            wrote += piece;
            /* What was sent comes back, so the two never wait on each other. */
            while (got < wrote && came) {
                long more = kit->read(connection, back + got, wrote - got);
                came = more > 0;
                got += came ? (size_t)more : 0;
            }
        }
        CHECK(went && came && got == TOTAL);
        bool same = true;
        for (size_t i = 0; i < TOTAL && same; i++) {
            char c = sent[i];
            same = back[i] == (c >= 'a' && c <= 'z' ? (char)(c - 'a' + 'A') : c);
        }
        CHECK(same);
        kit->end(connection);
        /* The descriptor is still the caller's to close. */
        CHECK(fcntl(descriptor, F_GETFD) != -1);
    }
    free(sent);
    free(back);
    part(descriptor);
}

void test_tls(void)
{
    static const char *const untrusted =
        "its certificate isn't signed by an authority in the sslrootcert file";
    CHECK(mkdtemp(folder) != NULL && certs_write(folder));
    char ours[600], other[600];
    snprintf(ours, sizeof ours, "%s", in_folder("ca.pem"));
    snprintf(other, sizeof other, "%s", in_folder("other-ca.pem"));

    /* A program built without the kit has none; with it, the same one
     * however often it is asked for. */
    festrt_tls_set(NULL);
    CHECK(festrt_tls() == NULL);
    festkit_tls_use();
    const FestTls *kit = festrt_tls();
    CHECK(kit != NULL);
    festkit_tls_use();
    CHECK(festrt_tls() == kit);
    if (kit == NULL) {
        return;
    }

    /* The certificate is signed by an authority the caller names, is in
     * date, and is made out to the host, by name or by address. */
    meets(SERVES, "server.pem", "server.key", "localhost", ours, FESTRT_TLS_HOST, NULL);
    meets(SERVES, "server.pem", "server.key", "127.0.0.1", ours, FESTRT_TLS_HOST, NULL);
    meets(SERVES, "server.pem", "server.key", "LOCALHOST", ours, FESTRT_TLS_HOST, NULL);
    meets(SERVES_12, "server.pem", "server.key", "localhost", ours, FESTRT_TLS_HOST, NULL);
    meets(SERVES_13, "server.pem", "server.key", "localhost", ours, FESTRT_TLS_HOST, NULL);
    meets(SERVES_ONCE, "server.pem", "server.key", "localhost", ours, FESTRT_TLS_HOST, NULL);
    carries();

    /* Made out to another host: refused when the host is checked, and
     * taken when only the authority is. */
    meets(SERVES, "server.pem", "server.key", "example.com", ours, FESTRT_TLS_HOST,
          "its certificate is for another host");
    meets(SERVES, "server.pem", "server.key", "127.0.0.2", ours, FESTRT_TLS_HOST,
          "its certificate is for another host");
    meets(SERVES, "server.pem", "server.key", "localhost.example.com", ours, FESTRT_TLS_HOST,
          "its certificate is for another host");
    meets(SERVES, "server.pem", "server.key", "example.com", ours, FESTRT_TLS_AUTHORITY, NULL);

    /* Signed by an authority that isn't among the ones named. */
    meets(SERVES, "server.pem", "server.key", "localhost", other, FESTRT_TLS_HOST, untrusted);
    meets(SERVES, "server.pem", "server.key", "localhost", other, FESTRT_TLS_AUTHORITY,
          untrusted);
    meets(SERVES_12, "server.pem", "server.key", "localhost", other, FESTRT_TLS_HOST, untrusted);
    /* The authority's own certificate is no server's: the key isn't its. */
    meets(SERVES, "other-ca.pem", "server.key", "localhost", other, FESTRT_TLS_HOST,
          "the encrypted connection couldn't be set up (");
    /* With no check asked for, anything encrypts. */
    meets(SERVES, "server.pem", "server.key", "example.com", NULL, FESTRT_TLS_UNCHECKED, NULL);
    meets(SERVES, "expired.pem", "expired.key", "example.com", NULL, FESTRT_TLS_UNCHECKED, NULL);

    /* Out of date, either way; being for another host as well changes
     * nothing about which is said. */
    meets(SERVES, "expired.pem", "expired.key", "localhost", ours, FESTRT_TLS_HOST,
          "its certificate has expired");
    meets(SERVES, "expired.pem", "expired.key", "localhost", ours, FESTRT_TLS_AUTHORITY,
          "its certificate has expired");
    meets(SERVES, "future.pem", "future.key", "localhost", ours, FESTRT_TLS_HOST,
          "its certificate isn't valid yet");
    meets(SERVES, "expired.pem", "expired.key", "example.com", ours, FESTRT_TLS_HOST,
          "its certificate has expired");
    meets(SERVES, "expired.pem", "expired.key", "localhost", other, FESTRT_TLS_HOST, untrusted);

    /* The system's authorities never signed the tests' certificate. */
    meets(SERVES, "server.pem", "server.key", "localhost", NULL, FESTRT_TLS_HOST,
          festkit_tls_system_roots() != NULL
              ? "its certificate isn't signed by an authority this machine trusts"
              : "this machine has no list of certificate authorities to trust");
    meets(SERVES, "server.pem", "server.key", "localhost", NULL, FESTRT_TLS_AUTHORITY,
          festkit_tls_system_roots() != NULL
              ? "its certificate isn't signed by an authority this machine trusts"
              : "this machine has no list of certificate authorities to trust");

    /* SSL_CERT_FILE names the list to trust in the system's place. */
    setenv("SSL_CERT_FILE", ours, 1);
    CHECK_STR(festkit_tls_system_roots(), ours);
    festkit_tls_forget_roots();
    meets(SERVES, "server.pem", "server.key", "localhost", NULL, FESTRT_TLS_HOST, NULL);
    meets(SERVES, "server.pem", "server.key", "127.0.0.1", NULL, FESTRT_TLS_AUTHORITY, NULL);
    meets(SERVES, "server.pem", "server.key", "example.com", NULL, FESTRT_TLS_HOST,
          "its certificate is for another host");
    /* The list is read once: a change is seen only once it is forgotten. */
    setenv("SSL_CERT_FILE", other, 1);
    meets(SERVES, "server.pem", "server.key", "localhost", NULL, FESTRT_TLS_HOST, NULL);
    festkit_tls_forget_roots();
    meets(SERVES, "server.pem", "server.key", "localhost", NULL, FESTRT_TLS_HOST,
          "its certificate isn't signed by an authority this machine trusts");
    setenv("SSL_CERT_FILE", in_folder("none.pem"), 1);
    festkit_tls_forget_roots();
    meets(SERVES, "server.pem", "server.key", "localhost", NULL, FESTRT_TLS_HOST,
          "this machine has no list of certificate authorities to trust");
    setenv("SSL_CERT_FILE", "", 1); /* empty is unset */
    festkit_tls_forget_roots();
    CHECK(festkit_tls_system_roots() == NULL ||
          strcmp(festkit_tls_system_roots(), "") != 0);
    unsetenv("SSL_CERT_FILE");

    /* Authorities that can't be read, and files that hold none. */
    char expected[700];
    snprintf(expected, sizeof expected, "can't read the certificates in %s/none.pem", folder);
    meets(SERVES, "server.pem", "server.key", "localhost", in_folder("none.pem"),
          FESTRT_TLS_HOST, expected);
    snprintf(expected, sizeof expected, "can't read the certificates in %s/server.key", folder);
    meets(SERVES, "server.pem", "server.key", "localhost", in_folder("server.key"),
          FESTRT_TLS_HOST, expected);

    /* A file with an authority and something that is none is not half
     * trusted: it is refused whole. */
    {
        char mixed[600], line[200];
        snprintf(mixed, sizeof mixed, "%s", in_folder("mixed.pem"));
        FILE *from = fopen(ours, "r"), *into = fopen(mixed, "w");
        CHECK(from != NULL && into != NULL);
        if (from != NULL && into != NULL) {
            while (fgets(line, sizeof line, from) != NULL) {
                fputs(line, into);
            }
            fputs("-----BEGIN CERTIFICATE-----\nbm90IGEgY2VydGlmaWNhdGU=\n"
                  "-----END CERTIFICATE-----\n",
                  into);
            fclose(from);
            fclose(into);
        }
        snprintf(expected, sizeof expected, "can't read the certificates in %s", mixed);
        meets(SERVES, "server.pem", "server.key", "localhost", mixed, FESTRT_TLS_HOST, expected);
        CHECK(unlink(mixed) == 0);
    }

    /* What answers is no TLS, or nothing. */
    meets(SPEAKS_PLAIN, "server.pem", "server.key", "localhost", ours, FESTRT_TLS_HOST,
          "the encrypted connection couldn't be set up (");
    meets(SPEAKS_PLAIN, "server.pem", "server.key", "localhost", NULL, FESTRT_TLS_UNCHECKED,
          "the encrypted connection couldn't be set up (");
    meets(HANGS_UP, "server.pem", "server.key", "localhost", ours, FESTRT_TLS_HOST,
          "the encrypted connection couldn't be set up (");

    static const char *const files[] = {"ca.pem",      "other-ca.pem", "server.pem", "server.key",
                                        "expired.pem", "expired.key",  "future.pem", "future.key"};
    for (size_t i = 0; i < sizeof files / sizeof files[0]; i++) {
        CHECK(unlink(in_folder(files[i])) == 0);
    }
    CHECK(rmdir(folder) == 0);
}
