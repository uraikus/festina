/* Requests to other servers (specification.md 3.21), against a server the
 * test runs itself in a process of its own. The server answers by the
 * path it is asked for, so each check asks for the reply it is about;
 * `/echo` answers with the request as it arrived, which shows what was
 * sent. */
#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "certs.h"
#include "check.h"
#include "festkit_http.h"
#include "festkit_tls.h"
#include "festrt.h"
#include "mbedtls/ssl.h"
#include "mbedtls/x509_crt.h"
#include "psa/crypto.h"

static char folder[] = "/tmp/festina-request.XXXXXX";
static char ca[600], other_ca[600], certificate[600], key[600];

/* ---- The server ---- */

typedef struct {
    int client;
    mbedtls_ssl_context *ssl; /* NULL on a plain port */
} Peer;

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

static long peer_read(Peer *peer, char *into, size_t size)
{
    if (peer->ssl != NULL) {
        return mbedtls_ssl_read(peer->ssl, (unsigned char *)into, size);
    }
    return recv(peer->client, into, size, 0);
}

static void peer_write(Peer *peer, const char *data, size_t length)
{
    size_t sent = 0;
    while (sent < length) {
        long wrote = peer->ssl != NULL
                         ? mbedtls_ssl_write(peer->ssl, (const unsigned char *)data + sent,
                                             length - sent)
                         : send(peer->client, data + sent, length - sent, MSG_NOSIGNAL);
        if (wrote <= 0) {
            return;
        }
        sent += (size_t)wrote;
    }
}

static void say(Peer *peer, const char *text)
{
    peer_write(peer, text, strlen(text));
}

/* Answers one request. `other` is the port of the server's other side:
 * the plain one's for the encrypted, and the other way around. */
