/* The http kit's reading of requests (specification.md 3.16), and the
 * request statements through phase 2, the loader and the reverse
 * transpiler. Serving itself is tested by scripts/test.sh, with real
 * connections. */
#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "festkit_http.h"
#include "fnb.h"
#include "phase2.h"
#include "reverse.h"

static FestHttpRequest request;

static long parse(const char *bytes)
{
    return festkit_http_parse(bytes, strlen(bytes), &request);
}

/* A piece of the request just read, as a string. */
static const char *piece(const char *bytes, FestHttpPiece where)
{
    static char text[4][256];
    static int turn;
    char *out = text[turn++ % 4];
    snprintf(out, 256, "%.*s", (int)where.length, bytes + where.start);
    return out;
}

static void requests(void)
{
    const char *get = "GET /users/7?sort=asc&x=1 HTTP/1.1\r\nHost: example.com\r\n"
                      "Accept:  text/html \r\n\r\n";
    CHECK(parse(get) == (long)strlen(get));
    CHECK_STR(piece(get, request.method), "GET");
    CHECK_STR(piece(get, request.path), "/users/7");
    CHECK_STR(piece(get, request.query), "sort=asc&x=1");
    CHECK_STR(piece(get, request.protocol), "HTTP/1.1");
    CHECK(request.header_count == 2 && request.body.length == 0 && request.keep_alive);
    CHECK_STR(piece(get, request.names[1]), "Accept");
    CHECK_STR(piece(get, request.values[1]), "text/html"); /* spaces around it are dropped */

    /* A body is as long as content-length says, and what follows it is
     * the next request's. */
    const char *post = "POST /n HTTP/1.1\r\nContent-Length: 5\r\n\r\nhelloGET / HTTP/1.1\r\n\r\n";
    CHECK(parse(post) == 44);
    CHECK_STR(piece(post, request.body), "hello");
    CHECK_STR(piece(post, request.query), "");

    /* Not all there yet. */
    CHECK(parse("") == 0);
    CHECK(parse("GET / HTTP/1.1\r\nHost: a\r\n") == 0);
    CHECK(parse("POST / HTTP/1.1\r\nContent-Length: 5\r\n\r\nhell") == 0);

    /* Whether the connection stays open. */
    CHECK(parse("GET / HTTP/1.1\r\nConnection: close\r\n\r\n") > 0 && !request.keep_alive);
    CHECK(parse("GET / HTTP/1.1\r\nConnection: Keep-Alive, CLOSE\r\n\r\n") > 0 &&
          !request.keep_alive);
    CHECK(parse("GET / HTTP/1.0\r\n\r\n") > 0 && !request.keep_alive);
    CHECK(parse("GET / HTTP/1.0\r\nConnection: keep-alive\r\n\r\n") > 0 && request.keep_alive);

    /* What is refused, and with which code. */
    CHECK(parse("GET /\r\n\r\n") == -400);
    CHECK(parse(" GET / HTTP/1.1\r\n\r\n") == -400);
    CHECK(parse("GET  / HTTP/1.1\r\n\r\n") == -400);
    CHECK(parse("GET users HTTP/1.1\r\n\r\n") == -400);
    CHECK(parse("GET http://a/ HTTP/1.1\r\n\r\n") == -400);
    CHECK(parse("G\tT / HTTP/1.1\r\n\r\n") == -400);
    CHECK(parse("GET /a b HTTP/1.1\r\n\r\n") == -400);
    CHECK(parse("GET / HTTP/1.1 \r\n\r\n") == -505);
    CHECK(parse("GET / HTTP/2.0\r\n\r\n") == -505);
    CHECK(parse("GET / HTTP/1.2\r\n\r\n") == -505);
    CHECK(parse("GET / FTP/1.1\r\n\r\n") == -400);
    CHECK(parse("GET / HTTP/1.1\r\nNo colon here\r\n\r\n") == -400);
    CHECK(parse("GET / HTTP/1.1\r\n: empty name\r\n\r\n") == -400);
    CHECK(parse("GET / HTTP/1.1\r\nName : space\r\n\r\n") == -400);
    CHECK(parse("GET / HTTP/1.1\r\nA: b\r\n folded\r\n\r\n") == -400);
    CHECK(parse("GET / HTTP/1.1\r\nA: b\x01\r\n\r\n") == -400);
    CHECK(parse("GET / HTTP/1.1\nHost: a\n\n") == 0); /* bare line feeds end nothing */
    CHECK(parse("POST / HTTP/1.1\r\nContent-Length: five\r\n\r\n") == -400);
    CHECK(parse("POST / HTTP/1.1\r\nContent-Length: -1\r\n\r\n") == -400);
    CHECK(parse("POST / HTTP/1.1\r\nContent-Length:\r\n\r\n") == -400);
    CHECK(parse("POST / HTTP/1.1\r\nContent-Length: 1\r\nContent-Length: 2\r\n\r\nab") == -400);
    CHECK(parse("POST / HTTP/1.1\r\nContent-Length: 2\r\ncontent-length: 2\r\n\r\nab") > 0);
    CHECK(parse("POST / HTTP/1.1\r\nContent-Length: 16777217\r\n\r\n") == -413);
    CHECK(parse("POST / HTTP/1.1\r\nContent-Length: 99999999999999999999999\r\n\r\n") == -413);
    CHECK(parse("POST / HTTP/1.1\r\nTransfer-Encoding: chunked\r\n\r\n") == -501);

    /* Too many headers, and headers that never end. */
    char *many = malloc(8192);
    char *huge = malloc(FESTKIT_HTTP_HEAD_MOST + 64);
    if (many != NULL && huge != NULL) {
        strcpy(many, "GET / HTTP/1.1\r\n");
        for (int i = 0; i < FESTKIT_HTTP_HEADERS_MOST; i++) {
            strcat(many, "a: b\r\n");
        }
        strcat(many, "\r\n");
        CHECK(parse(many) > 0 && request.header_count == FESTKIT_HTTP_HEADERS_MOST);
        many[strlen(many) - 2] = '\0';
        strcat(many, "a: b\r\n\r\n");
        CHECK(parse(many) == -431);

        memset(huge, 'a', FESTKIT_HTTP_HEAD_MOST + 63);
        memcpy(huge, "GET /", 5);
        huge[FESTKIT_HTTP_HEAD_MOST + 63] = '\0';
        CHECK(parse(huge) == -431);
        huge[FESTKIT_HTTP_HEAD_MOST - 1] = '\0';
        CHECK(parse(huge) == 0); /* one byte short of the limit: it may yet end */
    }
    free(many);
    free(huge);

    /* Whatever one changed byte makes of a request, reading it stays
     * inside the bytes it was given: the sanitizers watch this. */
    char *changed = malloc(strlen(post) + 1);
    for (size_t at = 0; changed != NULL && at < strlen(post); at++) {
        static const char values[] = {'\0', '\r', '\n', ' ', ':', '?', '9', '\x7f', '\xff'};
        for (size_t v = 0; v < sizeof values; v++) {
            memcpy(changed, post, strlen(post) + 1);
            changed[at] = values[v];
            for (size_t length = strlen(post) - 3; length <= strlen(post); length++) {
                char *exact = malloc(length); /* no byte to spare past the end */
                if (exact != NULL) {
                    memcpy(exact, changed, length);
                    long taken = festkit_http_parse(exact, length, &request);
                    CHECK(taken <= (long)length);
                    if (taken > 0) {
                        CHECK(request.body.start + request.body.length <= (size_t)taken);
                        CHECK(request.path.start + request.path.length <= (size_t)taken);
                    }
                    free(exact);
                }
            }
        }
    }
    free(changed);

    /* Every cut of a good request is either unfinished or the whole of it. */
    for (size_t cut = 0; cut < strlen(post); cut++) {
        long taken = festkit_http_parse(post, cut, &request);
        CHECK(taken == 0 || (taken == 44 && cut >= 44));
    }
}

