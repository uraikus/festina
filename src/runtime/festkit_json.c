#include "festkit_json.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void put(FestText *text, const char *data, size_t length)
{
    festrt_append_text(text, data, length);
}

/* Text as a JSON string: quotes, backslashes and control characters are
 * escaped, and every other byte goes out as it is. */
static void put_string(FestText *text, const char *data, uint64_t length)
{
    put(text, "\"", 1);
    uint64_t from = 0;
    for (uint64_t i = 0; i < length; i++) {
        unsigned char c = (unsigned char)data[i];
        char escape[8];
        size_t size;
        if (c == '"' || c == '\\') {
            escape[0] = '\\';
            escape[1] = (char)c;
            size = 2;
        } else if (c == '\n' || c == '\r' || c == '\t') {
            escape[0] = '\\';
            escape[1] = c == '\n' ? 'n' : c == '\r' ? 'r' : 't';
            size = 2;
        } else if (c < 0x20) {
            size = (size_t)snprintf(escape, sizeof escape, "\\u%04x", (unsigned)c);
        } else {
            continue;
        }
        put(text, data + from, (size_t)(i - from));
        put(text, escape, size);
        from = i + 1;
    }
    put(text, data + from, (size_t)(length - from));
    put(text, "\"", 1);
}

/* A number as JSON writes it; one that isn't finite has no JSON form. */
static void put_decimal(FestText *text, double value)
{
    char number[64];
    if (isfinite(value)) {
        put(text, number, festrt_format_decimal(value, number));
    } else {
        put(text, "null", 4);
    }
}

/* ---- Writing ---- */

static void write_group(const FestGroup *group, FestText *text, unsigned depth);

static void write_thing(const FestThing *thing, FestText *text, unsigned depth)
{
    if (depth > FESTRT_NESTING_MOST) {
        festrt_fail_nesting(0);
    }
    put(text, "{", 1);
    for (uint64_t i = 0; thing != NULL && i < thing->count; i++) {
        const FestProperty *property = &thing->properties[i];
        char number[64];
        if (i > 0) {
            put(text, ",", 1);
        }
        put_string(text, property->name, property->length);
        put(text, ":", 1);
        switch (property->type) {
        case 1:
            put_string(text, property->value.text.data, property->value.text.length);
            break;
        case 2:
            put(text, number,
                (size_t)snprintf(number, sizeof number, "%lld",
                                 (long long)property->value.integer));
            break;
        case 3:
            put_decimal(text, property->value.decimal);
            break;
        case 6:
            write_thing(property->value.thing, text, depth + 1);
            break;
        case 7:
            write_group(property->value.group, text, depth + 1);
            break;
        default:
            put(text, property->value.boolean ? "true" : "false",
                property->value.boolean ? 4 : 5);
            break;
        }
    }
    put(text, "}", 1);
}

static void write_group(const FestGroup *group, FestText *text, unsigned depth)
{
    if (depth > FESTRT_NESTING_MOST) {
        festrt_fail_nesting(0);
    }
    put(text, "[", 1);
    for (uint64_t i = 0; i < group->count; i++) {
        char number[64];
        if (i > 0) {
            put(text, ",", 1);
        }
        if (group->item == 1) {
            const FestText *item = (const FestText *)group->items + i;
            put_string(text, item->data, item->length);
        } else if (group->item == 6) {
            FestThing *thing;
            memcpy(&thing, (const char *)group->items + i * sizeof thing, sizeof thing);
            write_thing(thing, text, depth + 1);
        } else if (group->item == 7) {
            FestGroup *inner;
            memcpy(&inner, (const char *)group->items + i * sizeof inner, sizeof inner);
            write_group(inner, text, depth + 1);
        } else if (group->item == 2) {
            int64_t value;
            memcpy(&value, (const char *)group->items + i * 8, sizeof value);
            put(text, number, (size_t)snprintf(number, sizeof number, "%lld", (long long)value));
        } else if (group->item == 3) {
            double value;
            memcpy(&value, (const char *)group->items + i * 8, sizeof value);
            put_decimal(text, value);
        } else {
            bool value = ((const unsigned char *)group->items)[i] != 0;
            put(text, value ? "true" : "false", value ? 4 : 5);
        }
    }
    put(text, "]", 1);
}

