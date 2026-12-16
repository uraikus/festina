/* The http kit (specification.md 3.16 and 3.27): ports, requests and
 * responses. Everything here runs on the program's own thread: libfestrt
 * calls `serve` when no context is ready, and that is where connections
 * are accepted, read and written. */
#define _POSIX_C_SOURCE 200809L

#include "festkit_http.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/epoll.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

/* The request properties, by the codes FNB gives them (5.6). */
enum {
    SOURCE_METHOD = 2,
    SOURCE_PATH,
    SOURCE_QUERY,
    SOURCE_PARAMETER,
    SOURCE_HEADER,
    SOURCE_PROTOCOL,
    SOURCE_BODY,
    SOURCE_ADDRESS,
    SOURCE_PORT
};

/* ---- Reading a request ---- */

/* A character of a method or of a header's name. */
static bool is_token(unsigned char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
           (c != '\0' && strchr("!#$%&'*+-.^_`|~", c) != NULL);
}

static bool same_word(const char *text, size_t length, const char *word)
{
    if (length != strlen(word)) {
        return false;
    }
    for (size_t i = 0; i < length; i++) {
        char c = text[i];
        if (((c >= 'A' && c <= 'Z') ? c - 'A' + 'a' : c) != word[i]) {
            return false;
        }
    }
    return true;
}

/* Whether a header's value, a list of words between commas, holds `word`. */
static bool lists_word(const char *value, size_t length, const char *word)
{
    size_t at = 0;
    while (at < length) {
        size_t end = at;
        while (end < length && value[end] != ',') {
            end++;
        }
        size_t from = at, to = end;
        while (from < to && (value[from] == ' ' || value[from] == '\t')) {
            from++;
        }
        while (to > from && (value[to - 1] == ' ' || value[to - 1] == '\t')) {
            to--;
        }
        if (same_word(value + from, to - from, word)) {
            return true;
        }
        at = end + 1;
    }
    return false;
}

/* Where "\r\n" next is in data[from..to), or `to`. */
static size_t line_end(const char *data, size_t from, size_t to)
{
    for (size_t i = from; i + 1 < to; i++) {
        if (data[i] == '\r' && data[i + 1] == '\n') {
            return i;
        }
    }
    return to;
}

long festkit_http_parse(const char *data, size_t length, FestHttpRequest *request)
{
    /* The first line and the headers end at an empty line. */
    size_t head = 0;
    size_t searched = length < FESTKIT_HTTP_HEAD_MOST ? length : FESTKIT_HTTP_HEAD_MOST;
    for (size_t i = 0; i + 3 < searched && head == 0; i++) {
        if (memcmp(data + i, "\r\n\r\n", 4) == 0) {
            head = i + 4;
        }
    }
    if (head == 0) {
        return length >= FESTKIT_HTTP_HEAD_MOST ? -431 : 0;
    }
    memset(request, 0, sizeof *request);

    /* METHOD, a space, the target, a space, the protocol. */
    size_t first_end = line_end(data, 0, head);
    size_t at = 0;
    while (at < first_end && is_token((unsigned char)data[at])) {
        at++;
    }
    if (at == 0 || at >= first_end || data[at] != ' ') {
        return -400;
    }
    request->method = (FestHttpPiece){0, at};
    size_t target = at + 1;
    at = target;
    while (at < first_end && (unsigned char)data[at] > 0x20 && data[at] != 0x7F) {
        at++;
    }
    if (at == target || at >= first_end || data[at] != ' ' || data[target] != '/') {
        return -400;
    }
    size_t target_end = at;
    request->protocol = (FestHttpPiece){at + 1, first_end - at - 1};
    const char *protocol = data + request->protocol.start;
    bool current = request->protocol.length == 8 && memcmp(protocol, "HTTP/1.1", 8) == 0;
    if (!current && !(request->protocol.length == 8 && memcmp(protocol, "HTTP/1.0", 8) == 0)) {
        bool shaped = request->protocol.length >= 6 && memcmp(protocol, "HTTP/", 5) == 0 &&
                      protocol[5] >= '0' && protocol[5] <= '9';
        return shaped ? -505 : -400;
    }
    size_t question = target;
    while (question < target_end && data[question] != '?') {
        question++;
    }
    request->path = (FestHttpPiece){target, question - target};
    if (question < target_end) {
        request->query = (FestHttpPiece){question + 1, target_end - question - 1};
    }

    /* The headers: a name, a colon, a value. */
    bool has_length = false;
    uint64_t body_length = 0;
    bool closes = false, keeps = false;
    for (size_t line = first_end + 2; line + 2 < head;) {
        size_t end = line_end(data, line, head);
        size_t colon = line;
        while (colon < end && is_token((unsigned char)data[colon])) {
            colon++;
        }
        if (colon == line || colon >= end || data[colon] != ':') {
            return -400; /* this also refuses a header that carries on from the line above */
        }
        size_t from = colon + 1, to = end;
        while (from < to && (data[from] == ' ' || data[from] == '\t')) {
            from++;
        }
        while (to > from && (data[to - 1] == ' ' || data[to - 1] == '\t')) {
            to--;
        }
        for (size_t i = from; i < to; i++) {
            unsigned char c = (unsigned char)data[i];
            if ((c < 0x20 && c != '\t') || c == 0x7F) {
                return -400;
            }
        }
        if (request->header_count == FESTKIT_HTTP_HEADERS_MOST) {
            return -431;
        }
        request->names[request->header_count] = (FestHttpPiece){line, colon - line};
        request->values[request->header_count++] = (FestHttpPiece){from, to - from};

        const char *name = data + line;
        size_t name_length = colon - line;
        if (same_word(name, name_length, "content-length")) {
            uint64_t value = 0;
            if (from == to) {
                return -400;
            }
            for (size_t i = from; i < to; i++) {
                if (data[i] < '0' || data[i] > '9') {
                    return -400;
                }
                value = value * 10 + (uint64_t)(data[i] - '0');
                if (value > FESTKIT_HTTP_BODY_MOST) {
                    return -413;
                }
            }
            if (has_length && value != body_length) {
                return -400;
            }
            has_length = true;
            body_length = value;
        } else if (same_word(name, name_length, "transfer-encoding")) {
            return -501; /* a body sent in chunks isn't read yet */
        } else if (same_word(name, name_length, "connection")) {
            closes = closes || lists_word(data + from, to - from, "close");
            keeps = keeps || lists_word(data + from, to - from, "keep-alive");
        }
        line = end + 2;
    }
    request->keep_alive = current ? !closes : (keeps && !closes);
    if (length - head < body_length) {
        return 0;
    }
    request->body = (FestHttpPiece){head, (size_t)body_length};
    return (long)(head + body_length);
}

