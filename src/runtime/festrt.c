/* open, read and write come from POSIX, not from C11 itself. */
#define _POSIX_C_SOURCE 200809L

#include "festrt.h"

#include <errno.h>
#include <fcntl.h>
#include <unistd.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *source_file = "program";
static bool source_lines = false;

void festrt_set_source(const char *file, bool lines)
{
    source_file = file;
    source_lines = lines;
}

int32_t festrt_run(void (*program)(void), const char *file, bool lines)
{
    festrt_set_source(file, lines);
    program();
    fflush(stdout);
    return 0;
}

/* Stops the program: the message goes to standard error after whatever
 * the program has printed so far. Location 0 means no line is known. */
static void write_out_files_quietly(void);

static _Noreturn void fail(uint32_t location, const char *message)
{
    fflush(stdout);
    write_out_files_quietly(); /* what the program wrote stays written (3.8) */
    if (location == 0 && source_lines) {
        fprintf(stderr, "%s: %s\n", source_file, message);
    } else {
        fprintf(stderr, "%s, %s %lu: %s\n", source_file, source_lines ? "line" : "instruction",
                (unsigned long)location, message);
    }
    exit(1);
}

void festrt_fail_overflow(uint32_t location)
{
    fail(location, "the result is too large for an integer.");
}

void festrt_fail_divide(uint32_t location)
{
    fail(location, "can't divide by zero.");
}

/* ---- Text ---- */

/* Makes room for `needed` bytes, keeping what the text holds. */
static void reserve(FestText *text, uint64_t needed)
{
    if (needed <= text->capacity) {
        return;
    }
    uint64_t capacity = text->capacity ? text->capacity : 16;
    while (capacity < needed) {
        capacity *= 2;
    }
    char *data = realloc(text->data, (size_t)capacity);
    if (data == NULL) {
        fail(0, "out of memory.");
    }
    text->data = data;
    text->capacity = capacity;
}

void festrt_text_set(FestText *text, const char *data, uint64_t length)
{
    /* The new value may be part of the old one, which growing would move. */
    bool inside = text->data != NULL && data >= text->data &&
                  data < text->data + text->capacity;
    size_t offset = inside ? (size_t)(data - text->data) : 0;
    reserve(text, length);
    if (inside) {
        data = text->data + offset;
    }
    if (length > 0) {
        memmove(text->data, data, (size_t)length);
    }
    text->length = length;
}

void festrt_text_copy(FestText *text, const FestText *source)
{
    if (text != source) {
        festrt_text_set(text, source->data, source->length);
    }
}

void festrt_text_free(FestText *text)
{
    free(text->data);
    text->data = NULL;
    text->length = 0;
    text->capacity = 0;
}

void festrt_text_clear(FestText *text)
{
    /* Volatile writes, so the compiler can't drop zeroing a buffer that is
     * about to be released. */
    volatile char *bytes = text->data;
    for (uint64_t i = 0; i < text->capacity; i++) {
        bytes[i] = 0;
    }
    festrt_text_free(text);
}

void festrt_text_move(FestText *text, FestText *source)
{
    if (text == source) {
        return;
    }
    free(text->data);
    *text = *source;
    source->data = NULL;
    source->length = 0;
    source->capacity = 0;
}

void festrt_append_text(FestText *text, const char *data, uint64_t length)
{
    if (length == 0) {
        return;
    }
    reserve(text, text->length + length);
    memcpy(text->data + text->length, data, (size_t)length);
    text->length += length;
}

void festrt_append_integer(FestText *text, int64_t value)
{
    char buffer[24];
    int length = snprintf(buffer, sizeof buffer, "%lld", (long long)value);
    festrt_append_text(text, buffer, (uint64_t)length);
}

void festrt_append_decimal(FestText *text, double value)
{
    char buffer[32];
    festrt_append_text(text, buffer, festrt_format_decimal(value, buffer));
}

void festrt_append_boolean(FestText *text, bool value)
{
    festrt_append_text(text, value ? "true" : "false", value ? 4 : 5);
}

/* ---- Printing ---- */

int32_t festrt_text_compare(const char *a, uint64_t a_length, const char *b, uint64_t b_length)
{
    uint64_t shared = a_length < b_length ? a_length : b_length;
    int order = shared > 0 ? memcmp(a, b, (size_t)shared) : 0;
    if (order != 0) {
        return order < 0 ? -1 : 1;
    }
    return a_length < b_length ? -1 : a_length > b_length ? 1 : 0;
}

