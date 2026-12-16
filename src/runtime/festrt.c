/* open, read and write come from POSIX, not from C11 itself. */
#define _POSIX_C_SOURCE 200809L

#include "festrt.h"

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <unistd.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#if defined(__linux__)
#include <sys/random.h>
#elif defined(_WIN32)
#include <bcrypt.h>
#endif

static const char *source_file = "program";
static bool source_lines = false;

void festrt_set_source(const char *file, bool lines)
{
    source_file = file;
    source_lines = lines;
}

static void run_contexts(void);
static void write_out_files_quietly(void);
static int exit_status = 0;

int32_t festrt_run(void (*program)(void), const char *file, bool lines)
{
    festrt_set_source(file, lines);
    /* A program with non-blocking blocks comes back from this call the
     * first time it has to wait, and is finished by the contexts' queue. */
    program();
    run_contexts();
    fflush(stdout);
    if (exit_status != 0) {
        /* The main program failed and `on error` took the failure (3.22). */
        write_out_files_quietly();
        exit(exit_status);
    }
    return 0;
}

/* Stops the program: the message goes to standard error after whatever
 * the program has printed so far. Location 0 means no line is known. */
static void write_out_files_quietly(void);

static void fail(uint32_t location, const char *message);
static _Noreturn void fatal(uint32_t location, const char *message);

/* ---- Failures (specification.md 3.22 and 7) ----
 *
 * A failure stops the program, unless compiled code has said it is inside
 * an attempt. Then the failure is kept, the function that met it returns
 * at once, leaving what it was given in a state that can be used or freed,
 * and compiled code, which asks after each instruction of an attempt,
 * leaves the attempt. Nothing unwinds: every function that can fail
 * returns by itself. Only the thread that runs the program fails this
 * way. */
static bool catching = false;
static bool failing = false;
static void context_catches(FestContext *context, bool on);
static char *failure_message = NULL;
static uint32_t failure_location = 0;

void festrt_catch(FestContext *context, bool on)
{
    catching = on;
    if (context != NULL) {
        context_catches(context, on);
    }
}

bool festrt_failing(void)
{
    return failing;
}

bool festrt_take_failure(FestText *message, int64_t *line)
{
    if (!failing) {
        return false;
    }
    festrt_text_set(message, failure_message, strlen(failure_message));
    *line = (int64_t)failure_location;
    free(failure_message);
    failure_message = NULL;
    failing = false;
    return true;
}

void festrt_fail(uint32_t location, const char *message)
{
    fail(location, message);
}

_Noreturn void festrt_fatal(uint32_t location, const char *message)
{
    fatal(location, message);
}

/* A failure an attempt can catch. It returns only inside an attempt, so
 * whoever calls it returns straight after. */
static void fail(uint32_t location, const char *message)
{
    if (!catching) {
        fatal(location, message);
    }
    if (failing) {
        return; /* the first failure is the one the attempt reports */
    }
    size_t size = strlen(message) + 1;
    failure_message = malloc(size);
    if (failure_message == NULL) {
        fatal(location, "out of memory.");
    }
    memcpy(failure_message, message, size);
    failure_location = location;
    failing = true;
}

/* A failure that always stops the program. */
static _Noreturn void fatal(uint32_t location, const char *message)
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
        fatal(0, "out of memory.");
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

/* ---- Groups ---- */

static size_t item_size(const FestGroup *group)
{
    return group->item == 1 ? sizeof(FestText) : group->item == 4 ? 1 : 8;
}

static void thing_release_deep(FestThing *thing, bool zero, unsigned depth);
static void group_release(FestGroup *group, bool zero, unsigned depth);

static void thing_release(FestThing *thing, bool zero)
{
    thing_release_deep(thing, zero, 0);
}

_Noreturn void festrt_fail_nesting(uint32_t location)
{
    fatal(location, "things and groups are nested too deeply.");
}

/* Lets go of what the item at `at` holds. */
static void item_release(const FestGroup *group, void *at, bool zero, unsigned depth)
{
    if (group->item == 1) {
        if (zero) {
            festrt_text_clear(at);
        }
        festrt_text_free(at);
    } else if (group->item == 6) {
        FestThing *thing;
        memcpy(&thing, at, sizeof thing);
        thing_release_deep(thing, zero, depth + 1);
    } else if (group->item == 7) {
        FestGroup *inner;
        memcpy(&inner, at, sizeof inner);
        group_release(inner, zero, depth + 1);
        free(inner);
    }
}

/* Frees what the group holds, zeroing it first when asked. */
static void group_release(FestGroup *group, bool zero, unsigned depth)
{
    if (depth > FESTRT_NESTING_MOST) {
        festrt_fail_nesting(0);
    }
    for (uint64_t i = 0; i < group->count; i++) {
        item_release(group, (char *)group->items + i * item_size(group), zero, depth);
    }
    if (zero) {
        volatile char *bytes = group->items;
        for (uint64_t i = 0; i < group->capacity * item_size(group); i++) {
            bytes[i] = 0;
        }
    }
    free(group->items);
    group->items = NULL;
    group->count = 0;
    group->capacity = 0;
}

void festrt_group_assign(FestGroup *group, uint32_t item)
{
    festrt_group_free(group);
    group->item = item;
}

/* Room for one more item; returns where it goes. */
static void *group_grow(FestGroup *group)
{
    size_t size = item_size(group);
    if (group->count == group->capacity) {
        uint64_t capacity = group->capacity ? group->capacity * 2 : 8;
        void *items = capacity > SIZE_MAX / size ? NULL : realloc(group->items, capacity * size);
        if (items == NULL) {
            fatal(0, "the program ran out of memory.");
        }
        group->items = items;
        group->capacity = capacity;
    }
    return (char *)group->items + group->count++ * size;
}

void festrt_group_add_text(FestGroup *group, const char *data, uint64_t length)
{
    if (group->item != 1) {
        return;
    }
    /* The text may be one of the group's own items, which growing moves. */
    FestText copy = {NULL, 0, 0};
    festrt_text_set(&copy, data, length);
    memcpy(group_grow(group), &copy, sizeof copy);
}

void festrt_group_add_bits(FestGroup *group, uint64_t bits)
{
    if (group->item == 4) {
        *(unsigned char *)group_grow(group) = bits != 0;
    } else if (group->item == 2 || group->item == 3) {
        memcpy(group_grow(group), &bits, sizeof bits);
    }
}

void festrt_group_add_thing(FestGroup *group, FestThing *thing)
{
    if (group->item != 6 || thing == NULL) {
        return;
    }
    thing->references++;
    memcpy(group_grow(group), &thing, sizeof thing);
}

static FestThing *thing_at(const FestGroup *group, int64_t place)
{
    FestThing *thing = NULL;
    if (group->item == 6 && place >= 1 && (uint64_t)place <= group->count) {
        memcpy(&thing, (const char *)group->items + ((uint64_t)place - 1) * sizeof thing,
               sizeof thing);
    }
    return thing;
}

void festrt_group_index(const FestGroup *group, int64_t place, FestThing **slot)
{
    FestThing *thing = thing_at(group, place);
    if (thing == NULL) {
        festrt_thing_assign(slot); /* past the end: a thing with no properties */
        return;
    }
    thing->references++;
    thing_release(*slot, false);
    *slot = thing;
}

void festrt_group_extract(FestGroup *group, int64_t place, FestThing **slot, uint32_t location)
{
    FestThing *thing = thing_at(group, place);
    if (thing == NULL) {
        char message[128];
        snprintf(message, sizeof message, "the group has no item %lld: it holds %llu.",
                 (long long)place, (unsigned long long)(group->item == 6 ? group->count : 0));
        fail(location, message);
        return;
    }
    /* The group's hold on the thing passes to the slot. */
    char *at = (char *)group->items + ((uint64_t)place - 1) * sizeof thing;
    memmove(at, at + sizeof thing, (size_t)(group->count - (uint64_t)place) * sizeof thing);
    group->count--;
    FestThing *old = *slot;
    *slot = thing;
    thing_release(old, false);
}

int64_t festrt_group_position(const FestGroup *group, const FestThing *thing)
{
    for (uint64_t i = 0; group->item == 6 && thing != NULL && i < group->count; i++) {
        if (thing_at(group, (int64_t)i + 1) == thing) {
            return (int64_t)i + 1;
        }
    }
    return 0;
}

int64_t festrt_group_count(const FestGroup *group)
{
    return (int64_t)group->count;
}

void festrt_group_remove(FestGroup *group, int64_t place, uint32_t location)
{
    if (place < 1 || (uint64_t)place > group->count) {
        char message[128];
        snprintf(message, sizeof message, "the group has no item %lld: it holds %llu.",
                 (long long)place, (unsigned long long)group->count);
        fail(location, message);
        return;
    }
    size_t size = item_size(group);
    char *at = (char *)group->items + ((uint64_t)place - 1) * size;
    item_release(group, at, false, 0);
    memmove(at, at + size, (size_t)(group->count - (uint64_t)place) * size);
    group->count--;
}

