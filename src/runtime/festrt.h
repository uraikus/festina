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

/* ---- Setup ---- */

/* Names the program for failure messages. With `lines` true a location is
 * a source line; otherwise it is an instruction number. */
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

/* Compares two texts byte by byte, which is Unicode order for UTF-8
 * (specification.md 3.10): negative, zero or positive as the first comes
 * before, equals or comes after the second. */
int32_t festrt_text_compare(const char *a, uint64_t a_length, const char *b, uint64_t b_length);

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

#endif