static const char *parameter(const char *query, const char *name)
{
    static char text[128];
    FestText value = {NULL, 0, 0};
    festkit_http_parameter(query, strlen(query), name, strlen(name), &value);
    snprintf(text, sizeof text, "%.*s", (int)value.length, value.data ? value.data : "");
    festrt_text_free(&value);
    return text;
}

static void parameters(void)
{
    CHECK_STR(parameter("id=7&sort=asc", "id"), "7");
    CHECK_STR(parameter("id=7&sort=asc", "sort"), "asc");
    CHECK_STR(parameter("id=7&sort=asc", "missing"), "");
    CHECK_STR(parameter("", "id"), "");
    CHECK_STR(parameter("id", "id"), "");
    CHECK_STR(parameter("id=", "id"), "");
    CHECK_STR(parameter("id=1&id=2", "id"), "1"); /* the first one */
    CHECK_STR(parameter("name=Ann+B%21&x=%41%62", "name"), "Ann B!");
    CHECK_STR(parameter("name=Ann+B%21&x=%41%62", "x"), "Ab");
    CHECK_STR(parameter("my%20key=v", "my key"), "v");
    CHECK_STR(parameter("a=100%", "a"), "100%");   /* a stray percent stays */
    CHECK_STR(parameter("a=%4", "a"), "%4");
    CHECK_STR(parameter("a=%zz", "a"), "%zz");
    CHECK_STR(parameter("a=b=c", "a"), "b=c");
    CHECK_STR(parameter("&&a=1&&", "a"), "1");
    CHECK_STR(parameter("ID=7", "id"), ""); /* names keep their case */
}