void festrt_print_text(const char *data, uint64_t length)
{
    if (length > 0) {
        fwrite(data, 1, (size_t)length, stdout);
    }
    fputc('\n', stdout);
}

void festrt_print_integer(int64_t value)
{
    printf("%lld\n", (long long)value);
}

void festrt_print_decimal(double value)
{
    char buffer[32];
    festrt_print_text(buffer, festrt_format_decimal(value, buffer));
}

void festrt_print_boolean(bool value)
{
    puts(value ? "true" : "false");
}

/* ---- Formats and parsing ---- */

size_t festrt_format_decimal(double value, char *buffer)
{
    if (isnan(value)) {
        memcpy(buffer, "nan", 3);
        return 3;
    }
    if (isinf(value)) {
        size_t length = value < 0 ? 4 : 3;
        memcpy(buffer, value < 0 ? "-inf" : "inf", length);
        return length;
    }
    if (value == 0) {
        buffer[0] = '0';
        return 1;
    }

    /* The fewest digits that read back as the same number. */
    char scientific[40];
    for (int digits = 1; digits <= 17; digits++) {
        snprintf(scientific, sizeof scientific, "%.*e", digits - 1, value);
        if (strtod(scientific, NULL) == value) {
            break;
        }
    }

    /* Take "-d.ddde+XX" apart into its digits and its exponent. */
    char digits[20];
    size_t count = 0;
    const char *at = scientific;
    bool negative = *at == '-';
    if (negative) {
        at++;
    }
    for (; *at != 'e'; at++) {
        if (*at != '.') {
            digits[count++] = *at;
        }
    }
    int exponent = atoi(at + 1);
    while (count > 1 && digits[count - 1] == '0') {
        count--;
    }

    size_t length = 0;
    if (negative) {
        buffer[length++] = '-';
    }
    if (exponent >= 21 || exponent < -6) {
        buffer[length++] = digits[0];
        if (count > 1) {
            buffer[length++] = '.';
            memcpy(buffer + length, digits + 1, count - 1);
            length += count - 1;
        }
        length += (size_t)snprintf(buffer + length, 8, "e%c%d", exponent < 0 ? '-' : '+',
                                   exponent < 0 ? -exponent : exponent);
    } else if (exponent >= 0) {
        size_t whole = (size_t)exponent + 1;
        for (size_t i = 0; i < whole; i++) {
            buffer[length++] = i < count ? digits[i] : '0';
        }
        if (count > whole) {
            buffer[length++] = '.';
            memcpy(buffer + length, digits + whole, count - whole);
            length += count - whole;
        }
    } else {
        buffer[length++] = '0';
        buffer[length++] = '.';
        for (int i = -1; i > exponent; i--) {
            buffer[length++] = '0';
        }
        memcpy(buffer + length, digits, count);
        length += count;
    }
    return length;
}

static bool is_blank(char c)
{
    return c == ' ' || c == '\t';
}

static bool is_digit(char c)
{
    return c >= '0' && c <= '9';
}

/* Drops the spaces and tabs around a value. */
static void trim(const char **data, size_t *length)
{
    while (*length > 0 && is_blank((*data)[0])) {
        (*data)++;
        (*length)--;
    }
    while (*length > 0 && is_blank((*data)[*length - 1])) {
        (*length)--;
    }
}

bool festrt_parse_integer(const char *data, size_t length, int64_t *value)
{
    trim(&data, &length);
    bool negative = length > 0 && data[0] == '-';
    size_t i = negative ? 1 : 0;
    if (i == length) {
        return false;
    }
    uint64_t limit = negative ? (uint64_t)INT64_MAX + 1 : (uint64_t)INT64_MAX;
    uint64_t magnitude = 0;
    for (; i < length; i++) {
        if (!is_digit(data[i])) {
            return false;
        }
        uint64_t digit = (uint64_t)(data[i] - '0');
        if (magnitude > (limit - digit) / 10) {
            return false;
        }
        magnitude = magnitude * 10 + digit;
    }
    *value = negative ? (int64_t)((uint64_t)0 - magnitude) : (int64_t)magnitude;
    return true;
}

