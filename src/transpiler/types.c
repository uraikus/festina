#include "fnb.h"
#include "types.h"

#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "blocks.h"
#include "flow.h"
#include "lexer.h"
#include "lines.h"
#include "registry.h"
#include "borrows.h"
#include "values.h"

/* One assign while it is being worked out. `kind` is the declared type, or
 * the type the first value gave an untyped slot; TYPE_NUMBER means the slot
 * is still to be resolved to an integer or a decimal. */
typedef struct {
    uint32_t slot;
    size_t line;
    size_t end;
    SlotType declared;
    SlotType kind;
    bool decimal; /* a TYPE_NUMBER slot that must be a decimal */
    bool unknown; /* its first value is a form this pass can't type yet */
    SlotType item; /* a group: what it holds */
} Definition;

/* `destination` receives the value of `source`, a TYPE_NUMBER definition.
 * A strict edge ends at an integer, which can't take a decimal. */
typedef struct {
    size_t source;
    size_t destination;
    size_t line;
    bool strict;
} Edge;

/* Two assigns of one slot that meet where branches join, so they must
 * give it one type. */
typedef struct {
    size_t first;
    size_t second;
    size_t line;
} Pair;

typedef enum {
    VALUE_UNKNOWN,
    VALUE_LITERAL,
    VALUE_SLOT,
    VALUE_INPUT,
    VALUE_FILE_CONTENTS, /* `from file <path>` */
    VALUE_ENV            /* `get <name> from env`: text */
} ValueKind;

typedef struct {
    ValueKind kind;
    SlotType type;     /* VALUE_LITERAL: text, integer, decimal or boolean */
    size_t definition; /* VALUE_SLOT */
} Value;

typedef struct {
    const char *file;
    VariableRegistry *registry;
    Diagnostics *out;
    /* The `for each` loops that are open: the slots each gives its item
     * and its index. */
    uint32_t (*loops)[2];
    size_t loop_count, loop_capacity;
    uint32_t loops_seen; /* how many the file has had so far */
    Borrows borrows;     /* the slots that show a thing some group holds (3.19) */
    Definition *definitions;
    size_t definition_count, definition_capacity;
    Edge *edges;
    size_t edge_count, edge_capacity;
    Pair *pairs;
    size_t pair_count, pair_capacity;
    Flow flow; /* each slot's state; a live slot's tag is its definition */
    SlotEvent *events; /* handed to the table at the end */
    size_t event_count, event_capacity;
    size_t after;      /* the line after which a change of state applies */
    size_t close_line; /* the line where the block being closed ended */
    bool out_of_memory;
    /* The line being read. */
    const char *line;
    const Token *tokens;
    size_t count;
    size_t line_number;
} State;

void types_init(TypeTable *table)
{
    memset(table, 0, sizeof *table);
}

void types_free(TypeTable *table)
{
    free(table->items);
    free(table->events);
    types_init(table);
}

const SlotDefinition *types_find(const TypeTable *table, uint32_t slot, size_t line)
{
    for (size_t i = 0; i < table->count; i++) {
        if (table->items[i].slot == slot && table->items[i].line == line) {
            return &table->items[i];
        }
    }
    return NULL;
}

SlotStatus types_state(const TypeTable *table, uint32_t slot, size_t line,
                       const SlotDefinition **definition)
{
    /* Events are in order of `after`: find the last one that applies. */
    size_t low = 0, high = table->event_count;
    while (low < high) {
        size_t middle = low + (high - low) / 2;
        if (table->events[middle].after < line) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }
    for (size_t i = low; i > 0; i--) {
        const SlotEvent *event = &table->events[i - 1];
        if (event->slot == slot) {
            if (event->status == SLOT_LIVE && definition != NULL) {
                *definition = &table->items[event->definition];
            }
            return (SlotStatus)event->status;
        }
    }
    return SLOT_NONE;
}

const SlotDefinition *types_live(const TypeTable *table, uint32_t slot, size_t line)
{
    const SlotDefinition *definition = NULL;
    return types_state(table, slot, line, &definition) == SLOT_LIVE ? definition : NULL;
}

SlotType type_from_words(const char *line, const Token *tokens, size_t from, size_t to)
{
    static const struct {
        const char *article;
        const char *word;
        SlotType type;
    } types[] = {
        {"a", "number", TYPE_NUMBER},   {"an", "integer", TYPE_INTEGER},
        {"a", "decimal", TYPE_DECIMAL}, {"a", "boolean", TYPE_BOOLEAN},
        {"a", "file", TYPE_FILE},       {"a", "thing", TYPE_THING},
        {"a", "group", TYPE_GROUP},
    };
    if (to - from == 1 && token_is(line, &tokens[from], "text")) {
        return TYPE_TEXT;
    }
    for (size_t i = 0; to - from == 2 && i < sizeof types / sizeof types[0]; i++) {
        if (token_is(line, &tokens[from], types[i].article) &&
            token_is(line, &tokens[from + 1], types[i].word)) {
            return types[i].type;
        }
    }
    return TYPE_NONE;
}