/* ---- The statements ---- */

static Diagnostics diagnostics;
static uint8_t *fnb;
static size_t fnb_length;

static const char *reversed(const char *source)
{
    static char text[4096];
    char *festl = NULL;
    size_t festl_length = 0;
    FnbProgram program;
    diagnostics_free(&diagnostics);
    diagnostics_init(&diagnostics);
    free(fnb);
    fnb = NULL;
    if (!transpile_phase2("app.festl", source, strlen(source), NULL, 0, &fnb, &fnb_length,
                          &diagnostics) ||
        !fnb_load("app.fnb", fnb, fnb_length, &program, &diagnostics) ||
        !reverse_transpile("app.fnb", &program, &festl, &festl_length, &diagnostics)) {
        snprintf(text, sizeof text, "failed: %s",
                 diagnostics.count > 0 ? diagnostics.items[0] : "?");
        return text;
    }
    snprintf(text, sizeof text, "%.*s", (int)festl_length, festl);
    /* What was written back compiles to the same bytes. */
    uint8_t *again = NULL;
    size_t again_length = 0;
    CHECK(transpile_phase2("app.festl", festl, festl_length, NULL, 0, &again, &again_length,
                           &diagnostics));
    CHECK(again != NULL && again_length == fnb_length && memcmp(again, fnb, fnb_length) == 0);
    free(again);
    free(festl);
    return text;
}

