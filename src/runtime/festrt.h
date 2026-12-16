/* libfestrt, the Festina runtime library: what compiled programs call for
 * text, printing, conversions, input and failures (specification.md 6). */
#ifndef FESTRT_H
#define FESTRT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* A text slot: a buffer libfestrt grows as needed. No terminator. */
typedef struct {
    char *data;
    uint64_t length;   /* in bytes */
    uint64_t capacity; /* in bytes */
} FestText;

/* A group: values of one type, in order (specification.md 3.19). Compiled
 * code keeps this layout in its slots. */
typedef struct FestGroup {
    void *items;       /* FestText for text; 8 bytes each for integers and decimals; 1 for
                          booleans; a FestThing pointer for things; a FestGroup pointer,
                          the group's own, for groups */
    uint64_t count;
    uint64_t capacity; /* in items */
    uint32_t item;     /* the type code of what it holds: 1 text, 2 integer, 3 decimal,
                          4 boolean, 6 thing, 7 group; 0 while a group read from JSON
                          is empty and so holds no type yet */
    uint32_t reserved;
} FestGroup;

struct FestThing;
struct FestGroup;

/* One property of a thing: a name and a value that carries its own type
 * (specification.md 3.19). */
typedef struct {
    char *name;
    uint32_t length;
    uint32_t type; /* 1 text, 2 integer, 3 decimal, 4 boolean, 6 thing, 7 group */
    union {
        FestText text;
        int64_t integer;
        double decimal;
        bool boolean;
        struct FestThing *thing; /* counted: this property is one of its holders */
        struct FestGroup *group; /* the property's own */
    } value;
} FestProperty;

/* A thing: properties in the order they were first set. A slot holds a
 * pointer to one, and nothing when it has none. Things are counted, so
 * one that a group and a slot both hold lives until both let go. */
typedef struct FestThing {
    uint64_t references;
    FestProperty *properties;
    uint64_t count;
    uint64_t capacity;
} FestThing;

/* How deep things and groups may sit inside one another. Past this, the
 * runtime stops the program instead of running out of stack. */
#define FESTRT_NESTING_MOST 1000

/* ---- Setup ---- */

/* Names the program for failure messages. With `lines` true a location is
 * a source line; otherwise it is an instruction number. */
/* Runs a compiled program: names it for failure messages, runs it, and
 * writes out what it printed. Returns the program's exit code, 0; a
 * failure never comes back, since it exits with 1. */
int32_t festrt_run(void (*program)(void), const char *file, bool lines);

void festrt_set_source(const char *file, bool lines);

/* ---- Failures: each prints "file, line N: message" to standard error,
 * flushes standard output and exits with code 1 (specification.md 7). ---- */

void festrt_fail_overflow(uint32_t location);
void festrt_fail_divide(uint32_t location);

/* ---- Text ---- */

void festrt_text_set(FestText *text, const char *data, uint64_t length);
void festrt_text_copy(FestText *text, const FestText *source);
void festrt_text_free(FestText *text);
/* Zeroes the buffer before releasing it (specification.md 6.4). */
void festrt_text_clear(FestText *text);
/* Gives `text` the buffer of `source`, which is left empty. */
void festrt_text_move(FestText *text, FestText *source);

void festrt_append_text(FestText *text, const char *data, uint64_t length);
void festrt_append_integer(FestText *text, int64_t value);
void festrt_append_decimal(FestText *text, double value);
void festrt_append_boolean(FestText *text, bool value);

/* ---- Printing: each ends with a line break (specification.md 3.7). ---- */

/* ---- Input and the environment (specification.md 3.14 and 3.17) ---- */

/* Whether standard input has more to read. */
bool festrt_input_remains(void);

/* Reads an environment variable into `text`, finding its name without
 * regard to case; a missing one reads as empty text. Stops the program
 * when two variables differ only in case. */
void festrt_env_get(FestText *text, const char *name, uint64_t length, uint32_t location);
bool festrt_env_has(const char *name, uint64_t length);

/* ---- Files (specification.md 3.8) ---- */

/* What a handle is used for, from its assign's flags (5.6). */
#define FESTRT_FILE_READ 1u
#define FESTRT_FILE_WRITE 2u
#define FESTRT_FILE_APPEND 4u

/* A file slot: a path, and the open file once it has been used. All zero
 * is a slot with no path. The compiler lays out the same record
 * (src/compiler/codegen.c), so the two must change together. */