bool festrt_parse_decimal(const char *data, size_t length, double *value)
{
    trim(&data, &length);
    /* -digits, then .digits, then e, a sign and digits; nothing else. */
    size_t i = 0;
    if (i < length && data[i] == '-') {
        i++;
    }
    size_t start = i;
    while (i < length && is_digit(data[i])) {
        i++;
    }
    if (i == start) {
        return false;
    }
    if (i < length && data[i] == '.') {
        start = ++i;
        while (i < length && is_digit(data[i])) {
            i++;
        }
        if (i == start) {
            return false;
        }
    }
    if (i < length && (data[i] == 'e' || data[i] == 'E')) {
        i++;
        if (i < length && (data[i] == '+' || data[i] == '-')) {
            i++;
        }
        start = i;
        while (i < length && is_digit(data[i])) {
            i++;
        }
        if (i == start) {
            return false;
        }
    }
    if (i != length) {
        return false;
    }

    char small[64];
    char *copy = length < sizeof small ? small : malloc(length + 1);
    if (copy == NULL) {
        return false;
    }
    memcpy(copy, data, length);
    copy[length] = '\0';
    double number = strtod(copy, NULL);
    if (copy != small) {
        free(copy);
    }
    if (!isfinite(number)) {
        return false;
    }
    *value = number;
    return true;
}

bool festrt_parse_boolean(const char *data, size_t length, bool *value)
{
    static const char *const words[] = {"false", "true"};
    trim(&data, &length);
    for (int w = 0; w < 2; w++) {
        if (length != strlen(words[w])) {
            continue;
        }
        size_t i = 0;
        while (i < length && (data[i] | 0x20) == words[w][i]) {
            i++;
        }
        if (i == length) {
            *value = w == 1;
            return true;
        }
    }
    return false;
}

/* ---- Conversions ---- */

static void fail_convert(uint32_t location, const char *data, uint64_t length,
                         const char *target)
{
    size_t size = (size_t)length + 64;
    char *message = malloc(size);
    if (message == NULL) {
        fail(location, "out of memory.");
    }
    snprintf(message, size, "can't convert '%.*s' to %s.", (int)length, data, target);
    fail(location, message);
}

int64_t festrt_text_to_integer(const char *data, uint64_t length, uint32_t location)
{
    int64_t value = 0;
    if (!festrt_parse_integer(data, (size_t)length, &value)) {
        fail_convert(location, data, length, "an integer");
    }
    return value;
}

double festrt_text_to_decimal(const char *data, uint64_t length, uint32_t location)
{
    double value = 0;
    if (!festrt_parse_decimal(data, (size_t)length, &value)) {
        fail_convert(location, data, length, "a decimal");
    }
    return value;
}

bool festrt_text_to_boolean(const char *data, uint64_t length, uint32_t location)
{
    bool value = false;
    if (!festrt_parse_boolean(data, (size_t)length, &value)) {
        fail_convert(location, data, length, "a boolean");
    }
    return value;
}

int64_t festrt_decimal_to_integer(double value, uint32_t location)
{
    /* 2^63 is the first value past an integer; NaN fails the test too. */
    if (!(value >= -9223372036854775808.0 && value < 9223372036854775808.0)) {
        char message[80];
        char number[32];
        size_t length = festrt_format_decimal(value, number);
        snprintf(message, sizeof message, "%.*s is too large for an integer.", (int)length,
                 number);
        fail(location, message);
    }
    return (int64_t)value;
}

/* ---- Input ---- */

void festrt_read_input_text(FestText *text, uint32_t location)
{
    fflush(stdout);
    text->length = 0;
    int c = fgetc(stdin);
    if (c == EOF) {
        fail(location, "there is no more input to read.");
    }
    while (c != EOF && c != '\n') {
        char byte = (char)c;
        festrt_append_text(text, &byte, 1);
        c = fgetc(stdin);
    }
    if (text->length > 0 && text->data[text->length - 1] == '\r') {
        text->length--;
    }
}

int64_t festrt_read_input_integer(uint32_t location)
{
    FestText line = {NULL, 0, 0};
    festrt_read_input_text(&line, location);
    int64_t value = festrt_text_to_integer(line.data, line.length, location);
    festrt_text_free(&line);
    return value;
}

double festrt_read_input_decimal(uint32_t location)
{
    FestText line = {NULL, 0, 0};
    festrt_read_input_text(&line, location);
    double value = festrt_text_to_decimal(line.data, line.length, location);
    festrt_text_free(&line);
    return value;
}

bool festrt_read_input_boolean(uint32_t location)
{
    FestText line = {NULL, 0, 0};
    festrt_read_input_text(&line, location);
    bool value = festrt_text_to_boolean(line.data, line.length, location);
    festrt_text_free(&line);
    return value;
}

