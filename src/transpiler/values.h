/* Reading slots and values the way `set … to` and `print` do
 * (specification.md 3.4, 3.5 and 3.7). */
#ifndef FESTINA_VALUES_H
#define FESTINA_VALUES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "lexer.h"
#include "variables.h"

typedef enum {
    SHAPE_SLOT,        /* the whole value is `$name` or `memory N` */
    SHAPE_TEXT,        /* quoted text, or anything else unquoted */
    SHAPE_INTEGER,     /* digits, with an optional leading minus */
    SHAPE_DECIMAL,     /* a number with a decimal point */
    SHAPE_BOOLEAN,     /* true or false */
    SHAPE_BLOCK_QUOTE, /* `block quote`, opening a block */
    SHAPE_INPUT,       /* `input`, after `from` */
    SHAPE_LATER        /* a form that later build steps add */
} ValueShape;

/* Reads `$name` or `memory N` at tokens[at]; sets how many tokens it used. */
bool read_slot(const VariableRegistry *registry, const char *line, const Token *tokens,
               size_t count, size_t at, uint32_t *slot, size_t *used);

/* The shape of the value in tokens[from..to), which holds at least one
 * token. Sets `slot` for SHAPE_SLOT. */
ValueShape value_shape(const VariableRegistry *registry, const char *line, const Token *tokens,
                       size_t from, size_t to, bool after_from, uint32_t *slot);

#endif
