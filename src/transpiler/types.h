/* `assign` and type inference: the type of every slot, with `a number`
 * resolved to an integer or a decimal (specification.md 3.2 to 3.5). */
#ifndef FESTINA_TYPES_H
#define FESTINA_TYPES_H

#include <stddef.h>
#include <stdint.h>

#include "diag.h"
#include "lexer.h"
#include "variables.h"

typedef enum {
    TYPE_NONE, /* not declared, or not known */
    TYPE_TEXT,
    TYPE_NUMBER, /* `a number`, before it is resolved */
    TYPE_INTEGER,
    TYPE_DECIMAL,
    TYPE_BOOLEAN,
    TYPE_FILE,
    TYPE_THING,
    TYPE_GROUP
} SlotType;

/* One `assign`: a slot's type from that line until the slot is freed. */
typedef struct {
    uint32_t slot;
    size_t line;       /* the line of the assign */
    size_t end;        /* the line of the free or clear that ends it; 0 for none */
    SlotType declared; /* as written; TYPE_NONE when the assign names no type */
    SlotType type;     /* the type to write into .festl; never TYPE_NUMBER.
                          TYPE_NONE when it can't be known yet. */
    SlotType item;     /* a group: what it holds; TYPE_NONE otherwise */
} SlotDefinition;

/* A slot's state changes after line `after`. */
typedef struct {
    size_t after;
    uint32_t slot;
    uint8_t status;    /* a SlotStatus */
    size_t definition; /* SLOT_LIVE: an index into the table's items */
} SlotEvent;

typedef enum {
    SLOT_NONE, /* not assigned, or freed */
    SLOT_LIVE, /* assigned on every path */
    SLOT_MAYBE /* assigned on some paths only (3.9) */
} SlotStatus;

typedef struct {
    SlotDefinition *items; /* in source order */
    size_t count;
    size_t capacity;
    SlotEvent *events; /* in source order */
    size_t event_count;
    size_t event_capacity;
} TypeTable;

void types_init(TypeTable *table);
void types_free(TypeTable *table);

/* Reads a .fest file whose names `registry` already holds, and works out
 * the type each assign gives its slot. Replaces what `table` held. Returns
 * how many errors were added. */
size_t infer_types(const char *file, const char *source, size_t length,
                   VariableRegistry *registry, TypeTable *table, Diagnostics *out);

/* The definition made by the assign of `slot` on `line`, or NULL. */
const SlotDefinition *types_find(const TypeTable *table, uint32_t slot, size_t line);

/* The state `slot` has where `line` begins, following every branch and
 * loop above it. Sets `*definition` for SLOT_LIVE. */
SlotStatus types_state(const TypeTable *table, uint32_t slot, size_t line,
                       const SlotDefinition **definition);

/* The definition `slot` has on `line` when it is assigned on every path
 * there; NULL otherwise. */
const SlotDefinition *types_live(const TypeTable *table, uint32_t slot, size_t line);

/* The type that tokens[from..to) spell, such as `an integer`, or TYPE_NONE.
 * `a number` gives TYPE_NUMBER; `a group of …` is not read here. */
SlotType type_from_words(const char *line, const Token *tokens, size_t from, size_t to);

/* The type as source writes it, such as "an integer". */
const char *type_name(SlotType type);

#endif