const char *type_name(SlotType type)
{
    switch (type) {
    case TYPE_TEXT:
        return "text";
    case TYPE_NUMBER:
        return "a number";
    case TYPE_INTEGER:
        return "an integer";
    case TYPE_DECIMAL:
        return "a decimal";
    case TYPE_BOOLEAN:
        return "a boolean";
    case TYPE_FILE:
        return "a file";
    case TYPE_THING:
        return "a thing";
    case TYPE_GROUP:
        return "a group";
    case TYPE_NONE:
        break;
    }
    return "no type";
}

static bool is_numeric(SlotType type)
{
    return type == TYPE_NUMBER || type == TYPE_INTEGER || type == TYPE_DECIMAL;
}

/* Makes room for one more item in a growing array. */
static bool grow(State *s, void **items, size_t count, size_t *capacity, size_t item_size)
{
    if (count < *capacity) {
        return true;
    }
    size_t wanted = *capacity ? *capacity * 2 : 16;
    void *bigger = realloc(*items, wanted * item_size);
    if (bigger == NULL) {
        s->out_of_memory = true;
        return false;
    }
    *items = bigger;
    *capacity = wanted;
    return true;
}

static void error(State *s, size_t line, const char *format, ...)
#if defined(__GNUC__)
    __attribute__((format(printf, 3, 4)))
#endif
    ;

static void error(State *s, size_t line, const char *format, ...)
{
    char message[512];
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(message, sizeof message, format, arguments);
    va_end(arguments);
    diagnostics_add(s->out, s->file, line, "%s", message);
}

/* A slot as its source wrote it: `$name`, or `memory N`. */
static const char *slot_text(const State *s, uint32_t slot, char *buffer, size_t size)
{
    const Variable *variable = variables_find_id(s->registry, slot);
    if (variable != NULL) {
        snprintf(buffer, size, "$%s", variable->name);
    } else {
        snprintf(buffer, size, "memory %lu", (unsigned long)slot);
    }
    return buffer;
}

static bool word_at(const State *s, size_t at, const char *word)
{
    return at < s->count && token_is(s->line, &s->tokens[at], word);
}

static bool slot_at(const State *s, size_t at, uint32_t *slot, size_t *used)
{
    return read_slot(s->registry, s->line, s->tokens, s->count, at, slot, used);
}

/* Notes that `slot` has this state after line `after`. */
static void note(State *s, size_t after, uint32_t slot, FlowState state)
{
    if (grow(s, (void **)&s->events, s->event_count, &s->event_capacity, sizeof *s->events)) {
        s->events[s->event_count++] = (SlotEvent){after, slot, (uint8_t)state.status, state.tag};
    }
}

/* The slot's live definition, or false when it isn't surely assigned. */
static bool live_definition(State *s, uint32_t slot, size_t *definition)
{
    FlowState state = flow_get(&s->flow, slot);
    if (state.status != FLOW_LIVE) {
        return false;
    }
    *definition = state.tag;
    return true;
}

static void define(State *s, uint32_t slot, SlotType declared)
{
    if (!grow(s, (void **)&s->definitions, s->definition_count, &s->definition_capacity,
              sizeof *s->definitions)) {
        return;
    }
    char name[128];
    FlowState state = flow_get(&s->flow, slot);
    if (state.status == FLOW_LIVE) {
        error(s, s->line_number, "%s is already assigned.",
              slot_text(s, slot, name, sizeof name));
    } else if (state.status == FLOW_MAYBE) {
        error(s, s->line_number, "%s might already be assigned here.",
              slot_text(s, slot, name, sizeof name));
    }
    flow_set(&s->flow, slot, FLOW_LIVE, (uint32_t)s->definition_count);
    note(s, s->line_number, slot, flow_get(&s->flow, slot));
    s->definitions[s->definition_count++] =
        (Definition){slot, s->line_number, 0, declared, declared, false, false, TYPE_NONE};
}

static void release(State *s, uint32_t slot)
{
    FlowState state = flow_get(&s->flow, slot);
    if (state.status == FLOW_NONE) {
        return;
    }
    if (!flow_owned(&s->flow, slot)) {
        char name[128];
        error(s, s->line_number,
              "%s was assigned outside this block, so it can't be freed or assigned again "
              "inside it.",
              slot_text(s, slot, name, sizeof name));
        return;
    }
    if (state.status == FLOW_LIVE && s->definitions[state.tag].end == 0) {
        s->definitions[state.tag].end = s->line_number;
    }
    flow_set(&s->flow, slot, FLOW_NONE, 0);
    note(s, s->line_number, slot, flow_get(&s->flow, slot));
}

/* Where paths part or meet. */
static void state_changed(void *context, uint32_t slot, FlowState state)
{
    State *s = context;
    note(s, s->after, slot, state);
}