static void answer(Peer *peer, int port, int other)
{
    static char request[70000];
    char reply[70400], line[300];
    size_t length = 0, head = 0, wanted = 0;
    while (head == 0 || length < head + wanted) {
        long got = peer_read(peer, request + length, sizeof request - 1 - length);
        if (got <= 0) {
            return;
        }
        length += (size_t)got;
        request[length] = '\0';
        if (request[0] == 0x16) {
            /* A TLS greeting on the plain side, which says so as servers do. */
            say(peer, "HTTP/1.1 400 Bad Request\r\ncontent-length: 0\r\n\r\n");
            return;
        }
        const char *end = strstr(request, "\r\n\r\n");
        if (head == 0 && end != NULL) {
            head = (size_t)(end - request) + 4;
            const char *size = strstr(request, "content-length: ");
            wanted = size != NULL && size < end ? (size_t)atol(size + 16) : 0;
        }
    }
    char path[200] = "";
    (void)sscanf(request, "%*s %199s", path);
    if (strncmp(path, "/echo", 5) == 0 || strstr(path, "y=2") != NULL) {
        snprintf(reply, sizeof reply,
                 "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\ncontent-length: %zu\r\n\r\n%s",
                 length, request);
        say(peer, reply);
    } else if (strcmp(path, "/chunked") == 0) {
        say(peer, "HTTP/1.1 200 OK\r\nTransfer-Encoding: gzip, chunked\r\n\r\n"
                  "6;note=1\r\nhello \r\n");
        say(peer, "5\r\nwo");
        say(peer, "rld\r\n0\r\nx-after: 1\r\n\r\n");
    } else if (strcmp(path, "/chunk-broken") == 0) {
        say(peer, "HTTP/1.1 200 OK\r\ntransfer-encoding: chunked\r\n\r\n5\r\nhelloXX");
    } else if (strcmp(path, "/chunk-short") == 0) {
        say(peer, "HTTP/1.1 200 OK\r\ntransfer-encoding: chunked\r\n\r\n5\r\nhel");
    } else if (strcmp(path, "/chunk-word") == 0) {
        say(peer, "HTTP/1.1 200 OK\r\ntransfer-encoding: chunked\r\n\r\nfive\r\nhello\r\n");
    } else if (strcmp(path, "/chunk-huge") == 0) {
        say(peer, "HTTP/1.1 200 OK\r\ntransfer-encoding: chunked\r\n\r\n40000001\r\n");
    } else if (strcmp(path, "/close") == 0) {
        say(peer, "HTTP/1.0 200 OK\r\n\r\nall of it, ");
        say(peer, "up to the close");
    } else if (strcmp(path, "/continue") == 0) {
        say(peer, "HTTP/1.1 100 Continue\r\n\r\nHTTP/1.1 103 Early Hints\r\nlink: x\r\n\r\n");
        say(peer, "HTTP/1.1 201 Created\r\ncontent-length: 4\r\n\r\nmade");
    } else if (strcmp(path, "/head") == 0) {
        say(peer, "HTTP/1.1 200 OK\r\ncontent-length: 5\r\n\r\n");
    } else if (strcmp(path, "/204") == 0) {
        say(peer, "HTTP/1.1 204 No Content\r\ncontent-length: 5\r\n\r\n");
    } else if (strcmp(path, "/404") == 0) {
        say(peer, "HTTP/1.1 404 Not Found\r\ncontent-length: 4\r\n\r\ngone");
    } else if (strcmp(path, "/headers") == 0) {
        say(peer, "HTTP/1.1 200 OK\r\nSet-Cookie: a=1\r\nX-Padded:  \t two words \t\r\n"
                  "set-cookie: b=2\r\nx.dotted: yes\r\nx-empty:\r\ncontent-length: 0\r\n\r\n");
    } else if (path[1] == 'r' && strlen(path) == 5) {
        /* /r301 and the rest: that redirect, to /echo */
        snprintf(reply, sizeof reply,
                 "HTTP/1.1 %s Moved\r\nlocation: /echo?from=%s\r\ncontent-length: 5\r\n\r\nmoved",
                 path + 2, path + 2);
        say(peer, reply);
    } else if (strcmp(path, "/rel/a") == 0) {
        say(peer, "HTTP/1.1 302 Found\r\nlocation: echo/b?x=1#part\r\ncontent-length: 0\r\n\r\n");
    } else if (strncmp(path, "/rel/echo/b", 11) == 0) {
        say(peer, "HTTP/1.1 302 Found\r\nlocation: ?y=2\r\ncontent-length: 0\r\n\r\n");
    } else if (strcmp(path, "/loop") == 0) {
        say(peer, "HTTP/1.1 302 Found\r\nlocation: /loop\r\ncontent-length: 0\r\n\r\n");
    } else if (strncmp(path, "/hops/", 6) == 0) {
        /* /hops/N redirects N more times, then echoes */
        int left = atoi(path + 6);
        if (left == 0) {
            snprintf(line, sizeof line, "/echo");
        } else {
            snprintf(line, sizeof line, "/hops/%d", left - 1);
        }
        snprintf(reply, sizeof reply,
                 "HTTP/1.1 307 Temporary\r\nlocation: %s\r\ncontent-length: 0\r\n\r\n", line);
        say(peer, reply);
    } else if (strcmp(path, "/other-name") == 0) {
        /* the same server, by another name */
        snprintf(reply, sizeof reply,
                 "HTTP/1.1 307 Temporary\r\nlocation: //localhost:%d/echo\r\n"
                 "content-length: 0\r\n\r\n",
                 port);
        say(peer, reply);
    } else if (strcmp(path, "/same-name") == 0) {
        snprintf(reply, sizeof reply,
                 "HTTP/1.1 307 Temporary\r\nlocation: HTTP://127.0.0.1:%d/echo\r\n"
                 "content-length: 0\r\n\r\n",
                 port);
        say(peer, reply);
    } else if (strcmp(path, "/to-plain") == 0) {
        snprintf(reply, sizeof reply,
                 "HTTP/1.1 302 Found\r\nlocation: http://localhost:%d/echo\r\n"
                 "content-length: 0\r\n\r\n",
                 other);
        say(peer, reply);
    } else if (strcmp(path, "/to-encrypted") == 0) {
        snprintf(reply, sizeof reply,
                 "HTTP/1.1 302 Found\r\nlocation: https://localhost:%d/echo\r\n"
                 "content-length: 0\r\n\r\n",
                 other);
        say(peer, reply);
    } else if (strcmp(path, "/other-port") == 0) {
        snprintf(reply, sizeof reply,
                 "HTTP/1.1 307 Temporary\r\nlocation: https://127.0.0.1:%d/echo\r\n"
                 "content-length: 0\r\n\r\n",
                 other);
        say(peer, reply);
    } else if (strcmp(path, "/nowhere") == 0) {
        say(peer, "HTTP/1.1 302 Found\r\nlocation: http://[zz/\r\ncontent-length: 0\r\n\r\n");
    } else if (strcmp(path, "/no-location") == 0) {
        say(peer, "HTTP/1.1 302 Found\r\ncontent-length: 4\r\n\r\nstay");
    } else if (strcmp(path, "/short") == 0) {
        say(peer, "HTTP/1.1 200 OK\r\ncontent-length: 10\r\n\r\nabc");
    } else if (strcmp(path, "/long") == 0) {
        say(peer, "HTTP/1.1 200 OK\r\ncontent-length: 3\r\n\r\nabcdef");
    } else if (strcmp(path, "/garbage") == 0) {
        say(peer, "hello there\r\n\r\n");
    } else if (strcmp(path, "/no-status") == 0) {
        say(peer, "HTTP/1.1 OK\r\n\r\n");
    } else if (strcmp(path, "/bad-header") == 0) {
        say(peer, "HTTP/1.1 200 OK\r\nno colon here\r\n\r\n");
    } else if (strcmp(path, "/bad-length") == 0) {
        say(peer, "HTTP/1.1 200 OK\r\ncontent-length: 1x\r\n\r\na");
    } else if (strcmp(path, "/too-large") == 0) {
        say(peer, "HTTP/1.1 200 OK\r\ncontent-length: 1073741825\r\n\r\n");
    } else if (strcmp(path, "/largest") == 0) {
        say(peer, "HTTP/1.1 200 OK\r\ncontent-length: 1073741824\r\n\r\n");
    } else if (strcmp(path, "/silent") == 0) {
        return; /* closes without a word */
    } else if (strcmp(path, "/hang") == 0) {
        char more[64];
        while (peer_read(peer, more, sizeof more) > 0) {
        }
    } else if (strcmp(path, "/big") == 0) {
        /* 300,000 bytes, in chunks of several sizes */
        static char big[300001];
        for (size_t i = 0; i < 300000; i++) {
            big[i] = (char)('a' + i % 26);
        }
        say(peer, "HTTP/1.1 200 OK\r\ntransfer-encoding: chunked\r\n\r\n");
        for (size_t at = 0, size = 1; at < 300000; at += size, size = size * 3 + 1) {
            if (size > 300000 - at) {
                size = 300000 - at;
            }
            snprintf(line, sizeof line, "%zX\r\n", size);
            say(peer, line);
            peer_write(peer, big + at, size);
            say(peer, "\r\n");
        }
        say(peer, "0\r\n\r\n");
    } else {
        say(peer, "HTTP/1.1 500 Unknown\r\ncontent-length: 0\r\n\r\n");
    }
}

