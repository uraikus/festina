/* The http kit's requests to other servers (specification.md 3.21).
 *
 * Compiled code builds a request a piece at a time and then sends it. The
 * sending is plain blocking code, `carry_out`, which touches nothing but
 * its request: the main program runs it where it stands, and a context
 * hands it to the runtime's pool and pauses, so that other contexts go on
 * meanwhile. Because it may run on another thread it never fails the
 * program; it writes down what went wrong, and the program's own thread
 * decides what that means once the work is back. */
#define _POSIX_C_SOURCE 200809L

#include "festkit_http.h"

#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

/* Bytes that grow. Once memory has run out it stays `failed`, and holds
 * nothing more. */
typedef struct {
    char *data;
    size_t length, capacity;
    bool failed;
} Bytes;

typedef struct {
    char *name; /* in small letters */
    char *value;
} Header;

typedef struct {
    Header *items;
    size_t count, capacity;
} Headers;

/* Where a request goes. */
typedef struct {
    bool secure;
    char host[256];      /* a name or an address, without brackets */
    char authority[280]; /* the host as a `host` header has it, with its port when one
                            was written */
    char port[8];
    char *target; /* the path and the query, from the slash on */
} Address;

struct FestRequest {
    unsigned method;
    Bytes address;
    Bytes body;
    bool has_body, json;
    Headers headers; /* the program's */
    int64_t seconds;
    FestContext *context; /* the context that waits for it, while it is out */
    struct FestRequest *next;
    /* What came of it. */
    bool no_memory;
    char problem[600]; /* why there is no reply; empty when there is one */
    int status;
    Headers reply_headers;
    Bytes reply_body;
};

static const char *const methods[] = {"",       "GET",    "POST", "PUT",
                                      "PATCH",  "DELETE", "HEAD", "OPTIONS"};

/* The request being built, and those that are out. Only the program's
 * thread touches these. */
static FestRequest *building = NULL;
static FestRequest *out_first = NULL;

/* ---- Bytes and headers ---- */

static void put(Bytes *bytes, const void *data, size_t length)
{
    if (bytes->failed || length == 0) {
        return;
    }
    if (bytes->length + length > bytes->capacity) {
        size_t capacity = bytes->capacity ? bytes->capacity : 256;
        while (capacity < bytes->length + length) {
            capacity *= 2;
        }
        char *data_now = realloc(bytes->data, capacity);
        if (data_now == NULL) {
            bytes->failed = true;
            return;
        }
        bytes->data = data_now;
        bytes->capacity = capacity;
    }
    memcpy(bytes->data + bytes->length, data, length);
    bytes->length += length;
}

static void put_text(Bytes *bytes, const char *text)
{
    put(bytes, text, strlen(text));
}

static void drop(Bytes *bytes)
{
    free(bytes->data);
    *bytes = (Bytes){NULL, 0, 0, false};
}

static char small(char c)
{
    return c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c;
}

static bool same_word(const char *a, size_t a_length, const char *b)
{
    size_t i = 0;
    for (; i < a_length && b[i] != '\0'; i++) {
        if (small(a[i]) != small(b[i])) {
            return false;
        }
    }
    return i == a_length && b[i] == '\0';
}

static char *copy_of(const char *data, size_t length)
{
    char *copy = malloc(length + 1);
    if (copy != NULL) {
        memcpy(copy, data, length);
        copy[length] = '\0';
    }
    return copy;
}

static void drop_headers(Headers *headers)
{
    for (size_t i = 0; i < headers->count; i++) {
        free(headers->items[i].name);
        free(headers->items[i].value);
    }
    free(headers->items);
    *headers = (Headers){NULL, 0, 0};
}

static const char *header_of(const Headers *headers, const char *name)
{
    for (size_t i = 0; i < headers->count; i++) {
        if (strcmp(headers->items[i].name, name) == 0) {
            return headers->items[i].value;
        }
    }
    return NULL;
}

/* Adds a header, its name put into small letters. One that is there
 * already takes the new value after its own and a comma, as HTTP joins a
 * header sent twice. False when memory has run out. */
