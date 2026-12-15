/* The tls kit (specification.md 3.27): a client's side of TLS, against a
 * server the test runs itself with Mbed TLS and the tests' certificates
 * (certs.h). What is checked is what the kit decides: which certificates
 * it takes, what it says of the ones it refuses, and that bytes get
 * through whole. */
#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#include "certs.h"
#include "check.h"
#include "festkit_http.h"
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

/* ---- A server's side ---- */

/* Waits until the descriptor can be read, or written. */
static void wait_for(int descriptor, bool to_write)
{
    struct pollfd waited = {descriptor, to_write ? POLLOUT : POLLIN, 0};
    (void)poll(&waited, 1, 20000);
}

/* One connection served with `identity` through the kit's server side,
 * which never waits inside the kit. The client, in a process of its own,
 * is the kit's client side: it checks the certificate against `roots`,
 * and must be refused with `expected`, or else send 200,000 bytes and get
 * them all back. */
static void serves(void *identity, const char *roots, const char *expected)
{
    enum { TOTAL = 200000, PIECE = 7000 };
    const FestTls *kit = festrt_tls();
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
    pid_t client = fork();
    if (client == 0) {
        const char *problem = NULL;
        static char sent[TOTAL], back[TOTAL];
        int descriptor = socket(AF_INET, SOCK_STREAM, 0);
        close(listener);
        if (connect(descriptor, (struct sockaddr *)&address, sizeof address) != 0) {
            _exit(2);
        }
        void *connection = kit->begin(descriptor, "localhost", roots, FESTRT_TLS_HOST, &problem);
        if (expected != NULL) {
            _exit(connection == NULL && problem != NULL &&
                          strncmp(problem, expected, strlen(expected)) == 0
                      ? 0
                      : 3);
        }
        if (connection == NULL) {
            fprintf(stderr, "    refused: %s\n", problem != NULL ? problem : "(nothing)");
            _exit(4);
        }
        festrt_random_bytes(sent, TOTAL);
        for (size_t done = 0; done < TOTAL; done += PIECE) {
            size_t piece = TOTAL - done < PIECE ? TOTAL - done : PIECE, got = 0;
            if (!kit->write(connection, sent + done, piece)) {
                _exit(5);
            }
            while (got < piece) {
                long more = kit->read(connection, back + done + got, piece - got);
                if (more <= 0) {
                    _exit(6);
                }
                got += (size_t)more;
            }
        }
        kit->end(connection);
        _exit(memcmp(sent, back, TOTAL) == 0 ? 0 : 7);
    }
    int descriptor = accept(listener, NULL, NULL);
    close(listener);
    CHECK(descriptor >= 0 && fcntl(descriptor, F_SETFL, O_NONBLOCK) == 0);
    void *connection = kit->accept(identity, descriptor);
    CHECK(connection != NULL);
    size_t echoed = 0;
    bool waited_to_read = false, ended = false;
    while (connection != NULL && !ended) {
        char bytes[3000]; /* less than the client sends at a time */
        long took = kit->take(connection, bytes, sizeof bytes);
        if (took == FESTRT_TLS_WANTS_READ || took == FESTRT_TLS_WANTS_WRITE) {
            waited_to_read = waited_to_read || took == FESTRT_TLS_WANTS_READ;
            wait_for(descriptor, took == FESTRT_TLS_WANTS_WRITE);
            continue;
        }
        if (took <= 0) {
            /* The client's goodbye after its bytes, or, where it refused
             * the certificate, the end of a handshake that failed. */
            ended = true;
            CHECK(expected != NULL || took == 0);
            break;
        }
        for (long given = 0; given < took;) {
            long gave = kit->give(connection, bytes + given, (size_t)(took - given));
            if (gave == FESTRT_TLS_WANTS_READ || gave == FESTRT_TLS_WANTS_WRITE) {
                wait_for(descriptor, gave == FESTRT_TLS_WANTS_WRITE);
            } else if (gave <= 0) {
                ended = true;
                CHECK(false);
                break;
            } else {
                given += gave;
            }
        }
        echoed += (size_t)took;
    }
    CHECK(expected != NULL ? echoed == 0 : echoed == TOTAL);
    CHECK(waited_to_read); /* it came back instead of waiting inside */
    if (connection != NULL) {
        kit->end(connection);
    }
    close(descriptor);
    int status = 0;
    waitpid(client, &status, 0);
    CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0);
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        fprintf(stderr, "    the client ended with %d\n", WEXITSTATUS(status));
    }
}