typedef struct FestFile {
    char *path; /* as the program gave it; not zero-terminated */
    uint64_t path_length;
    int32_t descriptor; /* valid while `state` says the file is open */
    uint32_t state;     /* the FESTRT_FILE_ uses, and whether it is open */
    char *buffer;       /* writes gathered for the file, FESTRT_FILE_BUFFER bytes */
    uint64_t buffered;  /* how many of them are waiting */
    struct FestFile *next, *previous; /* the other open files */
} FestFile;

/* How much a handle gathers before handing it to the operating system. */
#define FESTRT_FILE_BUFFER 65536

void festrt_file_assign(FestFile *file, uint32_t uses);
/* Points the handle at a path, closing the file it had open. */
void festrt_file_set_path(FestFile *file, const char *path, uint64_t length);
void festrt_file_copy(FestFile *file, const FestFile *source);
void festrt_file_free(FestFile *file);
void festrt_file_clear(FestFile *file);

/* Reads from the handle's position to the end, into `text`. */
void festrt_file_read(FestFile *file, FestText *text, uint32_t location);
/* Writes at the handle's position, or at the end when `append` is set. */
void festrt_file_write(FestFile *file, const char *data, uint64_t length, bool append,
                       uint32_t location);
/* The same, on a path, opening and closing the file. */
void festrt_path_read(const char *path, uint64_t path_length, FestText *text,
                      uint32_t location);
void festrt_path_write(const char *path, uint64_t path_length, const char *data,
                       uint64_t length, bool append, uint32_t location);

/* Turns a path as written into one for this system: `\` becomes `/`, and
 * `~/` the home folder `home`. Returns a new zero-terminated string the
 * caller frees, or NULL with the reason in `*problem`. */
char *festrt_resolve_path(const char *path, uint64_t length, const char *home,
                          const char **problem);

/* Compares two texts byte by byte, which is Unicode order for UTF-8
 * (specification.md 3.10): negative, zero or positive as the first comes
 * before, equals or comes after the second. */
int32_t festrt_text_compare(const char *a, uint64_t a_length, const char *b, uint64_t b_length);

/* ---- Groups ---- */

/* Makes `group` an empty group of items with type code `item`. */
void festrt_group_assign(FestGroup *group, uint32_t item);
/* Adds one item at the end: a copy of the text, or the 8 bytes of an
 * integer or a decimal, or 0 or 1 for a boolean. */
void festrt_group_add_text(FestGroup *group, const char *data, uint64_t length);
void festrt_group_add_bits(FestGroup *group, uint64_t bits);
/* Adds a thing at the end. The group holds it from then on, and so does
 * whoever held it before: both see the same thing. */
void festrt_group_add_thing(FestGroup *group, FestThing *thing);
/* `index … of`: makes the slot hold the group's thing at `place`, counting
 * from 1, or a new thing with no properties when there is no such place. */
void festrt_group_index(const FestGroup *group, int64_t place, FestThing **slot);
/* `extract`: takes the thing at `place` out of the group and into the
 * slot; the items after it move up. Fails when there is no such place. */
void festrt_group_extract(FestGroup *group, int64_t place, FestThing **slot, uint32_t location);
/* Where the thing is in the group, counting from 1; 0 when it isn't. */
int64_t festrt_group_position(const FestGroup *group, const FestThing *thing);
int64_t festrt_group_count(const FestGroup *group);
/* Takes out the item at `place`, counting from 1; the items after it move
 * up. Fails when the group has no such place. */
void festrt_group_remove(FestGroup *group, int64_t place, uint32_t location);
/* A loop's next step: `*index` is how many items the loop has had, and
 * `item` is storage for one value with type code `held`. When the group
 * holds that type and has another item, copies it into `item`, counts it
 * and returns true. */
bool festrt_group_next(const FestGroup *group, int64_t *index, void *item, uint32_t held);
void festrt_group_free(FestGroup *group);
/* Zeroes what the group held, then frees it. */
void festrt_group_clear(FestGroup *group);

/* ---- Things ---- */

/* Gives the slot a new thing with no properties. */
void festrt_thing_assign(FestThing **slot);
/* Lets go of the slot's thing; `clear` zeroes its values first when no
 * other holder is left. */
void festrt_thing_free(FestThing **slot);
void festrt_thing_clear(FestThing **slot);
/* Sets a property, replacing one of the same name; names ignore case.
 * `bits` is an integer, the 8 bytes of a decimal, or 0 or 1. */
