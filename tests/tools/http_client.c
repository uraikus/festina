/* A client for the served cases in tests/cases/serve: it sends bytes to a
 * port on this machine exactly as written and prints what comes back, so
 * the tests need no outside tool.
 *
 *   http-client <port> wait            wait until the port takes connections
 *   http-client <port> <file>          one exchange per line of the file
 *
 * A line holds the bytes to send, with \r, \n and \\ written out. Before
 * them may come `slow:` to send a few bytes at a time, or `many <n>:` to
 * send on <n> connections at once and print how many gave the answer the
 * first one gave. A line that starts with # is skipped. After each
 * exchange the response is printed without its date and without carriage
 * returns, then a line `--`.
 *
 * `size:` prints the answer's headers and, in place of its body, how many
 * bytes that had, and `late:` waits a while before it reads the answer, so
 * that a long one fills what the system holds for it and the server has
 * to wait. An answer over TLS that ends without the goodbye TLS ends
 * with, as one cut short would, is followed by a line that says so.
 *
 * Before any of that may come `tls:`, `tls12:` or `tls13:`, for an
 * exchange over TLS, of any version or of that one, with the port in the
 * environment variable FESTINA_TEST_HTTPS_PORT. The server's certificate
 * must be for localhost and signed by the authority in ca.pem, in the
 * folder FESTINA_TEST_CERTS names; `tls other:` checks it against
 * other-ca.pem there instead, and `plain:` sends to that port without
 * TLS. The client speaks TLS with Mbed TLS itself, and not through
 * Festina's tls kit, so the two sides are not one piece of code. */
#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <netinet/in.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#include "mbedtls/ssl.h"
#include "mbedtls/x509_crt.h"
#include "psa/crypto.h"

/* One connection: plain, or with TLS over it. */
typedef struct {
    int descriptor;
    bool encrypted;
    mbedtls_ssl_context ssl;
    mbedtls_ssl_config config;
    mbedtls_x509_crt roots;
} Link;