void festkit_json_thing(const FestThing *thing, FestText *text)
{
    write_thing(thing, text, 0);
}

void festkit_json_group(const FestGroup *group, FestText *text)
{
    write_group(group, text, 0);
}

void festkit_json_print_thing(const FestThing *thing)
{
    FestText text = {NULL, 0, 0};
    festkit_json_thing(thing, &text);
    festrt_print_text(text.data, text.length);
    festrt_text_free(&text);
}

void festkit_json_print_group(const FestGroup *group)
{
    FestText text = {NULL, 0, 0};
    festkit_json_group(group, &text);
    festrt_print_text(text.data, text.length);
    festrt_text_free(&text);
}

void festkit_json_from_thing(const FestThing *thing, FestText *into)
{
    FestText text = {NULL, 0, 0};
    festkit_json_thing(thing, &text);
    festrt_text_set(into, text.data, text.length);
    festrt_text_free(&text);
}

void festkit_json_from_group(const FestGroup *group, FestText *into)
{
    FestText text = {NULL, 0, 0};
    festkit_json_group(group, &text);
    festrt_text_set(into, text.data, text.length);
    festrt_text_free(&text);
}

/* ---- Reading (specification.md 3.21) ---- */

/* How deep JSON being read may nest. */
#define JSON_DEPTH_MOST 200

typedef struct {
    const char *data;
    size_t length;
    size_t at;
    uint32_t location;
} Reader;

/* One value as it was read. */
typedef struct {
    uint32_t type; /* a type code; 0 for null */
    FestText text;
    int64_t integer;
    double decimal;
    bool boolean;
    FestThing *thing; /* held once, by this */
    FestGroup *group; /* this one's own, from malloc */
} Value;

/* The text is no JSON. Outside an attempt this stops the program; inside
 * one it returns false, and so does every reader below, each letting go
 * of what it had read so far. */
static bool bad(const Reader *r, const char *what)
{
    char message[320];
    snprintf(message, sizeof message, "can't read this text as JSON: %.240s, at character %zu.",
             what, r->at + 1);
    festrt_fail(r->location, message);
    return false;
}

/* Lets go of a value that was read and is not kept. */
static void drop(Value *value)
{
    if (value->type == 1) {
        festrt_text_free(&value->text);
    } else if (value->type == 6) {
        festrt_thing_free(&value->thing);
    } else if (value->type == 7 && value->group != NULL) {
        festrt_group_free(value->group);
        free(value->group);
        value->group = NULL;
    }
    value->type = 0;
}

static void skip_space(Reader *r)
{
    while (r->at < r->length && (r->data[r->at] == ' ' || r->data[r->at] == '\t' ||
                                 r->data[r->at] == '\n' || r->data[r->at] == '\r')) {
        r->at++;
    }
}

static bool word(Reader *r, const char *text)
{
    size_t size = strlen(text);
    if (r->length - r->at >= size && memcmp(r->data + r->at, text, size) == 0) {
        r->at += size;
        return true;
    }
    return false;
}

static bool hex4(Reader *r, unsigned *code)
{
    unsigned value = 0;
    if (r->length - r->at < 4) {
        return bad(r, "a \\u escape is cut short");
    }
    for (int i = 0; i < 4; i++) {
        char c = r->data[r->at];
        unsigned digit = c >= '0' && c <= '9'   ? (unsigned)(c - '0')
                         : c >= 'a' && c <= 'f' ? (unsigned)(c - 'a' + 10)
                         : c >= 'A' && c <= 'F' ? (unsigned)(c - 'A' + 10)
                                                : 16;
        if (digit == 16) {
            return bad(r, "a \\u escape needs four hex digits");
        }
        value = value * 16 + digit;
        r->at++;
    }
    *code = value;
    return true;
}