static void state_problem(void *context, FlowProblem problem, uint32_t slot, uint32_t first,
                          uint32_t second)
{
    State *s = context;
    char name[128];
    slot_text(s, slot, name, sizeof name);
    switch (problem) {
    case FLOW_CONFLICT:
        if (grow(s, (void **)&s->pairs, s->pair_count, &s->pair_capacity, sizeof *s->pairs)) {
            s->pairs[s->pair_count++] = (Pair){first, second, s->close_line};
        }
        break;
    case FLOW_LOOP_ASSIGNED:
        error(s, s->close_line, "%s is assigned inside the loop but not freed before it repeats.",
              name);
        break;
    case FLOW_LOOP_FREED:
        error(s, s->close_line,
              "%s is freed inside the loop, so it is missing when the loop repeats.", name);
        break;
    case FLOW_LOOP_MAYBE:
        error(s, s->close_line, "%s might not be assigned when the loop repeats.", name);
        break;
    case FLOW_BLOCK_ASSIGNED:
        error(s, s->close_line, "%s is assigned inside the block but not freed before it ends.",
              name);
        break;
    case FLOW_BLOCK_FREED:
        error(s, s->close_line,
              "%s was assigned outside this block, so it can't be freed or assigned again "
              "inside it.",
              name);
        break;
    case FLOW_BLOCK_MAYBE:
        error(s, s->close_line, "%s might not be assigned when the block ends.", name);
        break;
    }
}

static void add_edge(State *s, size_t source, size_t destination, bool strict)
{
    if (grow(s, (void **)&s->edges, s->edge_count, &s->edge_capacity, sizeof *s->edges)) {
        s->edges[s->edge_count++] = (Edge){source, destination, s->line_number, strict};
    }
}

static void mismatch(State *s, const Definition *d, const char *received)
{
    char name[128];
    error(s, s->line_number, "%s is %s but received %s.",
          slot_text(s, d->slot, name, sizeof name), type_name(d->kind), received);
}

/* Reads the value in tokens[from..to). A form later build steps add, and a
 * slot with no assign, are left unknown. */
static Value classify(State *s, size_t from, size_t to, bool after_from)
{
    Value value = {VALUE_UNKNOWN, TYPE_NONE, 0};
    uint32_t slot;
    switch (value_shape(s->registry, s->line, s->tokens, from, to, after_from, &slot)) {
    case SHAPE_SLOT:
        if (live_definition(s, slot, &value.definition)) {
            value.kind = VALUE_SLOT;
        }
        break;
    case SHAPE_TEXT:
    case SHAPE_BLOCK_QUOTE:
        value = (Value){VALUE_LITERAL, TYPE_TEXT, 0};
        break;
    case SHAPE_INTEGER:
        value = (Value){VALUE_LITERAL, TYPE_INTEGER, 0};
        break;
    case SHAPE_DECIMAL:
        value = (Value){VALUE_LITERAL, TYPE_DECIMAL, 0};
        break;
    case SHAPE_BOOLEAN:
        value = (Value){VALUE_LITERAL, TYPE_BOOLEAN, 0};
        break;
    case SHAPE_INPUT:
        value.kind = VALUE_INPUT;
        break;
    case SHAPE_FILE_PATH:
        value.kind = VALUE_FILE_CONTENTS;
        break;
    case SHAPE_ENV:
        value.kind = VALUE_ENV;
        break;
    case SHAPE_RANDOM: {
        /* Random text and UUIDs are text. A random number is a decimal
         * when it says so or a bound is one, and otherwise as whole as its
         * bounds: a bound that is a slot passes its own type on. */
        RandomRead read;
        size_t bound;
        if (!read_random(s->line, s->tokens, from, to, &read)) {
            break;
        }
        if (read.kind != FNB_RANDOM_INTEGER && read.kind != FNB_RANDOM_DECIMAL) {
            value.kind = VALUE_ENV;
            break;
        }
        value = (Value){VALUE_LITERAL,
                        read.kind == FNB_RANDOM_DECIMAL ? TYPE_DECIMAL : TYPE_INTEGER, 0};
        for (int side = 0; side < 2 && value.type == TYPE_INTEGER; side++) {
            size_t at = side == 0 ? read.first_from : read.second_from;
            size_t end = side == 0 ? read.first_to : read.second_to;
            switch (value_shape(s->registry, s->line, s->tokens, at, end, false, &slot)) {
            case SHAPE_DECIMAL:
                value.type = TYPE_DECIMAL;
                break;
            case SHAPE_SLOT:
                if (live_definition(s, slot, &bound) && value.kind == VALUE_LITERAL &&
                    is_numeric(s->definitions[bound].kind)) {
                    value.kind = VALUE_SLOT;
                    value.definition = bound;
                } else if (live_definition(s, slot, &bound) &&
                           s->definitions[bound].kind == TYPE_DECIMAL) {
                    value.definition = bound; /* of two slots, a decimal one decides */
                }
                break;
            default:
                break;
            }
        }
        if (value.type == TYPE_DECIMAL) {
            value.kind = VALUE_LITERAL;
        }
        break;
    }
    case SHAPE_PROPERTY: /* its type is known only when the program runs */
    case SHAPE_LATER:
        break;
    }
    return value;
}