/* One side of the server: every connection in turn, until it is killed. */
static void serve(int listener, bool secure, int port, int other)
{
    mbedtls_ssl_config config;
    mbedtls_x509_crt chain;
    mbedtls_pk_context secret;
    if (secure) {
        mbedtls_ssl_config_init(&config);
        mbedtls_x509_crt_init(&chain);
        mbedtls_pk_init(&secret);
        if (psa_crypto_init() != PSA_SUCCESS ||
            mbedtls_x509_crt_parse_file(&chain, certificate) != 0 ||
            mbedtls_pk_parse_keyfile(&secret, key, NULL, random_for, NULL) != 0 ||
            mbedtls_ssl_config_defaults(&config, MBEDTLS_SSL_IS_SERVER,
                                        MBEDTLS_SSL_TRANSPORT_STREAM,
                                        MBEDTLS_SSL_PRESET_DEFAULT) != 0 ||
            mbedtls_ssl_conf_own_cert(&config, &chain, &secret) != 0) {
            _exit(3);
        }
        mbedtls_ssl_conf_rng(&config, random_for, NULL);
    }
    for (;;) {
        Peer peer = {accept(listener, NULL, NULL), NULL};
        mbedtls_ssl_context ssl;
        if (peer.client < 0) {
            _exit(2);
        }
        if (secure) {
            mbedtls_ssl_init(&ssl);
            if (mbedtls_ssl_setup(&ssl, &config) != 0) {
                _exit(3);
            }
            mbedtls_ssl_set_bio(&ssl, &peer.client, send_some, receive_some, NULL);
            if (mbedtls_ssl_handshake(&ssl) == 0) {
                peer.ssl = &ssl;
                answer(&peer, port, other);
                (void)mbedtls_ssl_close_notify(&ssl);
            }
            mbedtls_ssl_free(&ssl);
        } else {
            answer(&peer, port, other);
        }
        (void)close(peer.client);
    }
}

static int plain_port, secure_port;
static pid_t servers[2];

static int listen_anywhere(int *port)
{
    struct sockaddr_in address;
    socklen_t length = sizeof address;
    int listener = socket(AF_INET, SOCK_STREAM, 0);
    memset(&address, 0, sizeof address);
    address.sin_family = AF_INET;
    /* Every address of this machine, so that 127.0.0.2 reaches it too. */
    address.sin_addr.s_addr = htonl(INADDR_ANY);
    CHECK(listener >= 0 && bind(listener, (struct sockaddr *)&address, sizeof address) == 0 &&
          listen(listener, 16) == 0 &&
          getsockname(listener, (struct sockaddr *)&address, &length) == 0);
    *port = ntohs(address.sin_port);
    return listener;
}

static void start_servers(void)
{
    int plain = listen_anywhere(&plain_port), secure = listen_anywhere(&secure_port);
    fflush(NULL);
    for (int i = 0; i < 2; i++) {
        servers[i] = fork();
        if (servers[i] == 0) {
            close(i == 0 ? secure : plain);
            serve(i == 0 ? plain : secure, i == 1, i == 0 ? plain_port : secure_port,
                  i == 0 ? secure_port : plain_port);
        }
    }
    close(plain);
    close(secure);
}

static void stop_servers(void)
{
    for (int i = 0; i < 2; i++) {
        int status;
        kill(servers[i], SIGKILL);
        waitpid(servers[i], &status, 0);
    }
}

/* ---- The checks ---- */

static FestThing *reply = NULL;
static char held[4][70000];

/* A property of the last reply, as text. */
static const char *of(const char *name)
{
    static int next = 0;
    char *into = held[next++ % 4];
    FestText text = {NULL, 0, 0};
    festrt_thing_get_text(reply, name, strlen(name), &text, 0);
    snprintf(into, sizeof held[0], "%.*s", (int)text.length, text.data != NULL ? text.data : "");
    festrt_text_free(&text);
    return into;
}

/* Begins a request to the test's server: `https` or `http`, then the
 * rest of the address. */
static void begin(unsigned method, bool secure, const char *rest)
{
    char address[400];
    snprintf(address, sizeof address, "%s://127.0.0.1:%d%s", secure ? "https" : "http",
             secure ? secure_port : plain_port, rest);
    festkit_request_begin(method);
    festkit_request_address(address, strlen(address), false);
}

static void send_it(void)
{
    festkit_request_send(&reply, 0);
}

/* Sends a GET for a path and checks the status and the body. */
static void gets(const char *path, int status, const char *body)
{
    begin(FESTKIT_REQUEST_GET, false, path);
    send_it();
    CHECK(festrt_thing_get_integer(reply, "status", 6, 0) == status);
    CHECK_STR(of("body"), body);
    CHECK_STR(of("error"), "");
}

/* Sends a GET for a path that gets no reply, and checks why. */
static void fails(const char *path, const char *error)
{
    begin(FESTKIT_REQUEST_GET, false, path);
    send_it();
    CHECK(festrt_thing_get_integer(reply, "status", 6, 0) == 0);
    CHECK_STR(of("body"), "");
    CHECK_STR(of("error"), error);
    CHECK(reply->count == 4); /* status, body, error, and header with nothing in it */
}