void festrt_thing_set_text(FestThing *thing, const char *name, uint64_t name_length,
                           const char *data, uint64_t length, uint32_t location);
void festrt_thing_set_bits(FestThing *thing, const char *name, uint64_t name_length,
                           uint32_t type, uint64_t bits, uint32_t location);
/* A name may be a path, outermost first with dots between, as in
 * `address.city`: each name but the last is a property that holds a thing.
 * One that is missing makes the whole read missing; one that holds
 * anything else stops the program.
 *
 * Sets a property to a thing, which the property then holds along with
 * whoever held it before, or to a copy of a group. Fails when the thing
 * would come to hold itself. */
void festrt_thing_set_thing(FestThing *thing, const char *name, uint64_t name_length,
                            FestThing *value, uint32_t location);
void festrt_thing_set_group(FestThing *thing, const char *name, uint64_t name_length,
                            const FestGroup *value, uint32_t location);
/* Makes the slot hold the thing a property holds; a missing property
 * gives a new thing with no properties. Fails for any other type. */
void festrt_thing_get_thing(const FestThing *thing, const char *name, uint64_t name_length,
                            FestThing **slot, uint32_t location);
/* Fills the group, which keeps its item type, with a copy of the group a
 * property holds; a missing property leaves it empty. Fails when the
 * property is no group, or holds another type of item. */
void festrt_thing_get_group(const FestThing *thing, const char *name, uint64_t name_length,
                            FestGroup *group, uint32_t location);
/* Adds a property under exactly this spelling, as reading JSON does: one
 * spelled the same is replaced, and one that differs only in case stays
 * beside it. Returns the property, its value zeroed and its type 0, for
 * the caller to fill. */
FestProperty *festrt_thing_add(FestThing *thing, const char *name, uint64_t name_length);
/* Empties `into`, which keeps its item type when it has one, and fills it
 * with a copy of `from`: text copied, things shared, groups copied. */
void festrt_group_copy(FestGroup *into, const FestGroup *from, uint32_t location);
/* Adds a group at the end of a group of groups, which then owns it; the
 * caller's pointer came from malloc. */
void festrt_group_add_group(FestGroup *group, FestGroup *item);
/* Stops the program: `what` is nested too deeply. */
_Noreturn void festrt_fail_nesting(uint32_t location);

/* Reads a property as a type. One of that type is given as it is, and an
 * integer and a decimal convert as numbers do; any other goes through
 * its text, and fails as text would. A missing property is empty text. */
void festrt_thing_get_text(const FestThing *thing, const char *name, uint64_t name_length,
                           FestText *into, uint32_t location);
int64_t festrt_thing_get_integer(const FestThing *thing, const char *name,
                                 uint64_t name_length, uint32_t location);
double festrt_thing_get_decimal(const FestThing *thing, const char *name, uint64_t name_length,
                                uint32_t location);
bool festrt_thing_get_boolean(const FestThing *thing, const char *name, uint64_t name_length,
                              uint32_t location);
/* Compares a property with a number: -1 when the property is less, 0 when
 * they are equal, 1 when it is greater, and 2 when one of them is not a
 * number that has an order. `bits` is an integer, or a decimal's 8 bytes
 * when `decimal` is set. Two integers compare exactly, and anything else
 * as decimals; text is read as the number it spells, and fails as a
 * conversion would when it spells none. */
int32_t festrt_thing_compare_number(const FestThing *thing, const char *name,
                                    uint64_t name_length, uint64_t bits, bool decimal,
                                    uint32_t location);
bool festrt_thing_has(const FestThing *thing, const char *name, uint64_t name_length,
                      uint32_t location);
bool festrt_thing_empty(const FestThing *thing);

void festrt_print_text(const char *data, uint64_t length);
void festrt_print_integer(int64_t value);
void festrt_print_decimal(double value);
void festrt_print_boolean(bool value);

/* ---- Conversions (specification.md 3.4); the text forms fail while
 * running when the text doesn't fit. ---- */

int64_t festrt_text_to_integer(const char *data, uint64_t length, uint32_t location);
double festrt_text_to_decimal(const char *data, uint64_t length, uint32_t location);
bool festrt_text_to_boolean(const char *data, uint64_t length, uint32_t location);
int64_t festrt_decimal_to_integer(double value, uint32_t location);