/* An untyped slot takes its type from its first value. */
static void adopt(State *s, size_t destination, const Value *value)
{
    Definition *d = &s->definitions[destination];
    if (value->kind == VALUE_INPUT || value->kind == VALUE_FILE_CONTENTS ||
        value->kind == VALUE_ENV) {
        d->kind = TYPE_TEXT;
    } else if (value->kind == VALUE_LITERAL) {
        if (is_numeric(value->type)) {
            d->kind = TYPE_NUMBER;
            d->decimal = value->type == TYPE_DECIMAL;
        } else {
            d->kind = value->type;
        }
    } else {
        const Definition *source = &s->definitions[value->definition];
        if (source->kind == TYPE_NONE) {
            d->unknown = true;
        } else if (source->kind == TYPE_FILE) {
            /* A file is never inferred: it could mean its path or its contents. */
            char name[128];
            error(s, s->line_number,
                  "%s needs a type first: \"as text\" takes the file's contents, and \"as a "
                  "file\" its path.",
                  slot_text(s, d->slot, name, sizeof name));
            d->unknown = true;
        } else {
            d->kind = source->kind;
            if (source->kind == TYPE_NUMBER) {
                add_edge(s, value->definition, destination, false);
            }
        }
    }
}

/* A number slot's value reaches another number slot. */
static void numeric_flow(State *s, size_t destination, size_t source)
{
    Definition *d = &s->definitions[destination];
    const Definition *from = &s->definitions[source];
    if (d->kind == TYPE_NUMBER) {
        if (from->kind == TYPE_NUMBER) {
            add_edge(s, source, destination, false);
        } else if (from->kind == TYPE_DECIMAL) {
            d->decimal = true;
        }
    } else if (d->kind == TYPE_INTEGER) {
        if (from->kind == TYPE_DECIMAL) {
            mismatch(s, d, "a decimal");
        } else if (from->kind == TYPE_NUMBER) {
            add_edge(s, source, destination, true);
        }
    }
}

/* A number literal reaches a number slot through `to` or arithmetic. */
static void numeric_literal(State *s, size_t destination, SlotType literal)
{
    Definition *d = &s->definitions[destination];
    if (literal == TYPE_DECIMAL) {
        if (d->kind == TYPE_NUMBER) {
            d->decimal = true;
        } else if (d->kind == TYPE_INTEGER) {
            mismatch(s, d, "a decimal");
        }
    }
}

static const char *literal_name(SlotType literal)
{
    return is_numeric(literal) ? "a number" : type_name(literal);
}

static void set_to(State *s, size_t destination, const Value *value)
{
    Definition *d = &s->definitions[destination];
    if (value->kind == VALUE_UNKNOWN) {
        d->unknown = d->unknown || d->kind == TYPE_NONE;
        return;
    }
    if (d->kind == TYPE_NONE) {
        adopt(s, destination, value);
        return;
    }
    if (value->kind == VALUE_ENV) {
        /* An environment variable is text; a number or a file takes it with `from`. */
        if (d->kind != TYPE_TEXT) {
            mismatch(s, d, type_name(TYPE_TEXT));
        }
        return;
    }
    if (value->kind == VALUE_LITERAL) {
        /* A literal set into a typed slot is read as that type. */
        if (d->kind == TYPE_TEXT || d->kind == TYPE_FILE) {
            return;
        }
        if (is_numeric(d->kind) && is_numeric(value->type)) {
            numeric_literal(s, destination, value->type);
        } else if (d->kind != value->type) {
            mismatch(s, d, literal_name(value->type));
        }
        return;
    }
    const Definition *source = &s->definitions[value->definition];
    if (source->kind == TYPE_NONE) {
        return;
    }
    if (is_numeric(d->kind) && is_numeric(source->kind)) {
        numeric_flow(s, destination, value->definition);
    } else if (d->kind != source->kind) {
        mismatch(s, d, type_name(source->kind));
    }
}

/* `from` converts by the table in specification.md 3.4. */
static void set_from(State *s, size_t destination, const Value *value)
{
    Definition *d = &s->definitions[destination];
    if (value->kind == VALUE_UNKNOWN) {
        d->unknown = d->unknown || d->kind == TYPE_NONE;
        return;
    }
    if (d->kind == TYPE_NONE) {
        adopt(s, destination, value);
        return;
    }

    SlotType source = TYPE_TEXT; /* a line of input is text */
    if (value->kind == VALUE_FILE_CONTENTS) {
        source = TYPE_FILE; /* only text can take a file's contents */
    } else if (value->kind == VALUE_LITERAL) {
        source = value->type;
    } else if (value->kind == VALUE_SLOT) {
        source = s->definitions[value->definition].kind;
        if (source == TYPE_NONE) {
            return;
        }
    }

    if (is_numeric(d->kind) && is_numeric(source)) {
        if (value->kind == VALUE_SLOT) {
            if (d->kind == TYPE_NUMBER) {
                numeric_flow(s, destination, value->definition);
            }
        } else if (d->kind == TYPE_NUMBER && source == TYPE_DECIMAL) {
            d->decimal = true;
        }
    } else if (source == TYPE_TEXT) {
        /* Text converts to every type; a number read from text is only
         * known while running, so it is a decimal. */
        if (d->kind == TYPE_NUMBER) {
            d->decimal = true;
        }
    } else if (d->kind != TYPE_TEXT && d->kind != source) {
        error(s, s->line_number, "can't convert %s to %s.", type_name(source),
              type_name(d->kind));
    }
}