/* Sends a request to an address as written and checks why it got no reply. */
static void refused(const char *address, const char *error)
{
    festkit_request_begin(FESTKIT_REQUEST_GET);
    festkit_request_address(address, strlen(address), false);
    send_it();
    CHECK(festrt_thing_get_integer(reply, "status", 6, 0) == 0);
    CHECK_STR(of("error"), error);
}

/* Whether the echoed request has this line among its headers. */
static bool sent(const char *line)
{
    char wanted[400];
    snprintf(wanted, sizeof wanted, "\r\n%s\r\n", line);
    return strstr(of("body"), wanted) != NULL;
}

static void failed_with(const char *expected)
{
    FestText kept = {NULL, 0, 0};
    int64_t line = -1;
    CHECK(festrt_take_failure(&kept, &line) && !festrt_failing());
    festrt_append_text(&kept, "", 1);
    CHECK_STR(kept.data != NULL ? kept.data : "", expected);
    festrt_text_free(&kept);
}

static void replies(void)
{
    char expected[400];
    gets("/chunked", 200, "hello world");
    gets("/close", 200, "all of it, up to the close");
    gets("/continue", 201, "made");
    gets("/204", 204, "");
    gets("/404", 404, "gone");
    gets("/long", 200, "abc"); /* no more than the length it gave */
    gets("/no-location", 302, "stay");
    begin(FESTKIT_REQUEST_HEAD, false, "/head");
    send_it();
    CHECK(festrt_thing_get_integer(reply, "status", 6, 0) == 200);
    CHECK_STR(of("body"), "");
    CHECK_STR(of("header.content-length"), "5");
    /* 300,000 bytes in chunks from 1 byte to many thousands */
    begin(FESTKIT_REQUEST_GET, false, "/big");
    send_it();
    const char *big = of("body");
    bool whole = strlen(big) == 60000 + 9999; /* `of` keeps the first 69,999 */
    for (size_t i = 0; whole && i < 69999; i++) {
        whole = big[i] == (char)('a' + i % 26);
    }
    CHECK(whole);
    FestText text = {NULL, 0, 0};
    festrt_thing_get_text(reply, "body", 4, &text, 0);
    CHECK(text.length == 300000 && text.data[299999] == (char)('a' + 299999 % 26));
    festrt_text_free(&text);

    /* Headers: names in small letters, read in any case; one sent twice
     * joined; the space around a value dropped. */
    gets("/headers", 200, "");
    CHECK_STR(of("header.set-cookie"), "a=1, b=2");
    CHECK_STR(of("header.Set-Cookie"), "a=1, b=2");
    CHECK_STR(of("header.x-padded"), "two words");
    CHECK_STR(of("header.x-empty"), "");
    CHECK_STR(of("header.x-missing"), "");
    FestThing *headers = NULL;
    festrt_thing_get_thing(reply, "header", 6, &headers, 0);
    CHECK(headers != NULL && headers->count == 5);
    bool dotted = false;
    for (uint64_t i = 0; headers != NULL && i < headers->count; i++) {
        dotted = dotted || (headers->properties[i].length == 8 &&
                            memcmp(headers->properties[i].name, "x.dotted", 8) == 0);
    }
    CHECK(dotted);
    festrt_thing_free(&headers);

    /* What isn't a reply. */
    snprintf(expected, sizeof expected, "%s", "127.0.0.1 didn't send a whole reply");
    fails("/short", expected);
    fails("/silent", expected);
    fails("/garbage", expected);
    fails("/no-status", expected);
    fails("/bad-header", expected);
    fails("/bad-length", expected);
    fails("/chunk-broken", expected);
    fails("/chunk-short", expected);
    fails("/chunk-word", expected);
    fails("/too-large", "127.0.0.1's reply is larger than 1 GB");
    fails("/chunk-huge", "127.0.0.1's reply is larger than 1 GB");
    /* The largest is taken, and then never comes. */
    fails("/largest", expected);
}

