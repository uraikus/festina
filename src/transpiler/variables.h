/* Named-variable registration: gives every $name a memory ID
 * (specification.md 3.1 and 5.2). */
#ifndef FESTINA_VARIABLES_H
#define FESTINA_VARIABLES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "diag.h"

#define SLOT_ID_MAX UINT32_MAX

typedef struct {
    char *name;    /* as first written, without the $ */
    uint32_t id;   /* the memory ID, from 1 */
    size_t line;   /* where the name first appears */
} Variable;

typedef struct {
    Variable *items; /* in first-use order */
    size_t count;
    size_t capacity;
    uint32_t *reserved; /* every N written as `memory N`: sorted, no repeats */
    size_t reserved_count;
    size_t reserved_capacity;
    uint32_t highest_id; /* the highest ID in use, 0 when there are no slots */
    /* Inside a `for each` loop: the slots the loop gives the item and its
     * index, which `this` and `this index` read (3.19); 0 outside one. The
     * pass reading the file keeps these up to date. Loop slots are numbered
     * after every other slot: the first loop in the file has highest_id + 1
     * for its item and highest_id + 2 for its index, the second the next
     * two, and so on. */
    uint32_t this_slot, this_index;
} VariableRegistry;

void variables_init(VariableRegistry *registry);
void variables_free(VariableRegistry *registry);

/* Reads a .fest file, reserves every `memory N` it writes, then gives each
 * name the lowest unused ID in first-use order. Replaces what `registry`
 * held. Returns how many errors were added. */
size_t register_variables(const char *file, const char *source, size_t length,
                          VariableRegistry *registry, Diagnostics *out);

/* Finds a name, written without its $, ignoring case. */
const Variable *variables_find(const VariableRegistry *registry, const char *name,
                               size_t length);

/* Finds the name that was given `id`, or NULL when it is a numbered slot. */
const Variable *variables_find_id(const VariableRegistry *registry, uint32_t id);

bool variables_is_reserved(const VariableRegistry *registry, uint32_t id);

/* The slot number a NUMBER token names, or 0 when it names none: a negative
 * number, a decimal, zero or a number past SLOT_ID_MAX. */
uint32_t slot_number(const char *text, size_t length);

#endif