bool festrt_group_next(const FestGroup *group, int64_t *index, void *item, uint32_t held)
{
    if (group->item != held || *index < 0 || (uint64_t)*index >= group->count) {
        return false;
    }
    const char *at = (const char *)group->items + (uint64_t)*index * item_size(group);
    if (group->item == 1) {
        festrt_text_copy(item, (const FestText *)(const void *)at);
    } else if (group->item == 6) {
        /* The loop's slot holds the group's thing, not a copy of it. */
        FestThing **slot = item;
        FestThing *thing;
        memcpy(&thing, at, sizeof thing);
        thing->references++;
        thing_release(*slot, false);
        *slot = thing;
    } else {
        memcpy(item, at, item_size(group));
    }
    (*index)++;
    return true;
}

void festrt_group_free(FestGroup *group)
{
    group_release(group, false, 0);
}

void festrt_group_clear(FestGroup *group)
{
    group_release(group, true, 0);
}

void festrt_group_add_group(FestGroup *group, FestGroup *item)
{
    if (group->item == 7 && item != NULL) {
        memcpy(group_grow(group), &item, sizeof item);
    }
}

static void group_copy(FestGroup *into, const FestGroup *from, unsigned depth, uint32_t location)
{
    if (depth > FESTRT_NESTING_MOST) {
        festrt_fail_nesting(location);
    }
    group_release(into, false, 0);
    if (into->item == 0) {
        into->item = from->item;
    }
    for (uint64_t i = 0; i < from->count; i++) {
        const char *at = (const char *)from->items + i * item_size(from);
        if (from->item == 1) {
            const FestText *text = (const FestText *)(const void *)at;
            festrt_group_add_text(into, text->data, text->length);
        } else if (from->item == 6) {
            FestThing *thing;
            memcpy(&thing, at, sizeof thing);
            festrt_group_add_thing(into, thing);
        } else if (from->item == 7) {
            const FestGroup *inner;
            memcpy(&inner, at, sizeof inner);
            FestGroup *copy = calloc(1, sizeof *copy);
            if (copy == NULL) {
                fatal(location, "the program ran out of memory.");
            }
            group_copy(copy, inner, depth + 1, location);
            festrt_group_add_group(into, copy);
        } else if (from->item == 4) {
            festrt_group_add_bits(into, *(const unsigned char *)at);
        } else {
            uint64_t bits;
            memcpy(&bits, at, sizeof bits);
            festrt_group_add_bits(into, bits);
        }
    }
}

void festrt_group_copy(FestGroup *into, const FestGroup *from, uint32_t location)
{
    if (into != from) {
        group_copy(into, from, 0, location);
    }
}

/* ---- Things ---- */

/* Lets go of a property's value and leaves it with none. */
static void value_release(FestProperty *property, bool zero, unsigned depth)
{
    if (property->type == 1) {
        if (zero) {
            festrt_text_clear(&property->value.text);
        }
        festrt_text_free(&property->value.text);
    } else if (property->type == 6) {
        thing_release_deep(property->value.thing, zero, depth + 1);
    } else if (property->type == 7) {
        group_release(property->value.group, zero, depth + 1);
        free(property->value.group);
    }
    volatile char *bytes = (volatile char *)&property->value;
    for (size_t i = 0; i < sizeof property->value; i++) {
        bytes[i] = 0;
    }
    property->type = 0;
}

static void thing_release_deep(FestThing *thing, bool zero, unsigned depth)
{
    if (thing == NULL || --thing->references > 0) {
        return;
    }
    if (depth > FESTRT_NESTING_MOST) {
        festrt_fail_nesting(0);
    }
    for (uint64_t i = 0; i < thing->count; i++) {
        value_release(&thing->properties[i], zero, depth);
        free(thing->properties[i].name);
    }
    free(thing->properties);
    free(thing);
}

void festrt_thing_assign(FestThing **slot)
{
    FestThing *thing = calloc(1, sizeof *thing);
    if (thing == NULL) {
        fatal(0, "the program ran out of memory.");
    }
    thing->references = 1;
    thing_release(*slot, false);
    *slot = thing;
}

void festrt_thing_free(FestThing **slot)
{
    thing_release(*slot, false);
    *slot = NULL;
}

void festrt_thing_clear(FestThing **slot)
{
    thing_release(*slot, true);
    *slot = NULL;
}

static bool same_name(const FestProperty *property, const char *name, uint64_t length)
{
    if (property->length != length) {
        return false;
    }
    for (uint64_t i = 0; i < length; i++) {
        unsigned char a = (unsigned char)property->name[i], b = (unsigned char)name[i];
        a = (a >= 'A' && a <= 'Z') ? (unsigned char)(a - 'A' + 'a') : a;
        b = (b >= 'A' && b <= 'Z') ? (unsigned char)(b - 'A' + 'a') : b;
        if (a != b) {
            return false;
        }
    }
    return true;
}

/* The property of that name, ignoring case. Two that differ only in case,
 * which JSON can bring, can't be told apart, so reading either stops the
 * program (3.21). */
static FestProperty *property_named(const FestThing *thing, const char *name, uint64_t length,
                                    uint32_t location)
{
    FestProperty *found = NULL;
    for (uint64_t i = 0; thing != NULL && i < thing->count; i++) {
        if (!same_name(&thing->properties[i], name, length)) {
            continue;
        }
        if (found != NULL) {
            size_t size = (size_t)found->length + thing->properties[i].length + 96;
            char *message = malloc(size);
            if (message == NULL) {
                fatal(location, "the program ran out of memory.");
            }
            snprintf(message, size,
                     "the thing has both \"%.*s\" and \"%.*s\", which differ only in case.",
                     (int)found->length, found->name, (int)thing->properties[i].length,
                     thing->properties[i].name);
            fail(location, message);
            free(message);
            return NULL; /* inside an attempt: as if it were missing */
        }
        found = &thing->properties[i];
    }
    return found;
}

/* Follows a path such as `address.city` to the thing that holds its last
 * name, which `*name` and `*length` are moved to. NULL when a name on the
 * way is missing; a name on the way that holds anything but a thing stops
 * the program. */
static FestThing *resolve(const FestThing *thing, const char **name, uint64_t *length,
                          uint32_t location)
{
    FestThing *at = (FestThing *)(uintptr_t)thing;
    for (;;) {
        const char *dot = at != NULL ? memchr(*name, '.', (size_t)*length) : NULL;
        if (dot == NULL) {
            return at;
        }
        uint64_t part = (uint64_t)(dot - *name);
        const FestProperty *property = property_named(at, *name, part, location);
        if (property != NULL && property->type != 6) {
            char message[400];
            snprintf(message, sizeof message, "\"%.*s\" holds no thing, so it has no \"%.*s\".",
                     (int)(part < 120 ? part : 120), *name,
                     (int)(*length - part - 1 < 120 ? *length - part - 1 : 120), dot + 1);
            fail(location, message);
            return NULL;
        }
        at = property != NULL ? property->value.thing : NULL;
        *length -= part + 1;
        *name = dot + 1;
    }
}

static FestProperty *property_of(const FestThing *thing, const char *name, uint64_t length,
                                 uint32_t location)
{
    const FestThing *holder = resolve(thing, &name, &length, location);
    return property_named(holder, name, length, location);
}

static FestProperty *property_new(FestThing *thing, const char *name, uint64_t length)
{
    if (thing->count == thing->capacity) {
        uint64_t capacity = thing->capacity ? thing->capacity * 2 : 4;
        FestProperty *grown = capacity > SIZE_MAX / sizeof *grown
                                  ? NULL
                                  : realloc(thing->properties, capacity * sizeof *grown);
        if (grown == NULL) {
            fatal(0, "the program ran out of memory.");
        }
        thing->properties = grown;
        thing->capacity = capacity;
    }
    char *copy = length > UINT32_MAX ? NULL : malloc(length ? length : 1);
    if (copy == NULL) {
        fatal(0, "the program ran out of memory.");
    }
    if (length > 0) {
        memcpy(copy, name, length);
    }
    FestProperty *property = &thing->properties[thing->count++];
    memset(property, 0, sizeof *property);
    property->name = copy;
    property->length = (uint32_t)length;
    return property;
}

/* The property to set: the one the path names, emptied, or a new one that
 * keeps the name as it was first written. A path whose way is missing
 * fails, and then there is no property: NULL. */
static FestProperty *property_for(FestThing *thing, const char *name, uint64_t length,
                                  uint32_t location)
{
    const char *whole = name;
    uint64_t whole_length = length;
    FestThing *holder = resolve(thing, &name, &length, location);
    if (holder == NULL) {
        char message[200];
        snprintf(message, sizeof message, "\"%.*s\" can't be set: part of it is missing.",
                 (int)(whole_length < 120 ? whole_length : 120), whole);
        fail(location, message);
        return NULL;
    }
    FestProperty *property = property_named(holder, name, length, location);
    if (failing) {
        return NULL;
    }
    if (property != NULL) {
        value_release(property, false, 0);
        return property;
    }
    return property_new(holder, name, length);
}