static void statement_assign(State *s, size_t at)
{
    uint32_t slot;
    size_t used;
    if (!slot_at(s, at + 1, &slot, &used)) {
        error(s, s->line_number, "\"assign\" needs a slot, such as $name or memory 1.");
        return;
    }
    size_t next = at + 1 + used;
    if (next == s->count) {
        define(s, slot, TYPE_NONE);
        return;
    }
    if (!word_at(s, next, "as")) {
        error(s, s->line_number, "\"assign\" needs \"as\" before the type.");
        return;
    }

    size_t first = next + 1;
    size_t n = s->count - first;
    SlotType type = type_from_words(s->line, s->tokens, first, n > 2 ? first + 2 : s->count);
    /* Only a group says more: `a group of <type>`. */
    if (n > 2 && !(type == TYPE_GROUP && n >= 4 && word_at(s, first + 2, "of"))) {
        type = TYPE_NONE;
    }
    if (type == TYPE_NONE) {
        error(s, s->line_number,
              "\"as\" needs a type: text, a number, an integer, a decimal, a boolean, a "
              "file, a thing or a group.");
        return;
    }
    /* What a group holds, when it says so and this pass knows the type
     * (3.19); phase 1 refuses the groups it can't write yet. */
    SlotType item = TYPE_NONE;
    if (type == TYPE_GROUP && n == 4) {
        item = item_type_from_word(s->line, &s->tokens[first + 3]);
    }
    size_t made = s->definition_count;
    define(s, slot, type);
    if (s->definition_count > made) {
        s->definitions[made].item = item;
    }
}

/* `for each <type> in <group> do`: the loop gives two slots of its own
 * their values, the item and its index, for as long as its body runs. */
static void open_for_each(State *s, const Token *tokens, size_t from, size_t to)
{
    uint32_t base = s->registry->highest_id + 2 * s->loops_seen++;
    uint32_t item = base + 1, index = base + 2;
    SlotType type = from < to ? item_type_from_word(s->line, &tokens[from]) : TYPE_NONE;
    size_t noted = s->event_count;
    define(s, item, type != TYPE_NONE ? type : TYPE_TEXT);
    define(s, index, TYPE_INTEGER);
    /* Unlike an assign's slot, these are read on the loop's own line, by a
     * body of one statement. */
    for (size_t i = noted; i < s->event_count; i++) {
        s->events[i].after = s->line_number - 1;
    }
    if (grow(s, (void **)&s->loops, s->loop_count, &s->loop_capacity, sizeof *s->loops)) {
        s->loops[s->loop_count][0] = item;
        s->loops[s->loop_count++][1] = index;
    }
    s->registry->this_slot = item;
    s->registry->this_index = index;
    flow_while(&s->flow);
}

static void close_for_each(State *s, const FlowHandler *handler)
{
    flow_end(&s->flow, handler);
    if (s->loop_count == 0) {
        return;
    }
    s->loop_count--;
    release(s, s->loops[s->loop_count][0]);
    release(s, s->loops[s->loop_count][1]);
    s->registry->this_slot = s->loop_count > 0 ? s->loops[s->loop_count - 1][0] : 0;
    s->registry->this_index = s->loop_count > 0 ? s->loops[s->loop_count - 1][1] : 0;
}