static void sends(void)
{
    char line[200];
    /* What goes out when the program gives nothing but the address. */
    begin(FESTKIT_REQUEST_GET, false, "/echo?a=1&b=two");
    send_it();
    CHECK(festrt_thing_get_integer(reply, "status", 6, 0) == 200);
    CHECK(strncmp(of("body"), "GET /echo?a=1&b=two HTTP/1.1\r\n", 30) == 0);
    snprintf(line, sizeof line, "host: 127.0.0.1:%d", plain_port);
    CHECK(sent(line));
    CHECK(sent("user-agent: festina"));
    CHECK(sent("accept: */*"));
    CHECK(sent("connection: close"));
    CHECK(strstr(of("body"), "content-") == NULL);
    CHECK_STR(of("header.content-type"), "text/plain");

    /* Every method, by its name. */
    static const char *const names[] = {"",       "GET",    "POST", "PUT",
                                        "PATCH",  "DELETE", "HEAD", "OPTIONS"};
    for (unsigned method = 1; method <= 7; method++) {
        if (method == FESTKIT_REQUEST_HEAD) {
            continue; /* its reply has no body to show it */
        }
        begin(method, false, "/echo");
        send_it();
        snprintf(line, sizeof line, "%s /echo HTTP/1.1\r\n", names[method]);
        CHECK(strncmp(of("body"), line, strlen(line)) == 0);
        /* A method that brings a body says how long it is, even with none. */
        CHECK(sent("content-length: 0") == (method == FESTKIT_REQUEST_POST ||
                                            method == FESTKIT_REQUEST_PUT ||
                                            method == FESTKIT_REQUEST_PATCH));
    }

    /* A body: text, and JSON. */
    begin(FESTKIT_REQUEST_POST, false, "/echo");
    festkit_request_body("some text", 9, false);
    send_it();
    CHECK(sent("content-type: text/plain; charset=utf-8") && sent("content-length: 9"));
    CHECK(strstr(of("body"), "\r\n\r\nsome text") != NULL);
    begin(FESTKIT_REQUEST_PUT, false, "/echo");
    festkit_request_body("{\"a\":1}", 7, true);
    send_it();
    CHECK(sent("content-type: application/json") && sent("content-length: 7"));
    CHECK(strstr(of("body"), "\r\n\r\n{\"a\":1}") != NULL);
    /* An empty body is still a body. */
    begin(FESTKIT_REQUEST_GET, false, "/echo");
    festkit_request_body("", 0, false);
    send_it();
    CHECK(sent("content-length: 0") && sent("content-type: text/plain; charset=utf-8"));

    /* Headers: one for each property, in small letters, of any plain type;
     * the program's own win over the kit's, but for the three that say how
     * the request is sent. */
    FestThing *headers = NULL;
    festrt_thing_assign(&headers);
    festrt_thing_set_text(headers, "X-Token", 7, "abc def", 7, 0);
    festrt_thing_set_bits(headers, "x-count", 7, 2, 42, 0);
    festrt_thing_set_bits(headers, "x-on", 4, 4, 1, 0);
    double half = 2.5;
    uint64_t bits;
    memcpy(&bits, &half, sizeof bits);
    festrt_thing_set_bits(headers, "x-half", 6, 3, bits, 0);
    festrt_thing_set_text(headers, "User-Agent", 10, "mine", 4, 0);
    festrt_thing_set_text(headers, "accept", 6, "text/html", 9, 0);
    festrt_thing_set_text(headers, "content-type", 12, "text/csv", 8, 0);
    festrt_thing_set_text(headers, "Content-Length", 14, "999", 3, 0);
    festrt_thing_set_text(headers, "connection", 10, "keep-alive", 10, 0);
    festrt_thing_set_text(headers, "Transfer-Encoding", 17, "chunked", 7, 0);
    festrt_thing_set_text(headers, "host", 4, "example.test", 12, 0);
    begin(FESTKIT_REQUEST_POST, false, "/echo");
    festkit_request_body("a,b", 3, false);
    festkit_request_headers(headers);
    send_it();
    CHECK(sent("x-token: abc def") && sent("x-count: 42") && sent("x-on: true") &&
          sent("x-half: 2.5"));
    CHECK(sent("user-agent: mine") && !sent("user-agent: festina"));
    CHECK(sent("accept: text/html") && !sent("accept: */*"));
    CHECK(sent("content-type: text/csv") && !sent("content-type: text/plain; charset=utf-8"));
    CHECK(sent("content-length: 3") && !sent("content-length: 999"));
    CHECK(sent("connection: close") && !sent("connection: keep-alive"));
    CHECK(strstr(of("body"), "ransfer-") == NULL);
    CHECK(sent("host: example.test") && strstr(of("body"), "host: 127") == NULL);
    festrt_thing_free(&headers);

    /* Headers a request can't have. */
    static const struct {
        const char *name, *value;
        unsigned type;
        const char *error;
    } bad[] = {
        {"two words", "x", 1, "a header can't be named \"two words\""},
        {"x:y", "x", 1, "a header can't be named \"x:y\""},
        {"x-line", "a\r\nb: c", 1, "the x-line header's value has a line break in it"},
        {"x-feed", "a\nb", 1, "the x-feed header's value has a line break in it"},
        {"x-thing", NULL, 6,
         "a header is text, a number or a boolean, and the x-thing header is a thing"},
    };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        FestThing *inner = NULL;
        festrt_thing_assign(&headers);
        festrt_thing_set_text(headers, "x-good", 6, "yes", 3, 0);
        if (bad[i].type == 1) {
            FestProperty *property = festrt_thing_add(headers, bad[i].name, strlen(bad[i].name));
            property->type = 1;
            festrt_text_set(&property->value.text, bad[i].value, strlen(bad[i].value));
        } else {
            festrt_thing_assign(&inner);
            festrt_thing_set_thing(headers, bad[i].name, strlen(bad[i].name), inner, 0);
            festrt_thing_free(&inner);
        }
        begin(FESTKIT_REQUEST_GET, false, "/echo");
        festkit_request_headers(headers);
        send_it();
        CHECK(festrt_thing_get_integer(reply, "status", 6, 0) == 0);
        CHECK_STR(of("error"), bad[i].error);
        festrt_thing_free(&headers);
    }

    /* A value in the address stays the one piece it was put in as. */
    festkit_request_begin(FESTKIT_REQUEST_GET);
    snprintf(line, sizeof line, "http://127.0.0.1:%d/echo/", plain_port);
    festkit_request_address(line, strlen(line), false);
    festkit_request_address("a b/c?d&e=f#g%h\xC3\xA9~-._", 21, true);
    festkit_request_address("?q=", 3, false);
    festkit_request_address("", 0, true);
    festkit_request_address("AZaz09", 6, true);
    send_it();
    const char *encoded = "GET /echo/a%20b%2Fc%3Fd%26e%3Df%23g%25h%C3%A9~-._?q=AZaz09 HTTP/1.1\r\n";
    CHECK(strncmp(of("body"), encoded, strlen(encoded)) == 0);

    /* What follows a `#` isn't sent, and an address with no path asks for `/`. */
    begin(FESTKIT_REQUEST_GET, false, "/echo?x=1#part");
    send_it();
    CHECK(strncmp(of("body"), "GET /echo?x=1 HTTP/1.1\r\n", 24) == 0);
    gets("", 500, "");
    gets("?x", 500, "");
    snprintf(line, sizeof line, "HTTP://LOCALHOST:%d/echo", plain_port);
    festkit_request_begin(FESTKIT_REQUEST_GET);
    festkit_request_address(line, strlen(line), false);
    send_it();
    snprintf(line, sizeof line, "host: localhost:%d", plain_port);
    CHECK(sent(line));
}