FestProperty *festrt_thing_add(FestThing *thing, const char *name, uint64_t name_length)
{
    for (uint64_t i = 0; i < thing->count; i++) {
        FestProperty *property = &thing->properties[i];
        if (property->length == name_length &&
            (name_length == 0 || memcmp(property->name, name, name_length) == 0)) {
            value_release(property, false, 0);
            return property;
        }
    }
    return property_new(thing, name, name_length);
}

/* Whether `target` is `thing` or is held somewhere inside it. */
static bool group_holds(const FestGroup *group, const FestThing *target, unsigned depth,
                        uint32_t location);

static bool thing_holds(const FestThing *thing, const FestThing *target, unsigned depth,
                        uint32_t location)
{
    if (thing == target) {
        return true;
    }
    if (depth > FESTRT_NESTING_MOST) {
        festrt_fail_nesting(location);
    }
    for (uint64_t i = 0; thing != NULL && i < thing->count; i++) {
        const FestProperty *property = &thing->properties[i];
        if ((property->type == 6 &&
             thing_holds(property->value.thing, target, depth + 1, location)) ||
            (property->type == 7 &&
             group_holds(property->value.group, target, depth + 1, location))) {
            return true;
        }
    }
    return false;
}

static bool group_holds(const FestGroup *group, const FestThing *target, unsigned depth,
                        uint32_t location)
{
    if (depth > FESTRT_NESTING_MOST) {
        festrt_fail_nesting(location);
    }
    for (uint64_t i = 0; (group->item == 6 || group->item == 7) && i < group->count; i++) {
        const void *item;
        memcpy(&item, (const char *)group->items + i * sizeof item, sizeof item);
        if (group->item == 6 ? thing_holds(item, target, depth + 1, location)
                             : group_holds(item, target, depth + 1, location)) {
            return true;
        }
    }
    return false;
}

void festrt_thing_set_thing(FestThing *thing, const char *name, uint64_t name_length,
                            FestThing *value, uint32_t location)
{
    if (thing == NULL || value == NULL) {
        return;
    }
    const char *last = name;
    uint64_t last_length = name_length;
    FestThing *holder = resolve(thing, &last, &last_length, location);
    if (failing) {
        return;
    }
    if (holder != NULL && thing_holds(value, holder, 0, location)) {
        fail(location, "a thing can't hold itself.");
        return;
    }
    value->references++; /* before the old value goes, which may be this one */
    FestProperty *property = property_for(thing, name, name_length, location);
    if (property == NULL) {
        value->references--; /* it failed, and nothing took the value */
        return;
    }
    property->type = 6;
    property->value.thing = value;
}

void festrt_thing_set_group(FestThing *thing, const char *name, uint64_t name_length,
                            const FestGroup *value, uint32_t location)
{
    if (thing == NULL) {
        return;
    }
    const char *last = name;
    uint64_t last_length = name_length;
    FestThing *holder = resolve(thing, &last, &last_length, location);
    if (failing) {
        return;
    }
    if (holder != NULL && group_holds(value, holder, 0, location)) {
        fail(location, "a thing can't hold itself.");
        return;
    }
    FestProperty *property = property_for(thing, name, name_length, location);
    if (property == NULL) {
        return;
    }
    FestGroup *copy = calloc(1, sizeof *copy);
    if (copy == NULL) {
        fatal(location, "the program ran out of memory.");
    }
    group_copy(copy, value, 0, location);
    property->type = 7;
    property->value.group = copy;
}

static const char *kind_name(uint32_t type)
{
    return type == 1   ? "text"
           : type == 2 ? "an integer"
           : type == 3 ? "a decimal"
           : type == 4 ? "a boolean"
           : type == 6 ? "a thing"
           : type == 7 ? "a group"
                       : "nothing";
}

static const char *items_name(uint32_t type)
{
    return type == 1   ? "text"
           : type == 2 ? "integers"
           : type == 3 ? "decimals"
           : type == 4 ? "booleans"
           : type == 6 ? "things"
           : type == 7 ? "groups"
                       : "nothing";
}

void festrt_thing_get_thing(const FestThing *thing, const char *name, uint64_t name_length,
                            FestThing **slot, uint32_t location)
{
    const FestProperty *property = property_of(thing, name, name_length, location);
    if (failing) {
        return;
    }
    if (property == NULL) {
        festrt_thing_assign(slot);
        return;
    }
    if (property->type != 6) {
        char message[200];
        snprintf(message, sizeof message, "\"%.*s\" is %s, not a thing.",
                 (int)(name_length < 120 ? name_length : 120), name, kind_name(property->type));
        fail(location, message);
        return;
    }
    FestThing *value = property->value.thing;
    value->references++;
    thing_release(*slot, false);
    *slot = value;
}

void festrt_thing_get_group(const FestThing *thing, const char *name, uint64_t name_length,
                            FestGroup *group, uint32_t location)
{
    const FestProperty *property = property_of(thing, name, name_length, location);
    if (failing) {
        return;
    }
    char message[240];
    if (property == NULL) {
        group_release(group, false, 0);
        return;
    }
    if (property->type != 7) {
        snprintf(message, sizeof message, "\"%.*s\" is %s, not a group.",
                 (int)(name_length < 120 ? name_length : 120), name, kind_name(property->type));
        fail(location, message);
        return;
    }
    const FestGroup *value = property->value.group;
    if (value->count > 0 && group->item != 0 && value->item != group->item &&
        !(group->item == 3 && value->item == 2)) {
        snprintf(message, sizeof message, "\"%.*s\" holds %s, but the group holds %s.",
                 (int)(name_length < 120 ? name_length : 120), name, items_name(value->item),
                 items_name(group->item));
        fail(location, message);
        return;
    }
    if (group->item == 3 && value->item == 2) {
        /* Whole numbers go into a group of decimals as decimals. */
        group_release(group, false, 0);
        for (uint64_t i = 0; i < value->count; i++) {
            int64_t whole;
            memcpy(&whole, (const char *)value->items + i * 8, sizeof whole);
            double decimal = (double)whole;
            uint64_t bits;
            memcpy(&bits, &decimal, sizeof bits);
            festrt_group_add_bits(group, bits);
        }
        return;
    }
    group_copy(group, value, 0, location);
}

void festrt_thing_set_text(FestThing *thing, const char *name, uint64_t name_length,
                           const char *data, uint64_t length, uint32_t location)
{
    if (thing == NULL) {
        return;
    }
    /* The text may be this property's own, which setting it frees. */
    FestText copy = {NULL, 0, 0};
    festrt_text_set(&copy, data, length);
    FestProperty *property = property_for(thing, name, name_length, location);
    if (property == NULL) {
        festrt_text_free(&copy);
        return;
    }
    property->type = 1;
    property->value.text = copy;
}

void festrt_thing_set_bits(FestThing *thing, const char *name, uint64_t name_length,
                           uint32_t type, uint64_t bits, uint32_t location)
{
    if (thing == NULL || type < 2 || type > 4) {
        return;
    }
    FestProperty *property = property_for(thing, name, name_length, location);
    if (property == NULL) {
        return;
    }
    property->type = type;
    if (type == 4) {
        property->value.boolean = bits != 0;
    } else {
        memcpy(&property->value, &bits, sizeof bits);
    }
}

void festrt_thing_get_text(const FestThing *thing, const char *name, uint64_t name_length,
                           FestText *into, uint32_t location)
{
    const FestProperty *property = property_of(thing, name, name_length, location);
    if (failing) {
        return;
    }
    festrt_text_set(into, "", 0);
    if (property == NULL) {
        return;
    }
    switch (property->type) {
    case 1:
        festrt_text_copy(into, &property->value.text);
        break;
    case 2:
        festrt_append_integer(into, property->value.integer);
        break;
    case 3:
        festrt_append_decimal(into, property->value.decimal);
        break;
    case 4:
        festrt_append_boolean(into, property->value.boolean);
        break;
    default: {
        /* A thing or a group has no text of its own. */
        char message[240];
        snprintf(message, sizeof message,
                 "\"%.*s\" is %s, so it can't be read as text or a number. Read it into a "
                 "slot of its own type first.",
                 (int)(name_length < 120 ? name_length : 120), name, kind_name(property->type));
        fail(location, message);
    }
    }
}

int64_t festrt_thing_get_integer(const FestThing *thing, const char *name,
                                 uint64_t name_length, uint32_t location)
{
    const FestProperty *property = property_of(thing, name, name_length, location);
    if (failing) {
        return 0;
    }
    if (property != NULL && property->type == 2) {
        return property->value.integer;
    }
    if (property != NULL && property->type == 3) {
        return festrt_decimal_to_integer(property->value.decimal, location);
    }
    FestText text = {NULL, 0, 0};
    festrt_thing_get_text(thing, name, name_length, &text, location);
    int64_t value = festrt_text_to_integer(text.data, text.length, location);
    festrt_text_free(&text);
    return value;
}