/* ---- Input: one line from standard input, without its line break
 * (specification.md 3.14). ---- */

void festrt_read_input_text(FestText *text, uint32_t location);
int64_t festrt_read_input_integer(uint32_t location);
double festrt_read_input_decimal(uint32_t location);
bool festrt_read_input_boolean(uint32_t location);

/* ---- The pieces above are built from; they report instead of failing. ---- */

/* Writes a decimal's printed form into `buffer`, which holds at least 32
 * bytes, and returns its length. No terminator is written. */
size_t festrt_format_decimal(double value, char *buffer);
bool festrt_parse_integer(const char *data, size_t length, int64_t *value);
bool festrt_parse_decimal(const char *data, size_t length, double *value);
bool festrt_parse_boolean(const char *data, size_t length, bool *value);

/* ---- Contexts: the main program and each run of a non-blocking block
 * (specification.md 3.15 and 6.6). Compiled code is a coroutine per
 * context; these keep the queue of contexts that are ready to go on. Each
 * function that returns a bool says whether the caller must pause: it has
 * been noted as waiting, and is resumed when what it waits for is so. ---- */

typedef struct FestContext FestContext;

/* The memory a coroutine keeps its slots in while it is paused. */
void *festrt_frame_alloc(uint64_t size);
void festrt_frame_free(void *frame);

/* Starts a context: a run of block `block`, started by `parent` (NULL for
 * the main program), whose coroutine is `handle`. */
FestContext *festrt_context_start(FestContext *parent, void *handle, uint64_t block);
/* Ends it, after it has waited for everything it started. */
void festrt_context_end(FestContext *context);

/* Before a context starts a block: when FESTRT_RUNS_MOST contexts are
 * going already, it waits for one to end, unless nothing else can go on. */
#define FESTRT_RUNS_MOST 1024
bool festrt_start_wait(FestContext *context);

/* `wait for`: until no run of `block` that this context started is left. */
bool festrt_wait(FestContext *context, uint64_t block);
/* Where a context ends: until nothing it started is left. */
bool festrt_wait_all(FestContext *context);

/* `lock` and `unlock`: each slot is named by where it is kept. */
bool festrt_lock(FestContext *context, void **slots, uint64_t count);
void festrt_unlock(FestContext *context, void **slots, uint64_t count);

/* Reading and writing a file by its path without holding up the other
 * contexts: `start` hands the work to a pool of threads and the caller
 * pauses; once resumed it calls `finish`, which stops the program if the
 * work failed. */
void festrt_path_read_start(FestContext *context, const char *path, uint64_t path_length,
                            uint32_t location);
void festrt_path_read_finish(FestContext *context, FestText *text, const char *path,
                             uint64_t path_length, uint32_t location);
void festrt_path_write_start(FestContext *context, const char *path, uint64_t path_length,
                             const char *data, uint64_t length, bool append,
                             uint32_t location);
void festrt_path_write_finish(FestContext *context, const char *path, uint64_t path_length,
                              uint32_t location);
/* A kit's work that waits, as a request to another server does, without
 * holding up the other contexts: `start` hands `work(data)` to the pool
 * and the caller pauses; once resumed it calls `finish`. The work runs on
 * another thread, so it touches nothing but what `data` holds, and never
 * fails the program: what went wrong goes into `data` for the caller. */
void festrt_work_start(FestContext *context, void (*work)(void *data), void *data);
void festrt_work_finish(FestContext *context);

/* ---- What kits build on (specification.md 3.27). libfestrt calls into a
 * kit only through the functions a kit hands it here, so a program that
 * uses no kit links none. ---- */

/* Stops the program in the usual way, with "file, line N: message". */
/* A run-time failure (specification.md 3.22 and 7). Outside an attempt it
 * stops the program with the message. Inside one it is kept for the
 * attempt and RETURNS, so whoever calls it must return at once, leaving
 * what it was given in a state that can be used or freed. */
void festrt_fail(uint32_t location, const char *message);
/* A failure no attempt catches, such as running out of memory. */
_Noreturn void festrt_fatal(uint32_t location, const char *message);

/* ---- Encryption (specification.md 3.27) ---- */

/* How far a server's certificate is checked. */
#define FESTRT_TLS_UNCHECKED 0 /* not at all: the connection is encrypted and no more */
#define FESTRT_TLS_AUTHORITY 1 /* signed by a trusted authority, and in date */
#define FESTRT_TLS_HOST 2      /* that, and made out to the host connected to */