/* Puts a copy of `from` where `to` is, as a new file, the way a renewal
 * replaces a certificate. */
static void replace(const char *from, const char *to)
{
    char fresh[700], line[300];
    snprintf(fresh, sizeof fresh, "%s.new", to);
    FILE *source = fopen(from, "r"), *copy = fopen(fresh, "w");
    CHECK(source != NULL && copy != NULL);
    if (source != NULL && copy != NULL) {
        while (fgets(line, sizeof line, source) != NULL) {
            fputs(line, copy);
        }
    }
    if (source != NULL) {
        fclose(source);
    }
    if (copy != NULL) {
        fclose(copy);
    }
    CHECK(rename(fresh, to) == 0);
}

/* What `identity` says of two files that are no certificate and its key. */
static void no_identity(const char *certificate, const char *key, const char *expected)
{
    const char *problem = NULL;
    void *identity = festrt_tls()->identity(certificate, key, &problem);
    CHECK(identity == NULL);
    CHECK_STR(problem != NULL ? problem : "", expected);
    if (identity != NULL) {
        festrt_tls()->identity_end(identity);
    }
}

/* Opens an HTTPS port, which must fail with `expected`. */
static void no_port(int64_t port, const char *certificate, size_t certificate_length,
                    const char *key, const char *expected)
{
    FestText kept = {NULL, 0, 0};
    int64_t line = -1;
    festrt_catch(NULL, true);
    festkit_http_open_port_secure(NULL, port, certificate, certificate_length, key, strlen(key),
                                  0);
    festrt_catch(NULL, false);
    CHECK(festrt_take_failure(&kept, &line));
    festrt_append_text(&kept, "", 1);
    CHECK_STR(kept.data != NULL ? kept.data : "", expected);
    festrt_text_free(&kept);
}