static void addresses(void)
{
    char address[300], expected[400];
    static const char *const bad[] = {
        "",
        "example.com",
        "ftp://example.com/",
        "http:/example.com",
        "http://",
        "http:///path",
        "http://exa mple.com/",
        "http://example.com/a b",
        "http://example.com/a\tb",
        "http://user:secret@example.com/",
        "http://example.com:0/",
        "http://example.com:65536/",
        "http://example.com:123456/",
        "http://example.com:8o/",
        "http://exam!ple.com/",
        "http://[::1/",
        "http://[::1]x/",
        "http://[::g]/",
        "http://[]/",
        "https://caf\xC3\xA9.example/",
    };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        snprintf(expected, sizeof expected, "\"%s\" isn't an address a request can go to",
                 bad[i]);
        refused(bad[i], expected);
    }
    /* A long one is shown by its first 200 bytes. */
    memset(address, 'a', 250);
    address[250] = '\0';
    snprintf(expected, sizeof expected, "\"%.200s\" isn't an address a request can go to",
             address);
    refused(address, expected);
    /* A host's name is as long as 253, and no longer. */
    for (int length = 253; length <= 254; length++) {
        snprintf(address, sizeof address, "http://%0*d:%d/", length, 0, 1);
        festkit_request_begin(FESTKIT_REQUEST_GET);
        festkit_request_address(address, strlen(address), false);
        festkit_request_timeout(1);
        send_it();
        CHECK((strstr(of("error"), "isn't an address") != NULL) == (length == 254));
    }

    /* Nothing listens: on a port, and at an IPv6 address written in brackets. */
    int unused = 0, listener = listen_anywhere(&unused);
    close(listener);
    snprintf(address, sizeof address, "http://127.0.0.1:%d/", unused);
    refused(address, "could not connect to 127.0.0.1");
    snprintf(address, sizeof address, "http://[::1]:%d/x", unused);
    refused(address, "could not connect to ::1");
    /* A name that names more than one address is tried at each. */
    snprintf(address, sizeof address, "http://localhost:%d/404", plain_port);
    festkit_request_begin(FESTKIT_REQUEST_GET);
    festkit_request_address(address, strlen(address), false);
    send_it();
    CHECK(festrt_thing_get_integer(reply, "status", 6, 0) == 404);
}

static void redirects(void)
{
    static const struct {
        const char *path;
        unsigned method;
        const char *first; /* how the request that follows the redirect begins */
        bool body;         /* whether the body went along */
    } cases[] = {
        {"/r301", FESTKIT_REQUEST_GET, "GET /echo?from=301 ", true},
        {"/r301", FESTKIT_REQUEST_POST, "GET /echo?from=301 ", false},
        {"/r301", FESTKIT_REQUEST_PUT, "PUT /echo?from=301 ", true},
        {"/r302", FESTKIT_REQUEST_POST, "GET /echo?from=302 ", false},
        {"/r302", FESTKIT_REQUEST_DELETE, "DELETE /echo?from=302 ", true},
        {"/r303", FESTKIT_REQUEST_POST, "GET /echo?from=303 ", false},
        {"/r303", FESTKIT_REQUEST_PUT, "GET /echo?from=303 ", false},
        {"/r307", FESTKIT_REQUEST_POST, "POST /echo?from=307 ", true},
        {"/r308", FESTKIT_REQUEST_POST, "POST /echo?from=308 ", true},
        {"/r308", FESTKIT_REQUEST_PATCH, "PATCH /echo?from=308 ", true},
    };
    FestThing *headers = NULL;
    festrt_thing_assign(&headers);
    festrt_thing_set_text(headers, "x-token", 7, "abc", 3, 0);
    festrt_thing_set_text(headers, "content-type", 12, "text/csv", 8, 0);
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        begin(cases[i].method, false, cases[i].path);
        festkit_request_body("a,b", 3, false);
        festkit_request_headers(headers);
        send_it();
        CHECK(festrt_thing_get_integer(reply, "status", 6, 0) == 200);
        CHECK(strncmp(of("body"), cases[i].first, strlen(cases[i].first)) == 0);
        CHECK((strstr(of("body"), "\r\n\r\na,b") != NULL) == cases[i].body);
        CHECK(sent("content-type: text/csv") == cases[i].body);
        CHECK(sent("content-length: 3") == cases[i].body);
        CHECK(sent("x-token: abc")); /* the same host keeps the headers */
    }
    /* A HEAD stays a HEAD through a 303. */
    begin(FESTKIT_REQUEST_HEAD, false, "/r303");
    send_it();
    CHECK(festrt_thing_get_integer(reply, "status", 6, 0) == 200);
    CHECK_STR(of("body"), "");
    CHECK_STR(of("header.content-type"), "text/plain");

    /* Beside what was asked for, then the same with another query. */
    begin(FESTKIT_REQUEST_GET, false, "/rel/a");
    send_it();
    CHECK(strncmp(of("body"), "GET /rel/echo/b?y=2 ", 20) == 0);

    /* The same host under another name gets none of the program's
     * headers; under the same name, written another way, it keeps them. */
    begin(FESTKIT_REQUEST_POST, false, "/other-name");
    festkit_request_body("a,b", 3, false);
    festkit_request_headers(headers);
    send_it();
    CHECK(strncmp(of("body"), "POST /echo ", 11) == 0);
    CHECK(!sent("x-token: abc") && !sent("content-type: text/csv"));
    CHECK(sent("content-type: text/plain; charset=utf-8") && sent("user-agent: festina"));
    CHECK(strstr(of("body"), "\r\n\r\na,b") != NULL);
    begin(FESTKIT_REQUEST_POST, false, "/same-name");
    festkit_request_headers(headers);
    send_it();
    CHECK(strncmp(of("body"), "POST /echo ", 11) == 0 && sent("x-token: abc"));
    festrt_thing_free(&headers);

    /* Ten are followed, and no more. */
    begin(FESTKIT_REQUEST_GET, false, "/hops/9");
    send_it();
    CHECK(festrt_thing_get_integer(reply, "status", 6, 0) == 200);
    fails("/hops/10", "127.0.0.1 redirected more than 10 times");
    fails("/loop", "127.0.0.1 redirected more than 10 times");
    fails("/nowhere", "127.0.0.1 redirected to an address a request can't go to");
}