static void statements(void)
{
    const char *program = "assign memory 1 as text\n"
                          "assign memory 2 as an integer\n"
                          "open port 8080\n"
                          "open port get memory 2 as an integer\n"
                          "open port get PORT from env\n"
                          "on request start\n"
                          "    assign memory 3 as an integer\n"
                          "    set memory 3 from the id parameter\n"
                          "    if the method equals 'POST' and 'x' does not equal the x-key header then start\n"
                          "        set the http code to 201\n"
                          "        set the http code to get memory 3 as an integer\n"
                          "        set the content-type header to text/html\n"
                          "        set the x-echo header to the query\n"
                          "        set the x-slot header to get memory 1 as text\n"
                          "        respond with block quote\n"
                          "        id {get memory 3 as an integer}\n"
                          "        end quote\n"
                          "    end\n"
                          "    else if the path equals '/a' then respond with the body\n"
                          "    else if the path equals '/b' then respond with get memory 3 as an integer\n"
                          "    else if the path equals '/c' then respond with 'status 200'\n"
                          "    else if the path equals '/d' then respond with file /site/index.html\n"
                          "    else if the path equals '/e' then respond with status get memory 3 as an integer\n"
                          "    else if the protocol equals the address then respond with the port\n"
                          "    else respond with status 404\n"
                          "    free memory 3\n"
                          "end\n";
    CHECK_STR(reversed(program), program);

    /* Routes: the path is always written in quotes. */
    const char *routed = "open port 8080\n"
                         "on route '/users/:id' start\n"
                         "    respond with the id parameter\n"
                         "end\n"
                         "on request start\n"
                         "    if the path equals '/' then respond with home\n"
                         "    else use route\n"
                         "end\n"
                         "on route '/it''s/a b/' start\n"
                         "    respond with status 204\n"
                         "end\n"
                         "on route '/' start\n"
                         "    respond with root\n"
                         "end\n";
    CHECK_STR(reversed(routed), routed);
    CHECK_STR(reversed("open port 80\non route '/a/:x' start\n    respond with a\nend\n"
                       "on route '/a/:y/' start\n    respond with b\nend\n"
                       "on request start\n    use route\nend\n"),
              "failed: app.festl, line 5: this route has the same shape as the one on line 2.");
    CHECK_STR(reversed("open port 80\non route /a start\n    respond with a\nend\n"
                       "on request start\n    use route\nend\n"),
              "failed: app.festl, line 2: \"on route\" needs a path in single quotes, then "
              "\"start\".");

    /* Text that would read as something else is put in quotes. */
    CHECK_STR(reversed("print 'the path'\nprint 'the end'\nprint 'status 5'\n"),
              "print 'the path'\nprint 'the end'\nprint 'status 5'\n");
    /* `the` with words that name no property is plain text to .festl. */
    CHECK_STR(reversed("print the weather today\n"), "print 'the weather today'\n");

    CHECK_STR(reversed("open port 0\n"),
              "failed: app.festl, line 1: a port is a number from 1 to 65535.");
    CHECK_STR(reversed("open port 65536\n"),
              "failed: app.festl, line 1: a port is a number from 1 to 65535.");
    /* A port that serves HTTPS: each path written out, in a text slot or
     * from the environment. A path with a space is written back in quotes. */
#define ANSWER "on request start\n    respond with ok\nend\n"
#define SECURE                                                                           \
    "a port that serves HTTPS reads \"open port 443 with certificate cert.pem and key "   \
    "key.pem\"."
    const char *secure =
        "assign memory 1 as text\nassign memory 2 as an integer\n"
        "open port 443 with certificate /etc/festina/cert.pem and key /etc/festina/key.pem\n"
        "open port get memory 2 as an integer with certificate get memory 1 as text and key "
        "get KEY from env\n"
        "open port get PORT from env with certificate 'my cert.pem' and key 'a and key b.pem'\n"
        "open port 8443 with certificate get CERT from env and key get memory 1 as text\n"
        ANSWER;
    CHECK_STR(reversed(secure), secure);
    CHECK_STR(reversed("open port 443 with certificate 'cert.pem' and key   key.pem\n" ANSWER),
              "open port 443 with certificate cert.pem and key key.pem\n" ANSWER);
    CHECK_STR(reversed("OPEN PORT 443 WITH CERTIFICATE a AND KEY b\n" ANSWER),
              "open port 443 with certificate a and key b\n" ANSWER);
    static const char *const shapeless[] = {
        "open port 80 with certificate a\n",
        "open port 80 with certificate a and key\n",
        "open port 80 with certificate and key b\n",
        "open port 80 with certificate a and b\n",
        "open port 80 with certificate a key b\n",
    };
    for (size_t i = 0; i < sizeof shapeless / sizeof shapeless[0]; i++) {
        CHECK_STR(reversed(shapeless[i]), "failed: app.festl, line 1: " SECURE);
    }
    CHECK_STR(reversed("open port with certificate a and key b\n"),
              "failed: app.festl, line 1: \"open port\" needs a whole number.");
    CHECK_STR(reversed("open port 0 with certificate a and key b\n"),
              "failed: app.festl, line 1: a port is a number from 1 to 65535.");
    CHECK_STR(reversed("open port 80 with a certificate\n"),
              "failed: app.festl, line 1: \"open port\" needs a whole number.");
    CHECK_STR(reversed("assign memory 2 as an integer\nopen port 80 with certificate get "
                       "memory 2 as an integer and key b\n"),
              "failed: app.festl, line 2: a path is text, but memory 2 is an integer.");
    CHECK_STR(reversed("assign memory 2 as an integer\nopen port 80 with certificate a and key "
                       "get memory 2 as an integer\n"),
              "failed: app.festl, line 2: a path is text, but memory 2 is an integer.");
    CHECK_STR(reversed("open port 80 with certificate a and key get memory 9 as text\n"),
              "failed: app.festl, line 1: memory 9 isn't assigned.");
    CHECK_STR(reversed("open port 80 with certificate the path and key b\n"),
              "failed: app.festl, line 1: a certificate's path and its key's are written out, "
              "read from a text slot, or read from the environment.");
    CHECK_STR(reversed("open port 80 with certificate a and key get random uuid\n"),
              "failed: app.festl, line 1: a certificate's path and its key's are written out, "
              "read from a text slot, or read from the environment.");
    /* It needs a request block like any port. */
    CHECK_STR(reversed("open port 80 with certificate a and key b\n"),
              "failed: app.festl, line 1: a program that opens a port needs an \"on request\" "
              "block to answer what arrives.");
#undef ANSWER
#undef SECURE
    CHECK_STR(reversed("open port 80\non request start\n    respond with status 99\nend\n"),
              "failed: app.festl, line 3: an http code is a number from 100 to 599.");
    CHECK_STR(reversed("assign memory 1 as a file\nopen port 80\non request start\n"
                       "    respond with get memory 1 as a file\nend\n"),
              "failed: app.festl, line 4: memory 1 is a file slot. To send a file, use "
              "\"respond with file\" and its path.");
}