static void statement_set(State *s, size_t at)
{
    uint32_t slot;
    size_t used;
    if (!slot_at(s, at + 1, &slot, &used)) {
        return; /* `set name of …` and `set the …` belong to later steps */
    }
    size_t connector = at + 1 + used;
    bool from = word_at(s, connector, "from");
    if (!from && !word_at(s, connector, "to")) {
        error(s, s->line_number, "\"set\" needs \"to\" or \"from\" after the slot.");
        return;
    }
    if (connector + 1 >= s->count) {
        error(s, s->line_number, "\"set\" needs a value after \"%s\".", from ? "from" : "to");
        return;
    }
    bool unsafe = from && word_at(s, connector + 1, "unsafe") &&
                  word_at(s, connector + 2, "query");
    if (unsafe || (from && word_at(s, connector + 1, "query"))) {
        /* A query gives a group of things, and a slot with no type yet
         * becomes one (3.19). */
        size_t rows;
        if (live_definition(s, slot, &rows) && s->definitions[rows].kind == TYPE_NONE) {
            s->definitions[rows].kind = TYPE_GROUP;
            s->definitions[rows].item = TYPE_THING;
        }
        return;
    }
    if (from && word_at(s, connector + 1, "request")) {
        /* A request's reply is a thing, and a slot with no type yet
         * becomes one (3.21). */
        size_t reply;
        if (live_definition(s, slot, &reply) && s->definitions[reply].kind == TYPE_NONE) {
            s->definitions[reply].kind = TYPE_THING;
        }
        return;
    }
    Value value = classify(s, connector + 1, s->count, from);
    if (!from && connector + 3 == s->count && word_at(s, connector + 1, "changed") &&
        word_at(s, connector + 2, "rows")) {
        value = (Value){VALUE_LITERAL, TYPE_INTEGER, 0}; /* `changed rows` is a count */
    }
    if (!from && (s->count == connector + 4 || s->count == connector + 5) &&
        word_at(s, connector + 2, "of") && word_at(s, connector + 3, "attempt") &&
        (word_at(s, connector + 1, "message") || word_at(s, connector + 1, "line"))) {
        /* What an attempt caught: its message is text and its line a number. */
        value = (Value){VALUE_LITERAL,
                        word_at(s, connector + 1, "line") ? TYPE_INTEGER : TYPE_TEXT, 0};
    }
    size_t destination;
    if (!live_definition(s, slot, &destination)) {
        return;
    }
    if (from) {
        set_from(s, destination, &value);
    } else {
        set_to(s, destination, &value);
    }
}

static void statement_arithmetic(State *s, size_t at, Keyword verb)
{
    size_t slot_index, value_from, value_to;
    uint32_t slot;
    size_t used;
    if (verb == KW_ADD || verb == KW_SUBTRACT) {
        /* add <value> to <slot>, subtract <value> from <slot> */
        if (s->count >= 1 && s->tokens[s->count - 1].kind == TOKEN_NAME) {
            slot_index = s->count - 1;
        } else if (s->count >= 2) {
            slot_index = s->count - 2;
        } else {
            return;
        }
        if (slot_index < at + 3 || !slot_at(s, slot_index, &slot, &used) ||
            slot_index + used != s->count ||
            !word_at(s, slot_index - 1, verb == KW_ADD ? "to" : "from")) {
            return;
        }
        value_from = at + 1;
        value_to = slot_index - 1;
    } else {
        /* multiply <slot> by <value>, divide <slot> by <value> */
        if (!slot_at(s, at + 1, &slot, &used) || !word_at(s, at + 1 + used, "by") ||
            at + 2 + used >= s->count) {
            return;
        }
        value_from = at + 2 + used;
        value_to = s->count;
    }

    size_t destination;
    if (!live_definition(s, slot, &destination)) {
        return;
    }
    Definition *d = &s->definitions[destination];
    if (d->kind == TYPE_NONE || d->kind == TYPE_GROUP) {
        return; /* `add` to a group appends (specification.md 3.19) */
    }
    if (!is_numeric(d->kind)) {
        char name[128];
        error(s, s->line_number, "\"%s\" needs a number slot, but %s is %s.",
              keyword_text(verb), slot_text(s, d->slot, name, sizeof name),
              type_name(d->kind));
        return;
    }

    Value value = classify(s, value_from, value_to, false);
    if (value.kind == VALUE_ENV) {
        error(s, s->line_number, "\"%s\" needs a number, but received %s.", keyword_text(verb),
              type_name(TYPE_TEXT));
        return;
    }
    if (value.kind == VALUE_LITERAL) {
        if (!is_numeric(value.type)) {
            error(s, s->line_number, "\"%s\" needs a number, but received %s.",
                  keyword_text(verb), type_name(value.type));
            return;
        }
        numeric_literal(s, destination, value.type);
    } else if (value.kind == VALUE_SLOT) {
        SlotType source = s->definitions[value.definition].kind;
        if (source != TYPE_NONE && !is_numeric(source)) {
            error(s, s->line_number, "\"%s\" needs a number, but received %s.",
                  keyword_text(verb), type_name(source));
            return;
        }
        if (source != TYPE_NONE) {
            numeric_flow(s, destination, value.definition);
        }
    }
    if (verb == KW_DIVIDE && d->kind == TYPE_NUMBER) {
        d->decimal = true;
    }
}

/* Reads the statement the line's tokens hold. */
static SlotType kind_of(State *s, uint32_t slot);
static bool last_slot(const State *s, const char *word, uint32_t *slot);