double festrt_thing_get_decimal(const FestThing *thing, const char *name, uint64_t name_length,
                                uint32_t location)
{
    const FestProperty *property = property_of(thing, name, name_length, location);
    if (failing) {
        return 0;
    }
    if (property != NULL && property->type == 3) {
        return property->value.decimal;
    }
    if (property != NULL && property->type == 2) {
        return (double)property->value.integer;
    }
    FestText text = {NULL, 0, 0};
    festrt_thing_get_text(thing, name, name_length, &text, location);
    double value = festrt_text_to_decimal(text.data, text.length, location);
    festrt_text_free(&text);
    return value;
}

bool festrt_thing_get_boolean(const FestThing *thing, const char *name, uint64_t name_length,
                              uint32_t location)
{
    const FestProperty *property = property_of(thing, name, name_length, location);
    if (failing) {
        return false;
    }
    if (property != NULL && property->type == 4) {
        return property->value.boolean;
    }
    FestText text = {NULL, 0, 0};
    festrt_thing_get_text(thing, name, name_length, &text, location);
    bool value = festrt_text_to_boolean(text.data, text.length, location);
    festrt_text_free(&text);
    return value;
}

int32_t festrt_thing_compare_number(const FestThing *thing, const char *name,
                                    uint64_t name_length, uint64_t bits, bool decimal,
                                    uint32_t location)
{
    const FestProperty *property = property_of(thing, name, name_length, location);
    if (failing) {
        return 2;
    }
    int64_t whole = 0;
    double other;
    bool is_whole = false;
    if (property != NULL && property->type == 2) {
        whole = property->value.integer;
        is_whole = true;
    } else if (property == NULL || property->type != 3) {
        /* Text, a boolean or nothing: the number its text spells. */
        FestText text = {NULL, 0, 0};
        festrt_thing_get_text(thing, name, name_length, &text, location);
        is_whole = festrt_parse_integer(text.data, (size_t)text.length, &whole);
        double spelled = is_whole ? 0 : festrt_text_to_decimal(text.data, text.length, location);
        festrt_text_free(&text);
        if (!is_whole) {
            memcpy(&other, &bits, sizeof other);
            other = decimal ? other : (double)(int64_t)bits;
            return spelled < other ? -1 : spelled > other ? 1 : spelled == other ? 0 : 2;
        }
    }
    if (is_whole && !decimal) {
        int64_t number = (int64_t)bits;
        return whole < number ? -1 : whole > number ? 1 : 0;
    }
    double value = is_whole ? (double)whole : property->value.decimal;
    memcpy(&other, &bits, sizeof other);
    other = decimal ? other : (double)(int64_t)bits;
    return value < other ? -1 : value > other ? 1 : value == other ? 0 : 2;
}

bool festrt_thing_has(const FestThing *thing, const char *name, uint64_t name_length,
                      uint32_t location)
{
    return property_of(thing, name, name_length, location) != NULL;
}

bool festrt_thing_empty(const FestThing *thing)
{
    return thing == NULL || thing->count == 0;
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
        fatal(location, "out of memory.");
    }
    snprintf(message, size, "can't convert '%.*s' to %s.", (int)length, data, target);
    fail(location, message);
    free(message);
}

int64_t festrt_text_to_integer(const char *data, uint64_t length, uint32_t location)
{
    int64_t value = 0;
    if (!festrt_parse_integer(data, (size_t)length, &value)) {
        fail_convert(location, data, length, "an integer");
        return 0;
    }
    return value;
}

double festrt_text_to_decimal(const char *data, uint64_t length, uint32_t location)
{
    double value = 0;
    if (!festrt_parse_decimal(data, (size_t)length, &value)) {
        fail_convert(location, data, length, "a decimal");
        return 0;
    }
    return value;
}