/* ---- The loader ---- */

static FnbWriter writer;

static void emit(unsigned opcode, unsigned flags, size_t count, const uint64_t *operands)
{
    fnb_emit(&writer, (uint16_t)opcode, (uint16_t)flags, operands, count);
}

#define EMIT(opcode, flags, ...)                                                         \
    emit(opcode, flags, sizeof((uint64_t[]){__VA_ARGS__}) / sizeof(uint64_t),            \
         (uint64_t[]){__VA_ARGS__})
#define EMIT0(opcode) emit(opcode, 0, 0, NULL)

/* A program that opens a port and answers; `emit` calls made before
 * `loaded` go inside its ON_REQUEST. */
static void begin(void)
{
    fnb_writer_free(&writer);
    fnb_writer_init(&writer);
    EMIT(OP_MEMORY_ASSIGN + FNB_TEXT, 0, 1);
    EMIT(OP_OPEN_PORT, FNB_VALUE_CONSTANT, 8080);
    EMIT0(OP_ON_REQUEST);
}

static const char *loaded(bool responds)
{
    static char text[256];
    if (responds) {
        EMIT(OP_RESPOND_STATUS, FNB_VALUE_CONSTANT, 204);
    }
    EMIT0(OP_END);
    diagnostics_free(&diagnostics);
    diagnostics_init(&diagnostics);
    free(fnb);
    fnb = NULL;
    fnb_use_slot(&writer, 2);
    CHECK(fnb_finish(&writer, &fnb, &fnb_length));
    FnbProgram program;
    bool ok = fnb != NULL && fnb_load("app.fnb", fnb, fnb_length, &program, &diagnostics);
    CHECK(ok == (diagnostics.count == 0));
    snprintf(text, sizeof text, "%s", diagnostics.count > 0 ? diagnostics.items[0] : "");
    return text;
}