static void read_statement(State *s)
{
    KeywordMatch match;
    if (s->count == 0 || !registry_match(s->line, s->tokens, s->count, 0, &match)) {
        return;
    }
    uint32_t slot, other;
    size_t used;
    switch (match.keyword) {
    case KW_ASSIGN:
        statement_assign(s, 0);
        if (slot_at(s, 1, &slot, &used)) {
            borrows_set(&s->borrows, slot, 0);
        }
        break;
    case KW_SET:
        statement_set(s, 0);
        /* set <thing> from index <place> of <group>: the slot shows the
         * group's thing from here. */
        if (slot_at(s, 1, &slot, &used) && word_at(s, 2 + used, "index") &&
            kind_of(s, slot) == TYPE_THING && last_slot(s, "of", &other) &&
            kind_of(s, other) == TYPE_GROUP) {
            borrows_set(&s->borrows, slot, other);
        }
        break;
    case KW_ADD:
        /* add <thing> to <group>: the same. */
        if (slot_at(s, 1, &slot, &used) && kind_of(s, slot) == TYPE_THING &&
            last_slot(s, "to", &other) && kind_of(s, other) == TYPE_GROUP) {
            borrows_set(&s->borrows, slot, other);
            break;
        }
        statement_arithmetic(s, 0, match.keyword);
        break;
    case KW_SUBTRACT:
    case KW_MULTIPLY:
    case KW_DIVIDE:
        statement_arithmetic(s, 0, match.keyword);
        break;
    case KW_EXTRACT:
        /* extract … to <thing>: the slot's own from here. */
        if (last_slot(s, "to", &other)) {
            borrows_set(&s->borrows, other, 0);
        }
        break;
    case KW_FREE:
    case KW_CLEAR:
        if (slot_at(s, 1, &slot, &used)) {
            /* The slots that show a group's things are freed with it. */
            while (kind_of(s, slot) == TYPE_GROUP && borrows_take(&s->borrows, slot, &other)) {
                if (flow_get(&s->flow, other).status == FLOW_LIVE) {
                    release(s, other);
                }
            }
            borrows_set(&s->borrows, slot, 0);
            release(s, slot);
        }
        break;
    default:
        break;
    }
}

/* The type the slot has now; TYPE_NONE when it isn't assigned. */
static SlotType kind_of(State *s, uint32_t slot)
{
    size_t definition;
    return live_definition(s, slot, &definition) ? s->definitions[definition].kind : TYPE_NONE;
}

/* The slot that ends the line, when `word` stands before it. */
static bool last_slot(const State *s, const char *word, uint32_t *slot)
{
    size_t used;
    for (size_t length = 1; length <= 2 && length + 1 < s->count; length++) {
        size_t at = s->count - length;
        if (slot_at(s, at, slot, &used) && used == length && word_at(s, at - 1, word)) {
            return true;
        }
    }
    return false;
}

/* Follows the blocks one line opens and closes, and reads its statement. */
static void read_events(State *s, const BlockTracker *blocks, const Token *tokens, size_t count)
{
    FlowHandler handler = {s, state_problem, state_changed};
    for (size_t i = 0; i < blocks->event_count; i++) {
        const BlockEvent *event = &blocks->events[i];
        switch (event->kind) {
        case BLOCK_IF:
            flow_if(&s->flow);
            break;
        case BLOCK_WHILE:
            flow_while(&s->flow);
            break;
        case BLOCK_FOR:
            open_for_each(s, tokens, event->from, event->to);
            break;
        case BLOCK_CLOSE_FOR:
            s->after = event->line;
            s->close_line = event->line;
            close_for_each(s, &handler);
            break;
        case BLOCK_NONBLOCKING:
        case BLOCK_REQUEST:
        case BLOCK_ERROR:
        case BLOCK_ROUTE:
            flow_block(&s->flow);
            break;
        case BLOCK_ATTEMPT:
            flow_attempt(&s->flow);
            break;
        case BLOCK_ELSE:
            s->after = event->line - 1;
            flow_else(&s->flow, &handler);
            break;
        case BLOCK_CLOSE_IF:
        case BLOCK_CLOSE_WHILE:
        case BLOCK_CLOSE_ATTEMPT:
        case BLOCK_CLOSE_ERROR:
        case BLOCK_CLOSE_NONBLOCKING:
        case BLOCK_CLOSE_REQUEST:
        case BLOCK_CLOSE_ROUTE:
            s->after = event->line;
            s->close_line = event->line;
            flow_end(&s->flow, &handler);
            break;
        case BLOCK_STATEMENT:
            s->tokens = tokens + event->from;
            s->count = count - event->from;
            read_statement(s);
            break;
        default:
            break;
        }
    }
}

/* Gives the assigns that meet where branches join one type: an untyped one
 * takes the other's, and numbers become integers or decimals together. */
static void join_pairs(State *s)
{
    bool changed = true;
    while (changed) {
        changed = false;
        for (size_t i = 0; i < s->pair_count; i++) {
            Definition *a = &s->definitions[s->pairs[i].first];
            Definition *b = &s->definitions[s->pairs[i].second];
            if (a->kind == TYPE_NONE && b->kind != TYPE_NONE) {
                a->kind = b->kind;
                a->unknown = b->unknown;
                changed = true;
            } else if (b->kind == TYPE_NONE && a->kind != TYPE_NONE) {
                b->kind = a->kind;
                b->unknown = a->unknown;
                changed = true;
            }
        }
    }
    for (size_t i = 0; i < s->pair_count; i++) {
        size_t first = s->pairs[i].first, second = s->pairs[i].second;
        Definition *a = &s->definitions[first];
        Definition *b = &s->definitions[second];
        if (a->kind == TYPE_NUMBER && b->kind == TYPE_NUMBER) {
            s->line_number = s->pairs[i].line;
            add_edge(s, first, second, false);
            add_edge(s, second, first, false);
        } else if (a->kind == TYPE_NUMBER && b->kind == TYPE_DECIMAL) {
            a->decimal = true;
        } else if (b->kind == TYPE_NUMBER && a->kind == TYPE_DECIMAL) {
            b->decimal = true;
        }
    }
}

