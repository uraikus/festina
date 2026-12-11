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
} SlotDefinition;

typedef struct {
    SlotDefinition *items; /* in source order */
    size_t count;
    size_t capacity;
} TypeTable;

void types_init(TypeTable *table);
void types_free(TypeTable *table);

/* Reads a .fest file whose names `registry` already holds, and works out
 * the type each assign gives its slot. Replaces what `table` held. Returns
 * how many errors were added. */
size_t infer_types(const char *file, const char *source, size_t length,
                   const VariableRegistry *registry, TypeTable *table, Diagnostics *out);

/* The definition made by the assign of `slot` on `line`, or NULL. */
const SlotDefinition *types_find(const TypeTable *table, uint32_t slot, size_t line);

/* The definition `slot` has on `line`: its latest assign above that line
 * that no free or clear has ended. NULL when it has none. */
const SlotDefinition *types_live(const TypeTable *table, uint32_t slot, size_t line);

/* The type that tokens[from..to) spell, such as `an integer`, or TYPE_NONE.
 * `a number` gives TYPE_NUMBER; `a group of …` is not read here. */
SlotType type_from_words(const char *line, const Token *tokens, size_t from, size_t to);

/* The type as source writes it, such as "an integer". */
const char *type_name(SlotType type);

#endif
