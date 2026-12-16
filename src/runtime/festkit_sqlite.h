/* The sqlite kit (specification.md 3.18 and 3.27): `connect to sqlite`,
 * `disconnect`, and `query` on such a connection. It holds SQLite's own
 * library, so a program that uses it needs nothing installed. */
#ifndef FESTKIT_SQLITE_H
#define FESTKIT_SQLITE_H

#include <stdbool.h>
#include <stdint.h>

#include "festrt.h"

/* Opens the database file at `path`, creating the file when it is
 * missing, after closing any connection the program has. */
void festkit_sqlite_connect(const char *path, uint64_t length, uint32_t location);
/* Closes the connection; with none, does nothing. */
void festkit_sqlite_disconnect(void);

/* A query is built a piece at a time and then run: `begin`, then its SQL
 * and its values in the order they stand, then `run`. A value is bound to
 * a placeholder, so the database never reads it as SQL; in an unsafe
 * query it is pasted into the SQL as `print` would show it. */
void festkit_sqlite_begin(bool unsafe);
void festkit_sqlite_sql(const char *data, uint64_t length);
void festkit_sqlite_text(const char *data, uint64_t length);
void festkit_sqlite_integer(int64_t value);
void festkit_sqlite_decimal(double value);
void festkit_sqlite_boolean(bool value);
/* Runs the query. `rows`, when given, is a group of things, which is
 * emptied and filled with one thing for each row. `context` is the
 * running context, or NULL: its count of changed rows is set. */
void festkit_sqlite_run(FestContext *context, FestGroup *rows, uint32_t location);

#endif