/* What the tls kit does for the other kits, which reach it through this
 * table so that a program can be built without it. */
typedef struct {
    /* Encrypts the connection `descriptor` as its client and checks the
     * server's certificate as `check` says, against the authorities in the
     * file `roots`, or the system's when that is NULL. Gives the
     * connection, or NULL with why in `*problem`, a sentence without its
     * full stop that stays readable until the next call. */
    void *(*begin)(int descriptor, const char *host, const char *roots, int check,
                   const char **problem);
    /* Reads up to `size` bytes: how many, 0 when the server closed, and
     * below 0 when the connection broke. */
    long (*read)(void *connection, void *into, size_t size);
    bool (*write)(void *connection, const void *data, size_t length);
    /* Ends the encryption and frees it; the descriptor stays the caller's. */
    void (*end)(void *connection);

    /* ---- A server's side, on descriptors that don't block ---- */

    /* Reads a server's certificate and key from two PEM files. Gives what
     * `accept` takes, or NULL with why in `*problem`, as `begin` does.
     * When the files change later, connections accepted from then on get
     * the new ones, once both can be read and belong together. */
    void *(*identity)(const char *certificate, const char *key, const char **problem);
    void (*identity_end)(void *identity);
    /* The server's side of a connection that has just been accepted. The
     * handshake is done by `take` and `give` as they go. NULL when it
     * can't be set up. */
    void *(*accept)(void *identity, int descriptor);
    /* Reads up to `size` bytes without waiting: how many, 0 when the
     * client has said it is done, or one of the values below. */
    long (*take)(void *connection, void *into, size_t size);
    /* Writes without waiting: how many bytes went, or one of the values
     * below. After FESTRT_TLS_WANTS_…, the next call gives the same bytes. */
    long (*give)(void *connection, const void *data, size_t length);
} FestTls;

#define FESTRT_TLS_BROKEN (-1)      /* the connection can't go on */
#define FESTRT_TLS_WANTS_READ (-2)  /* call again once the descriptor can be read */
#define FESTRT_TLS_WANTS_WRITE (-3) /* call again once it can be written */

void festrt_tls_set(const FestTls *kit);
/* The tls kit, or NULL in a program built without it. */
const FestTls *festrt_tls(void);

/* ---- Random values (specification.md 3.20) ---- */

/* Fills `into` from the system's secure random source, and stops the
 * program when the system gives nothing: there is no weaker source. */
void festrt_random_bytes(void *into, size_t length);
/* `count` characters from the 62 letters and digits. A negative count fails. */
void festrt_random_text(FestText *into, int64_t count, uint32_t location);
/* A UUID as 36 characters: version 7 when `seven`, and version 4 otherwise. */
void festrt_random_uuid(FestText *into, bool seven);
/* The 16 bytes of a version 7 UUID made at `milliseconds` since 1970. One
 * made at the same time as the last, or before it, comes after it. */
void festrt_uuid7_bytes(uint64_t milliseconds, uint8_t bytes[16]);
/* A whole number from `least` to `most`, both included; fails when `least`
 * is the greater. */
int64_t festrt_random_integer(int64_t least, int64_t most, uint32_t location);
/* A decimal from `least` up to, but not including, `below`. */
double festrt_random_decimal(double least, double below, uint32_t location);
/* Compiled code says when it enters and leaves an attempt: `context` is
 * the running context, or NULL in a program with none. A context that
 * pauses inside an attempt is inside it again when it goes on. */
void festrt_catch(FestContext *context, bool on);
/* `on error` (3.22). The program hands over its block, as a function that
 * is started like any block's, with the context that waits for it and what
 * it reaches of that context's slots. */
void festrt_on_error(FestContext *parent, void (*block)(void *parent, void *outer), void *outer);
/* The failure the context kept was caught by no attempt: its work ends
 * here. The failure is taken, the locks the context holds are given back,
 * and the `on error` block runs in a context of its own, which holds the
 * message and the line. `kind` says what failed: 0 the main program, whose
 * exit code becomes 1; 1 a non-blocking block, which whoever waits for it
 * will find failed; 2 a request's or a route's block. With no `on error`
 * block handed over yet, it stops the program with the message. */
void festrt_uncaught(FestContext *context, uint32_t kind);
/* Inside `on error`: `the message` when `line` is false, `the line`, as
 * text, when it is true. */