/* ---- Input and the environment (specification.md 3.14 and 3.17) ---- */

bool festrt_input_remains(void)
{
    int c = fgetc(stdin);
    if (c == EOF) {
        return false;
    }
    ungetc(c, stdin);
    return true;
}

extern char **environ;

static char lower(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

/* The entry of the environment whose name is `name`, ignoring case, or
 * NULL. `*twin` is a second entry whose name differs from the first only
 * in case, when there is one. */
static const char *find_env(const char *name, uint64_t length, const char **twin)
{
    const char *found = NULL;
    *twin = NULL;
    for (char **entry = environ; entry != NULL && *entry != NULL; entry++) {
        const char *text = *entry;
        uint64_t i = 0;
        while (i < length && text[i] != '\0' && text[i] != '=' &&
               lower(text[i]) == lower(name[i])) {
            i++;
        }
        if (i != length || text[i] != '=') {
            continue;
        }
        if (found == NULL) {
            found = text;
        } else if (strncmp(found, text, (size_t)length) != 0 && *twin == NULL) {
            *twin = text;
        }
    }
    return found;
}

void festrt_env_get(FestText *text, const char *name, uint64_t length, uint32_t location)
{
    const char *twin = NULL;
    const char *found = find_env(name, length, &twin);
    if (twin != NULL) {
        /* Always in the same order, whatever order the environment has. */
        const char *first = strncmp(found, twin, (size_t)length) < 0 ? found : twin;
        const char *second = first == found ? twin : found;
        int shown = length < 200 ? (int)length : 200;
        char message[512];
        snprintf(message, sizeof message,
                 "the environment has both %.*s and %.*s, which differ only in case.", shown,
                 first, shown, second);
        fail(location, message);
    }
    const char *value = found != NULL ? found + length + 1 : "";
    festrt_text_set(text, value, strlen(value));
}

bool festrt_env_has(const char *name, uint64_t length)
{
    const char *twin = NULL;
    return find_env(name, length, &twin) != NULL;
}

/* ---- Files (specification.md 3.8) ---- */

#define FILE_OPEN 0x100u

char *festrt_resolve_path(const char *path, uint64_t length, const char *home,
                          const char **problem)
{
    if (length == 0) {
        *problem = "the path is empty.";
        return NULL;
    }
    if (memchr(path, '\0', (size_t)length) != NULL) {
        *problem = "a path can't hold a zero byte.";
        return NULL;
    }
    bool from_home = length >= 2 && path[0] == '~' && (path[1] == '/' || path[1] == '\\');
    if (from_home && (home == NULL || home[0] == '\0')) {
        *problem = "can't find the home folder.";
        return NULL;
    }
    size_t home_length = from_home ? strlen(home) : 0;
    size_t skip = from_home ? 1 : 0; /* the `~`; its separator stays */
    char *resolved = malloc(home_length + (size_t)length - skip + 1);
    if (resolved == NULL) {
        *problem = "out of memory.";
        return NULL;
    }
    if (from_home) {
        memcpy(resolved, home, home_length);
    }
    size_t used = home_length;
    for (uint64_t i = skip; i < length; i++) {
        resolved[used++] = path[i] == '\\' ? '/' : path[i];
    }
    resolved[used] = '\0';
    return resolved;
}

/* Stops the program over a file: "can't read notes.txt: it doesn't exist." */
static void fail_file(uint32_t location, bool writing, const char *path, uint64_t length,
                      int error)
{
    const char *reason = error == ENOENT   ? (writing ? "its folder doesn't exist"
                                                      : "it doesn't exist")
                         : error == EACCES ? "permission was denied"
                         : error == EISDIR ? "it is a folder"
                                           : strerror(error);
    size_t shown = length < 400 ? (size_t)length : 400;
    char message[640];
    snprintf(message, sizeof message, "can't %s %.*s: %s.", writing ? "write" : "read",
             (int)shown, path, reason);
    fail(location, message);
}

/* Opens `path` for the uses given; returns -1 with errno set, or stops
 * the program when the path itself can't be used. */
static int open_path(const char *path, uint64_t length, uint32_t uses, uint32_t location)
{
    const char *problem = NULL;
    char *resolved = festrt_resolve_path(path, length, getenv("HOME"), &problem);
    if (resolved == NULL) {
        fail(location, problem);
    }
    int flags;
    if (uses & FESTRT_FILE_READ) {
        /* Read and written: never emptied, and made if it is missing. */
        flags = (uses & (FESTRT_FILE_WRITE | FESTRT_FILE_APPEND)) ? O_RDWR | O_CREAT : O_RDONLY;
    } else if (uses & FESTRT_FILE_WRITE) {
        flags = O_WRONLY | O_CREAT | O_TRUNC;
    } else {
        flags = O_WRONLY | O_CREAT | O_APPEND;
    }
    int descriptor;
    do {
        descriptor = open(resolved, flags, 0666);
    } while (descriptor < 0 && errno == EINTR);
    int error = errno;
    free(resolved);
    errno = error;
    return descriptor;
}

static void close_descriptor(int descriptor)
{
    /* A close is not retried: the descriptor is gone either way. */
    (void)close(descriptor);
}

/* Reads to the end of `descriptor` into `text`, replacing what it held. */
static bool read_all(int descriptor, FestText *text)
{
    FestText read_text = {NULL, 0, 0};
    for (;;) {
        if (read_text.capacity - read_text.length < 4096) {
            uint64_t capacity = read_text.capacity ? read_text.capacity * 2 : 8192;
            char *data = realloc(read_text.data, (size_t)capacity);
            if (data == NULL) {
                free(read_text.data);
                fail(0, "out of memory.");
            }
            read_text.data = data;
            read_text.capacity = capacity;
        }
        ssize_t got = read(descriptor, read_text.data + read_text.length,
                           (size_t)(read_text.capacity - read_text.length));
        if (got < 0 && errno == EINTR) {
            continue;
        }
        if (got < 0) {
            int error = errno;
            free(read_text.data);
            errno = error;
            return false;
        }
        if (got == 0) {
            break;
        }
        read_text.length += (uint64_t)got;
    }
    festrt_text_move(text, &read_text);
    return true;
}

static bool write_all(int descriptor, const char *data, uint64_t length)
{
    while (length > 0) {
        ssize_t wrote = write(descriptor, data, (size_t)length);
        if (wrote < 0 && errno == EINTR) {
            continue;
        }
        if (wrote < 0) {
            return false;
        }
        data += wrote;
        length -= (uint64_t)wrote;
    }
    return true;
}

/* Every open file, so that what handles have gathered can be written out
 * before any file is read, and when the program stops. */
static FestFile *open_files = NULL;

/* Hands the operating system what the handle has gathered. */
static bool write_out(FestFile *file)
{
    uint64_t waiting = file->buffered;
    file->buffered = 0;
    return waiting == 0 || write_all(file->descriptor, file->buffer, waiting);
}

/* Writes out every handle, so the files on disk are as the program left
 * them. Stops the program on a write the operating system refuses. */
static void write_out_files(uint32_t location)
{
    for (FestFile *file = open_files; file != NULL; file = file->next) {
        if (!write_out(file)) {
            fail_file(location, true, file->path, file->path_length, errno);
        }
    }
}

/* The same when the program is already stopping: nothing more can be
 * reported, so a refused write is passed over. */
static void write_out_files_quietly(void)
{
    for (FestFile *file = open_files; file != NULL; file = file->next) {
        (void)write_out(file);
    }
}

void festrt_file_assign(FestFile *file, uint32_t uses)
{
    file->path = NULL;
    file->path_length = 0;
    file->descriptor = -1;
    file->state = uses & (FESTRT_FILE_READ | FESTRT_FILE_WRITE | FESTRT_FILE_APPEND);
    file->buffer = NULL;
    file->buffered = 0;
    file->next = file->previous = NULL;
}

static void close_file(FestFile *file)
{
    if (!(file->state & FILE_OPEN)) {
        return;
    }
    bool written = write_out(file);
    int error = errno;
    if (file->previous != NULL) {
        file->previous->next = file->next;
    } else {
        open_files = file->next;
    }
    if (file->next != NULL) {
        file->next->previous = file->previous;
    }
    file->next = file->previous = NULL;
    close_descriptor(file->descriptor);
    file->state &= ~FILE_OPEN;
    file->descriptor = -1;
    if (!written) {
        fail_file(0, true, file->path, file->path_length, error);
    }
}

void festrt_file_set_path(FestFile *file, const char *path, uint64_t length)
{
    char *copy = NULL;
    if (length > 0) {
        copy = malloc((size_t)length);
        if (copy == NULL) {
            fail(0, "out of memory.");
        }
        memcpy(copy, path, (size_t)length);
    }
    close_file(file);
    free(file->path);
    file->path = copy;
    file->path_length = length;
}

void festrt_file_copy(FestFile *file, const FestFile *source)
{
    if (file != source) {
        festrt_file_set_path(file, source->path, source->path_length);
    }
}

void festrt_file_free(FestFile *file)
{
    close_file(file);
    free(file->path);
    free(file->buffer);
    file->path = NULL;
    file->path_length = 0;
    file->buffer = NULL;
    file->buffered = 0;
    file->state = 0;
    file->descriptor = 0;
}

void festrt_file_clear(FestFile *file)
{
    close_file(file); /* what was gathered reaches the file first */
    volatile char *bytes = file->path;
    for (uint64_t i = 0; i < file->path_length; i++) {
        bytes[i] = 0;
    }
    bytes = file->buffer;
    for (uint64_t i = 0; bytes != NULL && i < FESTRT_FILE_BUFFER; i++) {
        bytes[i] = 0;
    }
    festrt_file_free(file);
}

/* Opens the handle's file on its first use. */
static void need_open(FestFile *file, bool writing, uint32_t location)
{
    if (file->state & FILE_OPEN) {
        return;
    }
    if (file->path == NULL) {
        fail(location, "this file slot has no path yet.");
    }
    int descriptor = open_path(file->path, file->path_length, file->state, location);
    if (descriptor < 0) {
        fail_file(location, writing, file->path, file->path_length, errno);
    }
    file->descriptor = descriptor;
    file->state |= FILE_OPEN;
    file->buffered = 0;
    file->previous = NULL;
    file->next = open_files;
    if (open_files != NULL) {
        open_files->previous = file;
    }
    open_files = file;
}

void festrt_file_read(FestFile *file, FestText *text, uint32_t location)
{
    need_open(file, false, location);
    write_out_files(location); /* a read sees everything written so far */
    if (!read_all(file->descriptor, text)) {
        fail_file(location, false, file->path, file->path_length, errno);
    }
}

void festrt_file_write(FestFile *file, const char *data, uint64_t length, bool append,
                       uint32_t location)
{
    need_open(file, true, location);
    /* An append goes to the end wherever the handle's position is. A
     * handle that is only appended to is opened so that every write does;
     * any other first writes out what it has gathered, then moves there. */
    bool only_appends = !(file->state & (FESTRT_FILE_READ | FESTRT_FILE_WRITE));
    if (append && !only_appends &&
        (!write_out(file) || (lseek(file->descriptor, 0, SEEK_END) < 0 && errno != ESPIPE))) {
        fail_file(location, true, file->path, file->path_length, errno);
    }
    if (file->buffer == NULL) {
        file->buffer = malloc(FESTRT_FILE_BUFFER); /* without one, writes go straight out */
    }
    if (file->buffer != NULL && length < FESTRT_FILE_BUFFER) {
        if (file->buffered + length > FESTRT_FILE_BUFFER && !write_out(file)) {
            fail_file(location, true, file->path, file->path_length, errno);
        }
        if (length > 0) {
            memcpy(file->buffer + file->buffered, data, (size_t)length);
        }
        file->buffered += length;
        return;
    }
    /* Too large to gather: after what came before it, it goes straight out. */
    if (!write_out(file) || !write_all(file->descriptor, data, length)) {
        fail_file(location, true, file->path, file->path_length, errno);
    }
}

void festrt_path_read(const char *path, uint64_t path_length, FestText *text,
                      uint32_t location)
{
    write_out_files(location); /* a read sees everything written so far */
    int descriptor = open_path(path, path_length, FESTRT_FILE_READ, location);
    if (descriptor < 0) {
        fail_file(location, false, path, path_length, errno);
    }
    bool ok = read_all(descriptor, text);
    int error = errno;
    close_descriptor(descriptor);
    if (!ok) {
        fail_file(location, false, path, path_length, error);
    }
}

void festrt_path_write(const char *path, uint64_t path_length, const char *data,
                       uint64_t length, bool append, uint32_t location)
{
    /* Writes through handles come first, so the order on disk is the order
     * of the program's statements. */
    write_out_files(location);
    int descriptor = open_path(path, path_length, append ? FESTRT_FILE_APPEND : FESTRT_FILE_WRITE,
                               location);
    if (descriptor < 0) {
        fail_file(location, true, path, path_length, errno);
    }
    bool ok = write_all(descriptor, data, length);
    int error = errno;
    close_descriptor(descriptor);
    if (!ok) {
        fail_file(location, true, path, path_length, error);
    }
}