static bool add_header(Headers *headers, const char *name, size_t name_length, const char *value,
                       size_t value_length)
{
    for (size_t i = 0; i < headers->count; i++) {
        Header *held = &headers->items[i];
        if (same_word(name, name_length, held->name)) {
            size_t length = strlen(held->value);
            char *joined = malloc(length + 2 + value_length + 1);
            if (joined == NULL) {
                return false;
            }
            memcpy(joined, held->value, length);
            memcpy(joined + length, ", ", 2);
            memcpy(joined + length + 2, value, value_length);
            joined[length + 2 + value_length] = '\0';
            free(held->value);
            held->value = joined;
            return true;
        }
    }
    if (headers->count == headers->capacity) {
        size_t capacity = headers->capacity ? headers->capacity * 2 : 16;
        Header *items = realloc(headers->items, capacity * sizeof *items);
        if (items == NULL) {
            return false;
        }
        headers->items = items;
        headers->capacity = capacity;
    }
    Header *header = &headers->items[headers->count];
    header->name = copy_of(name, name_length);
    header->value = copy_of(value, value_length);
    if (header->name == NULL || header->value == NULL) {
        free(header->name);
        free(header->value);
        return false;
    }
    for (size_t i = 0; i < name_length; i++) {
        header->name[i] = small(header->name[i]);
    }
    headers->count++;
    return true;
}

static void free_request(FestRequest *request)
{
    if (request == NULL) {
        return;
    }
    drop(&request->address);
    drop(&request->body);
    drop(&request->reply_body);
    drop_headers(&request->headers);
    drop_headers(&request->reply_headers);
    free(request);
}

/* ---- Building a request: what compiled code calls ---- */

void festkit_request_begin(uint32_t method)
{
    /* One that was begun and never sent was left behind by a failure. */
    free_request(building);
    building = calloc(1, sizeof *building);
    if (building == NULL) {
        festrt_fatal(0, "out of memory.");
    }
    building->method = method >= 1 && method <= 7 ? method : 1;
    building->seconds = FESTKIT_REQUEST_SECONDS;
}

/* The first thing that keeps the request from being sent is the one the
 * program hears of. */
static void refuse(FestRequest *request, const char *format, const char *a, const char *b)
{
    if (request->problem[0] == '\0') {
        snprintf(request->problem, sizeof request->problem, format, a, b);
    }
}

void festkit_request_address(const char *data, uint64_t length, bool value)
{
    static const char digits[] = "0123456789ABCDEF";
    if (building == NULL) {
        return;
    }
    if (!value) {
        put(&building->address, data, (size_t)length);
        return;
    }
    /* A value keeps only the characters that mean nothing in an address,
     * so that it stays the one piece it was put in as. */
    for (uint64_t i = 0; i < length; i++) {
        unsigned char c = (unsigned char)data[i];
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
            c == '-' || c == '.' || c == '_' || c == '~') {
            put(&building->address, &data[i], 1);
        } else {
            char encoded[3] = {'%', digits[c >> 4], digits[c & 15]};
            put(&building->address, encoded, 3);
        }
    }
}

void festkit_request_body(const char *data, uint64_t length, bool json)
{
    if (building != NULL) {
        building->body.length = 0;
        put(&building->body, data, (size_t)length);
        building->has_body = true;
        building->json = json;
    }
}

/* Whether a header can have this name: the characters HTTP calls a token. */
static bool is_header_name(const char *name, size_t length)
{
    for (size_t i = 0; i < length; i++) {
        unsigned char c = (unsigned char)name[i];
        if (c <= ' ' || c >= 0x7F || strchr("()<>@,;:\\\"/[]?={}", c) != NULL) {
            return false;
        }
    }
    return length > 0;
}

void festkit_request_headers(const FestThing *thing)
{
    if (building == NULL || thing == NULL) {
        return;
    }
    for (uint64_t i = 0; i < thing->count; i++) {
        const FestProperty *property = &thing->properties[i];
        char number[40], name[200];
        const char *value = number;
        size_t length = 0;
        snprintf(name, sizeof name, "%.*s", (int)(property->length > 150 ? 150 : property->length),
                 property->name);
        if (!is_header_name(property->name, property->length)) {
            refuse(building, "a header can't be named \"%s\"", name, "");
            return;
        }
        switch (property->type) {
        case 1:
            value = property->value.text.data;
            length = (size_t)property->value.text.length;
            break;
        case 2:
            length = (size_t)snprintf(number, sizeof number, "%lld",
                                      (long long)property->value.integer);
            break;
        case 3:
            length = festrt_format_decimal(property->value.decimal, number);
            break;
        case 4:
            value = property->value.boolean ? "true" : "false";
            length = strlen(value);
            break;
        default:
            refuse(building,
                   "a header is text, a number or a boolean, and the %s header is a %s", name,
                   property->type == 6 ? "thing" : "group");
            return;
        }
        for (size_t c = 0; c < length; c++) {
            if (value[c] == '\r' || value[c] == '\n' || value[c] == '\0') {
                refuse(building, "the %s header's value has a line break in it", name, "");
                return;
            }
        }
        /* These three say how the request itself is sent, which is the
         * kit's to say. */
        if (same_word(property->name, property->length, "content-length") ||
            same_word(property->name, property->length, "transfer-encoding") ||
            same_word(property->name, property->length, "connection")) {
            continue;
        }
        if (!add_header(&building->headers, property->name, property->length, value, length)) {
            building->no_memory = true;
            return;
        }
    }
}