static void loader(void)
{
    const char *damaged = "app.fnb, instruction 3: the instruction is damaged.";
    uint64_t name = 0, bad_name = 0;

    begin();
    name = fnb_text(&writer, "x-key", 5);
    EMIT(OP_PRINT_TEXT, FNB_SOURCE_PATH << FNB_VALUE_SOURCE_SHIFT, 0);
    EMIT(OP_MEMORY_ASSIGN + FNB_TEXT, 0, 2); /* the request's own slot */
    EMIT(OP_MEMORY_SET_TEXT, FNB_SOURCE_HEADER << FNB_VALUE_SOURCE_SHIFT, 2, name);
    EMIT(OP_SET_HEADER, FNB_VALUE_CONSTANT, name, name);
    EMIT(OP_SET_HEADER, 0, name, 1);
    EMIT(OP_SET_STATUS, FNB_SOURCE_PARAMETER << FNB_VALUE_SOURCE_SHIFT, name);
    EMIT(OP_MEMORY_FREE, 0, 2);
    CHECK_STR(loaded(true), "");

    /* A property that has no name takes no operand, and one that has a
     * name needs a plain word for it. */
    begin();
    name = fnb_text(&writer, "x-key", 5);
    EMIT(OP_PRINT_TEXT, FNB_SOURCE_PATH << FNB_VALUE_SOURCE_SHIFT, name);
    CHECK_STR(loaded(true), damaged);
    begin();
    bad_name = fnb_text(&writer, "x key\r\n", 7);
    EMIT(OP_PRINT_TEXT, FNB_SOURCE_HEADER << FNB_VALUE_SOURCE_SHIFT, bad_name);
    CHECK_STR(loaded(true), damaged);
    begin();
    EMIT(OP_PRINT_TEXT, 15 << FNB_VALUE_SOURCE_SHIFT, 0); /* no such source */
    CHECK_STR(loaded(true), damaged);
    begin();
    bad_name = fnb_text(&writer, "x:y", 3);
    EMIT(OP_SET_HEADER, FNB_VALUE_CONSTANT, bad_name, bad_name);
    CHECK_STR(loaded(true), damaged);
    begin();
    EMIT(OP_PRINT_INTEGER, FNB_SOURCE_PATH << FNB_VALUE_SOURCE_SHIFT, 0);
    CHECK_STR(loaded(true), damaged); /* PRINT_INTEGER takes no source */

    /* Numbers out of range, and slots of the wrong type. */
    begin();
    EMIT(OP_SET_STATUS, FNB_VALUE_CONSTANT, 600);
    CHECK_STR(loaded(true), "app.fnb, instruction 3: its constant is damaged.");
    begin();
    EMIT(OP_OPEN_PORT, FNB_VALUE_CONSTANT, 0);
    CHECK_STR(loaded(true), "app.fnb, instruction 3: its constant is damaged.");
    begin();
    EMIT(OP_SET_STATUS, 0, 1);
    CHECK_STR(loaded(true),
              "app.fnb, instruction 3: memory 1 is text, but SET_STATUS needs an integer.");
    begin();
    EMIT(OP_RESPOND_INTEGER, 0, 1);
    CHECK_STR(loaded(false),
              "app.fnb, instruction 3: memory 1 is text, but RESPOND_INTEGER needs an integer.");
    begin();
    EMIT(OP_RESPOND_FILE, 0, (uint64_t)900 << 32);
    CHECK_STR(loaded(false), "app.fnb, instruction 3: its text lies outside the file.");

    /* The rules of responding. */
    begin();
    CHECK_STR(loaded(false), "app.fnb, instruction 3: a request must get one response on every "
                             "path.");
    begin();
    EMIT(OP_RESPOND_TEXT, 0, 1);
    CHECK_STR(loaded(true), "app.fnb, instruction 4: a request must get one response on every "
                            "path.");
    begin();
    EMIT(OP_RESPOND_TEXT, 0, 1);
    EMIT(OP_SET_STATUS, FNB_VALUE_CONSTANT, 200);
    CHECK_STR(loaded(false), "app.fnb, instruction 4: SET_STATUS comes after the response.");
    begin();
    EMIT0(OP_NONBLOCKING);
    EMIT(OP_RESPOND_TEXT, 0, 1);
    EMIT0(OP_END);
    CHECK_STR(loaded(true), "app.fnb, instruction 4: RESPOND_TEXT belongs inside ON_REQUEST, "
                            "and not in a block inside it.");
    begin();
    EMIT0(OP_ON_REQUEST);
    EMIT(OP_RESPOND_TEXT, 0, 1);
    EMIT0(OP_END);
    CHECK_STR(loaded(true), "app.fnb, instruction 3: a program has one ON_REQUEST, outside "
                            "every block.");

    /* Routes: a path that follows the rules, and a shape no other has. */
    static const struct {
        const char *path, *message;
    } paths[] = {
        {"/users/:id", ""},
        {"/", ""},
        {"users", "app.fnb, instruction 4: its path is no route's path."},
        {"/a//b", "app.fnb, instruction 4: its path is no route's path."},
        {"/:", "app.fnb, instruction 4: its path is no route's path."},
        {"/:1", "app.fnb, instruction 4: its path is no route's path."},
        {"/:a/:a", "app.fnb, instruction 4: its path is no route's path."},
        {"/a\nb", "app.fnb, instruction 4: its path is no route's path."},
        {"/first/:other/",
         "app.fnb, instruction 4: this route has the same shape as the one at instruction 1."},
    };
    for (size_t i = 0; i < sizeof paths / sizeof paths[0]; i++) {
        fnb_writer_free(&writer);
        fnb_writer_init(&writer);
        EMIT(OP_OPEN_PORT, FNB_VALUE_CONSTANT, 8080);
        EMIT(OP_ON_ROUTE, 0, fnb_text(&writer, "/first/:one", 11));
        EMIT(OP_RESPOND_STATUS, FNB_VALUE_CONSTANT, 204);
        EMIT0(OP_END);
        EMIT(OP_ON_ROUTE, 0, fnb_text(&writer, paths[i].path, strlen(paths[i].path)));
        EMIT(OP_RESPOND_STATUS, FNB_VALUE_CONSTANT, 204);
        EMIT0(OP_END);
        EMIT0(OP_ON_REQUEST);
        EMIT0(OP_USE_ROUTE);
        CHECK_STR(loaded(false), paths[i].message);
    }
    begin();
    EMIT0(OP_USE_ROUTE);
    CHECK_STR(loaded(false), "app.fnb, instruction 3: USE_ROUTE in a program with no ON_ROUTE.");
    fnb_writer_free(&writer);
    fnb_writer_init(&writer);
    EMIT(OP_OPEN_PORT, FNB_VALUE_CONSTANT, 8080);
    EMIT(OP_ON_ROUTE, 0, fnb_text(&writer, "/a", 2));
    EMIT0(OP_USE_ROUTE);
    EMIT(OP_RESPOND_STATUS, FNB_VALUE_CONSTANT, 204);
    EMIT0(OP_END);
    EMIT0(OP_ON_REQUEST);
    CHECK_STR(loaded(true), "app.fnb, instruction 2: USE_ROUTE belongs inside ON_REQUEST, and "
                            "not in a block inside it.");
    fnb_writer_free(&writer);
    fnb_writer_init(&writer);
    EMIT(OP_OPEN_PORT, FNB_VALUE_CONSTANT, 8080);
    EMIT(OP_ON_ROUTE, 0, fnb_text(&writer, "/a", 2));
    EMIT(OP_RESPOND_STATUS, FNB_VALUE_CONSTANT, 204);
    EMIT0(OP_END);
    EMIT0(OP_ON_REQUEST);
    CHECK_STR(loaded(true), "app.fnb, instruction 1: ON_ROUTE in a program with no USE_ROUTE.");

    /* Outside ON_REQUEST. */
    fnb_writer_free(&writer);
    fnb_writer_init(&writer);
    EMIT(OP_PRINT_TEXT, FNB_SOURCE_PATH << FNB_VALUE_SOURCE_SHIFT, 0);
    EMIT0(OP_ON_REQUEST);
    CHECK_STR(loaded(true), "app.fnb, instruction 0: PRINT_TEXT belongs inside ON_REQUEST, and "
                            "not in a block inside it.");
    fnb_writer_free(&writer);
    fnb_writer_init(&writer);
    EMIT(OP_OPEN_PORT, FNB_VALUE_CONSTANT, 80);
    diagnostics_free(&diagnostics);
    diagnostics_init(&diagnostics);
    free(fnb);
    fnb = NULL;
    CHECK(fnb_finish(&writer, &fnb, &fnb_length));
    FnbProgram unanswered;
    CHECK(!fnb_load("app.fnb", fnb, fnb_length, &unanswered, &diagnostics));
    CHECK_STR(diagnostics.count > 0 ? diagnostics.items[0] : "",
              "app.fnb, instruction 0: OPEN_PORT in a program with no ON_REQUEST.");
}

void test_http(void)
{
    requests();
    parameters();
    statements();
    loader();
    diagnostics_free(&diagnostics);
    free(fnb);
    fnb = NULL;
    fnb_writer_free(&writer);
}