static int hex_digit(char c)
{
    return c >= '0' && c <= '9'   ? c - '0'
           : c >= 'a' && c <= 'f' ? c - 'a' + 10
           : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                  : -1;
}

/* Undoes percent encoding, and `+` for a space where `plus` says so, in
 * place; returns the new length. */
static size_t decode_as(char *text, size_t length, bool plus)
{
    size_t made = 0;
    for (size_t i = 0; i < length; i++) {
        if (text[i] == '+' && plus) {
            text[made++] = ' ';
        } else if (text[i] == '%' && i + 2 < length && hex_digit(text[i + 1]) >= 0 &&
                   hex_digit(text[i + 2]) >= 0) {
            text[made++] = (char)(hex_digit(text[i + 1]) * 16 + hex_digit(text[i + 2]));
            i += 2;
        } else {
            text[made++] = text[i];
        }
    }
    return made;
}

static size_t decode(char *text, size_t length)
{
    return decode_as(text, length, true);
}

void festkit_http_parameter(const char *query, size_t query_length, const char *name,
                            size_t name_length, FestText *value)
{
    festrt_text_set(value, "", 0);
    char *scratch = malloc(query_length + 1);
    if (scratch == NULL) {
        festrt_fatal(0, "out of memory.");
    }
    for (size_t at = 0; at < query_length;) {
        size_t end = at;
        while (end < query_length && query[end] != '&') {
            end++;
        }
        size_t equals = at;
        while (equals < end && query[equals] != '=') {
            equals++;
        }
        memcpy(scratch, query + at, equals - at);
        size_t key = decode(scratch, equals - at);
        if (key == name_length && memcmp(scratch, name, key) == 0) {
            size_t length = equals < end ? end - equals - 1 : 0;
            if (length > 0) {
                memcpy(scratch, query + equals + 1, length);
            }
            festrt_text_set(value, scratch, decode(scratch, length));
            break;
        }
        at = end + 1;
    }
    free(scratch);
}

/* ---- Connections ---- */

enum { KIND_LISTENER, KIND_CONNECTION };

typedef struct {
    int kind;
    int descriptor;
    int port;
    void *identity; /* a port that serves HTTPS: its certificate and key, in the tls kit */
} Listener;

typedef struct {
    char *name, *value;
} Header;

typedef struct Connection {
    int kind;
    int descriptor; /* -1 once the client has gone */
    void *encrypted; /* on an HTTPS port: the tls kit's side of the connection */
    int port;
    char address[INET6_ADDRSTRLEN];
    enum {
        READS,   /* more of a request is to arrive */
        WAITS,   /* a whole request is there, and its handler hasn't started */
        HANDLED, /* the handler is running */
        SENDS,   /* the handler is done, and the response is going out */
        LINGERS  /* the last response is out, and the client is given time to take it */
    } state;
    char *in; /* what has arrived and isn't dealt with yet */
    size_t in_length, in_capacity;
    char *out; /* the response */
    size_t out_length, out_sent;
    FestHttpRequest request; /* pieces of `in` */
    size_t request_bytes;
    bool close_after; /* no further request is read from it */
    bool input_ended; /* the client has sent all it is going to */
    /* The response as the handler shapes it. */
    int status; /* 0 until `set the http code` */
    bool responded;
    Header *headers;
    size_t header_count, header_capacity;
    time_t touched; /* when it last made progress */
    struct Connection *next, *previous; /* every connection */
    struct Connection *next_waiting;
} Connection;

#define LISTENERS_MOST 64
#define CONNECTIONS_MOST 10000
#define IDLE_SECONDS 60
#define LINGER_SECONDS 5

static int epoll_descriptor = -1;
static bool wake_added = false;
static Listener listeners[LISTENERS_MOST];
static size_t listener_count = 0;
static Connection *connections = NULL;
static size_t connection_count = 0;
static Connection *waiting_first = NULL, *waiting_last = NULL;
static void (*request_handler)(FestContext *, void **) = NULL;
static FestContext *handler_context = NULL;
static void **handler_outer = NULL;
static FestContext *held_root = NULL; /* the main program, kept from ending */
static volatile sig_atomic_t stopping = 0;
static volatile sig_atomic_t wake_for_signal = -1;
static time_t last_sweep = 0;

static void watch(Connection *connection, uint32_t events)
{
    struct epoll_event event;
    memset(&event, 0, sizeof event);
    event.events = events;
    event.data.ptr = connection;
    if (connection->descriptor >= 0) {
        (void)epoll_ctl(epoll_descriptor, EPOLL_CTL_MOD, connection->descriptor, &event);
    }
}