void festkit_request_timeout(int64_t seconds)
{
    if (building == NULL) {
        return;
    }
    if (seconds < 1 || seconds > FESTKIT_REQUEST_SECONDS_MOST) {
        char given[40];
        snprintf(given, sizeof given, "%lld", (long long)seconds);
        refuse(building, "a request waits from 1 to 86400 seconds, and this one was given %s",
               given, "");
        return;
    }
    building->seconds = seconds;
}

/* ---- Addresses ---- */

/* Reads `text` as an address. False when it is none a request can go to,
 * or, with `*no_memory` set, when memory has run out. */
static bool read_address(const char *text, size_t length, Address *address, bool *no_memory)
{
    memset(address, 0, sizeof *address);
    for (size_t i = 0; i < length; i++) {
        unsigned char c = (unsigned char)text[i];
        if (c <= ' ' || c == 0x7F) {
            return false;
        }
    }
    size_t at;
    if (length >= 7 && same_word(text, 7, "http://")) {
        at = 7;
    } else if (length >= 8 && same_word(text, 8, "https://")) {
        address->secure = true;
        at = 8;
    } else {
        return false;
    }
    size_t end = at;
    while (end < length && text[end] != '/' && text[end] != '?' && text[end] != '#') {
        end++;
    }
    /* A name and a password before the host are sent nowhere: `@` is no
     * character of a host or a port, so such an address is none. */
    size_t host_from = at, host_to, port_from = end;
    if (at < end && text[at] == '[') {
        const char *close = memchr(text + at, ']', end - at);
        if (close == NULL) {
            return false;
        }
        host_from = at + 1;
        host_to = (size_t)(close - text);
        if (host_to + 1 < end) {
            if (text[host_to + 1] != ':') {
                return false;
            }
            port_from = host_to + 2;
        }
        for (size_t i = host_from; i < host_to; i++) {
            char c = small(text[i]);
            if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || c == ':' || c == '.')) {
                return false;
            }
        }
    } else {
        host_to = end;
        for (size_t i = at; i < end; i++) {
            if (text[i] == ':') {
                host_to = i;
                port_from = i + 1;
                break;
            }
        }
        for (size_t i = host_from; i < host_to; i++) {
            char c = small(text[i]);
            if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || c == '-' || c == '.' ||
                  c == '_')) {
                return false;
            }
        }
    }
    if (host_to == host_from || host_to - host_from > 253) {
        return false;
    }
    for (size_t i = host_from; i < host_to; i++) {
        address->host[i - host_from] = small(text[i]);
    }
    long port = address->secure ? 443 : 80;
    bool written = port_from < end;
    if (written) {
        if (end - port_from > 5) {
            return false;
        }
        port = 0;
        for (size_t i = port_from; i < end; i++) {
            if (text[i] < '0' || text[i] > '9') {
                return false;
            }
            port = port * 10 + (text[i] - '0');
        }
        if (port < 1 || port > 65535) {
            return false;
        }
    }
    snprintf(address->port, sizeof address->port, "%ld", port);
    bool bracketed = text[at] == '[';
    if (written) {
        snprintf(address->authority, sizeof address->authority, "%s%s%s:%ld", bracketed ? "[" : "",
                 address->host, bracketed ? "]" : "", port);
    } else {
        snprintf(address->authority, sizeof address->authority, "%s%s%s", bracketed ? "[" : "",
                 address->host, bracketed ? "]" : "");
    }
    /* What follows a `#` is for whoever reads the reply, and isn't sent. */
    size_t target_to = end;
    while (target_to < length && text[target_to] != '#') {
        target_to++;
    }
    bool slash = end < target_to && text[end] == '/';
    address->target = malloc(target_to - end + 2);
    if (address->target == NULL) {
        *no_memory = true;
        return false;
    }
    size_t n = 0;
    if (!slash) {
        address->target[n++] = '/';
    }
    memcpy(address->target + n, text + end, target_to - end);
    address->target[n + target_to - end] = '\0';
    return true;
}

/* Where a redirect leads: what its `location` header says, read from
 * where the request went. False as `read_address` gives it. */