static void encrypted(void)
{
    char address[300], expected[300];
    setenv("SSL_CERT_FILE", ca, 1);
    festkit_tls_forget_roots();
    begin(FESTKIT_REQUEST_POST, true, "/echo");
    festkit_request_body("secret", 6, false);
    send_it();
    CHECK(festrt_thing_get_integer(reply, "status", 6, 0) == 200);
    CHECK_STR(of("error"), "");
    CHECK(strncmp(of("body"), "POST /echo HTTP/1.1\r\n", 21) == 0);
    CHECK(strstr(of("body"), "\r\n\r\nsecret") != NULL);
    snprintf(address, sizeof address, "host: 127.0.0.1:%d", secure_port);
    CHECK(sent(address));
    begin(FESTKIT_REQUEST_GET, true, "/chunked");
    send_it();
    CHECK_STR(of("body"), "hello world");
    begin(FESTKIT_REQUEST_GET, true, "/big");
    send_it();
    FestText text = {NULL, 0, 0};
    festrt_thing_get_text(reply, "body", 4, &text, 0);
    CHECK(text.length == 300000);
    festrt_text_free(&text);
    /* A body that runs to the close ends with the server's goodbye. */
    begin(FESTKIT_REQUEST_GET, true, "/close");
    send_it();
    CHECK_STR(of("body"), "all of it, up to the close");

    /* From a plain address to an encrypted one, a redirect is followed;
     * from an encrypted one to a plain one it is the reply. */
    begin(FESTKIT_REQUEST_GET, false, "/to-encrypted");
    send_it();
    CHECK(festrt_thing_get_integer(reply, "status", 6, 0) == 200);
    CHECK(strncmp(of("body"), "GET /echo HTTP/1.1\r\n", 20) == 0);
    begin(FESTKIT_REQUEST_GET, true, "/to-plain");
    send_it();
    CHECK(festrt_thing_get_integer(reply, "status", 6, 0) == 302);
    snprintf(expected, sizeof expected, "http://localhost:%d/echo", plain_port);
    CHECK_STR(of("header.location"), expected);
    CHECK_STR(of("error"), "");

    /* The same host at another port is another server: it gets none of
     * the program's headers. */
    FestThing *headers = NULL;
    festrt_thing_assign(&headers);
    festrt_thing_set_text(headers, "x-token", 7, "abc", 3, 0);
    begin(FESTKIT_REQUEST_GET, false, "/other-port");
    festkit_request_headers(headers);
    send_it();
    CHECK(strncmp(of("body"), "GET /echo HTTP/1.1\r\n", 20) == 0 && !sent("x-token: abc"));
    festrt_thing_free(&headers);

    /* A plain port asked for encryption. */
    snprintf(address, sizeof address, "https://127.0.0.1:%d/echo", plain_port);
    festkit_request_begin(FESTKIT_REQUEST_GET);
    festkit_request_address(address, strlen(address), false);
    send_it();
    CHECK(festrt_thing_get_integer(reply, "status", 6, 0) == 0);
    CHECK(strncmp(of("error"),
                  "could not connect to 127.0.0.1: the encrypted connection couldn't be set up (",
                  77) == 0);

    /* A certificate for another host. */
    snprintf(address, sizeof address, "https://127.0.0.2:%d/echo", secure_port);
    refused(address, "127.0.0.2's certificate is for another host");
    /* One no authority here signed. */
    setenv("SSL_CERT_FILE", other_ca, 1);
    festkit_tls_forget_roots();
    snprintf(address, sizeof address, "https://localhost:%d/echo", secure_port);
    refused(address, "localhost's certificate isn't signed by an authority this machine trusts");
    /* No authorities at all. */
    setenv("SSL_CERT_FILE", "/nonexistent/roots.pem", 1);
    festkit_tls_forget_roots();
    refused(address,
            "could not connect to localhost: this machine has no list of certificate "
            "authorities to trust");
    unsetenv("SSL_CERT_FILE");
    festkit_tls_forget_roots();
}