static void clear_response(Connection *connection)
{
    for (size_t i = 0; i < connection->header_count; i++) {
        free(connection->headers[i].name);
        free(connection->headers[i].value);
    }
    connection->header_count = 0;
    connection->status = 0;
    connection->responded = false;
    free(connection->out);
    connection->out = NULL;
    connection->out_length = connection->out_sent = 0;
}

/* The client is no longer there: nothing more is read or written. */
static void hang_up(Connection *connection)
{
    if (connection->encrypted != NULL) {
        festrt_tls()->end(connection->encrypted); /* with a goodbye, if it can still go */
        connection->encrypted = NULL;
    }
    if (connection->descriptor >= 0) {
        (void)epoll_ctl(epoll_descriptor, EPOLL_CTL_DEL, connection->descriptor, NULL);
        (void)close(connection->descriptor);
        connection->descriptor = -1;
    }
}

static void free_connection(Connection *connection)
{
    hang_up(connection);
    if (connection->previous != NULL) {
        connection->previous->next = connection->next;
    } else {
        connections = connection->next;
    }
    if (connection->next != NULL) {
        connection->next->previous = connection->previous;
    }
    connection_count--;
    clear_response(connection);
    free(connection->headers);
    free(connection->in);
    free(connection);
}

/* Lets go of a connection as far as its state allows: one whose handler
 * is waiting or running is kept until the handler is done with it. */
static void drop(Connection *connection)
{
    if (connection->state == WAITS || connection->state == HANDLED) {
        hang_up(connection);
    } else {
        free_connection(connection);
    }
}

static const char *reason(int status)
{
    switch (status) {
    case 200: return "OK";
    case 201: return "Created";
    case 202: return "Accepted";
    case 204: return "No Content";
    case 301: return "Moved Permanently";
    case 302: return "Found";
    case 303: return "See Other";
    case 304: return "Not Modified";
    case 307: return "Temporary Redirect";
    case 308: return "Permanent Redirect";
    case 400: return "Bad Request";
    case 401: return "Unauthorized";
    case 403: return "Forbidden";
    case 404: return "Not Found";
    case 405: return "Method Not Allowed";
    case 409: return "Conflict";
    case 410: return "Gone";
    case 413: return "Content Too Large";
    case 415: return "Unsupported Media Type";
    case 422: return "Unprocessable Content";
    case 429: return "Too Many Requests";
    case 431: return "Request Header Fields Too Large";
    case 500: return "Internal Server Error";
    case 501: return "Not Implemented";
    case 502: return "Bad Gateway";
    case 503: return "Service Unavailable";
    case 504: return "Gateway Timeout";
    case 505: return "HTTP Version Not Supported";
    default: return status < 200   ? "Informational"
                    : status < 300 ? "Success"
                    : status < 400 ? "Redirection"
                    : status < 500 ? "Client Error"
                                   : "Server Error";
    }
}

static const Header *find_header(const Connection *connection, const char *name)
{
    for (size_t i = 0; i < connection->header_count; i++) {
        if (same_word(connection->headers[i].name, strlen(connection->headers[i].name), name)) {
            return &connection->headers[i];
        }
    }
    return NULL;
}

/* Builds the response: the status line, the headers the program set, the
 * ones every response carries, and the body. It is the request's one
 * response; a second is ignored. */
static void respond(Connection *connection, int status, const char *type, const char *body,
                    size_t length)
{
    if (connection->responded) {
        return;
    }
    connection->responded = true;
    bool bodiless = status < 200 || status == 204 || status == 304;
    bool head_only = same_word(connection->in + connection->request.method.start,
                               connection->request.method.length, "head");
    char date[64] = "";
    time_t now = time(NULL);
    struct tm parts;
    if (gmtime_r(&now, &parts) != NULL) {
        strftime(date, sizeof date, "%a, %d %b %Y %H:%M:%S GMT", &parts);
    }
    size_t needed = 256 + length;
    for (size_t i = 0; i < connection->header_count; i++) {
        needed += strlen(connection->headers[i].name) + strlen(connection->headers[i].value) + 4;
    }
    char *out = malloc(needed);
    if (out == NULL) {
        festrt_fatal(0, "out of memory.");
    }
    size_t used = (size_t)snprintf(out, needed, "HTTP/1.1 %d %s\r\ndate: %s\r\nconnection: %s\r\n",
                                   status, reason(status), date,
                                   connection->close_after ? "close" : "keep-alive");
    if (!bodiless) {
        used += (size_t)snprintf(out + used, needed - used, "content-length: %lu\r\n",
                                 (unsigned long)length);
        if (length > 0 && find_header(connection, "content-type") == NULL) {
            used += (size_t)snprintf(out + used, needed - used, "content-type: %s\r\n",
                                     type != NULL ? type : "text/plain; charset=utf-8");
        }
    }
    for (size_t i = 0; i < connection->header_count; i++) {
        used += (size_t)snprintf(out + used, needed - used, "%s: %s\r\n",
                                 connection->headers[i].name, connection->headers[i].value);
    }
    memcpy(out + used, "\r\n", 2);
    used += 2;
    if (!bodiless && !head_only && length > 0) {
        memcpy(out + used, body, length);
        used += length;
    }
    free(connection->out);
    connection->out = out;
    connection->out_length = used;
    connection->out_sent = 0;
}

static bool read_requests(Connection *connection);
static void read_or_close(Connection *connection);

/* Closes a connection whose last response has gone out, without cutting
 * that response short. Closing while something the client sent is still
 * unread makes the system tell the client the connection broke, and the
 * client may then throw away what it hadn't read yet. So the server says
 * it is done sending, and waits a little for the client to close. */