static bool follow(const Address *from, const char *location, Address *to, bool *no_memory)
{
    size_t length = strlen(location);
    Bytes whole = {NULL, 0, 0, false};
    if ((length >= 7 && same_word(location, 7, "http://")) ||
        (length >= 8 && same_word(location, 8, "https://"))) {
        put(&whole, location, length);
    } else {
        put_text(&whole, from->secure ? "https:" : "http:");
        if (length < 2 || location[0] != '/' || location[1] != '/') {
            put_text(&whole, "//");
            put_text(&whole, from->authority);
            if (location[0] != '/') {
                /* Beside what was asked for, or the same with another query. */
                size_t path = strcspn(from->target, "?");
                if (location[0] != '?') {
                    while (path > 0 && from->target[path - 1] != '/') {
                        path--;
                    }
                }
                put(&whole, from->target, path);
            }
        }
        put(&whole, location, length);
    }
    if (whole.failed) {
        drop(&whole);
        *no_memory = true;
        return false;
    }
    bool read = read_address(whole.data, whole.length, to, no_memory);
    drop(&whole);
    return read;
}

/* ---- The connection ---- */

typedef struct {
    int descriptor;
    const FestTls *kit;
    void *encrypted;
    int64_t deadline; /* in milliseconds on the clock below */
} Wire;

static int64_t now(void)
{
    struct timespec time;
    clock_gettime(CLOCK_MONOTONIC, &time);
    return (int64_t)time.tv_sec * 1000 + time.tv_nsec / 1000000;
}

/* Lets what the wire does next wait until the deadline and no longer.
 * False when the deadline has passed. */
static bool allow_wait(const Wire *wire)
{
    int64_t left = wire->deadline - now();
    if (left <= 0) {
        return false;
    }
    struct timeval wait = {(time_t)(left / 1000), (suseconds_t)(left % 1000 * 1000)};
    (void)setsockopt(wire->descriptor, SOL_SOCKET, SO_RCVTIMEO, &wait, sizeof wait);
    (void)setsockopt(wire->descriptor, SOL_SOCKET, SO_SNDTIMEO, &wait, sizeof wait);
    return true;
}

/* How many bytes were read; 0 when the server closed; below 0 when the
 * connection broke or the time ran out. */
static long wire_read(Wire *wire, void *into, size_t size)
{
    if (!allow_wait(wire)) {
        return -1;
    }
    if (wire->encrypted != NULL) {
        return wire->kit->read(wire->encrypted, into, size);
    }
    for (;;) {
        ssize_t got = recv(wire->descriptor, into, size, 0);
        if (got >= 0 || errno != EINTR) {
            return (long)got;
        }
    }
}

static bool wire_write(Wire *wire, const char *data, size_t length)
{
    if (wire->encrypted != NULL) {
        return allow_wait(wire) && wire->kit->write(wire->encrypted, data, length);
    }
    size_t sent = 0;
    while (sent < length) {
        if (!allow_wait(wire)) {
            return false;
        }
        ssize_t wrote = send(wire->descriptor, data + sent, length - sent, MSG_NOSIGNAL);
        if (wrote > 0) {
            sent += (size_t)wrote;
        } else if (errno != EINTR) {
            return false;
        }
    }
    return true;
}

static void wire_close(Wire *wire)
{
    if (wire->encrypted != NULL) {
        (void)allow_wait(wire);
        wire->kit->end(wire->encrypted);
        wire->encrypted = NULL;
    }
    if (wire->descriptor >= 0) {
        (void)close(wire->descriptor);
        wire->descriptor = -1;
    }
}

/* Connects to the address's host before the deadline; -1 when it can't,
 * with `*found` saying whether the host's name was known. */
static int connect_to(const Address *address, int64_t deadline, bool *found)
{
    struct addrinfo hints, *list = NULL;
    memset(&hints, 0, sizeof hints);
    hints.ai_socktype = SOCK_STREAM;
    *found = getaddrinfo(address->host, address->port, &hints, &list) == 0 && list != NULL;
    if (!*found) {
        return -1;
    }
    int made = -1;
    for (const struct addrinfo *one = list; one != NULL && made < 0; one = one->ai_next) {
        int64_t left = deadline - now();
        if (left <= 0) {
            break;
        }
        made = socket(one->ai_family, one->ai_socktype, one->ai_protocol);
        if (made < 0) {
            continue;
        }
        (void)fcntl(made, F_SETFD, FD_CLOEXEC);
        int flags = fcntl(made, F_GETFL);
        (void)fcntl(made, F_SETFL, flags | O_NONBLOCK);
        bool connected = connect(made, one->ai_addr, one->ai_addrlen) == 0;
        if (!connected && (errno == EINPROGRESS || errno == EINTR)) {
            struct pollfd waiting = {made, POLLOUT, 0};
            int ready;
            do {
                left = deadline - now();
                ready = poll(&waiting, 1, left > 0 ? (int)(left > 1000000 ? 1000000 : left) : 0);
            } while (ready < 0 && errno == EINTR);
            int error = 0;
            socklen_t size = sizeof error;
            connected = ready > 0 &&
                        getsockopt(made, SOL_SOCKET, SO_ERROR, &error, &size) == 0 && error == 0;
        }
        if (connected) {
            (void)fcntl(made, F_SETFL, flags & ~O_NONBLOCK);
        } else {
            (void)close(made);
            made = -1;
        }
    }
    freeaddrinfo(list);
    return made;
}