/* A string, whose opening quote is at r->at, into `text`. */
static bool read_string(Reader *r, FestText *text)
{
    festrt_text_set(text, "", 0);
    r->at++;
    for (;;) {
        size_t from = r->at;
        while (r->at < r->length && r->data[r->at] != '"' && r->data[r->at] != '\\' &&
               (unsigned char)r->data[r->at] >= 0x20) {
            r->at++;
        }
        festrt_append_text(text, r->data + from, r->at - from);
        if (r->at >= r->length) {
            return bad(r, "a string is never closed");
        }
        char c = r->data[r->at];
        if (c == '"') {
            r->at++;
            return true;
        }
        if (c != '\\') {
            return bad(r, "a string holds a control character, which JSON writes as an escape");
        }
        if (++r->at >= r->length) {
            return bad(r, "a string is never closed");
        }
        c = r->data[r->at++];
        const char *plain = "\"\\/bfnrt";
        const char *found = c != '\0' ? strchr(plain, c) : NULL;
        if (found != NULL) {
            festrt_append_text(text, &"\"\\/\b\f\n\r\t"[found - plain], 1);
            continue;
        }
        if (c != 'u') {
            r->at--;
            return bad(r, "a string has an escape JSON doesn't have");
        }
        unsigned code;
        if (!hex4(r, &code)) {
            return false;
        }
        if (code >= 0xDC00 && code <= 0xDFFF) {
            return bad(r, "a \\u escape is half of a pair with no first half");
        }
        if (code >= 0xD800 && code <= 0xDBFF) {
            /* The first half of a pair: the second must follow. */
            if (!word(r, "\\u")) {
                return bad(r, "a \\u escape is half of a pair with no second half");
            }
            unsigned low;
            if (!hex4(r, &low)) {
                return false;
            }
            if (low < 0xDC00 || low > 0xDFFF) {
                return bad(r, "a \\u escape is half of a pair with no second half");
            }
            code = 0x10000 + ((code - 0xD800) << 10) + (low - 0xDC00);
        }
        char bytes[4];
        size_t size;
        if (code < 0x80) {
            bytes[0] = (char)code;
            size = 1;
        } else if (code < 0x800) {
            bytes[0] = (char)(0xC0 | (code >> 6));
            bytes[1] = (char)(0x80 | (code & 0x3F));
            size = 2;
        } else if (code < 0x10000) {
            bytes[0] = (char)(0xE0 | (code >> 12));
            bytes[1] = (char)(0x80 | ((code >> 6) & 0x3F));
            bytes[2] = (char)(0x80 | (code & 0x3F));
            size = 3;
        } else {
            bytes[0] = (char)(0xF0 | (code >> 18));
            bytes[1] = (char)(0x80 | ((code >> 12) & 0x3F));
            bytes[2] = (char)(0x80 | ((code >> 6) & 0x3F));
            bytes[3] = (char)(0x80 | (code & 0x3F));
            size = 4;
        }
        festrt_append_text(text, bytes, size);
    }
}

static size_t digits(Reader *r)
{
    size_t from = r->at;
    while (r->at < r->length && r->data[r->at] >= '0' && r->data[r->at] <= '9') {
        r->at++;
    }
    return r->at - from;
}

/* A number: an integer when it is whole and fits in 64 bits, and a
 * decimal otherwise. */
