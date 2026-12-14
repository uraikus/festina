/* The sqlite kit: one connection to an SQLite database file, and queries
 * on it (specification.md 3.18). Only the thread that runs the program
 * calls in here, so queries take turns without a lock of their own. */
#include "festkit_sqlite.h"

#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static sqlite3 *database = NULL;
static bool closes_at_exit = false;

/* One value of the query being built. */
typedef struct {
    uint32_t type; /* 1 text, 2 integer, 3 decimal, 4 boolean */
    const char *data;
    uint64_t length;
    int64_t integer;
    double decimal;
} Bound;

static FestText sql = {NULL, 0, 0};
static Bound *bound = NULL;
static size_t bound_count = 0, bound_capacity = 0;
static bool pasting = false; /* an unsafe query: values go into the SQL */

/* Closes the file; libfestrt calls it when the program disconnects or
 * connects to something else. */
static void close_database(void)
{
    if (database != NULL) {
        sqlite3_close(database);
        database = NULL;
    }
}

void festkit_sqlite_disconnect(void)
{
    close_database();
}

/* What the kit holds is let go when the program ends, however it ends. */
static void at_exit(void)
{
    close_database();
    festrt_text_free(&sql);
    free(bound);
    bound = NULL;
    bound_count = bound_capacity = 0;
}

static void let_go_at_exit(void)
{
    if (!closes_at_exit) {
        closes_at_exit = true;
        atexit(at_exit);
    }
}

void festkit_sqlite_connect(const char *path, uint64_t length, uint32_t location)
{
    char message[1200];
    const char *problem = NULL;
    festrt_database_set(NULL); /* whatever the program was connected to is closed */
    close_database();
    let_go_at_exit();
    char *resolved = festrt_resolve_path(path, length, getenv("HOME"), &problem);
    if (resolved == NULL) {
        festrt_fail(location, problem); /* as a file's path fails (3.8) */
        return;
    }
    int result = sqlite3_open_v2(resolved, &database,
                                 SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, NULL);
    if (result == SQLITE_OK) {
        /* Another program may hold the file for a moment: wait for it. */
        sqlite3_busy_timeout(database, 5000);
        /* SQLite reads the file only when it must, so this is what finds
         * out that the file is no database. */
        result = sqlite3_exec(database, "select count(*) from sqlite_master", NULL, NULL, NULL);
    }
    if (result != SQLITE_OK) {
        snprintf(message, sizeof message, "can't open the SQLite database at %.400s: %.600s.",
                 resolved, database != NULL ? sqlite3_errmsg(database) : "out of memory");
        free(resolved);
        close_database();
        festrt_fail(location, message);
        return;
    }
    free(resolved);
    static const FestDatabase connected = {close_database,        festkit_sqlite_begin,
                                           festkit_sqlite_sql,    festkit_sqlite_text,
                                           festkit_sqlite_integer, festkit_sqlite_decimal,
                                           festkit_sqlite_boolean, festkit_sqlite_run};
    festrt_database_set(&connected);
}

void festkit_sqlite_begin(bool unsafe)
{
    let_go_at_exit();
    sql.length = 0;
    bound_count = 0;
    pasting = unsafe;
}

void festkit_sqlite_sql(const char *data, uint64_t length)
{
    festrt_append_text(&sql, data, length);
}

static Bound *next_bound(uint32_t type)
{
    if (bound_count == bound_capacity) {
        size_t capacity = bound_capacity == 0 ? 8 : bound_capacity * 2;
        Bound *grown = realloc(bound, capacity * sizeof *grown);
        if (grown == NULL) {
            festrt_fatal(0, "out of memory.");
        }
        bound = grown;
        bound_capacity = capacity;
    }
    Bound *value = &bound[bound_count++];
    memset(value, 0, sizeof *value);
    value->type = type;
    festrt_append_text(&sql, "?", 1);
    return value;
}

void festkit_sqlite_text(const char *data, uint64_t length)
{
    if (pasting) {
        festrt_append_text(&sql, data, length);
        return;
    }
    Bound *value = next_bound(1);
    value->data = data != NULL ? data : "";
    value->length = length;
}

void festkit_sqlite_integer(int64_t value)
{
    if (pasting) {
        festrt_append_integer(&sql, value);
    } else {
        next_bound(2)->integer = value;
    }
}

void festkit_sqlite_decimal(double value)
{
    if (pasting) {
        festrt_append_decimal(&sql, value);
    } else {
        next_bound(3)->decimal = value;
    }
}

void festkit_sqlite_boolean(bool value)
{
    if (pasting) {
        festrt_append_boolean(&sql, value);
    } else {
        next_bound(4)->integer = value ? 1 : 0; /* SQLite keeps true and false as 1 and 0 */
    }
}