static void waits(void)
{
    struct timespec before, after;
    /* The server never answers: the request gives up when its time is out. */
    clock_gettime(CLOCK_MONOTONIC, &before);
    begin(FESTKIT_REQUEST_GET, false, "/hang");
    festkit_request_timeout(1);
    send_it();
    clock_gettime(CLOCK_MONOTONIC, &after);
    double took = (double)(after.tv_sec - before.tv_sec) +
                  (double)(after.tv_nsec - before.tv_nsec) / 1e9;
    CHECK(took > 0.9 && took < 3.0);
    CHECK(festrt_thing_get_integer(reply, "status", 6, 0) == 0);
    CHECK_STR(of("error"), "no reply from 127.0.0.1 within 1 second");
    /* The same when the connection is encrypted. */
    setenv("SSL_CERT_FILE", ca, 1);
    festkit_tls_forget_roots();
    clock_gettime(CLOCK_MONOTONIC, &before);
    begin(FESTKIT_REQUEST_GET, true, "/hang");
    festkit_request_timeout(2);
    send_it();
    clock_gettime(CLOCK_MONOTONIC, &after);
    took = (double)(after.tv_sec - before.tv_sec) +
           (double)(after.tv_nsec - before.tv_nsec) / 1e9;
    CHECK(took > 1.9 && took < 4.0);
    CHECK_STR(of("error"), "no reply from 127.0.0.1 within 2 seconds");
    unsetenv("SSL_CERT_FILE");
    festkit_tls_forget_roots();
    /* A server that takes the connection and never speaks TLS. */
    int port = 0, listener = listen_anywhere(&port);
    char address[100];
    snprintf(address, sizeof address, "https://127.0.0.1:%d/", port);
    clock_gettime(CLOCK_MONOTONIC, &before);
    festkit_request_begin(FESTKIT_REQUEST_GET);
    festkit_request_address(address, strlen(address), false);
    festkit_request_timeout(1);
    send_it();
    clock_gettime(CLOCK_MONOTONIC, &after);
    took = (double)(after.tv_sec - before.tv_sec) +
           (double)(after.tv_nsec - before.tv_nsec) / 1e9;
    CHECK(took > 0.9 && took < 3.0);
    CHECK_STR(of("error"), "no reply from 127.0.0.1 within 1 second");
    close(listener);

    /* The time a request can be given. */
    static const int64_t out[] = {0, -1, 86401, INT64_MIN, INT64_MAX};
    for (size_t i = 0; i < sizeof out / sizeof out[0]; i++) {
        char expected[200];
        snprintf(expected, sizeof expected,
                 "a request waits from 1 to 86400 seconds, and this one was given %lld",
                 (long long)out[i]);
        begin(FESTKIT_REQUEST_GET, false, "/echo");
        festkit_request_timeout(out[i]);
        send_it();
        CHECK_STR(of("error"), expected);
    }
    begin(FESTKIT_REQUEST_GET, false, "/404");
    festkit_request_timeout(86400);
    send_it();
    CHECK(festrt_thing_get_integer(reply, "status", 6, 0) == 404);
}

/* A request whose reply isn't kept: one that gets a reply goes by, whatever
 * its status; one that gets none fails. */
static void unkept(void)
{
    festrt_catch(NULL, true);
    begin(FESTKIT_REQUEST_GET, false, "/404");
    festkit_request_send(NULL, 0);
    CHECK(!festrt_failing());
    begin(FESTKIT_REQUEST_GET, false, "/silent");
    festkit_request_send(NULL, 0);
    failed_with("request failed: 127.0.0.1 didn't send a whole reply.");
    festkit_request_begin(FESTKIT_REQUEST_GET);
    festkit_request_address("nowhere", 7, false);
    festkit_request_send(NULL, 0);
    failed_with("request failed: \"nowhere\" isn't an address a request can go to.");
    /* One that was begun and left is forgotten by the next. */
    festkit_request_begin(FESTKIT_REQUEST_POST);
    festkit_request_address("nowhere", 7, false);
    festkit_request_body("left behind", 11, false);
    begin(FESTKIT_REQUEST_GET, false, "/echo");
    send_it();
    CHECK(strncmp(of("body"), "GET /echo HTTP/1.1\r\n", 20) == 0);
    CHECK(strstr(of("body"), "left behind") == NULL);
    /* With nothing begun there is nothing to send. */
    festkit_request_send(NULL, 0);
    CHECK(!festrt_failing());
    festrt_catch(NULL, false);
}

void test_request(void)
{
    char path[600];
    CHECK(mkdtemp(folder) != NULL && certs_write(folder));
    snprintf(ca, sizeof ca, "%s/ca.pem", folder);
    snprintf(other_ca, sizeof other_ca, "%s/other-ca.pem", folder);
    snprintf(certificate, sizeof certificate, "%s/server.pem", folder);
    snprintf(key, sizeof key, "%s/server.key", folder);
    festkit_tls_use();
    start_servers();
    festrt_thing_assign(&reply);
    replies();
    sends();
    addresses();
    redirects();
    encrypted();
    waits();
    unkept();
    festrt_thing_free(&reply);
    stop_servers();
    static const char *const files[] = {"ca.pem",      "other-ca.pem", "server.pem",
                                        "server.key",  "expired.pem",  "expired.key",
                                        "future.pem",  "future.key",   "renewed.pem",
                                        "renewed.key"};
    for (size_t i = 0; i < sizeof files / sizeof files[0]; i++) {
        snprintf(path, sizeof path, "%s/%s", folder, files[i]);
        (void)remove(path);
    }
    CHECK(rmdir(folder) == 0);
}