/* ---- One exchange ---- */

typedef enum {
    WENT,      /* a reply was read */
    BROKE,     /* the connection ended, or said something that isn't HTTP */
    TOO_LARGE, /* the reply is larger than a request takes */
    NO_MEMORY
} Went;

/* Reads more of the reply; false when nothing more came. */
static bool read_more(Wire *wire, Bytes *in, Went *went)
{
    char some[16384];
    long got = wire_read(wire, some, sizeof some);
    if (got <= 0) {
        *went = BROKE;
        return false;
    }
    put(in, some, (size_t)got);
    if (in->failed) {
        *went = NO_MEMORY;
        return false;
    }
    return true;
}

/* The end of the line that starts at `at`, where its line feed is; or
 * `in->length` when the line hasn't all arrived. */
static size_t line_end(const Bytes *in, size_t at)
{
    const char *feed = at < in->length ? memchr(in->data + at, '\n', in->length - at) : NULL;
    return feed != NULL ? (size_t)(feed - in->data) : in->length;
}

/* Reads the reply's status and headers from the start of `in`, reading
 * more as needed; `*body` is where they end. */
static Went read_head(Wire *wire, Bytes *in, int *status, Headers *headers, size_t *body)
{
    Went went = WENT;
    size_t at = 0;
    bool first = true;
    drop_headers(headers);
    for (;;) {
        size_t end = line_end(in, at);
        if (end == in->length) {
            if (in->length > FESTKIT_HTTP_HEAD_MOST) {
                return BROKE;
            }
            if (!read_more(wire, in, &went)) {
                return went;
            }
            continue;
        }
        const char *line = in->data + at;
        size_t length = end - at;
        if (length > 0 && line[length - 1] == '\r') {
            length--;
        }
        at = end + 1;
        if (first) {
            /* HTTP/1.1 200 OK */
            if (length < 12 || memcmp(line, "HTTP/1.", 7) != 0 || line[7] < '0' ||
                line[7] > '9' || line[8] != ' ') {
                return BROKE;
            }
            *status = 0;
            for (size_t i = 9; i < 12; i++) {
                if (line[i] < '0' || line[i] > '9') {
                    return BROKE;
                }
                *status = *status * 10 + (line[i] - '0');
            }
            if (*status < 100 || (length > 12 && line[12] != ' ')) {
                return BROKE;
            }
            first = false;
            continue;
        }
        if (length == 0) {
            *body = at;
            return WENT;
        }
        const char *colon = memchr(line, ':', length);
        if (colon == NULL || colon == line || !is_header_name(line, (size_t)(colon - line))) {
            return BROKE;
        }
        const char *value = colon + 1, *value_end = line + length;
        while (value < value_end && (*value == ' ' || *value == '\t')) {
            value++;
        }
        while (value_end > value && (value_end[-1] == ' ' || value_end[-1] == '\t')) {
            value_end--;
        }
        if (memchr(value, '\0', (size_t)(value_end - value)) != NULL) {
            return BROKE;
        }
        if (!add_header(headers, line, (size_t)(colon - line), value,
                        (size_t)(value_end - value))) {
            return NO_MEMORY;
        }
    }
}

/* Whether the reply's body comes in chunks: `chunked` is the last word of
 * its transfer-encoding. */
static bool is_chunked(const Headers *headers)
{
    const char *coding = header_of(headers, "transfer-encoding");
    if (coding == NULL) {
        return false;
    }
    const char *last = strrchr(coding, ',');
    last = last != NULL ? last + 1 : coding;
    while (*last == ' ' || *last == '\t') {
        last++;
    }
    return same_word(last, strlen(last), "chunked");
}

