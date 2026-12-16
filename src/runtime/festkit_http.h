/* The http kit: serving HTTP (specification.md 3.16 and 3.27). It builds on
 * libfestrt, and compiled code calls it only when a program opens a port. */
#ifndef FESTKIT_HTTP_H
#define FESTKIT_HTTP_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "festrt.h"

/* The most a request's first line and headers, and its body, may take. */
#define FESTKIT_HTTP_HEAD_MOST 65536u
#define FESTKIT_HTTP_BODY_MOST (16u * 1024u * 1024u)
#define FESTKIT_HTTP_HEADERS_MOST 100

/* A piece of the bytes a request arrived in. */
typedef struct {
    size_t start, length;
} FestHttpPiece;

/* One request, as pieces of the bytes it was read from. */
typedef struct {
    FestHttpPiece method, path, query, protocol, body;
    FestHttpPiece names[FESTKIT_HTTP_HEADERS_MOST], values[FESTKIT_HTTP_HEADERS_MOST];
    size_t header_count;
    bool keep_alive; /* the client will send another request on this connection */
} FestHttpRequest;

/* Reads a request from the bytes that have arrived so far. Returns how
 * many bytes the request takes when all of it is there; 0 when more must
 * arrive; or the http code to refuse it with, negated, such as -400. */
long festkit_http_parse(const char *data, size_t length, FestHttpRequest *request);

/* One value from a query such as `id=7&sort=asc`, with `+` and percent
 * encoding undone; empty when the query has no such name. */
void festkit_http_parameter(const char *query, size_t query_length, const char *name,
                            size_t name_length, FestText *value);

/* ---- What compiled code calls ---- */

/* `open port`: stops the program when the port can't be opened. */
void festkit_http_open_port(FestContext *context, int64_t port, uint32_t location);
/* Opens a port that serves HTTPS (3.16), with the certificate and the key
 * in the two PEM files named. Fails when the tls kit isn't in the program,
 * or when the files can't be read or don't belong together. */
void festkit_http_open_port_secure(FestContext *context, int64_t port, const char *certificate,
                                   uint64_t certificate_length, const char *key,
                                   uint64_t key_length, uint32_t location);
/* `on request`: `handler` is the block's coroutine, and `outer` what it is
 * started with. Requests are answered from here on. */
void festkit_http_on_request(FestContext *context, void (*handler)(FestContext *, void **),
                             void **outer);
/* A property of the request `context` is answering, as text: `source` is
 * FNB's code for it (specification.md 5.6). */
void festkit_http_request_text(FestContext *context, FestText *text, int32_t source,
                               const char *name, uint64_t name_length);
/* The pieces of the request's path, between its slashes, for `use route`
 * and a route's parameters: how many there are, where a slash at the very
 * end adds none, and one of them with its percent encoding undone. */
int64_t festkit_http_piece_count(FestContext *context);
void festkit_http_piece(FestContext *context, int64_t index, FestText *text);
void festkit_http_set_status(FestContext *context, int64_t status, uint32_t location);
void festkit_http_set_header(FestContext *context, const char *name, uint64_t name_length,
                             const char *value, uint64_t value_length);
void festkit_http_respond(FestContext *context, const char *data, uint64_t length);
/* The same, for a body that is JSON: its type is application/json unless
 * the program set one. */
void festkit_http_respond_json(FestContext *context, const char *data, uint64_t length);
void festkit_http_respond_status(FestContext *context, int64_t status);
/* `respond with file`: `start` returns whether the caller must pause while
 * the file is read, and `finish` sends it, or 404 or 500. */
bool festkit_http_file_start(FestContext *context, const char *path, uint64_t path_length);
void festkit_http_file_finish(FestContext *context, const char *path, uint64_t path_length);

/* ---- Requests to other servers (specification.md 3.21) ---- */

/* The methods, numbered as FNB numbers them (5.6). */
#define FESTKIT_REQUEST_GET 1
#define FESTKIT_REQUEST_POST 2
#define FESTKIT_REQUEST_PUT 3
#define FESTKIT_REQUEST_PATCH 4
#define FESTKIT_REQUEST_DELETE 5
#define FESTKIT_REQUEST_HEAD 6
#define FESTKIT_REQUEST_OPTIONS 7

#define FESTKIT_REQUEST_SECONDS 30         /* how long a request waits when it isn't told */
#define FESTKIT_REQUEST_SECONDS_MOST 86400 /* the longest it can be told to */
#define FESTKIT_REQUEST_REDIRECTS 10       /* how many redirects it follows */
#define FESTKIT_REQUEST_BODY_MOST (UINT64_C(1) << 30) /* the largest reply it takes */

typedef struct FestRequest FestRequest;

/* A request is built a piece at a time, then sent. `begin` starts one. */
void festkit_request_begin(uint32_t method);
/* The next piece of the address: as it is, or, when it is a `value`,
 * percent-encoded so that it stays one piece of the address. */
void festkit_request_address(const char *data, uint64_t length, bool value);
/* The body, and whether it is JSON, which decides the content-type sent
 * when the program's headers name none. */
void festkit_request_body(const char *data, uint64_t length, bool json);
/* One header for each property: text, a number or a boolean. */
void festkit_request_headers(const FestThing *thing);
void festkit_request_timeout(int64_t seconds);
/* Sends the request and waits for its reply, which becomes the thing in
 * `reply`: `status`, `body`, `error`, and `header`, a thing with one
 * property for each header. With no reply at all the status is 0 and
 * `error` says why. When `reply` is NULL that fails the program instead,
 * with `request failed: ` before the reason. */
void festkit_request_send(FestThing **reply, uint32_t location);
/* The same from a context, which pauses between the two while the
 * runtime's pool carries the request out. */
void festkit_request_start(FestContext *context);
void festkit_request_finish(FestContext *context, FestThing **reply, uint32_t location);

#endif