static void server_side(const char *ours, const char *other)
{
    static const char *const untrusted =
        "its certificate isn't signed by an authority in the sslrootcert file";
    const FestTls *kit = festrt_tls();
    char certificate[600], key[600], renewed[600], renewed_key[600], live[600], live_key[600],
        expected[1400];
    snprintf(certificate, sizeof certificate, "%s/server.pem", folder);
    snprintf(key, sizeof key, "%s/server.key", folder);
    snprintf(renewed, sizeof renewed, "%s/renewed.pem", folder);
    snprintf(renewed_key, sizeof renewed_key, "%s/renewed.key", folder);
    snprintf(live, sizeof live, "%s/live.pem", folder);
    snprintf(live_key, sizeof live_key, "%s/live.key", folder);

    /* Files that aren't there, that are something else, or that don't
     * belong together: the message names the file. */
    snprintf(expected, sizeof expected, "can't read the certificate in %s", live);
    no_identity(live, key, expected);
    snprintf(expected, sizeof expected, "can't read the key in %s", live_key);
    no_identity(certificate, live_key, expected);
    snprintf(expected, sizeof expected, "can't read the certificate in %s", key);
    no_identity(key, key, expected);
    snprintf(expected, sizeof expected, "can't read the key in %s", certificate);
    no_identity(certificate, certificate, expected);
    snprintf(expected, sizeof expected,
             "the key in %s doesn't belong to the certificate in %s", renewed_key, certificate);
    no_identity(certificate, renewed_key, expected);
    no_identity("", key, "the certificate's path is empty");
    no_identity(certificate, "", "the key's path is empty");
    /* A folder is no file. */
    snprintf(expected, sizeof expected, "can't read the certificate in %s", folder);
    no_identity(folder, key, expected);
    snprintf(expected, sizeof expected, "can't read the key in %s", folder);
    no_identity(certificate, folder, expected);

    /* The same through `open port`, which says which port it was. */
    snprintf(expected, sizeof expected, "can't open port 8443: can't read the certificate in %s.",
             live);
    no_port(8443, live, strlen(live), key, expected);
    snprintf(expected, sizeof expected,
             "can't open port 443: the key in %s doesn't belong to the certificate in %s.",
             renewed_key, certificate);
    no_port(443, certificate, strlen(certificate), renewed_key, expected);
    no_port(0, certificate, strlen(certificate), key,
            "a port is a number from 1 to 65535, not 0.");
    no_port(65536, live, strlen(live), key, "a port is a number from 1 to 65535, not 65536.");
    no_port(8443, "a\0b", 3, key, "can't open port 8443: a path can't hold a zero byte.");
    festrt_tls_set(NULL);
    no_port(8443, certificate, strlen(certificate), key,
            "this needs the tls kit, which this program was built without.");
    festkit_tls_use();
    {
        /* A port that is taken: the certificate was read, and is let go of. */
        struct sockaddr_in address;
        socklen_t length = sizeof address;
        int taken = socket(AF_INET, SOCK_STREAM, 0);
        memset(&address, 0, sizeof address);
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_ANY);
        CHECK(taken >= 0 && bind(taken, (struct sockaddr *)&address, sizeof address) == 0 &&
              listen(taken, 1) == 0 &&
              getsockname(taken, (struct sockaddr *)&address, &length) == 0);
        snprintf(expected, sizeof expected, "can't open port %d: it is already in use.",
                 ntohs(address.sin_port));
        no_port(ntohs(address.sin_port), certificate, strlen(certificate), key, expected);
        close(taken);
    }

    replace(certificate, live);
    replace(key, live_key);
    const char *problem = NULL;
    void *identity = kit->identity(live, live_key, &problem);
    CHECK(identity != NULL && problem == NULL);
    if (identity == NULL) {
        return;
    }
    serves(identity, ours, NULL);
    serves(identity, ours, NULL); /* and again, on a new connection */
    serves(identity, other, untrusted);

    /* A renewal, one file at a time. With only the certificate new, the
     * two don't belong together, and the old ones stay in use. */
    replace(renewed, live);
    serves(identity, ours, NULL);
    serves(identity, ours, NULL);
    /* With the key new as well, connections from then on get the new
     * certificate, which the other authority signed. */
    replace(renewed_key, live_key);
    serves(identity, other, NULL);
    serves(identity, ours, untrusted);
    /* Files that go missing, or turn into something unreadable, change
     * nothing about what is in use. */
    CHECK(unlink(live) == 0);
    serves(identity, other, NULL);
    replace(key, live);
    serves(identity, other, NULL);
    /* And back to the first pair. */
    replace(key, live_key);
    replace(certificate, live);
    serves(identity, ours, NULL);
    kit->identity_end(identity);
    kit->identity_end(NULL);
    CHECK(unlink(live) == 0 && unlink(live_key) == 0);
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

    snprintf(expected, sizeof expected, "can't read the certificates in %s", folder);
    meets(SERVES, "server.pem", "server.key", "localhost", folder, FESTRT_TLS_HOST, expected);

    /* What answers is no TLS, or nothing. */
    meets(SPEAKS_PLAIN, "server.pem", "server.key", "localhost", ours, FESTRT_TLS_HOST,
          "the encrypted connection couldn't be set up (");
    meets(SPEAKS_PLAIN, "server.pem", "server.key", "localhost", NULL, FESTRT_TLS_UNCHECKED,
          "the encrypted connection couldn't be set up (");
    meets(HANGS_UP, "server.pem", "server.key", "localhost", ours, FESTRT_TLS_HOST,
          "the encrypted connection couldn't be set up (");

    server_side(ours, other);

    static const char *const files[] = {"ca.pem",      "other-ca.pem", "server.pem",
                                        "server.key",  "expired.pem",  "expired.key",
                                        "future.pem",  "future.key",   "renewed.pem",
                                        "renewed.key"};
    for (size_t i = 0; i < sizeof files / sizeof files[0]; i++) {
        CHECK(unlink(in_folder(files[i])) == 0);
    }
    CHECK(rmdir(folder) == 0);
}