bool festrt_text_to_boolean(const char *data, uint64_t length, uint32_t location)
{
    bool value = false;
    if (!festrt_parse_boolean(data, (size_t)length, &value)) {
        fail_convert(location, data, length, "a boolean");
        return false;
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
        return 0;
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
        return;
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
        return;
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

static int open_resolved(const char *resolved, uint32_t uses);

/* Opens `path` for the uses given; returns -1 with errno set, or stops
 * the program when the path itself can't be used. */
static int open_path(const char *path, uint64_t length, uint32_t uses, uint32_t location)
{
    const char *problem = NULL;
    char *resolved = festrt_resolve_path(path, length, getenv("HOME"), &problem);
    if (resolved == NULL) {
        fail(location, problem);
        errno = EINVAL; /* inside an attempt: the failure is kept already */
        return -1;
    }
    int descriptor = open_resolved(resolved, uses);
    int error = errno;
    free(resolved);
    errno = error;
    return descriptor;
}

/* Opens a path that has been resolved; returns -1 with errno set. */
static int open_resolved(const char *resolved, uint32_t uses)
{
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
    return descriptor;
}

static void close_descriptor(int descriptor)
{
    /* A close is not retried: the descriptor is gone either way. */
    (void)close(descriptor);
}

/* Reads to the end of `descriptor` into `read_text`, which starts empty.
 * Returns 0, or what went wrong: an errno, with ENOMEM for no memory. It
 * stops nothing itself, so a pool thread can run it. */
static int read_whole(int descriptor, FestText *read_text)
{
    for (;;) {
        if (read_text->capacity - read_text->length < 4096) {
            uint64_t capacity = read_text->capacity ? read_text->capacity * 2 : 8192;
            char *data = realloc(read_text->data, (size_t)capacity);
            if (data == NULL) {
                free(read_text->data);
                read_text->data = NULL;
                return ENOMEM;
            }
            read_text->data = data;
            read_text->capacity = capacity;
        }
        ssize_t got = read(descriptor, read_text->data + read_text->length,
                           (size_t)(read_text->capacity - read_text->length));
        if (got < 0 && errno == EINTR) {
            continue;
        }
        if (got < 0) {
            int error = errno;
            free(read_text->data);
            read_text->data = NULL;
            return error;
        }
        if (got == 0) {
            return 0;
        }
        read_text->length += (uint64_t)got;
    }
}

/* Reads to the end of `descriptor` into `text`, replacing what it held. */
static bool read_all(int descriptor, FestText *text)
{
    FestText read_text = {NULL, 0, 0};
    int error = read_whole(descriptor, &read_text);
    if (error == ENOMEM) {
        fatal(0, "out of memory.");
    }
    if (error != 0) {
        errno = error;
        return false;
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
            return;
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
            fatal(0, "out of memory.");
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

/* Opens the handle's file on its first use. False when that failed. */
static bool need_open(FestFile *file, bool writing, uint32_t location)
{
    if (file->state & FILE_OPEN) {
        return true;
    }
    if (file->path == NULL) {
        fail(location, "this file slot has no path yet.");
        return false;
    }
    int descriptor = open_path(file->path, file->path_length, file->state, location);
    if (descriptor < 0) {
        fail_file(location, writing, file->path, file->path_length, errno);
        return false;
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
    return true;
}

void festrt_file_read(FestFile *file, FestText *text, uint32_t location)
{
    if (!need_open(file, false, location)) {
        return;
    }
    write_out_files(location); /* a read sees everything written so far */
    if (failing) {
        return;
    }
    if (!read_all(file->descriptor, text)) {
        fail_file(location, false, file->path, file->path_length, errno);
    }
}

void festrt_file_write(FestFile *file, const char *data, uint64_t length, bool append,
                       uint32_t location)
{
    if (!need_open(file, true, location)) {
        return;
    }
    /* An append goes to the end wherever the handle's position is. A
     * handle that is only appended to is opened so that every write does;
     * any other first writes out what it has gathered, then moves there. */
    bool only_appends = !(file->state & (FESTRT_FILE_READ | FESTRT_FILE_WRITE));
    if (append && !only_appends &&
        (!write_out(file) || (lseek(file->descriptor, 0, SEEK_END) < 0 && errno != ESPIPE))) {
        fail_file(location, true, file->path, file->path_length, errno);
        return;
    }
    if (file->buffer == NULL) {
        file->buffer = malloc(FESTRT_FILE_BUFFER); /* without one, writes go straight out */
    }
    if (file->buffer != NULL && length < FESTRT_FILE_BUFFER) {
        if (file->buffered + length > FESTRT_FILE_BUFFER && !write_out(file)) {
            fail_file(location, true, file->path, file->path_length, errno);
            return;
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
    if (failing) {
        return;
    }
    int descriptor = open_path(path, path_length, FESTRT_FILE_READ, location);
    if (descriptor < 0) {
        fail_file(location, false, path, path_length, errno);
        return;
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
    if (failing) {
        return;
    }
    int descriptor = open_path(path, path_length, append ? FESTRT_FILE_APPEND : FESTRT_FILE_WRITE,
                               location);
    if (descriptor < 0) {
        fail_file(location, true, path, path_length, errno);
        return;
    }
    bool ok = write_all(descriptor, data, length);
    int error = errno;
    close_descriptor(descriptor);
    if (!ok) {
        fail_file(location, true, path, path_length, error);
    }
}

/* ---- Contexts (specification.md 3.15 and 6.6) ---- */

/* Work handed to the pool: a file to read or write, or work of a kit's
 * own. Everything in it is the job's own, so no thread but the one doing
 * the work touches it until it is done. */
typedef struct FestJob {
    FestContext *context;
    void (*work)(void *data); /* a kit's work, or NULL for a file */
    void *data;
    char *resolved; /* the path, ready to open */
    bool writing, append;
    FestText text; /* what to write, or what was read */
    int error;     /* an errno; 0 when the work succeeded */
    struct FestJob *next;
} FestJob;

typedef struct {
    uint64_t block;
    uint64_t running; /* runs of it this context started that haven't ended */
    char *failed;     /* what the first of them to fail said, until a wait takes it */
} FestStarted;

struct FestContext {
    void *handle; /* its coroutine */
    FestContext *parent;
    uint64_t block;
    FestStarted *started;
    size_t started_count, started_capacity;
    uint64_t running; /* runs of any block it started that haven't ended */
    enum { WAITS_NOT, WAITS_BLOCK, WAITS_ALL, WAITS_LOCK, WAITS_JOB, WAITS_START } waits;
    uint64_t waits_block;
    void **wanted; /* the slots of the lock it waits for */
    uint64_t wanted_count;
    FestJob *job;      /* the file work it asked for, once done */
    void *data;        /* what a kit attached to it, and to what it starts */
    int64_t changed_rows; /* by its most recent query */
    bool catching;        /* it is inside an attempt */
    char *error_message;  /* an `on error` run: the failure it was started for */
    uint32_t error_line;
    void (*ended)(void *data); /* called when it ends; only the context the
                                  kit started has one */
    FestContext *next; /* in the ready queue, or among those waiting for a lock
                          or to start a block */
};

/* Only the thread that runs the program touches any of these. */
static int64_t changed_rows_alone = 0; /* the count of a program with no contexts */

/* ---- Databases (specification.md 3.18) ---- */

static const FestDatabase *database = NULL;

void festrt_database_set(const FestDatabase *connected)
{
    const FestDatabase *before = database;
    database = connected;
    if (before != NULL && before != connected && before->disconnect != NULL) {
        before->disconnect();
    }
}

void festrt_disconnect(void)
{
    festrt_database_set(NULL);
}

void festrt_query_begin(bool unsafe)
{
    if (database != NULL) {
        database->begin(unsafe);
    }
}

void festrt_query_sql(const char *data, uint64_t length)
{
    if (database != NULL) {
        database->sql(data, length);
    }
}

void festrt_query_text(const char *data, uint64_t length)
{
    if (database != NULL) {
        database->text(data, length);
    }
}

void festrt_query_integer(int64_t value)
{
    if (database != NULL) {
        database->integer(value);
    }
}

void festrt_query_decimal(double value)
{
    if (database != NULL) {
        database->decimal(value);
    }
}

void festrt_query_boolean(bool value)
{
    if (database != NULL) {
        database->boolean(value);
    }
}

void festrt_query_run(FestContext *context, FestGroup *rows, uint32_t location)
{
    if (database == NULL) {
        fail(location, "no database is connected: \"connect\" comes before a query.");
        return;
    }
    database->run(context, rows, location);
}

static int argument_count = 0;
static char **argument_list = NULL;

void festrt_set_arguments(int count, char **arguments)
{
    argument_count = count;
    argument_list = arguments;
}

bool festrt_has_argument(const char *flag)
{
    for (int i = 1; i < argument_count; i++) {
        if (argument_list[i] != NULL && strcmp(argument_list[i], flag) == 0) {
            return true;
        }
    }
    return false;
}

static void context_catches(FestContext *context, bool on)
{
    context->catching = on;
}

int64_t festrt_changed_rows(const FestContext *context)
{
    return context != NULL ? context->changed_rows : changed_rows_alone;
}

void festrt_set_changed_rows(FestContext *context, int64_t rows)
{
    if (context != NULL) {
        context->changed_rows = rows;
    } else {
        changed_rows_alone = rows;
    }
}

static uint64_t live_contexts = 0;
static FestContext *ready_first = NULL, *ready_last = NULL;
static FestContext *lock_first = NULL, *lock_last = NULL;
static FestContext *start_first = NULL, *start_last = NULL; /* waiting to start a block */
static void **held = NULL; /* every slot some context has locked */
static FestContext **held_by = NULL; /* and, beside each, the context that has */
static size_t held_count = 0, held_capacity = 0;
static uint64_t jobs_out = 0; /* handed to the pool and not yet taken back */
static uint64_t waits_out = 0; /* those of them that are a kit's work */
static pthread_mutex_t pool_mutex; /* defined with the file pool, below */
static void *starting_data = NULL; /* see festrt_set_starting */
static void (*starting_ended)(void *data) = NULL;
static bool (*poller)(int wake, bool wait) = NULL;
/* A pipe that ends the poller's wait: the pool writes to it when a job is
 * done. Both ends never block. */
static int wake_read = -1, wake_write = -1;

void *festrt_frame_alloc(uint64_t size)
{
    void *frame = malloc(size > 0 ? (size_t)size : 1);
    if (frame == NULL) {
        fatal(0, "out of memory.");
    }
    return frame;
}

void festrt_frame_free(void *frame)
{
    free(frame);
}

static void make_ready(FestContext *context)
{
    context->waits = WAITS_NOT;
    context->next = NULL;
    if (ready_last != NULL) {
        ready_last->next = context;
    } else {
        ready_first = context;
    }
    ready_last = context;
}

/* The count of runs of `block` that `context` has started; made on first
 * need when `make` is set, and NULL otherwise when there is none. */
static FestStarted *started_of(FestContext *context, uint64_t block, bool make)
{
    for (size_t i = 0; i < context->started_count; i++) {
        if (context->started[i].block == block) {
            return &context->started[i];
        }
    }
    if (!make) {
        return NULL;
    }
    if (context->started_count == context->started_capacity) {
        size_t capacity = context->started_capacity ? context->started_capacity * 2 : 4;
        FestStarted *started = realloc(context->started, capacity * sizeof *started);
        if (started == NULL) {
            fatal(0, "out of memory.");
        }
        context->started = started;
        context->started_capacity = capacity;
    }
    FestStarted *made = &context->started[context->started_count++];
    made->block = block;
    made->running = 0;
    made->failed = NULL;
    return made;
}

/* Lets the context that has waited longest to start a block go on. */
static bool let_one_start(void)
{
    FestContext *context = start_first;
    if (context == NULL) {
        return false;
    }
    start_first = context->next;
    if (start_first == NULL) {
        start_last = NULL;
    }
    make_ready(context);
    return true;
}

/* ---- `on error` (specification.md 3.22) ---- */

static void (*error_block)(void *parent, void *outer) = NULL;
static FestContext *error_parent = NULL;
static void *error_outer = NULL;
/* What the next context to start is an `on error` run for. */
static char *starting_error = NULL;
static uint32_t starting_error_line = 0;

void festrt_on_error(FestContext *parent, void (*block)(void *parent, void *outer), void *outer)
{
    error_parent = parent;
    error_block = block;
    error_outer = outer;
}

void festrt_error_text(const FestContext *context, FestText *text, bool line)
{
    if (line) {
        text->length = 0;
        festrt_append_integer(text, context != NULL ? (int64_t)context->error_line : 0);
    } else {
        const char *message =
            context != NULL && context->error_message != NULL ? context->error_message : "";
        festrt_text_set(text, message, strlen(message));
    }
}

static void unlock_all(FestContext *context);

void festrt_uncaught(FestContext *context, uint32_t kind)
{
    if (!failing) {
        return;
    }
    char *message = failure_message;
    uint32_t line = failure_location;
    failure_message = NULL;
    failing = false;
    catching = false; /* what goes wrong from here is no attempt's */
    if (error_block == NULL) {
        fatal(line, message); /* no `on error` has been reached yet */
    }
    if (context != NULL) {
        unlock_all(context);
    }
    if (kind == 0) {
        exit_status = 1;
    } else if (kind == 1 && context != NULL && context->parent != NULL) {
        FestStarted *started = started_of(context->parent, context->block, false);
        if (started != NULL && started->failed == NULL) {
            size_t size = strlen(message) + 1;
            started->failed = malloc(size);
            if (started->failed == NULL) {
                fatal(0, "out of memory.");
            }
            memcpy(started->failed, message, size);
        }
    }
    /* The block runs until it first has to wait, and takes the message. */
    starting_error = message;
    starting_error_line = line;
    error_block(error_parent, error_outer);
    catching = false;
}

void festrt_wait_failed(FestContext *context, uint64_t block, uint32_t location)
{
    FestStarted *started = context != NULL ? started_of(context, block, false) : NULL;
    if (started == NULL || started->failed == NULL) {
        return;
    }
    char *said = started->failed;
    started->failed = NULL;
    size_t size = strlen(said) + 64;
    char *message = malloc(size);
    if (message == NULL) {
        fatal(0, "out of memory.");
    }
    snprintf(message, size, "the block this line waited for failed: %s", said);
    free(said);
    fail(location, message);
    free(message);
}

FestContext *festrt_context_start(FestContext *parent, void *handle, uint64_t block)
{
    FestContext *context = calloc(1, sizeof *context);
    if (context == NULL) {
        fatal(0, "out of memory.");
    }
    context->handle = handle;
    context->parent = parent;
    context->block = block;
    context->error_message = starting_error;
    context->error_line = starting_error_line;
    starting_error = NULL;
    if (starting_data != NULL || starting_ended != NULL) {
        context->data = starting_data;
        context->ended = starting_ended;
        starting_data = NULL;
        starting_ended = NULL;
    } else if (parent != NULL) {
        context->data = parent->data;
    }
    if (parent != NULL) {
        parent->running++;
        started_of(parent, block, true)->running++;
    }
    live_contexts++;
    return context;
}

void festrt_set_starting(void *data, void (*ended)(void *data))
{
    starting_data = data;
    starting_ended = ended;
}

void *festrt_context_data(const FestContext *context)
{
    return context != NULL ? context->data : NULL;
}

bool festrt_room_to_start(void)
{
    return live_contexts <= FESTRT_RUNS_MOST;
}

FestContext *festrt_root(FestContext *context)
{
    while (context != NULL && context->parent != NULL) {
        context = context->parent;
    }
    return context;
}

void festrt_hold(FestContext *context)
{
    context->running++;
}

void festrt_release(FestContext *context)
{
    context->running--;
    if (context->waits == WAITS_ALL && context->running == 0) {
        make_ready(context);
    }
}

void festrt_set_poller(bool (*poll)(int wake, bool wait))
{
    poller = poll;
    if (poll != NULL && wake_read < 0) {
        int ends[2];
        if (pipe(ends) == 0) {
            (void)fcntl(ends[0], F_SETFL, O_NONBLOCK);
            (void)fcntl(ends[1], F_SETFL, O_NONBLOCK);
            (void)fcntl(ends[0], F_SETFD, FD_CLOEXEC);
            (void)fcntl(ends[1], F_SETFD, FD_CLOEXEC);
            pthread_mutex_lock(&pool_mutex);
            wake_read = ends[0];
            wake_write = ends[1];
            pthread_mutex_unlock(&pool_mutex);
        }
    }
}

int festrt_wake_descriptor(void)
{
    return wake_write;
}

void festrt_context_end(FestContext *context)
{
    if (context->ended != NULL) {
        context->ended(context->data);
    }
    FestContext *parent = context->parent;
    if (parent != NULL) {
        FestStarted *started = started_of(parent, context->block, false);
        if (started != NULL && started->running > 0) {
            started->running--;
        }
        parent->running--;
        if ((parent->waits == WAITS_BLOCK && parent->waits_block == context->block &&
             (started == NULL || started->running == 0)) ||
            (parent->waits == WAITS_ALL && parent->running == 0)) {
            make_ready(parent);
        }
    }
    for (size_t i = 0; i < context->started_count; i++) {
        free(context->started[i].failed);
    }
    free(context->started);
    free(context->error_message);
    free(context);
    live_contexts--;
    if (live_contexts <= FESTRT_RUNS_MOST) {
        let_one_start();
    }
}

bool festrt_start_wait(FestContext *context)
{
    if (live_contexts <= FESTRT_RUNS_MOST) {
        return false;
    }
    context->waits = WAITS_START;
    context->next = NULL;
    if (start_last != NULL) {
        start_last->next = context;
    } else {
        start_first = context;
    }
    start_last = context;
    return true;
}

bool festrt_wait(FestContext *context, uint64_t block)
{
    const FestStarted *started = started_of(context, block, false);
    if (started == NULL || started->running == 0) {
        return false;
    }
    context->waits = WAITS_BLOCK;
    context->waits_block = block;
    return true;
}

bool festrt_wait_all(FestContext *context)
{
    if (context->running == 0) {
        return false;
    }
    context->waits = WAITS_ALL;
    return true;
}

static bool is_held(const void *slot)
{
    for (size_t i = 0; i < held_count; i++) {
        if (held[i] == slot) {
            return true;
        }
    }
    return false;
}

/* Takes every slot for `owner`, or none of them. */
static bool take(void **slots, uint64_t count, FestContext *owner)
{
    for (uint64_t i = 0; i < count; i++) {
        if (is_held(slots[i])) {
            return false;
        }
    }
    if (held_count + count > held_capacity) {
        size_t capacity = held_capacity ? held_capacity * 2 : 8;
        while (capacity < held_count + count) {
            capacity *= 2;
        }
        void **grown = realloc(held, capacity * sizeof *grown);
        if (grown == NULL) {
            fatal(0, "out of memory.");
        }
        held = grown;
        FestContext **owners = realloc(held_by, capacity * sizeof *owners);
        if (owners == NULL) {
            fatal(0, "out of memory.");
        }
        held_by = owners;
        held_capacity = capacity;
    }
    for (uint64_t i = 0; i < count; i++) {
        held_by[held_count] = owner;
        held[held_count++] = slots[i];
    }
    return true;
}

bool festrt_lock(FestContext *context, void **slots, uint64_t count)
{
    if (take(slots, count, context)) {
        return false;
    }
    context->waits = WAITS_LOCK;
    context->wanted = slots;
    context->wanted_count = count;
    context->next = NULL;
    if (lock_last != NULL) {
        lock_last->next = context;
    } else {
        lock_first = context;
    }
    lock_last = context;
    return true;
}

/* Gives back every lock the context holds: its work has ended early. */
static void unlock_all(FestContext *context)
{
    for (size_t at = held_count; at > 0; at--) {
        if (at <= held_count && held_by[at - 1] == context) {
            void *slot = held[at - 1];
            festrt_unlock(context, &slot, 1);
        }
    }
}

void festrt_unlock_own(FestContext *context, void **slots, uint64_t count)
{
    /* The ones it holds are moved to the front, and given back together. */
    uint64_t own = 0;
    for (uint64_t i = 0; i < count; i++) {
        for (size_t at = 0; at < held_count; at++) {
            if (held[at] == slots[i] && held_by[at] == context) {
                void *slot = slots[i];
                slots[i] = slots[own];
                slots[own++] = slot;
                break;
            }
        }
    }
    if (own > 0) {
        festrt_unlock(context, slots, own);
    }
}

void festrt_unlock(FestContext *context, void **slots, uint64_t count)
{
    (void)context;
    for (uint64_t i = 0; i < count; i++) {
        for (size_t at = 0; at < held_count; at++) {
            if (held[at] == slots[i]) {
                held[at] = held[--held_count];
                held_by[at] = held_by[held_count];
                break;
            }
        }
    }
    /* Those waiting get their locks in the order they asked. Each of them
     * waits for a slot that was held until now, so once every slot given
     * back is taken again, no one further down the line can go on. */
    FestContext *previous = NULL;
    for (FestContext *waiter = lock_first; waiter != NULL;) {
        FestContext *following = waiter->next;
        bool all_taken = true;
        for (uint64_t i = 0; i < count && all_taken; i++) {
            all_taken = is_held(slots[i]);
        }
        if (all_taken) {
            break;
        }
        if (take(waiter->wanted, waiter->wanted_count, waiter)) {
            if (previous != NULL) {
                previous->next = following;
            } else {
                lock_first = following;
            }
            if (lock_last == waiter) {
                lock_last = previous;
            }
            make_ready(waiter);
        } else {
            previous = waiter;
        }
        waiter = following;
    }
}

/* ---- The file pool ---- */

static pthread_mutex_t pool_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t pool_has_work = PTHREAD_COND_INITIALIZER;
static pthread_cond_t pool_has_done = PTHREAD_COND_INITIALIZER;
/* Guarded by pool_mutex. */
static FestJob *work_first = NULL, *work_last = NULL;
static FestJob *done_first = NULL, *done_last = NULL;
static bool pool_stopping = false;
/* Only the program's thread starts and stops threads. */
#define FESTRT_POOL_MOST 64
static pthread_t pool_threads[FESTRT_POOL_MOST];
static unsigned pool_count = 0;

/* The work itself: on a pool thread, or on the program's when no thread
 * could be started. */
static void do_job(FestJob *job)
{
    if (job->work != NULL) {
        job->work(job->data);
        return;
    }
    uint32_t uses = !job->writing ? FESTRT_FILE_READ
                    : job->append ? FESTRT_FILE_APPEND
                                  : FESTRT_FILE_WRITE;
    int descriptor = open_resolved(job->resolved, uses);
    if (descriptor < 0) {
        job->error = errno;
        return;
    }
    if (job->writing) {
        job->error = write_all(descriptor, job->text.data, job->text.length) ? 0 : errno;
    } else {
        job->error = read_whole(descriptor, &job->text);
    }
    close_descriptor(descriptor);
}

static void *pool_thread(void *unused)
{
    (void)unused;
    pthread_mutex_lock(&pool_mutex);
    for (;;) {
        while (work_first == NULL && !pool_stopping) {
            pthread_cond_wait(&pool_has_work, &pool_mutex);
        }
        if (work_first == NULL) {
            break; /* stopping, with nothing left to do */
        }
        FestJob *job = work_first;
        work_first = job->next;
        if (work_first == NULL) {
            work_last = NULL;
        }
        pthread_mutex_unlock(&pool_mutex);
        do_job(job);
        pthread_mutex_lock(&pool_mutex);
        job->next = NULL;
        if (done_last != NULL) {
            done_last->next = job;
        } else {
            done_first = job;
        }
        done_last = job;
        pthread_cond_signal(&pool_has_done);
        if (wake_write >= 0) {
            (void)!write(wake_write, "j", 1); /* a full pipe wakes the poller as well */
        }
    }
    pthread_mutex_unlock(&pool_mutex);
    return NULL;
}

/* Hands a job to the pool, which grows by a thread while there is more
 * work out than threads. File work uses the processor's cores and no
 * more. A kit's work mostly waits, for another machine, so each piece of
 * it out gets a thread beside those, up to FESTRT_POOL_MOST in all. */
static void submit(FestJob *job)
{
    long cores = sysconf(_SC_NPROCESSORS_ONLN);
    uint64_t most = cores < 1 ? 1 : (uint64_t)cores;
    if (job->work != NULL) {
        waits_out++;
    }
    most += waits_out;
    if (most > FESTRT_POOL_MOST) {
        most = FESTRT_POOL_MOST;
    }
    if (pool_count < most && jobs_out >= pool_count &&
        pthread_create(&pool_threads[pool_count], NULL, pool_thread, NULL) == 0) {
        pool_count++;
    }
    job->next = NULL;
    job->context->waits = WAITS_JOB;
    jobs_out++;
    pthread_mutex_lock(&pool_mutex);
    if (pool_count == 0) {
        /* No thread could be started: the work is done here and now, and
         * is found among the finished jobs like any other. */
        pthread_mutex_unlock(&pool_mutex);
        do_job(job);
        pthread_mutex_lock(&pool_mutex);
        if (done_last != NULL) {
            done_last->next = job;
        } else {
            done_first = job;
        }
        done_last = job;
    } else {
        if (work_last != NULL) {
            work_last->next = job;
        } else {
            work_first = job;
        }
        work_last = job;
        pthread_cond_signal(&pool_has_work);
    }
    pthread_mutex_unlock(&pool_mutex);
}

/* Gives a finished job to the context that asked for it. With `wait` it
 * waits for one; without, it returns false when none has finished. */
static bool collect_job(bool wait)
{
    pthread_mutex_lock(&pool_mutex);
    while (wait && done_first == NULL) {
        pthread_cond_wait(&pool_has_done, &pool_mutex);
    }
    if (done_first == NULL) {
        pthread_mutex_unlock(&pool_mutex);
        return false;
    }
    FestJob *job = done_first;
    done_first = job->next;
    if (done_first == NULL) {
        done_last = NULL;
    }
    pthread_mutex_unlock(&pool_mutex);
    jobs_out--;
    if (job->work != NULL) {
        waits_out--;
    }
    job->context->job = job;
    make_ready(job->context);
    return true;
}

static void stop_pool(void)
{
    if (pool_count == 0) {
        return;
    }
    pthread_mutex_lock(&pool_mutex);
    pool_stopping = true;
    pthread_cond_broadcast(&pool_has_work);
    pthread_mutex_unlock(&pool_mutex);
    for (unsigned i = 0; i < pool_count; i++) {
        pthread_join(pool_threads[i], NULL);
    }
    pool_count = 0;
    pool_stopping = false;
}

/* A job for `path`; NULL, with `*problem` saying why, when the path can't
 * be used or memory has run out. */
static FestJob *try_job(FestContext *context, const char *path, uint64_t path_length,
                        bool writing, const char **problem)
{
    char *resolved = festrt_resolve_path(path, path_length, getenv("HOME"), problem);
    if (resolved == NULL) {
        return NULL;
    }
    FestJob *job = calloc(1, sizeof *job);
    if (job == NULL) {
        free(resolved);
        *problem = "out of memory.";
        return NULL;
    }
    job->context = context;
    job->resolved = resolved;
    job->writing = writing;
    return job;
}

static FestJob *new_job(FestContext *context, const char *path, uint64_t path_length,
                        bool writing, uint32_t location)
{
    const char *problem = NULL;
    FestJob *job = try_job(context, path, path_length, writing, &problem);
    if (job == NULL) {
        fail(location, problem);
    }
    return job;
}

/* The context's finished job, taken from it. */
static FestJob *take_job(FestContext *context)
{
    FestJob *job = context->job;
    context->job = NULL;
    if (job == NULL) {
        fatal(0, "a file was never read or written."); /* a fault in festina itself */
    }
    free(job->resolved);
    job->resolved = NULL;
    return job;
}

void festrt_path_read_start(FestContext *context, const char *path, uint64_t path_length,
                            uint32_t location)
{
    write_out_files(location); /* a read sees everything written so far */
    if (failing) {
        return; /* compiled code asks before it pauses for the job */
    }
    FestJob *job = new_job(context, path, path_length, false, location);
    if (job != NULL) {
        submit(job);
    }
}

void festrt_path_read_finish(FestContext *context, FestText *text, const char *path,
                             uint64_t path_length, uint32_t location)
{
    FestJob *job = take_job(context);
    int error = job->error;
    FestText read_text = job->text;
    free(job);
    if (error == ENOMEM) {
        fatal(location, "out of memory.");
    }
    if (error != 0) {
        fail_file(location, false, path, path_length, error);
        festrt_text_free(&read_text);
        return;
    }
    festrt_text_move(text, &read_text);
}

void festrt_path_write_start(FestContext *context, const char *path, uint64_t path_length,
                             const char *data, uint64_t length, bool append, uint32_t location)
{
    /* Writes through handles come first, as when the program waits. */
    write_out_files(location);
    if (failing) {
        return;
    }
    FestJob *job = new_job(context, path, path_length, true, location);
    if (job == NULL) {
        return;
    }
    job->append = append;
    /* The job writes a copy, so the slot is free to change meanwhile. */
    if (length > 0) {
        job->text.data = malloc((size_t)length);
        if (job->text.data == NULL) {
            free(job->resolved);
            free(job);
            fatal(location, "out of memory.");
        }
        memcpy(job->text.data, data, (size_t)length);
    }
    job->text.length = job->text.capacity = length;
    submit(job);
}

void festrt_path_write_finish(FestContext *context, const char *path, uint64_t path_length,
                              uint32_t location)
{
    FestJob *job = take_job(context);
    int error = job->error;
    free(job->text.data);
    free(job);
    if (error != 0) {
        fail_file(location, true, path, path_length, error);
    }
}

void festrt_work_start(FestContext *context, void (*work)(void *data), void *data)
{
    FestJob *job = calloc(1, sizeof *job);
    if (job == NULL) {
        fatal(0, "out of memory.");
    }
    job->context = context;
    job->work = work;
    job->data = data;
    submit(job);
}

void festrt_work_finish(FestContext *context)
{
    FestJob *job = context->job;
    context->job = NULL;
    if (job == NULL) {
        fatal(0, "work was never done."); /* a fault in festina itself */
    }
    free(job);
}

bool festrt_file_start(FestContext *context, const char *path, uint64_t path_length)
{
    const char *problem = NULL;
    FestJob *job = try_job(context, path, path_length, false, &problem);
    if (job == NULL) {
        return false;
    }
    write_out_files(0); /* a read sees everything written so far */
    submit(job);
    return true;
}

int festrt_file_finish(FestContext *context, FestText *text)
{
    FestJob *job = context->job;
    context->job = NULL;
    if (job == NULL) {
        return EINVAL; /* the path couldn't be used, so nothing was read */
    }
    int error = job->error;
    if (error == 0) {
        festrt_text_move(text, &job->text);
    }
    free(job->resolved);
    free(job);
    return error;
}

/* Resumes a paused coroutine: its first word is the function that does. */
static void resume(void *handle)
{
    void (*go_on)(void *);
    memcpy(&go_on, handle, sizeof go_on);
    go_on(handle);
}

/* Lets every context run to its end, one at a time, each until it next
 * has to wait. */
static void run_contexts(void)
{
    for (;;) {
        FestContext *context = ready_first;
        if (context != NULL) {
            ready_first = context->next;
            if (ready_first == NULL) {
                ready_last = NULL;
            }
            context->next = NULL;
            catching = context->catching; /* as it was where it paused */
            resume(context->handle);
            catching = false;
            continue;
        }
        if (collect_job(false)) {
            continue;
        }
        /* A kit that serves looks at what has arrived, which may start
         * contexts; with nothing ready after that, it waits. */
        bool serving = poller != NULL && poller(wake_read, false);
        if (ready_first != NULL) {
            continue;
        }
        if (live_contexts == 0 && !serving) {
            break;
        }
        if (jobs_out == 0 && let_one_start()) {
            /* Everything going is waiting, perhaps for what this one holds:
             * the limit gives way rather than stop the program. */
        } else if (serving) {
            (void)poller(wake_read, true);
            char drained[64];
            while (wake_read >= 0 && read(wake_read, drained, sizeof drained) > 0) {
            }
        } else if (jobs_out > 0) {
            (void)collect_job(true);
        } else {
            fatal(0, "the program is waiting for something that can never happen.");
        }
    }
    stop_pool();
    free(held);
    free(held_by);
    held_by = NULL;
    held = NULL;
    held_count = held_capacity = 0;
}

/* ---- Encryption (specification.md 3.27) ---- */

static const FestTls *tls_kit = NULL;

void festrt_tls_set(const FestTls *kit)
{
    tls_kit = kit;
}

const FestTls *festrt_tls(void)
{
    return tls_kit;
}

/* ---- Random values (specification.md 3.20) ---- */

void festrt_random_bytes(void *into, size_t length)
{
    uint8_t *bytes = into;
#if defined(__linux__)
    size_t got = 0;
    while (got < length) {
        ssize_t count = getrandom(bytes + got, length - got, 0);
        if (count < 0 && errno == EINTR) {
            continue;
        }
        if (count <= 0) {
            /* No weaker source stands in: a guessable value is worse than none. */
            festrt_fatal(0, "the system gave no random bytes.");
        }
        got += (size_t)count;
    }
#elif defined(_WIN32)
    if (BCryptGenRandom(NULL, bytes, (ULONG)length, BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) {
        festrt_fatal(0, "the system gave no random bytes.");
    }
#else
    arc4random_buf(bytes, length);
#endif
}

/* Random bytes a few hundred at a time, so that a long text or a loop of
 * small numbers doesn't ask the system for each one. Nothing is kept
 * after it is handed out. */
static uint8_t random_pool[256];
static size_t random_left = 0;

static void random_take(void *into, size_t length)
{
    uint8_t *bytes = into;
    while (length > 0) {
        if (random_left == 0) {
            festrt_random_bytes(random_pool, sizeof random_pool);
            random_left = sizeof random_pool;
        }
        size_t count = length < random_left ? length : random_left;
        uint8_t *from = random_pool + sizeof random_pool - random_left;
        memcpy(bytes, from, count);
        memset(from, 0, count);
        random_left -= count;
        bytes += count;
        length -= count;
    }
}

static uint64_t random_bits(void)
{
    uint64_t bits;
    random_take(&bits, sizeof bits);
    return bits;
}

/* A number from 0 up to, but not including, `span`, each as likely as the
 * next: values past the last whole multiple of the span are drawn again. */
static uint64_t random_below(uint64_t span)
{
    uint64_t limit = UINT64_MAX - UINT64_MAX % span;
    uint64_t bits;
    do {
        bits = random_bits();
    } while (bits >= limit);
    return bits % span;
}

void festrt_random_text(FestText *into, int64_t count, uint32_t location)
{
    static const char characters[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789";
    char message[96];
    if (count < 0) {
        /* The text is left as it was, which for compiled code is empty. */
        snprintf(message, sizeof message, "random text can't have %lld characters.",
                 (long long)count);
        festrt_fail(location, message);
        return;
    }
    festrt_text_set(into, "", 0);
    char some[64];
    size_t held = 0;
    for (int64_t made = 0; made < count;) {
        uint8_t byte;
        random_take(&byte, 1);
        byte &= 63; /* six bits; 62 and 63 name no character and are drawn again */
        if (byte >= 62) {
            continue;
        }
        some[held++] = characters[byte];
        made++;
        if (held == sizeof some || made == count) {
            festrt_append_text(into, some, held);
            held = 0;
        }
    }
    memset(some, 0, sizeof some);
}

/* Writes 16 bytes as a UUID's 36 characters. */
static void uuid_text(FestText *into, const uint8_t bytes[16])
{
    static const char digits[] = "0123456789abcdef";
    char text[36];
    size_t at = 0;
    for (size_t i = 0; i < 16; i++) {
        if (i == 4 || i == 6 || i == 8 || i == 10) {
            text[at++] = '-';
        }
        text[at++] = digits[bytes[i] >> 4];
        text[at++] = digits[bytes[i] & 15];
    }
    festrt_text_set(into, text, sizeof text);
}

void festrt_uuid7_bytes(uint64_t milliseconds, uint8_t bytes[16])
{
    /* The last one made: its time, and the 74 bits after it as 10 bytes
     * with the top six bits of the first unused. */
    static uint64_t last_time = 0;
    static uint8_t last[10];
    static bool made = false;
    if (made && milliseconds <= last_time) {
        /* The same millisecond, or a clock that went back: the last one's
         * bits plus a random step, so this one still sorts after it and
         * can't be guessed from it. */
        uint32_t step;
        random_take(&step, sizeof step);
        uint64_t carry = (uint64_t)step + 1;
        milliseconds = last_time;
        for (size_t i = 10; i > 0 && carry != 0; i--) {
            carry += last[i - 1];
            last[i - 1] = (uint8_t)carry;
            carry >>= 8;
        }
        if (last[0] > 3) {
            /* All 74 bits were used up: on to the next millisecond. */
            milliseconds++;
            random_take(last, sizeof last);
            last[0] &= 1;
        }
    } else {
        random_take(last, sizeof last);
        last[0] &= 1; /* the top bit clear leaves room to count upward */
    }
    made = true;
    last_time = milliseconds;
    for (size_t i = 0; i < 6; i++) {
        bytes[i] = (uint8_t)(milliseconds >> (40 - 8 * i));
    }
    /* 74 bits: 12 after the version, then 62 after the variant. */
    uint64_t high = ((uint64_t)last[0] << 8 | last[1]) << 2 | (last[2] >> 6); /* 12 bits */
    bytes[6] = (uint8_t)(0x70 | (high >> 8));
    bytes[7] = (uint8_t)high;
    bytes[8] = (uint8_t)(0x80 | (last[2] & 0x3F));
    memcpy(bytes + 9, last + 3, 7);
}

void festrt_random_uuid(FestText *into, bool seven)
{
    uint8_t bytes[16];
    if (seven) {
        struct timespec now;
        clock_gettime(CLOCK_REALTIME, &now);
        festrt_uuid7_bytes((uint64_t)now.tv_sec * 1000 + (uint64_t)now.tv_nsec / 1000000, bytes);
    } else {
        random_take(bytes, sizeof bytes);
        bytes[6] = (uint8_t)(0x40 | (bytes[6] & 0x0F)); /* version 4 */
        bytes[8] = (uint8_t)(0x80 | (bytes[8] & 0x3F)); /* the variant of RFC 9562 */
    }
    uuid_text(into, bytes);
}

int64_t festrt_random_integer(int64_t least, int64_t most, uint32_t location)
{
    if (least > most) {
        char message[128];
        snprintf(message, sizeof message,
                 "a random number runs from the lower bound to the higher, and %lld is "
                 "greater than %lld.",
                 (long long)least, (long long)most);
        festrt_fail(location, message);
        return 0;
    }
    uint64_t span = (uint64_t)most - (uint64_t)least + 1; /* 0 when every integer is in range */
    uint64_t picked = span == 0 ? random_bits() : random_below(span);
    return (int64_t)((uint64_t)least + picked);
}

double festrt_random_decimal(double least, double below, uint32_t location)
{
    if (least > below) {
        FestText message = {NULL, 0, 0};
        static const char start[] = "a random number runs from the lower bound to the higher, and ";
        static const char middle[] = " is greater than ";
        festrt_append_text(&message, start, sizeof start - 1);
        festrt_append_decimal(&message, least);
        festrt_append_text(&message, middle, sizeof middle - 1);
        festrt_append_decimal(&message, below);
        festrt_append_text(&message, ".", 2);
        festrt_fail(location, message.data);
        festrt_text_free(&message);
        return 0;
    }
    /* 53 random bits make a fraction from 0 up to, but not including, 1. */
    double fraction = (double)(random_bits() >> 11) * 0x1.0p-53;
    double picked = least * (1 - fraction) + below * fraction;
    return picked >= below || picked < least ? least : picked; /* rounding can reach an end */
}