void festrt_error_text(const FestContext *context, FestText *text, bool line);
/* After a wait for `block`: fails when a run of it failed, with that
 * failure's message after `the block this line waited for failed: `. */
void festrt_wait_failed(FestContext *context, uint64_t block, uint32_t location);
/* Gives back those of the slots that the context holds locked: what an
 * attempt that failed between a lock and its unlock does (3.22). */
void festrt_unlock_own(FestContext *context, void **slots, uint64_t count);
/* Whether a failure is kept and not yet taken: asked after each
 * instruction of an attempt, and by a function after one it called. */
bool festrt_failing(void);
/* Takes the kept failure into an attempt's message and line; false, with
 * both left alone, when there is none. */
bool festrt_take_failure(FestText *message, int64_t *line);

/* The next context to start carries `data`, as does every context started
 * inside it, and `ended` is called with it when that first context ends.
 * A kit sets this just before it starts a coroutine, such as a request's. */
void festrt_set_starting(void *data, void (*ended)(void *data));
void *festrt_context_data(const FestContext *context);

/* ---- Databases (3.18) ----
 * A program is connected to one database at a time. The kit that connects
 * hands libfestrt its way of running a query, and compiled code runs
 * queries through libfestrt, so a program holds only the kits of the
 * databases it connects to. */
typedef struct {
    /* Closes the connection. */
    void (*disconnect)(void);
    /* A query is built a piece at a time and then run: `begin`, then its
     * SQL and its values in the order they stand, then `run`. A value is
     * sent beside the SQL, so the database never reads it as SQL; in an
     * unsafe query it is pasted into the SQL as `print` would show it. */
    void (*begin)(bool unsafe);
    void (*sql)(const char *data, uint64_t length);
    void (*text)(const char *data, uint64_t length);
    void (*integer)(int64_t value);
    void (*decimal)(double value);
    void (*boolean)(bool value);
    /* `rows`, when given, is a group of things, which is emptied and
     * filled with one thing for each row. The context's count of changed
     * rows is set. */
    void (*run)(FestContext *context, FestGroup *rows, uint32_t location);
} FestDatabase;

/* A kit has connected: the connection there was is closed, and queries go
 * to this one. NULL when a kit has closed its own. */
void festrt_database_set(const FestDatabase *database);
/* What compiled code calls. */
void festrt_disconnect(void);
void festrt_query_begin(bool unsafe);
void festrt_query_sql(const char *data, uint64_t length);
void festrt_query_text(const char *data, uint64_t length);
void festrt_query_integer(int64_t value);
void festrt_query_decimal(double value);
void festrt_query_boolean(bool value);
void festrt_query_run(FestContext *context, FestGroup *rows, uint32_t location);

/* What a program was started with, for the flags a kit looks for, such as
 * --allow-unencrypted-postgres (7). */
void festrt_set_arguments(int count, char **arguments);
bool festrt_has_argument(const char *flag);

/* How many rows the context's most recent query changed (3.18). A program
 * with no contexts passes NULL, and has one count. */
int64_t festrt_changed_rows(const FestContext *context);
void festrt_set_changed_rows(FestContext *context, int64_t rows);

/* Whether one more context may start now (see festrt_start_wait). */
bool festrt_room_to_start(void);

/* The main program's context, found from any context. */
FestContext *festrt_root(FestContext *context);
/* Keeps a context from ending, as a block it started would, until the
 * matching release: a program that serves doesn't end at its last line. */
void festrt_hold(FestContext *context);
void festrt_release(FestContext *context);

/* Gives libfestrt something else to wait for when no context is ready.
 * `poll` deals with what has happened, starting contexts if it needs to;
 * when `wait` is set it first waits until something does, or until
 * `wake`, a descriptor, can be read. It returns whether the kit still has
 * anything to wait for. */
void festrt_set_poller(bool (*poll)(int wake, bool wait));
/* The descriptor a signal handler may write one byte to, to end a wait;
 * -1 before a poller is set. */
int festrt_wake_descriptor(void);

/* Reads a file by its path on the pool, without stopping the program when
 * it fails. `start` returns whether the caller must pause; `finish` gives
 * 0 with the file's bytes in `text`, or what went wrong, as an errno. */
bool festrt_file_start(FestContext *context, const char *path, uint64_t path_length);
int festrt_file_finish(FestContext *context, FestText *text);

#endif