static bool read_number(Reader *r, Value *value)
{
    size_t from = r->at;
    bool whole = true;
    if (r->data[r->at] == '-') {
        r->at++;
    }
    size_t first = r->at;
    size_t count = digits(r);
    if (count == 0 || (count > 1 && r->data[first] == '0')) {
        r->at = first;
        return bad(r, count == 0 ? "a number needs a digit" : "a number can't start with 0");
    }
    if (r->at < r->length && r->data[r->at] == '.') {
        whole = false;
        r->at++;
        if (digits(r) == 0) {
            return bad(r, "a number needs a digit after its point");
        }
    }
    if (r->at < r->length && (r->data[r->at] == 'e' || r->data[r->at] == 'E')) {
        whole = false;
        r->at++;
        if (r->at < r->length && (r->data[r->at] == '+' || r->data[r->at] == '-')) {
            r->at++;
        }
        if (digits(r) == 0) {
            return bad(r, "a number needs a digit in its exponent");
        }
    }
    size_t size = r->at - from;
    if (whole && festrt_parse_integer(r->data + from, size, &value->integer)) {
        value->type = 2;
        return true;
    }
    char small[64];
    char *copy = size < sizeof small ? small : malloc(size + 1);
    if (copy == NULL) {
        festrt_fatal(r->location, "the program ran out of memory.");
    }
    memcpy(copy, r->data + from, size);
    copy[size] = '\0';
    value->decimal = strtod(copy, NULL);
    if (copy != small) {
        free(copy);
    }
    if (!isfinite(value->decimal)) {
        r->at = from;
        return bad(r, "a number is too large");
    }
    value->type = 3;
    return true;
}

static const char *kind(uint32_t type)
{
    return type == 1   ? "text"
           : type == 2 ? "a whole number"
           : type == 3 ? "a number with a fraction"
           : type == 4 ? "true or false"
           : type == 6 ? "an object"
           : type == 7 ? "a list"
                       : "null";
}

static const char *holds(uint32_t item)
{
    return item == 1   ? "text"
           : item == 2 ? "integers"
           : item == 3 ? "decimals"
           : item == 4 ? "booleans"
           : item == 6 ? "things"
                       : "groups";
}

static bool read_value(Reader *r, Value *value, unsigned depth);

/* An object as a thing; NULL when it is no JSON. */
static FestThing *read_object(Reader *r, unsigned depth)
{
    FestThing *thing = NULL;
    FestText key = {NULL, 0, 0};
    festrt_thing_assign(&thing);
    r->at++;
    skip_space(r);
    if (r->at < r->length && r->data[r->at] == '}') {
        r->at++;
        return thing;
    }
    for (;;) {
        skip_space(r);
        if (r->at >= r->length || r->data[r->at] != '"') {
            bad(r, "an object needs a name in double quotes here");
            break;
        }
        if (!read_string(r, &key)) {
            break;
        }
        skip_space(r);
        if (r->at >= r->length || r->data[r->at] != ':') {
            bad(r, "a name needs \":\" after it");
            break;
        }
        r->at++;
        Value value;
        if (!read_value(r, &value, depth + 1)) {
            break;
        }
        if (value.type != 0) {
            /* A null is left out: the property reads as missing. */
            FestProperty *property = festrt_thing_add(thing, key.data, key.length);
            property->type = value.type;
            switch (value.type) {
            case 1:
                property->value.text = value.text;
                break;
            case 2:
                property->value.integer = value.integer;
                break;
            case 3:
                property->value.decimal = value.decimal;
                break;
            case 4:
                property->value.boolean = value.boolean;
                break;
            case 6:
                property->value.thing = value.thing;
                break;
            default:
                property->value.group = value.group;
                break;
            }
        }
        skip_space(r);
        if (r->at < r->length && r->data[r->at] == ',') {
            r->at++;
            continue;
        }
        if (r->at < r->length && r->data[r->at] == '}') {
            r->at++;
            festrt_text_free(&key);
            return thing;
        }
        bad(r, "an object needs \",\" or \"}\" here");
        break;
    }
    festrt_text_free(&key);
    festrt_thing_free(&thing);
    return NULL;
}

/* A list into `group`. A group holds one type: the one it was assigned
 * with when `typed`, and otherwise the type of the list's first item. A
 * whole number goes among decimals as a decimal. */