static void linger(Connection *connection)
{
    if (connection->descriptor < 0) {
        free_connection(connection);
        return;
    }
    if (connection->encrypted != NULL) {
        festrt_tls()->end(connection->encrypted); /* the goodbye of TLS goes first */
        connection->encrypted = NULL;
    }
    (void)shutdown(connection->descriptor, SHUT_WR);
    connection->state = LINGERS;
    connection->touched = time(NULL);
    watch(connection, EPOLLIN);
}

/* Throws away what a client sends after the last response. */
static void discard_input(Connection *connection)
{
    char unread[4096];
    for (;;) {
        ssize_t got = recv(connection->descriptor, unread, sizeof unread, 0);
        if (got < 0 && errno == EINTR) {
            continue;
        }
        if (got < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            return;
        }
        if (got <= 0) {
            free_connection(connection); /* the client has closed, or the connection broke */
            return;
        }
    }
}

/* The response is out: the connection closes, or reads its next request. */
static void finish_response(Connection *connection)
{
    if (stopping) {
        free_connection(connection);
        return;
    }
    if (connection->close_after) {
        linger(connection);
        return;
    }
    size_t rest = connection->in_length - connection->request_bytes;
    memmove(connection->in, connection->in + connection->request_bytes, rest);
    connection->in_length = rest;
    connection->request_bytes = 0;
    clear_response(connection);
    connection->state = READS;
    connection->touched = time(NULL);
    watch(connection, EPOLLIN);
    read_or_close(connection); /* one may have arrived along with the last */
}

/* Sends what it can of the response. */
static void send_out(Connection *connection)
{
    while (connection->descriptor >= 0 && connection->out_sent < connection->out_length) {
        ssize_t sent;
        if (connection->encrypted != NULL) {
            long gave = festrt_tls()->give(connection->encrypted,
                                           connection->out + connection->out_sent,
                                           connection->out_length - connection->out_sent);
            if (gave == FESTRT_TLS_WANTS_READ || gave == FESTRT_TLS_WANTS_WRITE) {
                /* The handshake may need to read before anything is written. */
                watch(connection, gave == FESTRT_TLS_WANTS_READ ? EPOLLIN : EPOLLOUT);
                return;
            }
            sent = gave;
            errno = EPIPE;
        } else {
            sent = send(connection->descriptor, connection->out + connection->out_sent,
                        connection->out_length - connection->out_sent, MSG_NOSIGNAL);
        }
        if (sent < 0 && errno == EINTR) {
            continue;
        }
        if (sent < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            watch(connection, EPOLLOUT);
            return;
        }
        if (sent < 0) {
            drop(connection); /* the client has gone: the response is dropped quietly */
            return;
        }
        connection->out_sent += (size_t)sent;
        connection->touched = time(NULL);
    }
    if (connection->state == SENDS) {
        if (connection->descriptor < 0) {
            free_connection(connection);
        } else if (connection->out_sent == connection->out_length) {
            finish_response(connection);
        }
    }
}

/* Looks for a whole request in what has arrived. Returns false when the
 * connection has been answered and may be gone. */
static bool read_requests(Connection *connection)
{
    long taken = festkit_http_parse(connection->in, connection->in_length, &connection->request);
    if (taken == 0) {
        return true;
    }
    if (taken < 0) {
        /* Not a request this server reads: it is refused, and the
         * connection closed, since where the next one starts is unknown. */
        memset(&connection->request, 0, sizeof connection->request);
        connection->close_after = true;
        respond(connection, (int)-taken, NULL, NULL, 0);
        connection->state = SENDS;
        watch(connection, 0);
        send_out(connection);
        return false;
    }
    connection->request_bytes = (size_t)taken;
    connection->close_after = !connection->request.keep_alive;
    connection->state = WAITS;
    connection->next_waiting = NULL;
    if (waiting_last != NULL) {
        waiting_last->next_waiting = connection;
    } else {
        waiting_first = connection;
    }
    waiting_last = connection;
    watch(connection, 0); /* nothing more is read until this one is answered */
    return true;
}

/* Looks for a request in what has arrived; a client that has finished
 * sending and left no whole request is let go. */
static void read_or_close(Connection *connection)
{
    if (read_requests(connection) && connection->state == READS && connection->input_ended) {
        free_connection(connection);
    }
}

static void read_in(Connection *connection)
{
    for (;;) {
        if (connection->in_capacity - connection->in_length < 4096) {
            size_t capacity = connection->in_capacity ? connection->in_capacity * 2 : 8192;
            char *in = realloc(connection->in, capacity);
            if (in == NULL) {
                festrt_fatal(0, "out of memory.");
            }
            connection->in = in;
            connection->in_capacity = capacity;
        }
        ssize_t got;
        if (connection->encrypted != NULL) {
            long took = festrt_tls()->take(connection->encrypted,
                                           connection->in + connection->in_length,
                                           connection->in_capacity - connection->in_length);
            if (took == FESTRT_TLS_WANTS_READ || took == FESTRT_TLS_WANTS_WRITE) {
                /* The handshake writes as well as reads; whichever it
                 * waits for brings the connection back here. */
                watch(connection, took == FESTRT_TLS_WANTS_READ ? EPOLLIN : EPOLLOUT);
                break;
            }
            got = took;
            errno = EPIPE;
        } else {
            got = recv(connection->descriptor, connection->in + connection->in_length,
                       connection->in_capacity - connection->in_length, 0);
        }
        if (got < 0 && errno == EINTR) {
            continue;
        }
        if (got < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            break;
        }
        if (got < 0) {
            free_connection(connection); /* broken */
            return;
        }
        if (got == 0) {
            /* The client has finished sending. What it sent is still
             * answered: it may only have closed its own side. */
            connection->input_ended = true;
            break;
        }
        connection->in_length += (size_t)got;
        connection->touched = time(NULL);
        if (connection->in_length > FESTKIT_HTTP_HEAD_MOST + FESTKIT_HTTP_BODY_MOST) {
            break; /* more than any request may hold: it is refused below */
        }
    }
    read_or_close(connection);
}