/* Reads a body that comes in chunks, from `in` at `at`. */
static Went read_chunks(Wire *wire, Bytes *in, size_t at, Bytes *body)
{
    Went went = WENT;
    for (;;) {
        size_t end = line_end(in, at);
        if (end == in->length) {
            if (in->length - at > 4096) {
                return BROKE; /* no chunk's size is that long */
            }
            if (!read_more(wire, in, &went)) {
                return went;
            }
            continue;
        }
        /* The chunk's size, in hexadecimal; what follows a `;` is ignored. */
        uint64_t size = 0;
        size_t digits = 0;
        for (size_t i = at; i < end; i++, digits++) {
            char c = small(in->data[i]);
            unsigned digit;
            if (c >= '0' && c <= '9') {
                digit = (unsigned)(c - '0');
            } else if (c >= 'a' && c <= 'f') {
                digit = (unsigned)(c - 'a') + 10;
            } else if (c == ';' || c == '\r' || c == ' ' || c == '\t') {
                break;
            } else {
                return BROKE;
            }
            if (size > FESTKIT_REQUEST_BODY_MOST) {
                return TOO_LARGE;
            }
            size = size * 16 + digit;
        }
        if (digits == 0) {
            return BROKE;
        }
        at = end + 1;
        if (size == 0) {
            /* Headers may follow the last chunk, up to an empty line; they
             * are read and left out. */
            for (;;) {
                end = line_end(in, at);
                if (end == in->length) {
                    if (in->length - at > FESTKIT_HTTP_HEAD_MOST) {
                        return BROKE;
                    }
                    if (!read_more(wire, in, &went)) {
                        return went;
                    }
                    continue;
                }
                bool empty = end == at || (end == at + 1 && in->data[at] == '\r');
                at = end + 1;
                if (empty) {
                    return WENT;
                }
            }
        }
        if (size > FESTKIT_REQUEST_BODY_MOST - body->length) {
            return TOO_LARGE;
        }
        /* The chunk and the line break after it. */
        while (in->length - at < size + 2) {
            /* What has arrived of the chunk moves on, so `in` stays small. */
            size_t have = in->length - at;
            size_t take = have < size ? have : (size_t)size;
            put(body, in->data + at, take);
            if (body->failed) {
                return NO_MEMORY;
            }
            size -= take;
            memmove(in->data, in->data + at + take, have - take);
            in->length = have - take;
            at = 0;
            if (!read_more(wire, in, &went)) {
                return went;
            }
        }
        put(body, in->data + at, (size_t)size);
        if (body->failed) {
            return NO_MEMORY;
        }
        at += (size_t)size;
        if (in->data[at] == '\r') {
            at++;
        }
        if (in->data[at] != '\n') {
            return BROKE;
        }
        at++;
    }
}

/* Reads the reply's body, which starts in `in` at `at`. */
static Went read_body(Wire *wire, unsigned method, int status, const Headers *headers, Bytes *in,
                      size_t at, Bytes *body)
{
    Went went = WENT;
    body->length = 0;
    if (method == FESTKIT_REQUEST_HEAD || status == 204 || status == 304) {
        return WENT; /* these have none, whatever their headers say */
    }
    if (is_chunked(headers)) {
        return read_chunks(wire, in, at, body);
    }
    const char *length_text = header_of(headers, "content-length");
    if (length_text != NULL) {
        uint64_t length = 0;
        if (*length_text == '\0') {
            return BROKE;
        }
        for (const char *c = length_text; *c != '\0'; c++) {
            if (*c < '0' || *c > '9') {
                return BROKE;
            }
            if (length > FESTKIT_REQUEST_BODY_MOST) {
                return TOO_LARGE;
            }
            length = length * 10 + (uint64_t)(*c - '0');
        }
        if (length > FESTKIT_REQUEST_BODY_MOST) {
            return TOO_LARGE;
        }
        size_t have = in->length - at;
        put(body, in->data + at, have < length ? have : (size_t)length);
        in->length = 0;
        while (!body->failed && body->length < length) {
            if (!read_more(wire, in, &went)) {
                return went; /* it ended before the length it gave */
            }
            size_t wanted = (size_t)(length - body->length);
            put(body, in->data, in->length < wanted ? in->length : wanted);
            in->length = 0;
        }
        return body->failed ? NO_MEMORY : WENT;
    }
    /* Neither: the body is whatever comes before the server closes. */
    put(body, in->data + at, in->length - at);
    for (;;) {
        char some[16384];
        if (body->failed) {
            return NO_MEMORY;
        }
        if (body->length > FESTKIT_REQUEST_BODY_MOST) {
            return TOO_LARGE;
        }
        long got = wire_read(wire, some, sizeof some);
        if (got == 0) {
            return WENT;
        }
        if (got < 0) {
            return BROKE;
        }
        put(body, some, (size_t)got);
    }
}