/* Fails over a query, after letting go of the statement. Inside an
 * attempt it returns, and so does whoever called it. */
static void failed(sqlite3_stmt *statement, uint32_t location, const char *what)
{
    char message[1200];
    snprintf(message, sizeof message, "query failed: %.1000s.", what);
    sqlite3_finalize(statement); /* `what` may be SQLite's own text, so it is copied first */
    festrt_fail(location, message);
}

/* One row as a thing: a property for each column that holds a value. */
static bool add_row(sqlite3_stmt *statement, FestGroup *rows, uint32_t location)
{
    FestThing *thing = NULL;
    festrt_thing_assign(&thing);
    int columns = sqlite3_column_count(statement);
    for (int i = 0; i < columns; i++) {
        int type = sqlite3_column_type(statement, i);
        const char *name = sqlite3_column_name(statement, i);
        if (type == SQLITE_NULL || name == NULL) {
            continue; /* a null is left out: the property reads as missing */
        }
        if (type == SQLITE_BLOB) {
            char what[400];
            snprintf(what, sizeof what,
                     "column \"%.200s\" holds bytes that are no text, which can't be read yet",
                     name);
            festrt_thing_free(&thing);
            failed(statement, location, what);
            return false;
        }
        FestProperty *property = festrt_thing_add(thing, name, strlen(name));
        if (type == SQLITE_INTEGER) {
            property->type = 2;
            property->value.integer = sqlite3_column_int64(statement, i);
        } else if (type == SQLITE_FLOAT) {
            property->type = 3;
            property->value.decimal = sqlite3_column_double(statement, i);
        } else {
            const unsigned char *text = sqlite3_column_text(statement, i);
            int bytes = sqlite3_column_bytes(statement, i);
            property->type = 1;
            festrt_text_set(&property->value.text, (const char *)text,
                            text != NULL && bytes > 0 ? (uint64_t)bytes : 0);
        }
    }
    festrt_group_add_thing(rows, thing);
    festrt_thing_free(&thing); /* the group holds it now */
    return true;
}

void festkit_sqlite_run(FestContext *context, FestGroup *rows, uint32_t location)
{
    if (database == NULL) {
        festrt_fail(location, "no database is connected: \"connect\" comes before a query.");
        return;
    }
    if (sql.length > 1000000000) {
        festrt_fail(location, "query failed: the SQL is too long.");
        return;
    }
    sqlite3_stmt *statement = NULL;
    const char *rest = NULL;
    const char *text = sql.data != NULL ? sql.data : "";
    if (sqlite3_prepare_v2(database, text, (int)sql.length, &statement, &rest) != SQLITE_OK) {
        failed(statement, location, sqlite3_errmsg(database));
        return;
    }
    if (statement == NULL) {
        failed(NULL, location, "there is no SQL to run");
        return;
    }
    /* What follows the statement may be spaces, a `;` or a comment, and
     * nothing SQLite would run. */
    const char *end = text + sql.length;
    if (rest != NULL && rest < end) {
        sqlite3_stmt *second = NULL;
        int result = sqlite3_prepare_v2(database, rest, (int)(end - rest), &second, NULL);
        bool more = result != SQLITE_OK || second != NULL;
        sqlite3_finalize(second);
        if (more) {
            failed(statement, location,
                   "a query runs one statement, and this SQL has more than one");
            return;
        }
    }
    if ((size_t)sqlite3_bind_parameter_count(statement) != bound_count) {
        failed(statement, location, "a value can only stand where SQL expects a value");
        return;
    }
    for (size_t i = 0; i < bound_count; i++) {
        const Bound *value = &bound[i];
        int at = (int)i + 1;
        int result = value->type == 1   ? sqlite3_bind_text64(statement, at, value->data,
                                                              value->length, SQLITE_STATIC,
                                                              SQLITE_UTF8)
                     : value->type == 3 ? sqlite3_bind_double(statement, at, value->decimal)
                                        : sqlite3_bind_int64(statement, at, value->integer);
        if (result != SQLITE_OK) {
            failed(statement, location, sqlite3_errmsg(database));
            return;
        }
    }
    if (rows != NULL) {
        festrt_group_free(rows);
        festrt_group_assign(rows, 6);
    }
    int64_t before = sqlite3_total_changes64(database);
    int step;
    while ((step = sqlite3_step(statement)) == SQLITE_ROW) {
        if (rows != NULL && !add_row(statement, rows, location)) {
            return;
        }
    }
    if (step != SQLITE_DONE) {
        failed(statement, location, sqlite3_errmsg(database));
        return;
    }
    sqlite3_finalize(statement);
    festrt_set_changed_rows(context, sqlite3_total_changes64(database) - before);
}