static void accept_from(Listener *listener)
{
    for (;;) {
        struct sockaddr_storage peer;
        socklen_t size = sizeof peer;
        int descriptor = accept(listener->descriptor, (struct sockaddr *)&peer, &size);
        if (descriptor < 0) {
            return; /* none waiting, or none that can be taken now */
        }
        Connection *connection =
            connection_count < CONNECTIONS_MOST ? calloc(1, sizeof *connection) : NULL;
        if (connection == NULL || fcntl(descriptor, F_SETFL, O_NONBLOCK) != 0) {
            free(connection);
            (void)close(descriptor);
            continue;
        }
        (void)fcntl(descriptor, F_SETFD, FD_CLOEXEC);
        connection->kind = KIND_CONNECTION;
        connection->descriptor = descriptor;
        if (listener->identity != NULL) {
            connection->encrypted = festrt_tls()->accept(listener->identity, descriptor);
            if (connection->encrypted == NULL) {
                free(connection);
                (void)close(descriptor);
                continue;
            }
        }
        connection->port = listener->port;
        connection->state = READS;
        connection->touched = time(NULL);
        if (peer.ss_family == AF_INET6) {
            const struct sockaddr_in6 *six = (const struct sockaddr_in6 *)&peer;
            if (IN6_IS_ADDR_V4MAPPED(&six->sin6_addr)) {
                const unsigned char *bytes = six->sin6_addr.s6_addr;
                snprintf(connection->address, sizeof connection->address, "%u.%u.%u.%u",
                         bytes[12], bytes[13], bytes[14], bytes[15]);
            } else {
                (void)inet_ntop(AF_INET6, &six->sin6_addr, connection->address,
                                sizeof connection->address);
            }
        } else if (peer.ss_family == AF_INET) {
            const struct sockaddr_in *four = (const struct sockaddr_in *)&peer;
            (void)inet_ntop(AF_INET, &four->sin_addr, connection->address,
                            sizeof connection->address);
        }
        struct epoll_event event;
        memset(&event, 0, sizeof event);
        event.events = EPOLLIN;
        event.data.ptr = connection;
        if (epoll_ctl(epoll_descriptor, EPOLL_CTL_ADD, descriptor, &event) != 0) {
            if (connection->encrypted != NULL) {
                festrt_tls()->end(connection->encrypted);
            }
            free(connection);
            (void)close(descriptor);
            continue;
        }
        connection->next = connections;
        if (connections != NULL) {
            connections->previous = connection;
        }
        connections = connection;
        connection_count++;
    }
}

/* The handler's context has ended: the response goes out. */
static void request_ended(void *data)
{
    Connection *connection = data;
    if (!connection->responded) {
        respond(connection, 500, NULL, NULL, 0); /* the transpiler rules this out */
    }
    connection->state = SENDS;
    send_out(connection);
}

/* Starts the handler for each request that is waiting, while there is
 * room for one more context. */
static void start_waiting(void)
{
    while (waiting_first != NULL && request_handler != NULL && festrt_room_to_start()) {
        Connection *connection = waiting_first;
        waiting_first = connection->next_waiting;
        if (waiting_first == NULL) {
            waiting_last = NULL;
        }
        connection->state = HANDLED;
        festrt_set_starting(connection, request_ended);
        request_handler(handler_context, handler_outer);
    }
}

static void close_listeners(void)
{
    for (size_t i = 0; i < listener_count; i++) {
        (void)epoll_ctl(epoll_descriptor, EPOLL_CTL_DEL, listeners[i].descriptor, NULL);
        (void)close(listeners[i].descriptor);
        if (listeners[i].identity != NULL) {
            festrt_tls()->identity_end(listeners[i].identity);
        }
    }
    listener_count = 0;
}

/* What libfestrt calls when no context is ready (see festrt_set_poller). */
static bool serve(int wake, bool wait)
{
    if (epoll_descriptor < 0) {
        return false;
    }
    if (!wake_added && wake >= 0) {
        struct epoll_event event;
        memset(&event, 0, sizeof event);
        event.events = EPOLLIN;
        event.data.ptr = NULL;
        wake_added = epoll_ctl(epoll_descriptor, EPOLL_CTL_ADD, wake, &event) == 0;
    }
    if (stopping) {
        /* Asked to stop: no new connections and no new requests, and the
         * requests in progress are finished. */
        close_listeners();
        for (Connection *connection = connections, *next; connection != NULL; connection = next) {
            next = connection->next;
            if (connection->state == READS || connection->state == LINGERS) {
                free_connection(connection);
            } else if (connection->state == WAITS) {
                connection->close_after = true; /* it arrived whole, so it is answered */
            }
        }
    }
    start_waiting();
    if (listener_count == 0 && connection_count == 0) {
        if (held_root != NULL) {
            festrt_release(held_root); /* the main program may end now */
            held_root = NULL;
        }
        return false;
    }

    struct epoll_event events[64];
    int timeout = !wait ? 0 : connection_count > 0 ? 1000 : -1;
    int count = epoll_wait(epoll_descriptor, events, 64, timeout);
    for (int i = 0; i < count; i++) {
        int *kind = events[i].data.ptr;
        if (kind == NULL) {
            continue; /* the wake descriptor: libfestrt empties it */
        }
        if (*kind == KIND_LISTENER) {
            accept_from(events[i].data.ptr);
            continue;
        }
        Connection *connection = events[i].data.ptr;
        if (events[i].events & (EPOLLHUP | EPOLLERR)) {
            drop(connection);
        } else if (connection->state == LINGERS) {
            discard_input(connection);
        } else if (connection->encrypted != NULL) {
            /* Encrypted, reading may wait to write and writing to read, so
             * the connection's state says what goes on, not the event. */
            if (connection->state == READS) {
                read_in(connection);
            } else if (connection->state == SENDS) {
                send_out(connection);
            }
        } else if ((events[i].events & EPOLLIN) && connection->state == READS) {
            read_in(connection);
        } else if (events[i].events & EPOLLOUT) {
            send_out(connection);
        }
    }
    /* A connection that makes no progress for a minute is closed. */
    time_t now = time(NULL);
    if (now != last_sweep) {
        last_sweep = now;
        for (Connection *connection = connections, *next; connection != NULL; connection = next) {
            next = connection->next;
            if (((connection->state == READS || connection->state == SENDS) &&
                 now - connection->touched > IDLE_SECONDS) ||
                (connection->state == LINGERS && now - connection->touched > LINGER_SECONDS)) {
                free_connection(connection);
            }
        }
    }
    start_waiting();
    return listener_count > 0 || connection_count > 0;
}