static int random_for(void *unused, unsigned char *into, size_t length)
{
    (void)unused;
    return psa_generate_random(into, length) == PSA_SUCCESS ? 0 : -1;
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

static int connect_to(int port)
{
    struct sockaddr_in address;
    memset(&address, 0, sizeof address);
    address.sin_family = AF_INET;
    address.sin_port = htons((uint16_t)port);
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int descriptor = socket(AF_INET, SOCK_STREAM, 0);
    if (descriptor < 0) {
        return -1;
    }
    struct timeval limit = {20, 0}; /* a server that never answers fails the test */
    (void)setsockopt(descriptor, SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof limit);
    if (connect(descriptor, (struct sockaddr *)&address, sizeof address) != 0) {
        close(descriptor);
        return -1;
    }
    return descriptor;
}

static void pause_briefly(void)
{
    struct timespec wait = {0, 2000000};
    nanosleep(&wait, NULL);
}

/* How an exchange is to go. */
typedef struct {
    int port;
    bool tls;
    int version;         /* 0 for any, or 12 or 13 */
    const char *roots;   /* the file of authorities the certificate is checked against */
} Way;

/* Opens a connection, with the TLS handshake done and the certificate
 * checked where the way says so. False when there is none to be had. */
static bool open_link(Link *link, const Way *way)
{
    memset(link, 0, sizeof *link);
    link->descriptor = connect_to(way->port);
    if (link->descriptor < 0) {
        return false;
    }
    if (!way->tls) {
        return true;
    }
    mbedtls_ssl_init(&link->ssl);
    mbedtls_ssl_config_init(&link->config);
    mbedtls_x509_crt_init(&link->roots);
    link->encrypted = true;
    bool ready = psa_crypto_init() == PSA_SUCCESS &&
                 mbedtls_x509_crt_parse_file(&link->roots, way->roots) == 0 &&
                 mbedtls_ssl_config_defaults(&link->config, MBEDTLS_SSL_IS_CLIENT,
                                             MBEDTLS_SSL_TRANSPORT_STREAM,
                                             MBEDTLS_SSL_PRESET_DEFAULT) == 0;
    if (ready) {
        mbedtls_ssl_conf_rng(&link->config, random_for, NULL);
        mbedtls_ssl_conf_authmode(&link->config, MBEDTLS_SSL_VERIFY_REQUIRED);
        mbedtls_ssl_conf_ca_chain(&link->config, &link->roots, NULL);
        if (way->version == 12) {
            mbedtls_ssl_conf_max_tls_version(&link->config, MBEDTLS_SSL_VERSION_TLS1_2);
        } else if (way->version == 13) {
            mbedtls_ssl_conf_min_tls_version(&link->config, MBEDTLS_SSL_VERSION_TLS1_3);
        }
        ready = mbedtls_ssl_setup(&link->ssl, &link->config) == 0 &&
                mbedtls_ssl_set_hostname(&link->ssl, "localhost") == 0;
    }
    if (ready) {
        mbedtls_ssl_set_bio(&link->ssl, &link->descriptor, send_some, receive_some, NULL);
        ready = mbedtls_ssl_handshake(&link->ssl) == 0;
    }
    if (!ready) {
        mbedtls_ssl_free(&link->ssl);
        mbedtls_ssl_config_free(&link->config);
        mbedtls_x509_crt_free(&link->roots);
        close(link->descriptor);
        link->descriptor = -1;
    }
    return ready;
}

/* Says that nothing more will be sent, as a client that waits for the
 * rest of the answer does. */
static void done_sending(Link *link)
{
    if (link->encrypted) {
        (void)mbedtls_ssl_close_notify(&link->ssl);
    } else {
        shutdown(link->descriptor, SHUT_WR);
    }
}

static void close_link(Link *link)
{
    if (link->encrypted) {
        mbedtls_ssl_free(&link->ssl);
        mbedtls_ssl_config_free(&link->config);
        mbedtls_x509_crt_free(&link->roots);
    }
    if (link->descriptor >= 0) {
        close(link->descriptor);
    }
}

static void send_all(Link *link, const char *bytes, size_t length, int slow)
{
    size_t step = slow ? 3 : length;
    for (size_t sent = 0; sent < length;) {
        size_t now = length - sent < step ? length - sent : step;
        ssize_t wrote = link->encrypted
                            ? mbedtls_ssl_write(&link->ssl, (const unsigned char *)bytes + sent,
                                                now)
                            : send(link->descriptor, bytes + sent, now, MSG_NOSIGNAL);
        if (wrote <= 0) {
            return;
        }
        sent += (size_t)wrote;
        if (slow) {
            pause_briefly();
        }
    }
}

/* Reads until the server closes, into a new string. */
static bool ended_well = true; /* the last answer read over TLS ended with its goodbye */

static char *read_all(Link *link, size_t *length)
{
    ended_well = true;
    size_t capacity = 4096;
    char *text = malloc(capacity);
    *length = 0;
    while (text != NULL) {
        if (capacity - *length < 2048) {
            capacity *= 2;
            char *grown = realloc(text, capacity);
            if (grown == NULL) {
                break;
            }
            text = grown;
        }
        ssize_t got;
        if (link->encrypted) {
            do {
                got = mbedtls_ssl_read(&link->ssl, (unsigned char *)text + *length,
                                       capacity - *length - 1);
            } while (got == MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET);
            if (got <= 0) {
                ended_well = got == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY;
            }
        } else {
            got = recv(link->descriptor, text + *length, capacity - *length - 1, 0);
        }
        if (got <= 0) {
            break;
        }
        *length += (size_t)got;
    }
    if (text != NULL) {
        text[*length] = '\0';
    }
    return text;
}

/* Prints a response without carriage returns and without its date lines. */
static void print_response(const char *text, size_t length)
{
    size_t line = 0;
    for (size_t i = 0; i <= length; i++) {
        if (i == length || text[i] == '\n') {
            if (!(i - line >= 5 && memcmp(text + line, "date:", 5) == 0)) {
                for (size_t k = line; k < i; k++) {
                    if (text[k] != '\r') {
                        putchar(text[k]);
                    }
                }
                if (i < length || i > line) {
                    putchar('\n');
                }
            }
            line = i + 1;
        }
    }
    printf("--\n");
}

/* Turns \r, \n and \\ into the bytes they stand for, in place. */
static size_t unescape(char *text)
{
    size_t made = 0;
    for (size_t i = 0; text[i] != '\0'; i++) {
        if (text[i] == '\\' && text[i + 1] != '\0') {
            i++;
            text[made++] = text[i] == 'r' ? '\r' : text[i] == 'n' ? '\n' : text[i];
        } else {
            text[made++] = text[i];
        }
    }
    return made;
}

int main(int argc, char **argv)
{
    if (argc != 3) {
        fprintf(stderr, "usage: http-client <port> wait | <file>\n");
        return 2;
    }
    int port = atoi(argv[1]);
    if (strcmp(argv[2], "wait") == 0) {
        for (int tries = 0; tries < 2500; tries++) {
            int descriptor = connect_to(port);
            if (descriptor >= 0) {
                close(descriptor);
                return 0;
            }
            pause_briefly();
            pause_briefly();
        }
        return 1;
    }
    FILE *file = fopen(argv[2], "r");
    if (file == NULL) {
        fprintf(stderr, "http-client: can't read %s\n", argv[2]);
        return 2;
    }
    static char line[70000];
    static char roots[600], other_roots[600];
    const char *certs = getenv("FESTINA_TEST_CERTS");
    snprintf(roots, sizeof roots, "%s/ca.pem", certs != NULL ? certs : ".");
    snprintf(other_roots, sizeof other_roots, "%s/other-ca.pem", certs != NULL ? certs : ".");
    while (fgets(line, sizeof line, file) != NULL) {
        size_t size = strlen(line);
        if (size > 0 && line[size - 1] == '\n') {
            line[size - 1] = '\0';
        }
        if (line[0] == '#' || line[0] == '\0') {
            continue;
        }
        char *bytes = line;
        int slow = 0, many = 1;
        Way way = {port, false, 0, roots};
        const char *secure = getenv("FESTINA_TEST_HTTPS_PORT");
        if (strncmp(bytes, "plain:", 6) == 0) {
            way.port = secure != NULL ? atoi(secure) : 0;
            bytes += 6;
        } else if (strncmp(bytes, "tls", 3) == 0 && strchr(bytes, ':') != NULL &&
                   strchr(bytes, ':') - bytes <= 9) {
            way.port = secure != NULL ? atoi(secure) : 0;
            way.tls = true;
            way.version = strncmp(bytes, "tls12", 5) == 0 ? 12 : strncmp(bytes, "tls13", 5) == 0 ? 13 : 0;
            if (strncmp(bytes, "tls other:", 10) == 0) {
                way.roots = other_roots;
            }
            bytes = strchr(bytes, ':') + 1;
        }
        bool sized = strncmp(bytes, "size:", 5) == 0;
        if (sized) {
            bytes += 5;
        }
        bool late = strncmp(bytes, "late:", 5) == 0;
        if (late) {
            bytes += 5;
        }
        if (strncmp(bytes, "slow:", 5) == 0) {
            slow = 1;
            bytes += 5;
        } else if (strncmp(bytes, "many ", 5) == 0) {
            many = atoi(bytes + 5);
            bytes = strchr(bytes, ':');
            if (bytes == NULL || many < 1 || many > 4000) {
                fprintf(stderr, "http-client: bad line\n");
                return 2;
            }
            bytes++;
        }
        size_t length = unescape(bytes);
        if (many == 1) {
            Link link;
            if (!open_link(&link, &way)) {
                printf("no connection\n--\n");
                continue;
            }
            send_all(&link, bytes, length, slow);
            done_sending(&link);
            if (late) {
                struct timespec wait = {0, 700000000};
                nanosleep(&wait, NULL);
            }
            size_t got;
            char *response = read_all(&link, &got);
            bool cut = link.encrypted && !ended_well;
            close_link(&link);
            char *body = response != NULL && sized ? strstr(response, "\r\n\r\n") : NULL;
            if (body != NULL) {
                size_t head = (size_t)(body - response) + 4;
                char count[64];
                int digits = snprintf(count, sizeof count, "(a body of %zu bytes)\n", got - head);
                memcpy(response + head, count, (size_t)digits);
                got = head + (size_t)digits;
            }
            if (response != NULL) {
                print_response(response, got);
            }
            if (cut) {
                printf("(the connection ended without a goodbye)\n--\n");
            }
            free(response);
            continue;
        }
        /* Every connection is opened and written to before any is read. */
        Link *links = malloc((size_t)many * sizeof *links);
        if (links == NULL) {
            return 2;
        }
        for (int i = 0; i < many; i++) {
            if (open_link(&links[i], &way)) {
                send_all(&links[i], bytes, length, 0);
                done_sending(&links[i]);
            }
        }
        char *first = NULL;
        size_t first_length = 0;
        int same = 0;
        for (int i = 0; i < many; i++) {
            if (links[i].descriptor < 0) {
                continue;
            }
            size_t got;
            char *response = read_all(&links[i], &got);
            close_link(&links[i]);
            if (response == NULL) {
                continue;
            }
            /* Compare from the blank line on: the body, not the date. */
            const char *body = strstr(response, "\r\n\r\n");
            if (first == NULL) {
                first = response;
                first_length = got;
                same++;
                continue;
            }
            const char *first_body = strstr(first, "\r\n\r\n");
            if (body != NULL && first_body != NULL && strcmp(body, first_body) == 0) {
                same++;
            }
            free(response);
        }
        if (first != NULL) {
            print_response(first, first_length);
        }
        printf("%d of %d connections got that answer\n--\n", same, many);
        free(first);
        free(links);
    }
    fclose(file);
    return 0;
}
