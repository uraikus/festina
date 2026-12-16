/* Reading slots and values the way `set … to` and `print` do
 * (specification.md 3.4, 3.5 and 3.7). */
#ifndef FESTINA_VALUES_H
#define FESTINA_VALUES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "lexer.h"
#include "registry.h"
#include "types.h"
#include "variables.h"

typedef enum {
    SHAPE_SLOT,        /* the whole value is `$name` or `memory N` */
    SHAPE_TEXT,        /* quoted text, or anything else unquoted */
    SHAPE_INTEGER,     /* digits, with an optional leading minus */
    SHAPE_DECIMAL,     /* a number with a decimal point */
    SHAPE_BOOLEAN,     /* true or false */
    SHAPE_BLOCK_QUOTE, /* `block quote`, opening a block */
    SHAPE_INPUT,       /* `input`, after `from` */
    SHAPE_FILE_PATH,   /* `file <path>`, after `from`; the path may be missing */
    SHAPE_ENV,         /* text read from outside the program: `get <name> from env`,
                          or a property of the request, such as `the path` */
    SHAPE_PROPERTY,    /* `<name> of <slot>`: a property; the slot is the thing and
                          tokens[from] the name. Inside a loop, `this <name>` too:
                          the slot is the loop's item and tokens[from + 1] the name */
    SHAPE_RANDOM,      /* `get random …`: a random value (3.20) */
    SHAPE_LATER        /* a form that later build steps add */
} ValueShape;

/* Reads `$name` or `memory N` at tokens[at]; sets how many tokens it used. */
bool read_slot(const VariableRegistry *registry, const char *line, const Token *tokens,
               size_t count, size_t at, uint32_t *slot, size_t *used);

/* The type one word names as what a group holds, or what `for each` goes
 * over: text, integer(s), decimal(s), boolean(s) or thing(s); TYPE_NONE for
 * any other. */
SlotType item_type_from_word(const char *line, const Token *token);
/* That type as .festl writes it after `a group of`, and after `for each`. */
const char *item_type_plural(SlotType type);
const char *item_type_word(SlotType type);

/* The shape of the value in tokens[from..to), which holds at least one
 * token. Sets `slot` for SHAPE_SLOT. */
ValueShape value_shape(const VariableRegistry *registry, const char *line, const Token *tokens,
                       size_t from, size_t to, bool after_from, uint32_t *slot);

/* One comparison of a condition: tokens[left_from..left_to), a comparison
 * keyword, and tokens[right_from..right_to). */
typedef struct {
    size_t left_from, left_to;
    Keyword comparison;
    size_t right_from, right_to;
    bool more; /* an `and` follows, and so another comparison must */
} ConditionTerm;

typedef enum {
    CONDITION_OK,
    CONDITION_MISSING,       /* nothing where a comparison should be */
    CONDITION_NO_COMPARISON, /* values with no comparison between them */
    CONDITION_ONE_SIDED,     /* a comparison with nothing on one side */
    CONDITION_LATER,         /* a condition later build steps add */
    CONDITION_ENV_HAS,       /* `env has <name>`; the name is tokens[left_from] */
    CONDITION_ENV_HAS_SHAPE, /* `env has` without exactly one name */
    CONDITION_INPUT_REMAINS, /* `input remains` */
    CONDITION_INPUT_SHAPE,   /* `input remains` with more beside it */
    CONDITION_THING_HAS,     /* `<thing> has <name>`: the thing is tokens[left_from..left_to)
                                and the name tokens[right_from] */
    CONDITION_THING_EMPTY,   /* `<thing> is empty`: the thing is tokens[left_from..left_to) */
    CONDITION_ATTEMPT_FAILED /* `attempt [label] failed`: the label, if any, is
                                tokens[left_from..left_to) */
} ConditionResult;

/* Reads the comparison that starts at tokens[*at], inside a condition that
 * ends at tokens[to], and moves *at past it and the `and` that follows. */
ConditionResult next_condition(const char *line, const Token *tokens, size_t *at, size_t to,
                               ConditionTerm *term);

/* True when tokens[from..to) read a property, as `<name> of <slot>` does:
 * one word that is no slot, `of`, and then at least one token. The names
 * may go on, as in `city of address of $user`, which reads a property of
 * a property. `*slot_from` is where the slot starts. */
/* How many tokens the property name at tokens[at] takes with what follows
 * it: 2 for `<name> of`, and 3 for `<name> header of`, which reads the
 * header of that name from the reply to a request (3.21). */
size_t property_name_width(const char *line, const Token *tokens, size_t at, size_t to);
bool is_property_read(const char *line, const Token *tokens, size_t from, size_t to,
                      size_t *slot_from);

/* The path of the property whose names are tokens[from], tokens[from + 2]
 * and so on up to `slot_from`, as FNB keeps it: outermost first, with dots
 * between, so `city of address of` gives `address.city`. Returns its
 * length, or 0 when a name is no word a property can have or the path
 * passes 255 bytes. */
size_t property_path(const char *line, const Token *tokens, size_t from, size_t slot_from,
                     char path[256]);

/* True when tokens[from..to) are `get <name> from env`, with a one-word name. */
bool is_env_read(const char *line, const Token *tokens, size_t from, size_t to);

/* Where the value in tokens[from..to) is read from, as FNB names it: 0 when
 * it is no such read, FNB_SOURCE_ENV for `get <name> from env`, or a request
 * property's code for `the path` and the like. `*name` is the token that
 * holds the name of a variable, a parameter or a header, or `to` for none. */
unsigned value_source(const char *line, const Token *tokens, size_t from, size_t to,
                      size_t *name);

/* A random value as it is written (3.20): `get random uuid`, `get random
 * uuid7`, `get random text of <count> characters`, and `get random number`
 * or `decimal` `between <first> and <second>`. */
typedef struct {
    unsigned kind;                 /* an FNB_RANDOM code; a `number` is FNB_RANDOM_INTEGER
                                      until a bound proves to be a decimal */
    size_t first_from, first_to;   /* the count, or the first bound */
    size_t second_from, second_to; /* the second bound */
} RandomRead;

/* True when tokens[from..to) start `get random`. */
bool is_random_read(const char *line, const Token *tokens, size_t from, size_t to);
/* Reads the random value in tokens[from..to); false when it is none of the
 * forms. The count and the bounds hold at least one token each. */
bool read_random(const char *line, const Token *tokens, size_t from, size_t to,
                 RandomRead *read);

typedef enum { COMPARE_OK, COMPARE_TYPES, COMPARE_BOOLEAN_ORDER } CompareCheck;

/* Whether values of these types can be compared this way (3.10). */
CompareCheck check_comparison(SlotType left, SlotType right, Keyword comparison);

#endif