static void stop_signal(int signal_number)
{
    (void)signal_number;
    stopping = 1;
    if (wake_for_signal >= 0) {
        int saved = errno;
        (void)!write((int)wake_for_signal, "s", 1);
        errno = saved;
    }
}

/* ---- What compiled code calls ---- */

/* A path as a string that ends, or NULL when it holds a zero byte. */
static char *path_text(const char *text, uint64_t length)
{
    if (length != 0 && memchr(text, '\0', (size_t)length) != NULL) {
        return NULL;
    }
    char *path = malloc((size_t)length + 1);
    if (path == NULL) {
        festrt_fatal(0, "out of memory.");
    }
    if (length != 0) {
        memcpy(path, text, (size_t)length);
    }
    path[length] = '\0';
    return path;
}

static void open_port(FestContext *context, int64_t port, void *identity, uint32_t location);

void festkit_http_open_port(FestContext *context, int64_t port, uint32_t location)
{
    open_port(context, port, NULL, location);
}

void festkit_http_open_port_secure(FestContext *context, int64_t port, const char *certificate,
                                   uint64_t certificate_length, const char *key,
                                   uint64_t key_length, uint32_t location)
{
    char message[900];
    const FestTls *kit = festrt_tls();
    const char *problem = NULL;
    if (kit == NULL) {
        festrt_fail(location, "this needs the tls kit, which this program was built without.");
        return;
    }
    if (port < 1 || port > 65535) {
        open_port(context, port, NULL, location); /* which says what a port is */
        return;
    }
    char *certificate_path = path_text(certificate, certificate_length);
    char *key_path = path_text(key, key_length);
    void *identity = certificate_path != NULL && key_path != NULL
                         ? kit->identity(certificate_path, key_path, &problem)
                         : NULL;
    if (identity == NULL) {
        snprintf(message, sizeof message, "can't open port %lld: %.800s.", (long long)port,
                 problem != NULL ? problem : "a path can't hold a zero byte");
        festrt_fail(location, message);
    } else {
        open_port(context, port, identity, location);
    }
    free(certificate_path);
    free(key_path);
}