static bool read_array(Reader *r, FestGroup *group, bool typed, unsigned depth)
{
    r->at++;
    skip_space(r);
    if (r->at < r->length && r->data[r->at] == ']') {
        r->at++;
        return true;
    }
    for (;;) {
        Value value;
        skip_space(r);
        size_t start = r->at;
        if (!read_value(r, &value, depth + 1)) {
            return false;
        }
        char message[200];
        if (value.type == 0) {
            r->at = start;
            return bad(r, "a list holds null, and a group has no gaps");
        }
        if (group->item == 0) {
            group->item = value.type;
        }
        if (group->item == 2 && value.type == 3 && !typed) {
            /* The list's whole numbers so far become decimals with this one. */
            for (uint64_t i = 0; i < group->count; i++) {
                int64_t whole;
                memcpy(&whole, (char *)group->items + i * 8, sizeof whole);
                double decimal = (double)whole;
                memcpy((char *)group->items + i * 8, &decimal, sizeof decimal);
            }
            group->item = 3;
        }
        if (group->item == 3 && value.type == 2) {
            value.type = 3;
            value.decimal = (double)value.integer;
        }
        if (value.type != group->item) {
            r->at = start;
            if (typed) {
                snprintf(message, sizeof message, "a list holds %s, but the group holds %s",
                         kind(value.type), holds(group->item));
            } else {
                snprintf(message, sizeof message,
                         "a list holds %s among %s, and a group holds one type",
                         kind(value.type), holds(group->item));
            }
            drop(&value);
            return bad(r, message);
        }
        uint64_t bits;
        switch (value.type) {
        case 1:
            festrt_group_add_text(group, value.text.data, value.text.length);
            festrt_text_free(&value.text);
            break;
        case 3:
            memcpy(&bits, &value.decimal, sizeof bits);
            festrt_group_add_bits(group, bits);
            break;
        case 4:
            festrt_group_add_bits(group, value.boolean);
            break;
        case 6:
            festrt_group_add_thing(group, value.thing); /* the group holds it now */
            festrt_thing_free(&value.thing);
            break;
        case 7:
            festrt_group_add_group(group, value.group);
            break;
        default:
            festrt_group_add_bits(group, (uint64_t)value.integer);
            break;
        }
        skip_space(r);
        if (r->at < r->length && r->data[r->at] == ',') {
            r->at++;
            continue;
        }
        if (r->at < r->length && r->data[r->at] == ']') {
            r->at++;
            return true;
        }
        return bad(r, "a list needs \",\" or \"]\" here");
    }
}

/* One value. False when it is no JSON, with nothing left held. */
static bool read_value(Reader *r, Value *value, unsigned depth)
{
    memset(value, 0, sizeof *value);
    skip_space(r);
    if (r->at >= r->length) {
        return bad(r, "it ends where a value should be");
    }
    if (depth > JSON_DEPTH_MOST) {
        return bad(r, "it is nested too deeply");
    }
    char c = r->data[r->at];
    if (c == '{') {
        value->thing = read_object(r, depth);
        if (value->thing == NULL) {
            return false;
        }
        value->type = 6;
    } else if (c == '[') {
        value->type = 7;
        value->group = calloc(1, sizeof *value->group);
        if (value->group == NULL) {
            festrt_fatal(r->location, "the program ran out of memory.");
        }
        if (!read_array(r, value->group, false, depth)) {
            drop(value);
            return false;
        }
    } else if (c == '"') {
        value->type = 1;
        if (!read_string(r, &value->text)) {
            drop(value);
            return false;
        }
    } else if (c == '-' || (c >= '0' && c <= '9')) {
        return read_number(r, value);
    } else if (word(r, "true")) {
        value->type = 4;
        value->boolean = true;
    } else if (word(r, "false")) {
        value->type = 4;
    } else if (!word(r, "null")) {
        return bad(r, "there is no value here");
    }
    return true;
}