/* The request as it goes over the wire. */
static void write_request(const FestRequest *request, unsigned method, const Address *address,
                          bool with_headers, bool with_body, Bytes *out)
{
    static const Headers none = {NULL, 0, 0};
    const Headers *headers = with_headers ? &request->headers : &none;
    char length[40];
    put_text(out, methods[method]);
    put_text(out, " ");
    put_text(out, address->target);
    put_text(out, " HTTP/1.1\r\n");
    if (header_of(headers, "host") == NULL) {
        put_text(out, "host: ");
        put_text(out, address->authority);
        put_text(out, "\r\n");
    }
    if (header_of(headers, "user-agent") == NULL) {
        put_text(out, "user-agent: festina\r\n");
    }
    if (header_of(headers, "accept") == NULL) {
        put_text(out, "accept: */*\r\n");
    }
    /* One request to a connection. */
    put_text(out, "connection: close\r\n");
    if (with_body) {
        if (header_of(headers, "content-type") == NULL) {
            put_text(out, request->json ? "content-type: application/json\r\n"
                                        : "content-type: text/plain; charset=utf-8\r\n");
        }
    }
    if (with_body || method == FESTKIT_REQUEST_POST || method == FESTKIT_REQUEST_PUT ||
        method == FESTKIT_REQUEST_PATCH) {
        snprintf(length, sizeof length, "content-length: %zu\r\n",
                 with_body ? request->body.length : (size_t)0);
        put_text(out, length);
    }
    for (size_t i = 0; i < headers->count; i++) {
        if (!with_body && strcmp(headers->items[i].name, "content-type") == 0) {
            continue; /* it described the body a redirect left behind */
        }
        put_text(out, headers->items[i].name);
        put_text(out, ": ");
        put_text(out, headers->items[i].value);
        put_text(out, "\r\n");
    }
    put_text(out, "\r\n");
    if (with_body) {
        put(out, request->body.data, request->body.length);
    }
}

/* Writes down why there is no reply. With the time run out, that is the
 * reason, whatever it was that noticed. */
static void no_reply(FestRequest *request, int64_t deadline, const char *format, const char *a,
                     const char *b)
{
    if (now() >= deadline) {
        char seconds[40];
        snprintf(seconds, sizeof seconds, "%lld", (long long)request->seconds);
        snprintf(request->problem, sizeof request->problem, "no reply from %s within %s second%s",
                 a, seconds, request->seconds == 1 ? "" : "s");
    } else {
        snprintf(request->problem, sizeof request->problem, format, a, b);
    }
}

/* Sends the request and reads its reply, going where redirects lead. */
static void carry_out(void *data)
{
    FestRequest *request = data;
    if (request->problem[0] != '\0' || request->no_memory) {
        return; /* it was refused while it was built */
    }
    if (request->address.failed || request->body.failed) {
        request->no_memory = true;
        return;
    }
    int64_t deadline = now() + request->seconds * 1000;
    Address address;
    unsigned method = request->method;
    bool with_headers = true, with_body = request->has_body;
    if (!read_address(request->address.data, request->address.length, &address,
                      &request->no_memory)) {
        char shown[240];
        snprintf(shown, sizeof shown, "%.*s",
                 (int)(request->address.length > 200 ? 200 : request->address.length),
                 request->address.data != NULL ? request->address.data : "");
        refuse(request, "\"%s\" isn't an address a request can go to", shown, "");
        return;
    }
    for (int redirects = 0;; redirects++) {
        Wire wire = {-1, NULL, NULL, deadline};
        Bytes out = {NULL, 0, 0, false}, in = {NULL, 0, 0, false};
        bool found = false;
        Went went = BROKE;
        wire.descriptor = connect_to(&address, deadline, &found);
        if (wire.descriptor < 0) {
            no_reply(request, deadline, found ? "could not connect to %s" : "could not find %s",
                     address.host, "");
            break;
        }
        if (address.secure) {
            const char *problem = NULL;
            wire.kit = festrt_tls();
            if (wire.kit == NULL) {
                refuse(request, "%s",
                       "this needs the tls kit, which this program was built without", "");
                wire_close(&wire);
                break;
            }
            if (allow_wait(&wire)) {
                wire.encrypted = wire.kit->begin(wire.descriptor, address.host, NULL,
                                                 FESTRT_TLS_HOST, &problem);
            }
            if (wire.encrypted == NULL) {
                /* The kit's words are about `it`: here, the host. */
                if (problem != NULL && strncmp(problem, "its ", 4) == 0) {
                    no_reply(request, deadline, "%s's %s", address.host, problem + 4);
                } else {
                    no_reply(request, deadline, "could not connect to %s: %s", address.host,
                             problem != NULL ? problem : "the time ran out");
                }
                wire_close(&wire);
                break;
            }
        }
        write_request(request, method, &address, with_headers, with_body, &out);
        if (out.failed) {
            went = NO_MEMORY;
        } else if (wire_write(&wire, out.data, out.length)) {
            size_t body = 0;
            /* A reply in the hundreds, but for 101, only says to go on waiting. */
            do {
                if (body > 0) {
                    memmove(in.data, in.data + body, in.length - body);
                    in.length -= body;
                }
                went = read_head(&wire, &in, &request->status, &request->reply_headers, &body);
            } while (went == WENT && request->status < 200 && request->status != 101);
            if (went == WENT) {
                went = read_body(&wire, method, request->status, &request->reply_headers, &in,
                                 body, &request->reply_body);
            }
        }
        wire_close(&wire);
        drop(&out);
        drop(&in);
        if (went == NO_MEMORY) {
            request->no_memory = true;
            break;
        }
        if (went == TOO_LARGE) {
            refuse(request, "%s's reply is larger than 1 GB", address.host, "");
            break;
        }
        if (went == BROKE) {
            no_reply(request, deadline, "%s didn't send a whole reply", address.host, "");
            break;
        }
        int status = request->status;
        const char *location = header_of(&request->reply_headers, "location");
        if ((status != 301 && status != 302 && status != 303 && status != 307 && status != 308) ||
            location == NULL) {
            break;
        }
        Address next;
        if (!follow(&address, location, &next, &request->no_memory)) {
            if (!request->no_memory) {
                refuse(request, "%s redirected to an address a request can't go to",
                       address.host, "");
            }
            break;
        }
        if (address.secure && !next.secure) {
            /* Never from an encrypted address to one that isn't: the
             * redirect itself is the reply. */
            free(next.target);
            break;
        }
        if (redirects == FESTKIT_REQUEST_REDIRECTS) {
            free(next.target);
            refuse(request, "%s redirected more than 10 times", address.host, "");
            break;
        }
        /* As browsers do: 303 turns anything but a HEAD into a GET, and so
         * do 301 and 302 with a POST; the body goes no further then. */
        if ((status == 303 && method != FESTKIT_REQUEST_HEAD) ||
            ((status == 301 || status == 302) && method == FESTKIT_REQUEST_POST)) {
            method = FESTKIT_REQUEST_GET;
            with_body = false;
        }
        /* Another host gets none of the program's headers, which may hold
         * what only the first was meant to see. */
        if (strcmp(next.host, address.host) != 0 || strcmp(next.port, address.port) != 0) {
            with_headers = false;
        }
        free(address.target);
        address = next;
    }
    free(address.target);
    if (request->problem[0] != '\0' || request->no_memory) {
        request->status = 0;
        drop_headers(&request->reply_headers);
        drop(&request->reply_body);
    }
}