/* Opens `port`; with `identity`, which becomes the port's own, for HTTPS. */
static void open_port(FestContext *context, int64_t port, void *identity, uint32_t location)
{
    char message[160];
    if (port < 1 || port > 65535) {
        snprintf(message, sizeof message, "a port is a number from 1 to 65535, not %lld.",
                 (long long)port);
        festrt_fail(location, message);
        goto failed;
    }
    if (epoll_descriptor < 0) {
        epoll_descriptor = epoll_create1(EPOLL_CLOEXEC);
        if (epoll_descriptor < 0) {
            snprintf(message, sizeof message, "can't open port %lld: %s.", (long long)port,
                     strerror(errno));
            festrt_fail(location, message);
            goto failed;
        }
        festrt_set_poller(serve);
        wake_for_signal = festrt_wake_descriptor();
        /* Ctrl+C, or a request to stop, ends the serving once; a second
         * one stops the program at once. */
        struct sigaction action;
        memset(&action, 0, sizeof action);
        action.sa_handler = stop_signal;
        action.sa_flags = (int)SA_RESETHAND;
        sigemptyset(&action.sa_mask);
        (void)sigaction(SIGINT, &action, NULL);
        (void)sigaction(SIGTERM, &action, NULL);
    }
    if (listener_count == LISTENERS_MOST) {
        festrt_fail(location, "too many ports are open.");
        goto failed;
    }
    /* One socket takes both kinds of address where the system allows. */
    int one = 1, zero = 0;
    int descriptor = socket(AF_INET6, SOCK_STREAM, 0);
    int result;
    if (descriptor >= 0) {
        struct sockaddr_in6 address;
        memset(&address, 0, sizeof address);
        address.sin6_family = AF_INET6;
        address.sin6_addr = in6addr_any;
        address.sin6_port = htons((uint16_t)port);
        (void)setsockopt(descriptor, IPPROTO_IPV6, IPV6_V6ONLY, &zero, sizeof zero);
        (void)setsockopt(descriptor, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
        result = bind(descriptor, (struct sockaddr *)&address, sizeof address);
    } else {
        descriptor = socket(AF_INET, SOCK_STREAM, 0);
        struct sockaddr_in address;
        memset(&address, 0, sizeof address);
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_ANY);
        address.sin_port = htons((uint16_t)port);
        result = -1;
        if (descriptor >= 0) {
            (void)setsockopt(descriptor, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
            result = bind(descriptor, (struct sockaddr *)&address, sizeof address);
        }
    }
    struct epoll_event event;
    memset(&event, 0, sizeof event);
    event.events = EPOLLIN;
    event.data.ptr = &listeners[listener_count];
    if (descriptor < 0 || result != 0 || listen(descriptor, 511) != 0 ||
        fcntl(descriptor, F_SETFL, O_NONBLOCK) != 0 ||
        epoll_ctl(epoll_descriptor, EPOLL_CTL_ADD, descriptor, &event) != 0) {
        int error = errno;
        if (descriptor >= 0) {
            (void)close(descriptor);
        }
        snprintf(message, sizeof message, "can't open port %lld: %s.", (long long)port,
                 error == EADDRINUSE ? "it is already in use"
                 : error == EACCES   ? "permission was denied"
                                     : strerror(error));
        festrt_fail(location, message);
        goto failed;
    }
    (void)fcntl(descriptor, F_SETFD, FD_CLOEXEC);
    listeners[listener_count++] = (Listener){KIND_LISTENER, descriptor, (int)port, identity};
    if (held_root == NULL) {
        /* A program that serves goes on after its last line (3.16). */
        held_root = festrt_root(context);
        festrt_hold(held_root);
    }
    return;
failed:
    if (identity != NULL) {
        festrt_tls()->identity_end(identity);
    }
}

void festkit_http_on_request(FestContext *context, void (*handler)(FestContext *, void **),
                             void **outer)
{
    request_handler = handler;
    handler_context = context;
    handler_outer = outer;
}

void festkit_http_request_text(FestContext *context, FestText *text, int32_t source,
                               const char *name, uint64_t name_length)
{
    const Connection *connection = festrt_context_data(context);
    festrt_text_set(text, "", 0);
    if (connection == NULL) {
        return;
    }
    const FestHttpRequest *request = &connection->request;
    const FestHttpPiece *piece = NULL;
    char number[16];
    switch (source) {
    case SOURCE_METHOD:
        piece = &request->method;
        break;
    case SOURCE_PATH:
        piece = &request->path;
        break;
    case SOURCE_QUERY:
        piece = &request->query;
        break;
    case SOURCE_PROTOCOL:
        piece = &request->protocol;
        break;
    case SOURCE_BODY:
        piece = &request->body;
        break;
    case SOURCE_HEADER:
        for (size_t i = 0; i < request->header_count && piece == NULL; i++) {
            if (request->names[i].length == name_length) {
                bool same = true;
                for (size_t k = 0; k < name_length && same; k++) {
                    char a = connection->in[request->names[i].start + k], b = name[k];
                    a = (a >= 'A' && a <= 'Z') ? (char)(a - 'A' + 'a') : a;
                    b = (b >= 'A' && b <= 'Z') ? (char)(b - 'A' + 'a') : b;
                    same = a == b;
                }
                if (same) {
                    piece = &request->values[i];
                }
            }
        }
        break;
    case SOURCE_PARAMETER:
        festkit_http_parameter(connection->in + request->query.start, request->query.length,
                               name, (size_t)name_length, text);
        return;
    case SOURCE_ADDRESS:
        festrt_text_set(text, connection->address, strlen(connection->address));
        return;
    case SOURCE_PORT:
        snprintf(number, sizeof number, "%d", connection->port);
        festrt_text_set(text, number, strlen(number));
        return;
    default:
        break;
    }
    if (piece != NULL) {
        festrt_text_set(text, connection->in + piece->start, piece->length);
    }
}

/* Finds piece `index` of the request's path; returns how many pieces
 * there are. A path is split at its slashes, after the one it starts with,
 * and a slash at the very end adds no piece. */
static int64_t find_piece(const Connection *connection, int64_t index, size_t *start,
                          size_t *length)
{
    const char *path = connection->in + connection->request.path.start;
    size_t size = connection->request.path.length;
    int64_t count = 0;
    for (size_t at = 1; at < size;) {
        size_t end = at;
        while (end < size && path[end] != '/') {
            end++;
        }
        if (count == index) {
            *start = at;
            *length = end - at;
        }
        count++;
        at = end + 1;
    }
    return count;
}

int64_t festkit_http_piece_count(FestContext *context)
{
    const Connection *connection = festrt_context_data(context);
    size_t start, length;
    return connection != NULL ? find_piece(connection, -1, &start, &length) : 0;
}

void festkit_http_piece(FestContext *context, int64_t index, FestText *text)
{
    const Connection *connection = festrt_context_data(context);
    size_t start = 0, length = 0;
    festrt_text_set(text, "", 0);
    if (connection == NULL || index < 0 || find_piece(connection, index, &start, &length) <= index ||
        length == 0) {
        return;
    }
    char *scratch = malloc(length);
    if (scratch == NULL) {
        festrt_fatal(0, "out of memory.");
    }
    memcpy(scratch, connection->in + connection->request.path.start + start, length);
    festrt_text_set(text, scratch, decode_as(scratch, length, false));
    free(scratch);
}

void festkit_http_set_status(FestContext *context, int64_t status, uint32_t location)
{
    Connection *connection = festrt_context_data(context);
    if (status < 100 || status > 599) {
        char message[96];
        snprintf(message, sizeof message, "an http code is a number from 100 to 599, not %lld.",
                 (long long)status);
        festrt_fail(location, message);
        return;
    }
    if (connection != NULL) {
        connection->status = (int)status;
    }
}

/* A copy of `length` bytes as a string, with what would break a header
 * taken out: line breaks and other control characters become spaces. */
static char *header_text(const char *text, size_t length)
{
    char *copy = malloc(length + 1);
    if (copy == NULL) {
        festrt_fatal(0, "out of memory.");
    }
    for (size_t i = 0; i < length; i++) {
        unsigned char c = (unsigned char)text[i];
        copy[i] = (c < 0x20 && c != '\t') || c == 0x7F ? ' ' : (char)c;
    }
    copy[length] = '\0';
    return copy;
}

void festkit_http_set_header(FestContext *context, const char *name, uint64_t name_length,
                             const char *value, uint64_t value_length)
{
    Connection *connection = festrt_context_data(context);
    if (connection == NULL || connection->responded) {
        return;
    }
    /* These three say how the response itself is framed, which is the
     * server's to decide. */
    if (same_word(name, (size_t)name_length, "content-length") ||
        same_word(name, (size_t)name_length, "connection") ||
        same_word(name, (size_t)name_length, "transfer-encoding")) {
        return;
    }
    for (size_t i = 0; i < name_length; i++) {
        if (!is_token((unsigned char)name[i])) {
            return; /* the loader rules this out */
        }
    }
    char *held_name = header_text(name, (size_t)name_length);
    char *held_value = header_text(value, (size_t)value_length);
    for (size_t i = 0; i < connection->header_count; i++) {
        if (same_word(held_name, (size_t)name_length, connection->headers[i].name) ||
            same_word(connection->headers[i].name, strlen(connection->headers[i].name),
                      held_name)) {
            free(connection->headers[i].value);
            connection->headers[i].value = held_value;
            free(held_name);
            return;
        }
    }
    if (connection->header_count == connection->header_capacity) {
        size_t capacity = connection->header_capacity ? connection->header_capacity * 2 : 8;
        Header *headers = realloc(connection->headers, capacity * sizeof *headers);
        if (headers == NULL) {
            festrt_fatal(0, "out of memory.");
        }
        connection->headers = headers;
        connection->header_capacity = capacity;
    }
    connection->headers[connection->header_count++] = (Header){held_name, held_value};
}

/* Sends what has been built, as far as the client takes it now; the rest
 * goes out as the client makes room. */
static void responded(Connection *connection)
{
    if (connection->descriptor >= 0) {
        send_out(connection);
    }
}

void festkit_http_respond(FestContext *context, const char *data, uint64_t length)
{
    Connection *connection = festrt_context_data(context);
    if (connection != NULL && !connection->responded) {
        respond(connection, connection->status != 0 ? connection->status : 200, NULL, data,
                (size_t)length);
        responded(connection);
    }
}

void festkit_http_respond_json(FestContext *context, const char *data, uint64_t length)
{
    Connection *connection = festrt_context_data(context);
    if (connection != NULL && !connection->responded) {
        respond(connection, connection->status != 0 ? connection->status : 200,
                "application/json", data, (size_t)length);
        responded(connection);
    }
}

void festkit_http_respond_status(FestContext *context, int64_t status)
{
    Connection *connection = festrt_context_data(context);
    if (connection != NULL && !connection->responded) {
        /* A number that is no http code can't be sent; responding never
         * fails, so the client is told the server went wrong. */
        respond(connection, status >= 100 && status <= 599 ? (int)status : 500, NULL, NULL, 0);
        responded(connection);
    }
}

bool festkit_http_file_start(FestContext *context, const char *path, uint64_t path_length)
{
    return festrt_file_start(context, path, path_length);
}

/* The content type a file's ending stands for. */
static const char *type_of(const char *path, size_t length)
{
    static const struct {
        const char *ending, *type;
    } types[] = {
        {"html", "text/html; charset=utf-8"},  {"htm", "text/html; charset=utf-8"},
        {"css", "text/css; charset=utf-8"},    {"js", "text/javascript; charset=utf-8"},
        {"mjs", "text/javascript; charset=utf-8"},
        {"json", "application/json"},          {"txt", "text/plain; charset=utf-8"},
        {"md", "text/markdown; charset=utf-8"}, {"csv", "text/csv; charset=utf-8"},
        {"xml", "application/xml"},            {"svg", "image/svg+xml"},
        {"png", "image/png"},                  {"jpg", "image/jpeg"},
        {"jpeg", "image/jpeg"},                {"gif", "image/gif"},
        {"webp", "image/webp"},                {"ico", "image/x-icon"},
        {"pdf", "application/pdf"},            {"wasm", "application/wasm"},
        {"woff", "font/woff"},                 {"woff2", "font/woff2"},
        {"mp3", "audio/mpeg"},                 {"mp4", "video/mp4"},
    };
    size_t dot = length;
    while (dot > 0 && path[dot - 1] != '.' && path[dot - 1] != '/') {
        dot--;
    }
    if (dot > 0 && path[dot - 1] == '.') {
        for (size_t i = 0; i < sizeof types / sizeof types[0]; i++) {
            if (same_word(path + dot, length - dot, types[i].ending)) {
                return types[i].type;
            }
        }
    }
    return "application/octet-stream";
}

void festkit_http_file_finish(FestContext *context, const char *path, uint64_t path_length)
{
    Connection *connection = festrt_context_data(context);
    FestText contents = {NULL, 0, 0};
    int error = festrt_file_finish(context, &contents);
    if (connection != NULL && !connection->responded) {
        if (error == 0) {
            respond(connection, connection->status != 0 ? connection->status : 200,
                    type_of(path, (size_t)path_length), contents.data, (size_t)contents.length);
        } else {
            /* A missing file is the client's mistake; any other is the server's. */
            respond(connection, error == ENOENT || error == ENOTDIR ? 404 : 500, NULL, NULL, 0);
        }
        responded(connection);
    }
    festrt_text_free(&contents);
}