static bool finish(Reader *r)
{
    skip_space(r);
    if (r->at < r->length) {
        return bad(r, "something follows the value");
    }
    return true;
}

void festkit_json_to_thing(const char *data, uint64_t length, FestThing **slot, uint32_t location)
{
    Reader r = {data, (size_t)length, 0, location};
    skip_space(&r);
    if (r.at >= r.length || r.data[r.at] != '{') {
        bad(&r, "a thing is read from an object, which starts with \"{\"");
        return;
    }
    FestThing *thing = read_object(&r, 0);
    if (thing == NULL) {
        return;
    }
    if (!finish(&r)) {
        festrt_thing_free(&thing);
        return;
    }
    festrt_thing_free(slot);
    *slot = thing;
}

void festkit_json_to_group(const char *data, uint64_t length, FestGroup *group, uint32_t location)
{
    Reader r = {data, (size_t)length, 0, location};
    skip_space(&r);
    if (r.at >= r.length || r.data[r.at] != '[') {
        bad(&r, "a group is read from a list, which starts with \"[\"");
        return;
    }
    /* The text may be one of the group's own items, so read into a new
     * group of the same type first. */
    FestGroup read = {NULL, 0, 0, group->item, 0};
    if (!read_array(&r, &read, group->item != 0, 0) || !finish(&r)) {
        festrt_group_free(&read);
        return;
    }
    uint32_t item = group->item;
    festrt_group_free(group);
    *group = read;
    group->item = item != 0 ? item : read.item;
}

/* The text a property holds, when it holds text: found the way libfestrt
 * finds a property, by its path and ignoring case. */
static bool property_text(const FestThing *thing, const char *name, uint64_t name_length,
                          FestText *text, uint32_t location)
{
    const FestThing *at = thing;
    for (;;) {
        const char *dot = memchr(name, '.', (size_t)name_length);
        uint64_t part = dot != NULL ? (uint64_t)(dot - name) : name_length;
        const FestProperty *found = NULL;
        for (uint64_t i = 0; at != NULL && i < at->count; i++) {
            const FestProperty *property = &at->properties[i];
            bool same = property->length == part;
            for (uint64_t c = 0; same && c < part; c++) {
                unsigned char a = (unsigned char)property->name[c], b = (unsigned char)name[c];
                a = (a >= 'A' && a <= 'Z') ? (unsigned char)(a - 'A' + 'a') : a;
                b = (b >= 'A' && b <= 'Z') ? (unsigned char)(b - 'A' + 'a') : b;
                same = a == b;
            }
            if (same && found != NULL) {
                return false; /* two that differ only in case: libfestrt reports it */
            }
            found = same ? property : found;
        }
        if (found == NULL) {
            return false;
        }
        if (dot == NULL) {
            if (found->type != 1) {
                return false;
            }
            festrt_text_copy(text, &found->value.text);
            return true;
        }
        if (found->type != 6) {
            return false;
        }
        at = found->value.thing;
        name_length -= part + 1;
        name = dot + 1;
    }
    (void)location;
}

void festkit_json_get_thing(const FestThing *thing, const char *name, uint64_t name_length,
                            FestThing **slot, uint32_t location)
{
    FestText text = {NULL, 0, 0};
    if (property_text(thing, name, name_length, &text, location)) {
        festkit_json_to_thing(text.data, text.length, slot, location);
    } else {
        festrt_thing_get_thing(thing, name, name_length, slot, location);
    }
    festrt_text_free(&text);
}

void festkit_json_get_group(const FestThing *thing, const char *name, uint64_t name_length,
                            FestGroup *group, uint32_t location)
{
    FestText text = {NULL, 0, 0};
    if (property_text(thing, name, name_length, &text, location)) {
        festkit_json_to_group(text.data, text.length, group, location);
    } else {
        festrt_thing_get_group(thing, name, name_length, group, location);
    }
    festrt_text_free(&text);
}