/* ---- Sending, and what the program gets ---- */

/* Gives the program what came of the request, and frees it. With `reply`
 * the slot's thing becomes the reply, whatever happened; without, a
 * request that got no reply fails. */
static void deliver(FestRequest *request, FestThing **reply, uint32_t location)
{
    if (request->no_memory) {
        festrt_fatal(location, "out of memory.");
    }
    if (reply == NULL) {
        if (request->problem[0] != '\0') {
            char message[700];
            snprintf(message, sizeof message, "request failed: %s.", request->problem);
            free_request(request);
            festrt_fail(location, message);
            return;
        }
        free_request(request);
        return;
    }
    FestThing *thing = NULL, *headers = NULL;
    festrt_thing_assign(&thing);
    festrt_thing_assign(&headers);
    festrt_thing_set_bits(thing, "status", 6, 2, (uint64_t)request->status, location);
    festrt_thing_set_text(thing, "body", 4, request->reply_body.data, request->reply_body.length,
                          location);
    festrt_thing_set_text(thing, "error", 5, request->problem, strlen(request->problem),
                          location);
    for (size_t i = 0; i < request->reply_headers.count; i++) {
        const Header *header = &request->reply_headers.items[i];
        /* Under exactly its name: a header's name may hold a dot, which a
         * property set by name would take for a path. */
        FestProperty *property = festrt_thing_add(headers, header->name, strlen(header->name));
        property->type = 1;
        festrt_text_set(&property->value.text, header->value, strlen(header->value));
    }
    festrt_thing_set_thing(thing, "header", 6, headers, location);
    festrt_thing_free(&headers);
    festrt_thing_free(reply);
    *reply = thing;
    free_request(request);
}

void festkit_request_send(FestThing **reply, uint32_t location)
{
    FestRequest *request = building;
    building = NULL;
    if (request == NULL) {
        return;
    }
    carry_out(request);
    deliver(request, reply, location);
}

void festkit_request_start(FestContext *context)
{
    FestRequest *request = building;
    building = NULL;
    if (request == NULL) {
        festrt_fatal(0, "a request was never built."); /* a fault in festina itself */
    }
    request->context = context;
    request->next = out_first;
    out_first = request;
    festrt_work_start(context, carry_out, request);
}

void festkit_request_finish(FestContext *context, FestThing **reply, uint32_t location)
{
    FestRequest **link = &out_first;
    while (*link != NULL && (*link)->context != context) {
        link = &(*link)->next;
    }
    FestRequest *request = *link;
    if (request == NULL) {
        festrt_fatal(0, "a request was never sent."); /* a fault in festina itself */
    }
    *link = request->next;
    festrt_work_finish(context);
    deliver(request, reply, location);
}