/* Spreads "must be a decimal" along the edges until nothing changes, then
 * reports each integer that would receive a decimal. */
static void resolve_numbers(State *s)
{
    bool changed = true;
    while (changed) {
        changed = false;
        for (size_t i = 0; i < s->edge_count; i++) {
            Definition *destination = &s->definitions[s->edges[i].destination];
            if (!s->edges[i].strict && s->definitions[s->edges[i].source].decimal &&
                !destination->decimal) {
                destination->decimal = true;
                changed = true;
            }
        }
    }
    for (size_t i = 0; i < s->edge_count; i++) {
        if (s->edges[i].strict && s->definitions[s->edges[i].source].decimal) {
            const Definition *d = &s->definitions[s->edges[i].destination];
            char name[128];
            error(s, s->edges[i].line, "%s is %s but received a decimal.",
                  slot_text(s, d->slot, name, sizeof name), type_name(d->kind));
        }
    }
}

size_t infer_types(const char *file, const char *source, size_t length,
                   VariableRegistry *registry, TypeTable *table, Diagnostics *out)
{
    size_t before = out->count;
    types_free(table);

    State s;
    memset(&s, 0, sizeof s);
    s.file = file;
    s.registry = registry;
    s.out = out;
    flow_init(&s.flow);
    BlockTracker blocks;
    blocks_init(&blocks, file, NULL);

    TokenList tokens;
    token_list_init(&tokens);
    LineReader reader;
    line_reader_init(&reader, source, length);
    const char *text;
    size_t text_length;
    bool in_block_quote = false;

    while (!s.out_of_memory && next_line(&reader, &text, &text_length)) {
        if (in_block_quote) {
            in_block_quote = !line_is_end_quote(text, text_length, &tokens);
            continue;
        }
        LexResult result = lex_line(text, text_length, &tokens);
        if (result == LEX_OUT_OF_MEMORY) {
            s.out_of_memory = true;
            break;
        }
        if (result != LEX_OK || tokens.count == 0 ||
            token_is(text, &tokens.items[0], "comment")) {
            continue;
        }
        s.line = text;
        s.line_number = reader.number;
        blocks_line(&blocks, reader.number, text, tokens.items, tokens.count);
        read_events(&s, &blocks, tokens.items, tokens.count);
        in_block_quote = tokens_open_block_quote(text, tokens.items, tokens.count);
    }
    blocks_finish(&blocks);
    read_events(&s, &blocks, NULL, 0);
    if (blocks.out_of_memory || s.flow.out_of_memory) {
        s.out_of_memory = true;
    }
    blocks_free(&blocks);
    flow_free(&s.flow);

    join_pairs(&s);
    resolve_numbers(&s);

    table->items = s.definition_count ? malloc(s.definition_count * sizeof *table->items) : NULL;
    if (s.definition_count > 0 && table->items == NULL) {
        s.out_of_memory = true;
    } else {
        table->capacity = s.definition_count;
        for (size_t i = 0; i < s.definition_count; i++) {
            const Definition *d = &s.definitions[i];
            SlotType type = d->kind;
            if (type == TYPE_NUMBER) {
                type = d->decimal ? TYPE_DECIMAL : TYPE_INTEGER;
            } else if (type == TYPE_NONE && !d->unknown) {
                char name[128];
                error(&s, d->line, "%s has no type. Give it one with \"as\", or set a value.",
                      slot_text(&s, d->slot, name, sizeof name));
            }
            table->items[table->count++] =
                (SlotDefinition){d->slot, d->line, d->end, d->declared, type, d->item};
        }
    }

    if (s.out_of_memory) {
        out->out_of_memory = true;
    }
    /* Assigns that meet where branches join must have ended with one type. */
    for (size_t i = 0; i < s.pair_count && table->count == s.definition_count; i++) {
        SlotType first = table->items[s.pairs[i].first].type;
        SlotType second = table->items[s.pairs[i].second].type;
        if (first != second && first != TYPE_NONE && second != TYPE_NONE) {
            char name[128];
            error(&s, s.pairs[i].line, "%s is %s in one branch but %s in the other.",
                  slot_text(&s, table->items[s.pairs[i].first].slot, name, sizeof name),
                  type_name(first), type_name(second));
        }
    }
    table->events = s.events;
    table->event_count = s.event_count;
    table->event_capacity = s.event_capacity;
    registry->this_slot = registry->this_index = 0;
    borrows_free(&s.borrows);
    free(s.loops);
    free(s.definitions);
    free(s.edges);
    free(s.pairs);
    token_list_free(&tokens);
    return out->count - before;
}
