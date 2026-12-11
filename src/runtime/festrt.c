#include "festrt.h"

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

/* Stops the program: the message goes to standard error after whatever
 * the program has printed so far. Location 0 means no line is known. */
static void fail(uint32_t location, const char *message)
{
    fflush(stdout);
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
