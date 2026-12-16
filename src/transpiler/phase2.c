#include "phase2.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "blocks.h"
#include "first_word.h"
#include "contexts.h"
#include "flow.h"
#include "fnb.h"
#include "lexer.h"
#include "lines.h"
#include "registry.h"
#include "routes.h"
#include "types.h"
#include "values.h"
#include "borrows.h"
#include "variables.h"

typedef enum {
    VALUE_BAD,
    VALUE_READ,
    VALUE_LITERAL,
    VALUE_BLOCK_QUOTE,
    VALUE_INPUT,
    VALUE_FILE_PATH, /* `file <path>`; from..to are the path's tokens */
    VALUE_ENV        /* text read from the environment or the request: `source`
                        says which, and tokens[from] is its name if `named` */
} ValueKind;

typedef enum { LITERAL_TEXT, LITERAL_INTEGER, LITERAL_DECIMAL, LITERAL_BOOLEAN } LiteralShape;

typedef struct {
    ValueKind kind;
    uint32_t slot;      /* VALUE_READ */
    SlotType type;      /* VALUE_READ */
    LiteralShape shape; /* VALUE_LITERAL */
    size_t from, to;    /* VALUE_LITERAL: its tokens */
    unsigned source;    /* VALUE_ENV: an FNB_SOURCE code */
    bool named;         /* VALUE_ENV: the source has a name */
    size_t names_end;   /* a property: where its names end and its thing's slot starts */
    uint64_t operand;   /* a random value: its operand, ready to emit */
} Value;

typedef struct {
    uint64_t *items;
    size_t count;
    size_t capacity;
} Operands;

typedef struct {
    const char *file;
    const size_t *line_map;
    size_t line_count;
    Diagnostics *out;
    FnbWriter writer;
    /* Each slot's state. An assigned slot's tag is its SlotType in the low
     * byte and, for a file, the number of its handle above that. */
    Flow flow;
    /* File handles: what each is used for, so its assign can say how to
     * open it (5.6). Handles that meet where branches join share a parent. */
    struct FileHandle *handles;
    size_t handle_count, handle_capacity;
    /* The contexts the program runs in, and what they may not do (3.15). */
    Contexts contexts;
    /* Every attempt read so far (3.22). */
    struct AttemptLabel *attempts;
    size_t attempt_count, attempt_capacity;
    size_t attempts_ended;
    /* The label of every non-blocking block read so far. */
    struct BlockLabel *labels;
    size_t label_count, label_capacity;
    /* The names phase 1 gave the slots, so errors can use them; NULL when
     * the text was written as .festl. */
    const VariableRegistry *names;
    RouteSet routes; /* the paths of the `on route` blocks so far, by line */
    /* The blocks that are open, innermost last: which loop a `stop loop`
     * means, and which groups are being looped over (3.19). */
    struct Open *open;
    size_t open_count, open_capacity;
    Borrows borrows; /* the slots that show a thing some group holds (3.19) */
    /* What turns the PRINT opcode of the block quote being read into the
     * one its statement wants: 0, or OP_RESPOND_FROM_PRINT. */
    unsigned quote_base;
    bool out_of_memory;
    /* The line being read. */
    const char *line;
    size_t line_length;
    const Token *tokens;
    size_t count;
    size_t line_number;
    TokenList *scratch; /* for what a statement lexes within its line */
} Phase2;

struct Open {
    enum { OPEN_IF, OPEN_LOOP, OPEN_CONTEXT, OPEN_ATTEMPT } kind;
    size_t instruction; /* the one that opened it */
    size_t flow_depth;  /* how many blocks the flow had open before it */
    uint32_t group, item, index; /* a `for each` loop's; 0 for others */
};

struct AttemptLabel {
    char label[64];     /* lowercase; empty for none */
    size_t instruction; /* its ATTEMPT */
    size_t context;     /* the instruction that opens the context it sits in */
    size_t line;
    bool closed;
    size_t ended; /* closed: its place among the attempts that have ended */
};

struct BlockLabel {
    char label[64];     /* lowercase */
    size_t instruction; /* the block's NONBLOCKING */
    size_t line;        /* where it starts, in the source's own numbers */
};

struct FileHandle {
    size_t parent;      /* itself, or a handle it was joined with */
    size_t instruction; /* its MEMORY_ASSIGN_FILE */
    uint16_t uses;      /* FNB_FILE_READ and the like */
};

static void error(Phase2 *p, const char *format, ...)
#if defined(__GNUC__)
    __attribute__((format(printf, 2, 3)))
#endif
    ;

static void error(Phase2 *p, const char *format, ...)
{
    char message[512];
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(message, sizeof message, format, arguments);
    va_end(arguments);
    size_t line = p->line_number;
    if (p->line_map != NULL && line >= 1 && line <= p->line_count) {
        line = p->line_map[line - 1];
    }
    diagnostics_add(p->out, p->file, line, "%s", message);
}

/* Adds one instruction, and shows it to the context rules. */
static void emit(Phase2 *p, uint16_t opcode, uint16_t flags, const uint64_t *operands,
                 size_t count)
{
    size_t index = fnb_instruction_count(&p->writer);
    fnb_emit(&p->writer, opcode, flags, operands, count);
    contexts_instruction(&p->contexts, index, opcode, flags, operands, count);
}

/* A slot as the source wrote it: `$name` when phase 1 named it. */
static const char *slot_text(const Phase2 *p, uint32_t slot, char *buffer, size_t size)
{
    const Variable *variable = p->names != NULL ? variables_find_id(p->names, slot) : NULL;
    if (variable != NULL) {
        snprintf(buffer, size, "$%s", variable->name);
    } else if (p->names != NULL && slot > p->names->highest_id) {
        /* The slots phase 1 gave a `for each` loop: its item, then its index. */
        snprintf(buffer, size, "%s",
                 (slot - p->names->highest_id) % 2 == 1 ? "\"this\"" : "\"this index\"");
    } else {
        snprintf(buffer, size, "memory %lu", (unsigned long)slot);
    }
    return buffer;
}

static void not_yet(Phase2 *p, const char *what)
{
    error(p, "\"%s\" can't be compiled yet.", what);
}

static bool word_at(const Phase2 *p, size_t at, const char *word)
{
    return at < p->count && token_is(p->line, &p->tokens[at], word);
}

/* Reads `memory N` at tokens[at]. .festl has no names. */
static bool slot_in(const char *line, const Token *tokens, size_t count, size_t at,
                    uint32_t *slot)
{
    if (at + 1 >= count || !token_is(line, &tokens[at], "memory") ||
        tokens[at + 1].kind != TOKEN_NUMBER) {
        return false;
    }
    *slot = slot_number(line + tokens[at + 1].start, tokens[at + 1].length);
    return *slot != 0;
}

static bool slot_at(const Phase2 *p, size_t at, uint32_t *slot)
{
    return slot_in(p->line, p->tokens, p->count, at, slot);
}

/* The slot's type, or an error and false when it isn't surely assigned. */
static bool live_type(Phase2 *p, uint32_t slot, SlotType *type)
{
    FlowState state = flow_get(&p->flow, slot);
    if (state.status != FLOW_LIVE) {
        error(p, state.status == FLOW_MAYBE ? "memory %lu might not be assigned here."
                                            : "memory %lu isn't assigned.",
              (unsigned long)slot);
        return false;
    }
    *type = (SlotType)(state.tag & 0xFF);
    return true;
}

/* The handle that stands for `handle` and every one joined with it. */
static size_t handle_root(const Phase2 *p, size_t handle)
{
    while (p->handles[handle].parent != handle) {
        handle = p->handles[handle].parent;
    }
    return handle;
}

/* Notes one more use of the file slot's handle. */
static void use_file(Phase2 *p, uint32_t slot, uint16_t use)
{
    FlowState state = flow_get(&p->flow, slot);
    size_t handle = state.tag >> 8;
    if (state.status == FLOW_LIVE && handle < p->handle_count) {
        p->handles[handle_root(p, handle)].uses |= use;
    }
}

static unsigned code_of(SlotType type)
{
    switch (type) {
    case TYPE_TEXT:
        return FNB_TEXT;
    case TYPE_INTEGER:
        return FNB_INTEGER;
    case TYPE_DECIMAL:
        return FNB_DECIMAL;
    case TYPE_BOOLEAN:
        return FNB_BOOLEAN;
    case TYPE_FILE:
        return FNB_FILE;
    case TYPE_THING:
        return FNB_THING;
    case TYPE_GROUP:
        return FNB_GROUP;
    default:
        return 0;
    }
}

static void open_push(Phase2 *p, int kind, uint32_t group, uint32_t item, uint32_t index)
{
    if (p->open_count == p->open_capacity) {
        size_t capacity = p->open_capacity ? p->open_capacity * 2 : 16;
        struct Open *open = realloc(p->open, capacity * sizeof *open);
        if (open == NULL) {
            p->out_of_memory = true;
            return;
        }
        p->open = open;
        p->open_capacity = capacity;
    }
    p->open[p->open_count++] = (struct Open){
        kind, fnb_instruction_count(&p->writer), flow_depth(&p->flow), group, item, index};
}

static void emit1(Phase2 *p, unsigned opcode, unsigned flags, uint64_t a)
{
    emit(p, (uint16_t)opcode, (uint16_t)flags, &a, 1);
}

static void emit3(Phase2 *p, unsigned opcode, unsigned flags, uint64_t a, uint64_t b, uint64_t c)
{
    uint64_t operands[3] = {a, b, c};
    emit(p, (uint16_t)opcode, (uint16_t)flags, operands, 3);
}

static void emit2(Phase2 *p, unsigned opcode, unsigned flags, uint64_t a, uint64_t b)
{
    uint64_t operands[2] = {a, b};
    emit(p, (uint16_t)opcode, (uint16_t)flags, operands, 2);
}

static void mismatch(Phase2 *p, uint32_t slot, SlotType type, const char *received)
{
    error(p, "memory %lu is %s but received %s.", (unsigned long)slot, type_name(type),
          received);
}

static const char *shape_name(LiteralShape shape)
{
    return shape == LITERAL_TEXT ? "text" : shape == LITERAL_BOOLEAN ? "a boolean" : "a number";
}

static SlotType shape_type(LiteralShape shape)
{
    switch (shape) {
    case LITERAL_INTEGER:
        return TYPE_INTEGER;
    case LITERAL_DECIMAL:
        return TYPE_DECIMAL;
    case LITERAL_BOOLEAN:
        return TYPE_BOOLEAN;
    case LITERAL_TEXT:
        break;
    }
    return TYPE_TEXT;
}

/* Reads `get memory N as <type>` in tokens[from..to), checking the type
 * against the slot. Returns 0 when the tokens are no read, 1 for a good
 * read, and -1 after reporting an error. */
static int read_get(Phase2 *p, const char *line, const Token *tokens, size_t from, size_t to,
                    uint32_t *slot, SlotType *type)
{
    if (to - from < 5 || !token_is(line, &tokens[from], "get") ||
        !slot_in(line, tokens, to, from + 1, slot) || !token_is(line, &tokens[from + 3], "as")) {
        return 0;
    }
    SlotType written = type_from_words(line, tokens, from + 4, to);
    if (written == TYPE_NONE || written == TYPE_NUMBER) {
        return 0;
    }
    if (!live_type(p, *slot, type)) {
        return -1;
    }
    if (*type != written) {
        error(p, "memory %lu is %s, but this line reads it as %s.", (unsigned long)*slot,
              type_name(*type), type_name(written));
        return -1;
    }
    return 1;
}

/* Whether tokens[at] can name a property; reports it when not. */
static bool property_word(Phase2 *p, size_t at)
{
    const Token *name = &p->tokens[at];
    if (fnb_property_word(p->line + name->start, name->length) &&
        memchr(p->line + name->start, '.', name->length) == NULL) {
        return true;
    }
    error(p, "a property's name is one word of letters, digits, \"_\" and \"-\", and not a "
             "word that conditions use, such as \"and\".");
    return false;
}

/* Whether the names in tokens[from..slot_from), with `of` after each, make
 * a path a property can have; reports it when not. */
static bool property_names(Phase2 *p, size_t from, size_t slot_from)
{
    char path[256];
    for (size_t at = from; at < slot_from;
         at += property_name_width(p->line, p->tokens, at, slot_from)) {
        if (!property_word(p, at)) {
            return false;
        }
    }
    if (property_path(p->line, p->tokens, from, slot_from, path) == 0) {
        error(p, "the names of a property of a property are 255 bytes at most together.");
        return false;
    }
    return true;
}

/* The operand that names the property whose names are checked already. */
static uint64_t property_operand(Phase2 *p, uint32_t thing, size_t from, size_t slot_from)
{
    char path[256];
    size_t length = property_path(p->line, p->tokens, from, slot_from, path);
    return fnb_property(&p->writer, thing, path, length);
}

static bool literal_number(Phase2 *p, const Value *value, bool as_decimal, uint64_t *bits);

/* One bound of a random value, or its count of characters, as written in
 * tokens[from..to): a number, or `get memory N as <type>`. */
typedef struct {
    bool is_slot;
    bool decimal;
    uint32_t slot;
    size_t at; /* the number's token */
} RandomBound;

static bool random_bound(Phase2 *p, size_t from, size_t to, RandomBound *bound)
{
    SlotType type = TYPE_NONE;
    *bound = (RandomBound){false, false, 0, from};
    if (to - from == 1 && p->tokens[from].kind == TOKEN_NUMBER) {
        const Token *number = &p->tokens[from];
        bound->decimal = memchr(p->line + number->start, '.', number->length) != NULL;
        return true;
    }
    int got = read_get(p, p->line, p->tokens, from, to, &bound->slot, &type);
    if (got < 0) {
        return false;
    }
    if (got == 0) {
        error(p, "a random value takes a number written out, or a slot that holds one.");
        return false;
    }
    if (type != TYPE_INTEGER && type != TYPE_DECIMAL) {
        char name[128];
        error(p, "a random value takes numbers, but %s is %s.",
              slot_text(p, bound->slot, name, sizeof name), type_name(type));
        return false;
    }
    if (bound->slot > FNB_RANDOM_BOUND_MASK) {
        error(p, "a program with this many slots can't use one in a random value.");
        return false;
    }
    bound->is_slot = true;
    bound->decimal = type == TYPE_DECIMAL;
    return true;
}

/* The 28 bits that stand for a bound in a random value's operand, and in
 * `*number` what it is when written out. */
static bool random_bits(Phase2 *p, const RandomBound *bound, bool as_decimal, uint64_t *field,
                        uint64_t *number)
{
    if (bound->is_slot) {
        *field = bound->slot;
        return true;
    }
    Value literal = {VALUE_LITERAL, 0, TYPE_NONE, LITERAL_INTEGER, bound->at, bound->at + 1,
                     0,             false, 0,     0};
    if (!literal_number(p, &literal, as_decimal, number)) {
        return false;
    }
    *field = fnb_number(&p->writer, *number);
    return true;
}

/* Reads `get random …` in tokens[from..to) (3.20) into a value read from a
 * source, whose type is the kind's own. */
static bool random_value(Phase2 *p, size_t from, size_t to, Value *value)
{
    RandomRead read;
    RandomBound first = {false, false, 0, 0}, second = {false, false, 0, 0};
    uint64_t first_field = 0, second_field = 0, first_number = 0, second_number = 0;
    if (!read_random(p->line, p->tokens, from, to, &read)) {
        error(p, "\"get random\" goes on as \"text of 8 characters\", \"uuid\", \"uuid7\", "
                 "\"number between 1 and 6\" or \"decimal between 0 and 1\".");
        return false;
    }
    unsigned kind = read.kind;
    uint64_t operand = 0;
    value->type = TYPE_TEXT;
    if (kind == FNB_RANDOM_TEXT) {
        if (!random_bound(p, read.first_from, read.first_to, &first)) {
            return false;
        }
        if (first.decimal) {
            error(p, "random text has a whole number of characters.");
            return false;
        }
        if (!random_bits(p, &first, false, &first_field, &first_number)) {
            return false;
        }
        if (!first.is_slot && (int64_t)first_number < 0) {
            error(p, "random text can't have %lld characters.", (long long)first_number);
            return false;
        }
    } else if (kind == FNB_RANDOM_INTEGER || kind == FNB_RANDOM_DECIMAL) {
        if (!random_bound(p, read.first_from, read.first_to, &first) ||
            !random_bound(p, read.second_from, read.second_to, &second)) {
            return false;
        }
        if (first.decimal || second.decimal) {
            kind = FNB_RANDOM_DECIMAL; /* a `number` between decimals is one */
        }
        bool decimal = kind == FNB_RANDOM_DECIMAL;
        if (!random_bits(p, &first, decimal, &first_field, &first_number) ||
            !random_bits(p, &second, decimal, &second_field, &second_number)) {
            return false;
        }
        if (!first.is_slot && !second.is_slot) {
            double low, high;
            memcpy(&low, &first_number, sizeof low);
            memcpy(&high, &second_number, sizeof high);
            if (decimal ? low > high : (int64_t)first_number > (int64_t)second_number) {
                const Token *a = &p->tokens[first.at], *b = &p->tokens[second.at];
                error(p, "a random number runs from the lower bound to the higher, and %.*s is "
                         "greater than %.*s.",
                      (int)a->length, p->line + a->start, (int)b->length, p->line + b->start);
                return false;
            }
        }
        if (decimal && first.is_slot && !first.decimal) {
            operand |= FNB_RANDOM_FIRST_WIDEN;
        }
        if (decimal && second.is_slot && !second.decimal) {
            operand |= FNB_RANDOM_SECOND_WIDEN;
        }
        value->type = decimal ? TYPE_DECIMAL : TYPE_INTEGER;
    }
    operand |= (uint64_t)kind << FNB_RANDOM_KIND_SHIFT;
    operand |= first.is_slot ? FNB_RANDOM_FIRST_SLOT : 0;
    operand |= second.is_slot ? FNB_RANDOM_SECOND_SLOT : 0;
    operand |= first_field << FNB_RANDOM_FIRST_SHIFT | second_field;
    value->kind = VALUE_ENV;
    value->source = FNB_SOURCE_RANDOM;
    value->named = true;
    value->operand = operand;
    return true;
}

/* Whether a value is a random number, which a place that takes typed
 * values can't read yet; reports it when so. */
static bool random_number_here(Phase2 *p, const Value *value, const char *where)
{
    if (value->kind == VALUE_ENV && value->source == FNB_SOURCE_RANDOM &&
        value->type != TYPE_TEXT) {
        error(p, "a random number can't go straight into %s yet: set a slot to it first.",
              where);
        return true;
    }
    return false;
}

/* Reads the value in tokens[from..to), which holds at least one token. */
static Value read_value(Phase2 *p, size_t from, size_t to, bool after_from)
{
    Value value = {VALUE_BAD, 0, TYPE_NONE, LITERAL_TEXT, from, to, 0, false, 0, 0};
    size_t n = to - from;
    const Token *first = &p->tokens[from];

    int got = read_get(p, p->line, p->tokens, from, to, &value.slot, &value.type);
    if (got != 0) {
        value.kind = got > 0 ? VALUE_READ : VALUE_BAD;
        return value;
    }
    /* get <name> of memory N as <type>: a property, read as that type. */
    size_t thing_at;
    if (n >= 5 && word_at(p, from, "get") &&
        is_property_read(p->line, p->tokens, from + 1, to, &thing_at) &&
        slot_in(p->line, p->tokens, to, thing_at, &value.slot)) {
        SlotType thing, wanted = TYPE_NONE;
        if (word_at(p, thing_at + 2, "as")) {
            wanted = type_from_words(p->line, p->tokens, thing_at + 3, to);
        }
        if (wanted != TYPE_TEXT && wanted != TYPE_INTEGER && wanted != TYPE_DECIMAL &&
            wanted != TYPE_BOOLEAN && wanted != TYPE_THING && wanted != TYPE_GROUP) {
            error(p, ".festl reads a property with \"get <name> of memory %lu as <type>\", "
                     "with text, an integer, a decimal, a boolean, a thing or a group as the "
                     "type.",
                  (unsigned long)value.slot);
            return value;
        }
        if (!live_type(p, value.slot, &thing)) {
            return value;
        }
        if (thing != TYPE_THING) {
            error(p, "memory %lu is %s, and only a thing has properties.",
                  (unsigned long)value.slot, type_name(thing));
            return value;
        }
        if (!property_names(p, from + 1, thing_at)) {
            return value;
        }
        value.kind = VALUE_ENV;
        value.type = wanted;
        value.source = FNB_SOURCE_PROPERTY;
        value.named = true;
        value.from = from + 1;
        value.names_end = thing_at;
        return value;
    }
    if (n == 2 && slot_in(p->line, p->tokens, to, from, &value.slot)) {
        error(p, ".festl reads a slot with \"get memory %lu as <type>\".",
              (unsigned long)value.slot);
        return value;
    }
    if (n == 2 && word_at(p, from, "block") && word_at(p, from + 1, "quote")) {
        value.kind = VALUE_BLOCK_QUOTE;
        return value;
    }
    if (n == 1 && after_from && word_at(p, from, "input")) {
        value.kind = VALUE_INPUT;
        return value;
    }
    if (after_from && word_at(p, from, "file")) {
        value.kind = VALUE_FILE_PATH;
        value.from = from + 1;
        return value;
    }
    if (is_random_read(p->line, p->tokens, from, to)) {
        random_value(p, from, to, &value);
        return value;
    }
    size_t name;
    unsigned source = value_source(p->line, p->tokens, from, to, &name);
    if (source != 0) {
        value.kind = VALUE_ENV;
        value.type = TYPE_TEXT;
        value.source = source;
        value.named = name < to;
        value.from = name;
        return value;
    }
    value.kind = VALUE_LITERAL;
    if (n == 1 && first->kind == TOKEN_NUMBER) {
        bool point = memchr(p->line + first->start, '.', first->length) != NULL;
        value.shape = point ? LITERAL_DECIMAL : LITERAL_INTEGER;
    } else if (n == 1 && (word_at(p, from, "true") || word_at(p, from, "false"))) {
        value.shape = LITERAL_BOOLEAN;
    }
    return value;
}

/* The operand of a value read from the environment or the request: its
 * name as constant text, or 0 when the source has none. */
static uint64_t env_name(Phase2 *p, const Value *value)
{
    if (!value->named) {
        return 0;
    }
    if (value->source == FNB_SOURCE_RANDOM) {
        return value->operand;
    }
    const Token *name = &p->tokens[value->from];
    if (value->source == FNB_SOURCE_PROPERTY) {
        return property_operand(p, value->slot, value->from, value->names_end);
    }
    return fnb_text(&p->writer, p->line + name->start, name->length);
}

/* Where only text can stand, a property is read as text. */
static bool sourced_text(Phase2 *p, const Value *value)
{
    if (value->kind == VALUE_ENV && value->source == FNB_SOURCE_RANDOM) {
        return true; /* a random number is read as its text */
    }
    if (value->kind == VALUE_ENV && value->type != TYPE_TEXT) {
        error(p, "a property is read as text here: write \"as text\".");
        return false;
    }
    return true;
}

/* The flags that say where such a value comes from. */
static unsigned source_flags(const Value *value)
{
    return value->source << FNB_VALUE_SOURCE_SHIFT;
}

/* Stores a literal as constant text. Quotes come off only when the whole
 * value is one quoted text (specification.md 5.6). */
static uint64_t literal_text(Phase2 *p, const Value *value)
{
    const Token *first = &p->tokens[value->from];
    const Token *last = &p->tokens[value->to - 1];
    const char *text = p->line + first->start;
    size_t length = last->start + last->length - first->start;
    if (value->to - value->from != 1 || first->kind != TOKEN_QUOTED) {
        return fnb_text(&p->writer, text, length);
    }
    char *unquoted = malloc(length);
    if (unquoted == NULL) {
        p->out_of_memory = true;
        return 0;
    }
    size_t used = 0;
    for (size_t i = 1; i + 1 < length; i++) {
        unquoted[used++] = text[i];
        if (text[i] == '\'') {
            i++; /* '' is one apostrophe */
        }
    }
    uint64_t packed = fnb_text(&p->writer, unquoted, used);
    free(unquoted);
    return packed;
}

/* The number a literal spells, as the 8 bytes of an integer or a decimal
 * constant. Reports a number too large for its type. */
static bool literal_number(Phase2 *p, const Value *value, bool as_decimal, uint64_t *bits)
{
    const Token *token = &p->tokens[value->from];
    const char *text = p->line + token->start;
    if (as_decimal) {
        char *copy = malloc(token->length + 1);
        if (copy == NULL) {
            p->out_of_memory = true;
            return false;
        }
        memcpy(copy, text, token->length);
        copy[token->length] = '\0';
        double number = strtod(copy, NULL);
        free(copy);
        if (!isfinite(number)) {
            error(p, "\"%.*s\" is too large for a decimal.", (int)token->length, text);
            return false;
        }
        memcpy(bits, &number, sizeof *bits);
        return true;
    }
    bool negative = text[0] == '-';
    uint64_t limit = negative ? (uint64_t)INT64_MAX + 1 : (uint64_t)INT64_MAX;
    uint64_t magnitude = 0;
    for (size_t i = negative ? 1 : 0; i < token->length; i++) {
        uint64_t digit = (uint64_t)(text[i] - '0');
        if (magnitude > (limit - digit) / 10) {
            error(p, "\"%.*s\" is too large for an integer.", (int)token->length, text);
            return false;
        }
        magnitude = magnitude * 10 + digit;
    }
    *bits = negative ? (uint64_t)0 - magnitude : magnitude;
    return true;
}

/* The constant a literal makes for a slot of `type`, read as that type. */
static bool literal_constant(Phase2 *p, const Value *value, uint32_t slot, SlotType type,
                             uint64_t *constant)
{
    switch (type) {
    case TYPE_TEXT:
    case TYPE_FILE: /* a path, read like text */
        *constant = literal_text(p, value);
        return true;
    case TYPE_INTEGER:
        if (value->shape == LITERAL_INTEGER) {
            return literal_number(p, value, false, constant);
        }
        mismatch(p, slot, type,
                 value->shape == LITERAL_DECIMAL ? "a decimal" : shape_name(value->shape));
        return false;
    case TYPE_DECIMAL:
        if (value->shape == LITERAL_INTEGER || value->shape == LITERAL_DECIMAL) {
            return literal_number(p, value, true, constant);
        }
        break;
    case TYPE_BOOLEAN:
        if (value->shape == LITERAL_BOOLEAN) {
            *constant = word_at(p, value->from, "true") ? 1 : 0;
            return true;
        }
        break;
    default:
        break;
    }
    mismatch(p, slot, type, shape_name(value->shape));
    return false;
}

static bool is_numeric(SlotType type)
{
    return type == TYPE_INTEGER || type == TYPE_DECIMAL;
}

/* The conversion table of specification.md 3.4, for the types built so far. */
static bool converts(SlotType source, SlotType target)
{
    if (source == TYPE_FILE || target == TYPE_FILE) {
        return source == TYPE_TEXT || target == TYPE_TEXT; /* a path in, contents out */
    }
    return source == TYPE_TEXT || target == TYPE_TEXT ||
           (is_numeric(source) && is_numeric(target));
}

static unsigned set_opcode(SlotType type)
{
    switch (type) {
    case TYPE_INTEGER:
        return OP_MEMORY_SET_INTEGER;
    case TYPE_DECIMAL:
        return OP_MEMORY_SET_DECIMAL;
    case TYPE_BOOLEAN:
        return OP_MEMORY_SET_BOOLEAN;
    case TYPE_FILE:
        return OP_MEMORY_SET_FILE;
    default:
        return OP_MEMORY_SET_TEXT;
    }
}

static bool push(Phase2 *p, Operands *operands, uint64_t value)
{
    if (operands->count == operands->capacity) {
        size_t capacity = operands->capacity ? operands->capacity * 2 : 16;
        uint64_t *items = realloc(operands->items, capacity * sizeof *items);
        if (items == NULL) {
            p->out_of_memory = true;
            return false;
        }
        operands->items = items;
        operands->capacity = capacity;
    }
    operands->items[operands->count++] = value;
    return true;
}

typedef struct {
    char *data;
    size_t length;
    size_t capacity;
} Text;

static void text_put(Phase2 *p, Text *text, char c)
{
    if (text->length == text->capacity) {
        size_t capacity = text->capacity ? text->capacity * 2 : 128;
        char *data = realloc(text->data, capacity);
        if (data == NULL) {
            p->out_of_memory = true;
            return;
        }
        text->data = data;
        text->capacity = capacity;
    }
    text->data[text->length++] = c;
}

/* Ends the constant text gathered so far, as one part. */
static void flush_text(Phase2 *p, Text *text, Operands *parts)
{
    if (text->length > 0) {
        push(p, parts, FNB_PART_CONSTANT);
        push(p, parts, fnb_text(&p->writer, text->data, text->length));
        text->length = 0;
    }
}

/* Reads line[i..length) into `text` and `parts`: constant text, with
 * doubled braces standing for one, and the slots between single braces.
 * `where` names what is being read, for the message. Returns false after
 * reporting an error. */
static bool read_parts_text(Phase2 *p, const char *line, size_t i, size_t length,
                            TokenList *scratch, Text *text, Operands *parts, const char *where)
{
    while (i < length) {
        char c = line[i];
        if ((c == '{' || c == '}') && i + 1 < length && line[i + 1] == c) {
            text_put(p, text, c);
            i += 2;
            continue;
        }
        if (c != '{' && c != '}') {
            text_put(p, text, c);
            i++;
            continue;
        }
        const char *close = c == '{' ? memchr(line + i, '}', length - i) : NULL;
        uint32_t slot = 0;
        SlotType type = TYPE_NONE;
        int got = 0;
        if (close != NULL) {
            const char *inside = line + i + 1;
            size_t inside_length = (size_t)(close - inside);
            if (lex_line(inside, inside_length, scratch) == LEX_OK) {
                got = read_get(p, inside, scratch->items, 0, scratch->count, &slot, &type);
            }
        }
        if (got == 0) {
            error(p, "a brace in %s must be doubled, or hold \"get memory N as <type>\".",
                  where);
        }
        if (got <= 0) {
            return false;
        }
        flush_text(p, text, parts);
        push(p, parts, code_of(type));
        push(p, parts, slot);
        i = (size_t)(close - line) + 1;
    }
    return true;
}

/* Reads a block quote's lines, up to its `end quote`, into parts: constant
 * text and the slots between braces (specification.md 3.4). Returns false
 * after reporting an error. The first-word pass has checked it is closed. */
static bool read_block_quote(Phase2 *p, LineReader *reader, TokenList *scratch, Operands *parts)
{
    LineReader body = *reader;
    const char *line;
    size_t length;
    size_t indentation = 0;
    while (next_line(reader, &line, &length)) {
        if (line_is_end_quote(line, length, scratch)) {
            while (indentation < length &&
                   (line[indentation] == ' ' || line[indentation] == '\t')) {
                indentation++;
            }
            break;
        }
    }

    Text text = {NULL, 0, 0};
    bool ok = true;
    bool first = true;
    while (ok && next_line(&body, &line, &length) && body.number < reader->number) {
        if (!first) {
            text_put(p, &text, '\n');
        }
        first = false;
        size_t i = 0;
        while (i < indentation && i < length && (line[i] == ' ' || line[i] == '\t')) {
            i++;
        }
        ok = read_parts_text(p, line, i, length, scratch, &text, parts, "a block quote");
    }
    /* Only what has one way to be written as text goes into text. */
    for (size_t i = 0; ok && i + 1 < parts->count; i += 2) {
        uint64_t kind = parts->items[i];
        if (kind != FNB_PART_CONSTANT && (kind < FNB_TEXT || kind > FNB_BOOLEAN)) {
            char name[128];
            error(p, "a value in a block quote is text, a number or a boolean, and %s is %s.",
                  slot_text(p, (uint32_t)parts->items[i + 1], name, sizeof name),
                  kind == FNB_FILE ? "a file" : kind == FNB_THING ? "a thing" : "a group");
            ok = false;
        }
    }
    if (ok) {
        flush_text(p, &text, parts);
    }
    free(text.data);
    return ok;
}

/* Emits a block quote as a set or a print: one constant when it has no
 * slots, and parts otherwise. `target` is 0 for a print. */
static void emit_block_quote(Phase2 *p, uint32_t target, const Operands *parts)
{
    bool constant = parts->count == 0 ||
                    (parts->count == 2 && parts->items[0] == FNB_PART_CONSTANT);
    if (constant) {
        uint64_t text = parts->count == 0 ? fnb_text(&p->writer, "", 0) : parts->items[1];
        if (target != 0) {
            emit2(p, OP_MEMORY_SET_TEXT, FNB_VALUE_CONSTANT, target, text);
        } else {
            emit1(p, p->quote_base + OP_PRINT_TEXT_CONSTANT, 0, text);
        }
        return;
    }
    Operands all = {NULL, 0, 0};
    if (target != 0) {
        push(p, &all, target);
    }
    for (size_t i = 0; i < parts->count; i++) {
        push(p, &all, parts->items[i]);
    }
    emit(p, (uint16_t)(target != 0 ? OP_MEMORY_SET_TEXT_PARTS
                                   : p->quote_base + OP_PRINT_TEXT_PARTS),
         0, all.items, all.count);
    free(all.items);
}

static void statement_assign(Phase2 *p)
{
    uint32_t slot;
    if (!slot_at(p, 1, &slot)) {
        error(p, "\"assign\" needs a slot, such as $name or memory 1.");
        return;
    }
    if (p->count == 3) {
        error(p, ".festl needs a type in every assign.");
        return;
    }
    if (!word_at(p, 3, "as")) {
        error(p, "\"assign\" needs \"as\" before the type.");
        return;
    }
    SlotType type = type_from_words(p->line, p->tokens, 4, p->count > 6 ? 6 : p->count);
    if (type == TYPE_NONE || type == TYPE_NUMBER || (p->count > 6 && type != TYPE_GROUP)) {
        error(p, "\"as\" needs a type: text, an integer, a decimal, a boolean, a file, a thing "
                 "or a group.");
        return;
    }
    if (code_of(type) == 0) {
        not_yet(p, type_name(type));
        return;
    }
    /* A group says what it holds: a group of text, integers, decimals or
     * booleans. */
    SlotType item = TYPE_NONE;
    if (type == TYPE_GROUP) {
        if (p->count != 8 || !word_at(p, 6, "of")) {
            error(p, ".festl says what a group holds, as in \"a group of text\".");
            return;
        }
        item = item_type_from_word(p->line, &p->tokens[7]);
        if (item == TYPE_NONE) {
            not_yet(p, "a group of groups");
            return;
        }
    }
    FlowState state = flow_get(&p->flow, slot);
    if (state.status != FLOW_NONE) {
        error(p, state.status == FLOW_LIVE ? "memory %lu is already assigned."
                                           : "memory %lu might already be assigned here.",
              (unsigned long)slot);
        return;
    }
    fnb_use_slot(&p->writer, slot);
    uint32_t tag = (uint32_t)type;
    if (type == TYPE_FILE) {
        if (p->handle_count == p->handle_capacity) {
            size_t capacity = p->handle_capacity ? p->handle_capacity * 2 : 8;
            struct FileHandle *handles = realloc(p->handles, capacity * sizeof *handles);
            if (handles == NULL) {
                p->out_of_memory = true;
                return;
            }
            p->handles = handles;
            p->handle_capacity = capacity;
        }
        if (p->handle_count >= (UINT32_MAX >> 8)) {
            p->writer.too_large = true;
            return;
        }
        p->handles[p->handle_count] = (struct FileHandle){
            p->handle_count, fnb_instruction_count(&p->writer), 0};
        tag |= (uint32_t)p->handle_count++ << 8;
    }
    if (type == TYPE_GROUP) {
        tag |= (uint32_t)item << 8;
    }
    if (!borrows_set(&p->borrows, slot, 0)) {
        p->out_of_memory = true;
    }
    flow_set(&p->flow, slot, FLOW_LIVE, tag);
    emit1(p, OP_MEMORY_ASSIGN + code_of(type),
          type == TYPE_GROUP ? code_of(item) << FNB_GROUP_ITEM_SHIFT : 0, slot);
}

/* What the group in `slot` holds. */
static SlotType item_of(Phase2 *p, uint32_t slot)
{
    return (SlotType)((flow_get(&p->flow, slot).tag >> 8) & 0xFF);
}

/* A group may not change while a loop goes over it (3.19). */
static bool not_looped_over(Phase2 *p, uint32_t slot)
{
    for (size_t i = 0; i < p->open_count; i++) {
        if (p->open[i].item != 0 && p->open[i].group == slot) {
            char name[128];
            error(p, "%s is being looped over, so it can't change here.",
                  slot_text(p, slot, name, sizeof name));
            return false;
        }
    }
    return true;
}

/* Returns true when the statement opened a block quote for `*target`. */
static void statement_set_the(Phase2 *p);

/* A whole number in tokens[from..]: a literal within `least` to `most`, an
 * integer slot, or text from the environment or the request. Emits
 * `opcode` with it; `what` and `range` are for the errors. */
/* Reads the whole number in tokens[from..to) that `what` takes: written
 * out and from `least` to `most`, in an integer slot, or as text from a
 * source. Gives the flags and the operand that stand for it. */
static bool read_number(Phase2 *p, size_t from, size_t to, int64_t least, int64_t most,
                        const char *what, const char *range, unsigned *flags,
                        uint64_t *operand)
{
    if (from >= to) {
        error(p, "%s needs a whole number.", what);
        return false;
    }
    Value value = read_value(p, from, to, false);
    uint64_t bits = 0;
    if (!sourced_text(p, &value)) {
    } else if (value.kind == VALUE_ENV) {
        *flags = source_flags(&value);
        *operand = env_name(p, &value);
        return true;
    } else if (value.kind == VALUE_READ && value.type == TYPE_INTEGER) {
        *flags = 0;
        *operand = value.slot;
        return true;
    } else if (value.kind == VALUE_READ) {
        error(p, "%s needs a whole number, but memory %lu is %s.", what,
              (unsigned long)value.slot, type_name(value.type));
    } else if (value.kind == VALUE_LITERAL && value.shape == LITERAL_INTEGER) {
        if (literal_number(p, &value, false, &bits)) {
            if ((int64_t)bits < least || (int64_t)bits > most) {
                error(p, "%s", range);
            } else {
                *flags = FNB_VALUE_CONSTANT;
                *operand = bits;
                return true;
            }
        }
    } else if (value.kind != VALUE_BAD) {
        error(p, "%s needs a whole number.", what);
    }
    return false;
}

static void emit_number(Phase2 *p, unsigned opcode, size_t from, int64_t least, int64_t most,
                        const char *what, const char *range)
{
    unsigned flags = 0;
    uint64_t operand = 0;
    if (read_number(p, from, p->count, least, most, what, range, &flags, &operand)) {
        emit1(p, opcode, flags, operand);
    }
}

/* A path of `open port … with certificate` in tokens[from..to): written
 * out, in a text slot, or read from the environment. */
static bool read_path(Phase2 *p, size_t from, size_t to, uint64_t *kind, uint64_t *value)
{
    Value path = read_value(p, from, to, false);
    switch (path.kind) {
    case VALUE_LITERAL:
        *kind = FNB_PATH_CONSTANT;
        *value = literal_text(p, &path);
        return true;
    case VALUE_READ:
        if (path.type != TYPE_TEXT) {
            error(p, "a path is text, but memory %lu is %s.", (unsigned long)path.slot,
                  type_name(path.type));
            return false;
        }
        *kind = FNB_PATH_SLOT;
        *value = path.slot;
        return true;
    case VALUE_ENV:
        if (path.source == FNB_SOURCE_ENV) {
            *kind = FNB_PATH_ENV;
            *value = env_name(p, &path);
            return true;
        }
        error(p, "a certificate's path and its key's are written out, read from a text "
                 "slot, or read from the environment.");
        return false;
    case VALUE_BAD:
        return false;
    default:
        error(p, "a certificate's path and its key's are written out, read from a text "
                 "slot, or read from the environment.");
        return false;
    }
}

static void statement_open(Phase2 *p)
{
    if (!word_at(p, 1, "port")) {
        not_yet(p, "open");
        return;
    }
    /* `with certificate <path> and key <path>` after the number makes the
     * port serve HTTPS (3.16). */
    size_t with = 0, and = 0;
    for (size_t i = 2; i + 1 < p->count && with == 0; i++) {
        if (word_at(p, i, "with") && word_at(p, i + 1, "certificate")) {
            with = i;
        }
    }
    if (with == 0) {
        emit_number(p, OP_OPEN_PORT, 2, 1, 65535, "\"open port\"",
                    "a port is a number from 1 to 65535.");
        return;
    }
    for (size_t i = with + 3; i + 1 < p->count && and == 0; i++) {
        if (word_at(p, i, "and") && word_at(p, i + 1, "key")) {
            and = i;
        }
    }
    if (and == 0 || and + 2 >= p->count) {
        error(p, "a port that serves HTTPS reads \"open port 443 with certificate cert.pem and key "
          "key.pem\".");
        return;
    }
    unsigned flags = 0;
    uint64_t operands[5] = {0, 0, 0, 0, 0};
    if (read_number(p, 2, with, 1, 65535, "\"open port\"",
                    "a port is a number from 1 to 65535.", &flags, &operands[0]) &&
        read_path(p, with + 2, and, &operands[1], &operands[2]) &&
        read_path(p, and + 2, p->count, &operands[3], &operands[4])) {
        emit(p, (uint16_t)OP_OPEN_PORT_SECURE, (uint16_t)flags, operands, 5);
    }
}

/* Returns true when it opened a block quote. */
static bool statement_show(Phase2 *p, size_t at, unsigned base);
static bool read_attempt(Phase2 *p, size_t from, size_t to, uint64_t *instruction);
static bool reads_attempt(const Phase2 *p, size_t at, bool *line);

static bool statement_respond(Phase2 *p)
{
    if (!word_at(p, 1, "with")) {
        error(p, "\"respond\" needs \"with\": a value, \"status\" and a number, or \"file\" "
                 "and a path.");
        return false;
    }
    if (word_at(p, 2, "status")) {
        emit_number(p, OP_RESPOND_STATUS, 3, 100, 599, "\"respond with status\"",
                    "an http code is a number from 100 to 599.");
        return false;
    }
    if (word_at(p, 2, "file")) {
        if (p->count <= 3) {
            error(p, "\"respond with file\" needs a path.");
            return false;
        }
        Value path = {VALUE_LITERAL, 0, TYPE_TEXT, LITERAL_TEXT, 3, p->count, 0, false, 0, 0};
        emit1(p, OP_RESPOND_FILE, 0, literal_text(p, &path));
        return false;
    }
    return statement_show(p, 2, OP_RESPOND_FROM_PRINT);
}

/* ---- Databases (specification.md 3.18) ---- */

/* Where the value of a `connect` ends: before `with <number> connections`
 * when the line ends with that, and `*pool` is then the number; -1 for one
 * that is no pool's size. */
static size_t connect_value_end(const Phase2 *p, int64_t *pool)
{
    *pool = 10;
    if (p->count >= 6 && word_at(p, p->count - 3, "with") &&
        word_at(p, p->count - 1, "connections")) {
        const Token *number = &p->tokens[p->count - 2];
        int64_t value = 0;
        bool digits = number->length > 0 && number->length <= 4;
        for (size_t i = 0; digits && i < number->length; i++) {
            char c = p->line[number->start + i];
            digits = c >= '0' && c <= '9';
            value = value * 10 + (c - '0');
        }
        *pool = digits && value >= 1 && value <= 1000 ? value : -1;
        return p->count - 3;
    }
    return p->count;
}

/* `connect to sqlite <path>` and `connect to postgres <connection string>`,
 * which may end `with <number> connections`: the value is text on one
 * line. */
static void statement_connect(Phase2 *p)
{
    if (!word_at(p, 1, "to") || p->count < 3) {
        error(p, "\"connect\" needs a database, as in \"connect to sqlite app.db\".");
        return;
    }
    bool postgres = word_at(p, 2, "postgres");
    if (!postgres && !word_at(p, 2, "sqlite")) {
        error(p, "\"connect to\" needs \"sqlite\" or \"postgres\" and then where the "
                 "database is.");
        return;
    }
    int64_t pool = 10;
    size_t end = postgres ? connect_value_end(p, &pool) : p->count;
    if (end <= 3) {
        error(p, postgres ? "\"connect to postgres\" needs a connection string, as in "
                            "\"connect to postgres postgres://localhost/app\"."
                          : "\"connect to sqlite\" needs the path of a database file.");
        return;
    }
    if (pool < 0) {
        error(p, "a pool holds from 1 to 1000 connections, as in \"with 20 connections\".");
        return;
    }
    uint16_t opcode = postgres ? OP_CONNECT_POSTGRES : OP_CONNECT_SQLITE;
    const char *what = postgres ? "a connection string" : "a database's path";
    uint64_t operands[2] = {0, (uint64_t)pool};
    size_t count = postgres ? 2 : 1;
    Value value = read_value(p, 3, end, false);
    switch (value.kind) {
    case VALUE_ENV:
        if (sourced_text(p, &value)) {
            operands[0] = env_name(p, &value);
            emit(p, opcode, source_flags(&value), operands, count);
        }
        break;
    case VALUE_READ:
        if (value.type != TYPE_TEXT) {
            error(p, "%s is text, but memory %lu is %s.", what, (unsigned long)value.slot,
                  type_name(value.type));
        } else {
            operands[0] = value.slot;
            emit(p, opcode, 0, operands, count);
        }
        break;
    case VALUE_LITERAL:
        operands[0] = literal_text(p, &value);
        emit(p, opcode, FNB_VALUE_CONSTANT, operands, count);
        break;
    case VALUE_BAD:
        break;
    default:
        error(p, "%s is text on one line.", what);
        break;
    }
}

/* The SQL of a query whose word `query` is tokens[at]: the rest of the
 * line, as parts. A slot between braces is a value of the query. `rows` is
 * the group the rows go into, or 0. */
static void emit_query(Phase2 *p, size_t at, bool unsafe, uint32_t rows)
{
    size_t from = p->tokens[at].start + p->tokens[at].length;
    size_t end = p->line_length;
    while (from < end && (p->line[from] == ' ' || p->line[from] == '\t')) {
        from++;
    }
    while (end > from && (p->line[end - 1] == ' ' || p->line[end - 1] == '\t' ||
                          p->line[end - 1] == '\r')) {
        end--;
    }
    if (from == end) {
        error(p, "\"query\" needs its SQL after it, on the same line.");
        return;
    }
    Text text = {NULL, 0, 0};
    Operands parts = {NULL, 0, 0};
    if (rows != 0) {
        push(p, &parts, rows);
    }
    bool ok = read_parts_text(p, p->line, from, end, p->scratch, &text, &parts, "a query");
    if (ok) {
        flush_text(p, &text, &parts);
    }
    for (size_t i = rows != 0 ? 1 : 0; ok && i + 1 < parts.count; i += 2) {
        if (parts.items[i] != FNB_PART_CONSTANT &&
            (parts.items[i] < FNB_TEXT || parts.items[i] > FNB_BOOLEAN)) {
            error(p, "a query's values are text, numbers and booleans, and memory %lu is "
                     "none of them.",
                  (unsigned long)parts.items[i + 1]);
            ok = false;
        }
    }
    if (ok) {
        emit(p,
             (uint16_t)(unsafe ? (rows != 0 ? OP_UNSAFE_QUERY_ROWS : OP_UNSAFE_QUERY)
                               : (rows != 0 ? OP_QUERY_ROWS : OP_QUERY)),
             0, parts.items, parts.count);
    }
    free(text.data);
    free(parts.items);
}

/* What follows a request's address: `with`, then a body, `headers` and a
 * thing, and `timeout` and a number of seconds, in any order, with `and`
 * between them. Each value is a read, as .festl has them. Fills the six
 * operands they make. */
static bool request_options(Phase2 *p, size_t at, uint64_t made[6])
{
    static const char *const shape =
        "after its address a request takes \"with\" and a body, \"headers\" and a thing, or "
        "\"timeout\" and a number of seconds, joined with \"and\".";
    bool timed = false;
    char name[128];
    if (at >= p->count) {
        return true;
    }
    if (!word_at(p, at, "with")) {
        error(p, "%s", shape);
        return false;
    }
    while (at < p->count) {
        /* One option: from after `with` or `and` to the next `and`. */
        size_t from = at + 1, to = from;
        while (to < p->count && !word_at(p, to, "and")) {
            to++;
        }
        at = to;
        uint32_t slot = 0;
        SlotType type = TYPE_NONE;
        if (from == to) {
            error(p, "%s", shape);
            return false;
        }
        if (word_at(p, from, "headers")) {
            int got = made[2] == 0 ? read_get(p, p->line, p->tokens, from + 1, to, &slot, &type)
                                   : 0;
            if (got == 0) {
                error(p, "%s", shape);
            } else if (got > 0 && type != TYPE_THING) {
                error(p, "a request's headers are a thing, but %s is %s.",
                      slot_text(p, slot, name, sizeof name), type_name(type));
                got = -1;
            }
            if (got <= 0) {
                return false;
            }
            made[2] = 1;
            made[3] = slot;
        } else if (word_at(p, from, "timeout")) {
            if (timed || to - from < 3 ||
                (!word_at(p, to - 1, "seconds") && !word_at(p, to - 1, "second"))) {
                error(p, timed ? shape
                               : "a request's timeout is in seconds, as in \"with timeout 5 "
                                 "seconds\".");
                return false;
            }
            const Token *number = &p->tokens[from + 1];
            if (to - from == 3 && number->kind == TOKEN_NUMBER) {
                uint64_t seconds = 0;
                bool whole = number->length <= 5;
                for (size_t i = 0; whole && i < number->length; i++) {
                    char c = p->line[number->start + i];
                    whole = c >= '0' && c <= '9';
                    seconds = seconds * 10 + (uint64_t)(c - '0');
                }
                if (!whole || seconds < 1 || seconds > FNB_TIMEOUT_MOST) {
                    error(p, "a request waits from 1 to 86400 seconds, as in \"with timeout 5 "
                             "seconds\".");
                    return false;
                }
                made[4] = FNB_TIMEOUT_CONSTANT;
                made[5] = seconds;
            } else {
                int got = read_get(p, p->line, p->tokens, from + 1, to - 1, &slot, &type);
                if (got == 0) {
                    error(p, "a request waits from 1 to 86400 seconds, as in \"with timeout 5 "
                             "seconds\".");
                } else if (got > 0 && type != TYPE_INTEGER) {
                    error(p, "a request's timeout is a whole number of seconds, but %s is "
                             "%s.",
                          slot_text(p, slot, name, sizeof name), type_name(type));
                    got = -1;
                }
                if (got <= 0) {
                    return false;
                }
                made[4] = FNB_TIMEOUT_SLOT;
                made[5] = slot;
            }
            timed = true;
        } else {
            int got = made[0] == 0 ? read_get(p, p->line, p->tokens, from, to, &slot, &type) : 0;
            if (got == 0) {
                error(p, "%s", shape);
            } else if (got > 0 && type != TYPE_TEXT && type != TYPE_THING &&
                       type != TYPE_GROUP) {
                error(p, "a request's body is text, a thing or a group, but %s is %s.",
                      slot_text(p, slot, name, sizeof name), type_name(type));
                got = -1;
            }
            if (got <= 0) {
                return false;
            }
            made[0] = code_of(type);
            made[1] = slot;
        }
    }
    return true;
}

/* A request to another server (3.21), whose word `request` is tokens[at]:
 * the method, the address, and what follows `with`. `reply` is the thing
 * the reply goes into, or 0. */
static void emit_request(Phase2 *p, size_t at, uint32_t reply)
{
    unsigned method = at + 1 < p->count && p->tokens[at + 1].kind == TOKEN_WORD
                          ? fnb_method(p->line + p->tokens[at + 1].start,
                                       p->tokens[at + 1].length)
                          : 0;
    if (method == 0) {
        error(p, "\"request\" needs a method after it: get, post, put, patch, delete, head or "
                 "options.");
        return;
    }
    if (at + 2 >= p->count) {
        error(p, "a request needs an address after its method, as in \"request get "
                 "https://example.com/users\".");
        return;
    }
    size_t next = at + 2; /* the token after the address */
    uint64_t kind = FNB_ADDRESS_PARTS, made[6] = {0, 0, 0, 0, FNB_TIMEOUT_DEFAULT, 0};
    uint32_t slot = 0;
    Text text = {NULL, 0, 0};
    Operands address = {NULL, 0, 0};
    bool ok = true;
    char name[128];
    if (word_at(p, at + 2, "get") && word_at(p, at + 3, "memory")) {
        /* get memory N as text: a slot holds the whole address */
        SlotType type = TYPE_NONE;
        while (next < p->count && !word_at(p, next, "with")) {
            next++;
        }
        int got = read_get(p, p->line, p->tokens, at + 2, next, &slot, &type);
        if (got == 0) {
            error(p, "a request's address is written out, read from a text slot, or read from "
                     "the environment.");
        } else if (got > 0 && type != TYPE_TEXT) {
            error(p, "a request's address is text, but %s is %s.",
                  slot_text(p, slot, name, sizeof name), type_name(type));
            got = -1;
        }
        ok = got > 0;
        kind = FNB_ADDRESS_SLOT;
        push(p, &address, slot);
    } else if (word_at(p, at + 2, "get")) {
        /* get <name> from env */
        next = at + 6 <= p->count ? at + 6 : p->count;
        Value value = read_value(p, at + 2, next, false);
        if (value.kind == VALUE_ENV && value.source == FNB_SOURCE_ENV) {
            kind = FNB_ADDRESS_ENV;
            push(p, &address, env_name(p, &value));
        } else {
            if (value.kind != VALUE_BAD) {
                error(p, "a request's address is written out, read from a text slot, or read "
                         "from the environment.");
            }
            ok = false;
        }
    } else {
        /* Written out: it runs to the next space, and holds no space but
         * inside the braces around a value. */
        size_t from = p->tokens[at + 2].start, end = from;
        size_t scheme = fnb_address_scheme(p->line + from, p->line_length - from);
        while (end < p->line_length && p->line[end] != ' ' && p->line[end] != '\t' &&
               p->line[end] != '\r') {
            if (p->line[end] == '{' && (end + 1 >= p->line_length || p->line[end + 1] != '{')) {
                const char *close = memchr(p->line + end, '}', p->line_length - end);
                if (close != NULL) {
                    end = (size_t)(close - p->line);
                }
            } else if (p->line[end] == '{') {
                end++;
            }
            end++;
        }
        if (scheme == 0 || memchr(p->line + from, '{', scheme) != NULL) {
            error(p, "a request's address starts with http:// or https://, or is a text slot or "
                     "read from the environment.");
            ok = false;
        }
        while (next < p->count && p->tokens[next].start < end) {
            next++;
        }
        ok = ok && read_parts_text(p, p->line, from, end, p->scratch, &text, &address,
                                   "an address");
        if (ok) {
            flush_text(p, &text, &address);
        }
        for (size_t i = 0; ok && i + 1 < address.count; i += 2) {
            if (address.items[i] != FNB_PART_CONSTANT &&
                (address.items[i] < FNB_TEXT || address.items[i] > FNB_BOOLEAN)) {
                error(p, "a value in an address is text, a number or a boolean, and %s "
                         "is none of them.",
                      slot_text(p, (uint32_t)address.items[i + 1], name, sizeof name));
                ok = false;
            }
        }
        if (ok && (address.count < 2 || address.items[0] != FNB_PART_CONSTANT)) {
            error(p, "a request's address starts with http:// or https://, or is a text slot or "
                     "read from the environment.");
            ok = false;
        }
    }
    /* The line's tokens are read again: reading the address's values used
     * the scratch list, not them. */
    if (ok && request_options(p, next, made)) {
        Operands all = {NULL, 0, 0};
        if (reply != 0) {
            push(p, &all, reply);
        }
        push(p, &all, method);
        for (size_t i = 0; i < 6; i++) {
            push(p, &all, made[i]);
        }
        push(p, &all, kind);
        for (size_t i = 0; i < address.count; i++) {
            push(p, &all, address.items[i]);
        }
        emit(p, (uint16_t)(reply != 0 ? OP_REQUEST_INTO : OP_REQUEST), 0, all.items, all.count);
        free(all.items);
    }
    free(text.data);
    free(address.items);
}

static void statement_set_the(Phase2 *p)
{
    if (word_at(p, 2, "http") && word_at(p, 3, "code") && word_at(p, 4, "to")) {
        emit_number(p, OP_SET_STATUS, 5, 100, 599, "\"set the http code\"",
                    "an http code is a number from 100 to 599.");
        return;
    }
    if (p->count <= 5 || !word_at(p, 3, "header") || !word_at(p, 4, "to")) {
        not_yet(p, "set"); /* `set the …` of later steps */
        return;
    }
    const Token *name = &p->tokens[2];
    if (name->kind == TOKEN_QUOTED || !fnb_request_name(p->line + name->start, name->length)) {
        error(p, "\"%.*s\" can't be a header's name.", (int)(name->length < 64 ? name->length : 64),
              p->line + name->start);
        return;
    }
    uint64_t header = fnb_text(&p->writer, p->line + name->start, name->length);
    Value value = read_value(p, 5, p->count, false);
    switch (value.kind) {
    case VALUE_ENV:
        if (sourced_text(p, &value)) {
            emit2(p, OP_SET_HEADER, source_flags(&value), header, env_name(p, &value));
        }
        break;
    case VALUE_READ:
        if (value.type != TYPE_TEXT) {
            error(p, "a header's value is text, but memory %lu is %s.", (unsigned long)value.slot,
                  type_name(value.type));
        } else {
            emit2(p, OP_SET_HEADER, 0, header, value.slot);
        }
        break;
    case VALUE_LITERAL:
        emit2(p, OP_SET_HEADER, FNB_VALUE_CONSTANT, header, literal_text(p, &value));
        break;
    case VALUE_BAD:
        break;
    default:
        error(p, "a header's value is text on one line.");
        break;
    }
}

/* set <name> of memory N as <type> to <value>: the property takes a value
 * of the type the line names. */
static void set_property(Phase2 *p)
{
    uint32_t thing = 0;
    SlotType held;
    size_t at = 1; /* where the thing's slot starts, after the names */
    is_property_read(p->line, p->tokens, 1, p->count, &at);
    size_t connector = at + 2;
    while (connector < p->count && !word_at(p, connector, "to") &&
           !word_at(p, connector, "from")) {
        connector++;
    }
    SlotType type = TYPE_NONE;
    if (slot_at(p, at, &thing) && word_at(p, at + 2, "as") && connector < p->count) {
        type = type_from_words(p->line, p->tokens, at + 3, connector);
    }
    if (type != TYPE_TEXT && type != TYPE_INTEGER && type != TYPE_DECIMAL &&
        type != TYPE_BOOLEAN && type != TYPE_THING && type != TYPE_GROUP) {
        error(p, ".festl sets a property with \"set <name> of memory 1 as <type> to <value>\", "
                 "with text, an integer, a decimal, a boolean, a thing or a group as the type.");
        return;
    }
    if (connector + 1 >= p->count) {
        error(p, "\"set\" needs a value after \"%s\".",
              word_at(p, connector, "from") ? "from" : "to");
        return;
    }
    if (!live_type(p, thing, &held)) {
        return;
    }
    if (held != TYPE_THING) {
        error(p, "memory %lu is %s, and only a thing has properties.", (unsigned long)thing,
              type_name(held));
        return;
    }
    if (!property_names(p, 1, at)) {
        return;
    }
    Value value = read_value(p, connector + 1, p->count, false);
    uint64_t constant;
    unsigned opcode = OP_SET_PROPERTY + code_of(type);
    const char *given = NULL;
    switch (value.kind) {
    case VALUE_READ:
        if (value.type != type) {
            given = type_name(value.type);
            break;
        }
        emit2(p, opcode, 0, property_operand(p, thing, 1, at), value.slot);
        return;
    case VALUE_ENV:
        if (value.source == FNB_SOURCE_PROPERTY) {
            not_yet(p, "a property set from a property");
            return;
        }
        if (type != TYPE_TEXT && random_number_here(p, &value, "a property")) {
            return;
        }
        if (type != TYPE_TEXT) {
            given = "text";
            break;
        }
        emit2(p, opcode, source_flags(&value), property_operand(p, thing, 1, at),
              env_name(p, &value));
        return;
    case VALUE_LITERAL:
        if (type == TYPE_THING || type == TYPE_GROUP) {
            given = value.shape == LITERAL_INTEGER   ? "an integer"
                    : value.shape == LITERAL_DECIMAL ? "a decimal"
                                                     : shape_name(value.shape);
            break;
        }
        if (type != TYPE_TEXT && shape_type(value.shape) != type &&
            !(type == TYPE_DECIMAL && value.shape == LITERAL_INTEGER)) {
            given = value.shape == LITERAL_INTEGER   ? "an integer"
                    : value.shape == LITERAL_DECIMAL ? "a decimal"
                                                     : shape_name(value.shape);
            break;
        }
        if (literal_constant(p, &value, thing, type, &constant)) {
            emit2(p, opcode, FNB_VALUE_CONSTANT, property_operand(p, thing, 1, at), constant);
        }
        return;
    case VALUE_BAD:
        return;
    default:
        error(p, "a property takes a value on one line.");
        return;
    }
    error(p, "this line sets the property as %s, but received %s.", type_name(type), given);
}

/* Whether the slot holds a group of things; reports it when not. */
static bool group_of_things(Phase2 *p, uint32_t group)
{
    SlotType type;
    char name[128];
    if (!live_type(p, group, &type)) {
        return false;
    }
    if (type != TYPE_GROUP || item_of(p, group) != TYPE_THING) {
        error(p, "%s is %s%s%s, and this needs a group of things.",
              slot_text(p, group, name, sizeof name), type_name(type),
              type == TYPE_GROUP ? " of " : "",
              type == TYPE_GROUP ? item_type_plural(item_of(p, group)) : "");
        return false;
    }
    return true;
}

/* <place> of memory G, in tokens[from..to): a whole number or an integer
 * slot, and a group of things. */
static bool read_place(Phase2 *p, size_t from, size_t to, uint32_t *group, uint64_t *place,
                       bool *constant)
{
    if (to < from + 4 || !word_at(p, to - 3, "of") || !slot_at(p, to - 2, group)) {
        error(p, "\"index\" needs a place and a group, as in \"index 1 of memory 2\".");
        return false;
    }
    if (!group_of_things(p, *group)) {
        return false;
    }
    Value value = read_value(p, from, to - 3, false);
    if (value.kind == VALUE_READ && value.type == TYPE_INTEGER) {
        *place = value.slot;
        *constant = false;
        return true;
    }
    if (value.kind == VALUE_LITERAL && value.shape == LITERAL_INTEGER) {
        *constant = true;
        return literal_number(p, &value, false, place);
    }
    if (value.kind != VALUE_BAD) {
        error(p, "\"index\" needs a whole number, such as 1 or an integer slot.");
    }
    return false;
}

/* extract index <place> of memory G to memory T */
static void statement_extract(Phase2 *p)
{
    uint32_t thing, group;
    uint64_t place;
    bool constant;
    SlotType held;
    if (p->count < 9 || !word_at(p, 1, "index") || !word_at(p, p->count - 3, "to") ||
        !slot_at(p, p->count - 2, &thing)) {
        error(p, "\"extract\" needs a place, a group and a slot, as in \"extract index 1 of "
                 "memory 2 to memory 3\".");
        return;
    }
    if (!live_type(p, thing, &held)) {
        return;
    }
    if (held != TYPE_THING) {
        error(p, "\"extract\" gives a thing, but memory %lu is %s.", (unsigned long)thing,
              type_name(held));
        return;
    }
    if (!read_place(p, 2, p->count - 3, &group, &place, &constant) ||
        !not_looped_over(p, group)) {
        return;
    }
    emit3(p, OP_GROUP_EXTRACT, constant ? FNB_VALUE_CONSTANT : 0, thing, group, place);
    borrows_set(&p->borrows, thing, 0); /* the slot's own from here */
}

static bool statement_set(Phase2 *p, uint32_t *target)
{
    uint32_t slot;
    if (!slot_at(p, 1, &slot)) {
        size_t thing_at;
        if (word_at(p, 1, "the")) {
            statement_set_the(p);
        } else if (is_property_read(p->line, p->tokens, 1, p->count, &thing_at)) {
            set_property(p);
        } else {
            error(p, "\"set\" needs a slot, a property of a thing, or \"the\" and a part of "
                     "the response.");
        }
        return false;
    }
    bool from = word_at(p, 3, "from");
    if (!from && !word_at(p, 3, "to")) {
        error(p, "\"set\" needs \"to\" or \"from\" after the slot.");
        return false;
    }
    if (p->count == 4) {
        error(p, "\"set\" needs a value after \"%s\".", from ? "from" : "to");
        return false;
    }
    SlotType type;
    if (!live_type(p, slot, &type)) {
        return false;
    }
    bool attempt_line = false;
    if (!from && reads_attempt(p, 4, &attempt_line)) {
        /* set memory N to message of attempt, or to line of attempt */
        uint64_t attempt = 0;
        if (type != (attempt_line ? TYPE_INTEGER : TYPE_TEXT)) {
            error(p, attempt_line ? "an attempt's line is an integer, but memory %lu is %s."
                                  : "an attempt's message is text, but memory %lu is %s.",
                  (unsigned long)slot, type_name(type));
        } else if (read_attempt(p, 7, p->count, &attempt)) {
            uint64_t operands[2] = {slot, attempt};
            emit(p, attempt_line ? OP_ATTEMPT_LINE : OP_ATTEMPT_MESSAGE, 0, operands, 2);
        }
        return false;
    }
    if (!from && word_at(p, 4, "changed") && word_at(p, 5, "rows") && p->count == 6) {
        /* set memory N to changed rows */
        if (type != TYPE_INTEGER) {
            error(p, "\"changed rows\" gives an integer, but memory %lu is %s.",
                  (unsigned long)slot, type_name(type));
        } else {
            emit1(p, OP_CHANGED_ROWS, 0, slot);
        }
        return false;
    }
    bool unsafe = from && word_at(p, 4, "unsafe") && word_at(p, 5, "query");
    if (unsafe || (from && word_at(p, 4, "query"))) {
        /* set memory N from query <sql>: the rows, as a group of things */
        if (group_of_things(p, slot) && not_looped_over(p, slot)) {
            emit_query(p, unsafe ? 5 : 4, unsafe, slot);
        }
        return false;
    }
    if (from && word_at(p, 4, "request")) {
        /* set memory N from request <method> <address> …: the reply */
        if (type != TYPE_THING) {
            char name[128];
            error(p, "a request's reply is a thing, but %s is %s.",
                  slot_text(p, slot, name, sizeof name), type_name(type));
        } else {
            emit_request(p, 4, slot);
        }
        return false;
    }
    if (!from && word_at(p, 4, "count") && word_at(p, 5, "of")) {
        /* set memory N to count of memory G */
        uint32_t group;
        SlotType group_type;
        if (p->count != 8 || !slot_at(p, 6, &group)) {
            error(p, "\"count of\" needs one group, such as memory 1.");
        } else if (live_type(p, group, &group_type)) {
            if (group_type != TYPE_GROUP) {
                error(p, "\"count of\" needs a group, but memory %lu is %s.",
                      (unsigned long)group, type_name(group_type));
            } else if (type != TYPE_INTEGER) {
                error(p, "\"count of\" gives an integer, but memory %lu is %s.",
                      (unsigned long)slot, type_name(type));
            } else {
                emit2(p, OP_GROUP_COUNT, 0, slot, group);
            }
        }
        return false;
    }
    if (word_at(p, 4, "index")) {
        /* set memory T from index <place> of memory G */
        uint32_t group;
        uint64_t place;
        bool constant_place;
        if (type != TYPE_THING) {
            error(p, "\"index … of\" gives a thing, but memory %lu is %s.", (unsigned long)slot,
                  type_name(type));
        } else if (read_place(p, 5, p->count, &group, &place, &constant_place)) {
            emit3(p, OP_GROUP_INDEX, constant_place ? FNB_VALUE_CONSTANT : 0, slot, group, place);
            if (!borrows_set(&p->borrows, slot, group)) {
                p->out_of_memory = true;
            }
        }
        return false;
    }
    if (!from && word_at(p, 4, "position") && word_at(p, 5, "of")) {
        /* set memory N to position of memory T in memory G */
        uint32_t thing, group;
        SlotType held;
        if (p->count != 11 || !slot_at(p, 6, &thing) || !word_at(p, 8, "in") ||
            !slot_at(p, 9, &group)) {
            error(p, "\"position of\" needs a thing and a group, as in \"position of memory 1 "
                     "in memory 2\".");
        } else if (type != TYPE_INTEGER) {
            error(p, "\"position of\" gives an integer, but memory %lu is %s.",
                  (unsigned long)slot, type_name(type));
        } else if (live_type(p, thing, &held) && group_of_things(p, group)) {
            if (held != TYPE_THING) {
                error(p, "\"position of\" needs a thing, but memory %lu is %s.",
                      (unsigned long)thing, type_name(held));
            } else {
                emit3(p, OP_GROUP_POSITION, 0, slot, group, thing);
            }
        }
        return false;
    }
    if (type == TYPE_GROUP || type == TYPE_THING) {
        /* A thing or a group is read from JSON text with `from`, or from
         * a property that holds one (3.21). */
        const char *how =
            type == TYPE_GROUP
                ? "a group takes its items one at a time, with \"add\", or is read from JSON "
                  "text with \"from\"."
                : "a thing takes its properties one at a time, as in \"set name of memory 1 as "
                  "text to Bob\", comes from \"index … of\" a group, or is read from JSON text "
                  "with \"from\".";
        unsigned read = OP_CONVERT_PAIR(code_of(TYPE_TEXT), code_of(type));
        if (!from) {
            error(p, "%s", how);
            return false;
        }
        if (type == TYPE_GROUP && !not_looped_over(p, slot)) {
            return false;
        }
        Value json = read_value(p, 4, p->count, true);
        if (json.kind == VALUE_READ && json.type == TYPE_TEXT) {
            emit2(p, read, 0, slot, json.slot);
        } else if (json.kind == VALUE_ENV && json.source == FNB_SOURCE_PROPERTY &&
                   json.type == type) {
            emit2(p, OP_GET_PROPERTY + code_of(type), 0, slot, env_name(p, &json));
        } else if (json.kind == VALUE_ENV && json.type == TYPE_TEXT) {
            emit2(p, read, source_flags(&json), slot, env_name(p, &json));
        } else if (json.kind == VALUE_ENV) {
            error(p, "memory %lu is %s, but this line reads the property as %s.",
                  (unsigned long)slot, type_name(type), type_name(json.type));
        } else if (json.kind == VALUE_LITERAL) {
            emit2(p, read, FNB_VALUE_CONSTANT, slot, literal_text(p, &json));
        } else if (json.kind != VALUE_BAD) {
            error(p, "%s", how);
        }
        return false;
    }
    Value value = read_value(p, 4, p->count, from);
    uint64_t constant;
    switch (value.kind) {
    case VALUE_BAD:
        break;
    case VALUE_BLOCK_QUOTE:
        if (type != TYPE_TEXT) {
            mismatch(p, slot, type, "text");
        }
        *target = slot;
        return true;
    case VALUE_INPUT:
        if (type == TYPE_FILE) {
            error(p, "input can't go into a file slot. Read it into text first.");
        } else {
            emit1(p, OP_READ_INPUT + code_of(type), 0, slot);
        }
        break;
    case VALUE_ENV:
        if (value.source == FNB_SOURCE_RANDOM && value.type != TYPE_TEXT) {
            /* A random number is its own type: a whole one fits a decimal
             * slot too, and `from` makes text of either. */
            if (type == TYPE_TEXT && from) {
                emit2(p, OP_MEMORY_SET_TEXT, source_flags(&value), slot, env_name(p, &value));
            } else if (type == value.type || type == TYPE_DECIMAL) {
                emit2(p, OP_CONVERT_PAIR(code_of(TYPE_TEXT), code_of(type)),
                      source_flags(&value), slot, env_name(p, &value));
            } else {
                mismatch(p, slot, type, type_name(value.type));
            }
            break;
        }
        if (value.source == FNB_SOURCE_PROPERTY) {
            /* A property is read as the slot's own type. */
            if (value.type != type) {
                error(p, "memory %lu is %s, but this line reads the property as %s.",
                      (unsigned long)slot, type_name(type), type_name(value.type));
            } else if (type == TYPE_TEXT) {
                emit2(p, OP_MEMORY_SET_TEXT, source_flags(&value), slot, env_name(p, &value));
            } else {
                emit2(p, OP_CONVERT_PAIR(code_of(TYPE_TEXT), code_of(type)),
                      source_flags(&value), slot, env_name(p, &value));
            }
            break;
        }
        /* A variable is text: `to` needs a text slot, and `from` converts. */
        if (type == TYPE_TEXT) {
            emit2(p, OP_MEMORY_SET_TEXT, source_flags(&value), slot, env_name(p, &value));
        } else if (from && converts(TYPE_TEXT, type)) {
            emit2(p, OP_CONVERT_PAIR(code_of(TYPE_TEXT), code_of(type)), source_flags(&value),
                  slot, env_name(p, &value));
        } else {
            mismatch(p, slot, type, "text");
        }
        break;
    case VALUE_FILE_PATH:
        if (value.from == value.to) {
            error(p, "\"set\" needs a path after \"file\".");
        } else if (type != TYPE_TEXT) {
            error(p, "can't convert a file to %s.", type_name(type));
        } else {
            emit2(p, OP_READ_FILE_TEXT, 0, slot, literal_text(p, &value));
        }
        break;
    case VALUE_READ:
        if (value.type == type) {
            emit2(p, set_opcode(type), 0, slot, value.slot);
        } else if (from ? converts(value.type, type)
                        : (type == TYPE_DECIMAL && value.type == TYPE_INTEGER)) {
            if (value.type == TYPE_FILE) {
                use_file(p, value.slot, FNB_FILE_READ); /* its contents are read */
            }
            emit2(p, OP_CONVERT_PAIR(code_of(value.type), code_of(type)), 0, slot, value.slot);
        } else if (from) {
            error(p, "can't convert %s to %s.", type_name(value.type), type_name(type));
        } else {
            mismatch(p, slot, type, type_name(value.type));
        }
        break;
    case VALUE_LITERAL:
        if (!from || shape_type(value.shape) == type) {
            if (literal_constant(p, &value, slot, type, &constant)) {
                emit2(p, set_opcode(type), FNB_VALUE_CONSTANT, slot, constant);
            }
        } else if (!converts(shape_type(value.shape), type)) {
            error(p, "can't convert %s to %s.", type_name(shape_type(value.shape)),
                  type_name(type));
        } else if (literal_constant(p, &value, slot, shape_type(value.shape), &constant)) {
            /* The literal keeps its own type, and the conversion runs. */
            emit2(p, OP_CONVERT_PAIR(code_of(shape_type(value.shape)), code_of(type)),
                  FNB_VALUE_CONSTANT, slot, constant);
        }
        break;
    }
    return false;
}

/* Returns true when the statement opened a block quote. */
/* `print <value>`, and with `base` set to OP_RESPOND_FROM_PRINT, `respond
 * with <value>`: the value starts at tokens[at]. */
static bool statement_show(Phase2 *p, size_t at, unsigned base)
{
    if (p->count <= at) {
        error(p, base == 0 ? "\"print\" needs a value." : "\"respond with\" needs a value.");
        return false;
    }
    Value value = read_value(p, at, p->count, false);
    switch (value.kind) {
    case VALUE_BLOCK_QUOTE:
        p->quote_base = base;
        return true;
    case VALUE_READ:
        if (value.type == TYPE_FILE) {
            error(p, base == 0 ? "memory %lu is a file and can't be printed. Copy its contents "
                                 "into a text slot first."
                               : "memory %lu is a file slot. To send a file, use \"respond with "
                                 "file\" and its path.",
                  (unsigned long)value.slot);
            break;
        }
        if (value.type == TYPE_GROUP || value.type == TYPE_THING) {
            emit1(p, base + (value.type == TYPE_GROUP ? OP_PRINT_GROUP : OP_PRINT_THING), 0,
                  value.slot);
            break;
        }
        emit1(p,
              base + (value.type == TYPE_INTEGER   ? OP_PRINT_INTEGER
                      : value.type == TYPE_DECIMAL ? OP_PRINT_DECIMAL
                      : value.type == TYPE_BOOLEAN ? OP_PRINT_BOOLEAN
                                                   : OP_PRINT_TEXT),
              0, value.slot);
        break;
    case VALUE_ENV:
        if (sourced_text(p, &value)) {
            emit1(p, base + OP_PRINT_TEXT, source_flags(&value), env_name(p, &value));
        }
        break;
    case VALUE_LITERAL:
        if (word_at(p, at, "from")) {
            not_yet(p, "print from"); /* `print from input` */
        } else {
            emit1(p, base + OP_PRINT_TEXT_CONSTANT, 0, literal_text(p, &value));
        }
        break;
    default:
        break;
    }
    return false;
}

/* add <value> to memory G: the value is of the type the group holds. */
static void group_add(Phase2 *p, uint32_t group, size_t from, size_t to)
{
    SlotType item = item_of(p, group);
    unsigned opcode = OP_GROUP_ADD + code_of(item);
    char name[128];
    if (!not_looped_over(p, group)) {
        return;
    }
    Value value = read_value(p, from, to, false);
    uint64_t constant;
    const char *given = NULL;
    switch (value.kind) {
    case VALUE_READ:
        if (value.type != item) {
            given = type_name(value.type);
        } else {
            emit2(p, opcode, 0, group, value.slot);
            if (item == TYPE_THING && !borrows_set(&p->borrows, value.slot, group)) {
                p->out_of_memory = true; /* the slot shows the group's thing from here */
            }
        }
        break;
    case VALUE_ENV:
        if (item != TYPE_TEXT && random_number_here(p, &value, "a group")) {
            break;
        }
        if (item != TYPE_TEXT) {
            given = "text";
        } else if (sourced_text(p, &value)) {
            emit2(p, opcode, source_flags(&value), group, env_name(p, &value));
        }
        break;
    case VALUE_LITERAL:
        if (item == TYPE_TEXT) {
            emit2(p, opcode, FNB_VALUE_CONSTANT, group, literal_text(p, &value));
        } else if (item == TYPE_THING) {
            given = value.shape == LITERAL_INTEGER   ? "an integer"
                    : value.shape == LITERAL_DECIMAL ? "a decimal"
                                                     : shape_name(value.shape);
        } else if (shape_type(value.shape) != item &&
                   !(item == TYPE_DECIMAL && value.shape == LITERAL_INTEGER)) {
            given = value.shape == LITERAL_INTEGER   ? "an integer"
                    : value.shape == LITERAL_DECIMAL ? "a decimal"
                                                     : shape_name(value.shape);
        } else if (literal_constant(p, &value, group, item, &constant)) {
            emit2(p, opcode, FNB_VALUE_CONSTANT, group, constant);
        }
        break;
    case VALUE_BLOCK_QUOTE:
    case VALUE_INPUT:
    case VALUE_FILE_PATH:
        error(p, "\"add\" needs a value of the type the group holds.");
        break;
    default:
        break;
    }
    if (given != NULL) {
        error(p, "%s is a group of %s, so it can't take %s.",
              slot_text(p, group, name, sizeof name), item_type_plural(item), given);
    }
}

/* remove index <number> of memory G */
static void statement_remove(Phase2 *p)
{
    uint32_t group;
    SlotType type;
    char name[128];
    if (p->count < 6 || !word_at(p, 1, "index") || !word_at(p, p->count - 3, "of") ||
        !slot_at(p, p->count - 2, &group)) {
        error(p, "\"remove\" needs a place and a group, as in \"remove index 1 of memory 2\".");
        return;
    }
    if (!live_type(p, group, &type)) {
        return;
    }
    if (type != TYPE_GROUP) {
        error(p, "\"remove\" needs a group, but %s is %s.",
              slot_text(p, group, name, sizeof name), type_name(type));
        return;
    }
    if (!not_looped_over(p, group)) {
        return;
    }
    Value value = read_value(p, 2, p->count - 3, false);
    uint64_t constant;
    if (value.kind == VALUE_READ && value.type == TYPE_INTEGER) {
        emit2(p, OP_GROUP_REMOVE, 0, group, value.slot);
    } else if (value.kind == VALUE_LITERAL && value.shape == LITERAL_INTEGER) {
        if (literal_number(p, &value, false, &constant)) {
            emit2(p, OP_GROUP_REMOVE, FNB_VALUE_CONSTANT, group, constant);
        }
    } else if (value.kind != VALUE_BAD) {
        error(p, "\"remove index\" needs a whole number, such as 1 or an integer slot.");
    }
}

/* Whether the slot is one a `for each` loop gave its item or its index. */
static bool loop_slot(void *context, uint32_t slot)
{
    const Phase2 *p = context;
    for (size_t i = 0; i < p->open_count; i++) {
        if (p->open[i].item != 0 && (p->open[i].item == slot || p->open[i].index == slot)) {
            return true;
        }
    }
    return false;
}

/* stop loop, or stop loop N for the loop N loops out. */
static void statement_stop(Phase2 *p)
{
    uint64_t out = 1;
    if (p->count > 3 || (p->count == 3 && p->tokens[2].kind != TOKEN_NUMBER)) {
        error(p, ".festl writes \"stop loop\", or \"stop loop\" and how many loops out.");
        return;
    }
    if (p->count == 3) {
        out = 0;
        for (size_t i = 0; i < p->tokens[2].length && out < 1000000; i++) {
            char c = p->line[p->tokens[2].start + i];
            out = (c >= '0' && c <= '9') ? out * 10 + (uint64_t)(c - '0') : 1000000;
        }
    }
    const struct Open *loop = NULL;
    for (size_t i = p->open_count; i > 0 && loop == NULL && out > 0; i--) {
        if (p->open[i - 1].kind == OPEN_CONTEXT) {
            break;
        }
        if (p->open[i - 1].kind == OPEN_ATTEMPT) {
            error(p, "\"stop loop\" can't leave an attempt: an attempt is left through its "
                     "end.");
            return;
        }
        if (p->open[i - 1].kind == OPEN_LOOP && --out == 0) {
            loop = &p->open[i - 1];
        }
    }
    if (loop == NULL) {
        error(p, "\"stop loop\" has no loop around it.");
        return;
    }
    uint32_t changed = 0;
    if (!flow_unchanged_since(&p->flow, loop->flow_depth, loop_slot, p, &changed)) {
        char name[128];
        error(p, "%s isn't as it was when the loop began. Free it or assign it before "
                 "\"stop loop\".",
              slot_text(p, changed, name, sizeof name));
        return;
    }
    emit1(p, OP_STOP_LOOP, 0, loop->instruction);
}

/* for each <type> in memory G as memory I at memory X do: tokens[from..to)
 * stand between `for each` and `do`. */
static void open_for_each(Phase2 *p, size_t from, size_t to)
{
    uint32_t group = 0, item = 0, index = 0;
    SlotType type = TYPE_NONE, held = from < to ? item_type_from_word(p->line, &p->tokens[from])
                                                : TYPE_NONE;
    char name[128];
    bool ok = false;
    if (to - from != 10 || !word_at(p, from + 1, "in") || !slot_at(p, from + 2, &group) ||
        !word_at(p, from + 4, "as") || !slot_at(p, from + 5, &item) ||
        !word_at(p, from + 7, "at") || !slot_at(p, from + 8, &index) || held == TYPE_NONE) {
        error(p, ".festl writes \"for each <type> in memory 1 as memory 2 at memory 3 do\", "
                 "with text, integer, decimal, boolean or thing as the type.");
    } else if (!live_type(p, group, &type)) {
    } else if (type != TYPE_GROUP) {
        error(p, "\"for each\" needs a group, but %s is %s.",
              slot_text(p, group, name, sizeof name), type_name(type));
    } else if (item_of(p, group) != held) {
        error(p, "%s is a group of %s, not of %s.", slot_text(p, group, name, sizeof name),
              item_type_plural(item_of(p, group)), item_type_plural(held));
    } else if (item == index || item == group || index == group ||
               flow_get(&p->flow, item).status != FLOW_NONE ||
               flow_get(&p->flow, index).status != FLOW_NONE) {
        error(p, "\"for each\" needs two slots of its own, not assigned, for the item and its "
                 "index.");
    } else {
        ok = true;
    }
    if (ok) {
        fnb_use_slot(&p->writer, item);
        fnb_use_slot(&p->writer, index);
        flow_set(&p->flow, item, FLOW_LIVE, (uint32_t)held);
        flow_set(&p->flow, index, FLOW_LIVE, (uint32_t)TYPE_INTEGER);
        open_push(p, OPEN_LOOP, group, item, index);
        uint64_t operands[3] = {group, item, index};
        emit(p, OP_FOR_EACH, (uint16_t)(code_of(held) << FNB_GROUP_ITEM_SHIFT), operands, 3);
    } else {
        /* Keep the blocks in step so the lines after still read well. */
        open_push(p, OPEN_LOOP, 0, 0, 0);
    }
    flow_while(&p->flow);
}

static void statement_arithmetic(Phase2 *p, Keyword verb)
{
    /* add <value> to <slot>, subtract <value> from <slot>,
     * multiply <slot> by <value>, divide <slot> by <value> */
    const char *connector = verb == KW_ADD ? "to" : verb == KW_SUBTRACT ? "from" : "by";
    uint32_t slot = 0;
    size_t value_from, value_to;
    bool parsed;
    if (verb == KW_ADD || verb == KW_SUBTRACT) {
        parsed = p->count >= 5 && slot_at(p, p->count - 2, &slot) &&
                 word_at(p, p->count - 3, connector);
        value_from = 1;
        value_to = p->count - 3;
    } else {
        parsed = p->count >= 5 && slot_at(p, 1, &slot) && word_at(p, 3, connector);
        value_from = 4;
        value_to = p->count;
    }
    if (!parsed) {
        error(p, "\"%s\" needs a value, \"%s\" and a slot.", keyword_text(verb), connector);
        return;
    }
    SlotType type;
    if (!live_type(p, slot, &type)) {
        return;
    }
    if (type == TYPE_GROUP && verb == KW_ADD) {
        group_add(p, slot, value_from, value_to);
        return;
    }
    if (!is_numeric(type)) {
        error(p, "\"%s\" needs a number slot, but memory %lu is %s.", keyword_text(verb),
              (unsigned long)slot, type_name(type));
        return;
    }
    unsigned opcode = (unsigned)(verb == KW_ADD        ? OP_ADD_INTEGER
                       : verb == KW_SUBTRACT ? OP_SUBTRACT_INTEGER
                       : verb == KW_MULTIPLY ? OP_MULTIPLY_INTEGER
                                             : OP_DIVIDE_INTEGER) +
                      (type == TYPE_DECIMAL ? 1u : 0u);

    Value value = read_value(p, value_from, value_to, false);
    uint64_t constant;
    if (random_number_here(p, &value, "arithmetic")) {
    } else if (value.kind == VALUE_ENV) {
        error(p, "\"%s\" needs a number, but received text.", keyword_text(verb));
    } else if (value.kind == VALUE_READ) {
        if (!is_numeric(value.type)) {
            error(p, "\"%s\" needs a number, but received %s.", keyword_text(verb),
                  type_name(value.type));
        } else if (type == TYPE_INTEGER && value.type == TYPE_DECIMAL) {
            mismatch(p, slot, type, "a decimal");
        } else {
            emit2(p, opcode, value.type != type ? FNB_VALUE_WIDEN : 0, slot, value.slot);
        }
    } else if (value.kind == VALUE_LITERAL || value.kind == VALUE_BLOCK_QUOTE) {
        if (value.kind == VALUE_BLOCK_QUOTE || value.shape == LITERAL_TEXT ||
            value.shape == LITERAL_BOOLEAN) {
            error(p, "\"%s\" needs a number, but received %s.", keyword_text(verb),
                  value.kind == VALUE_BLOCK_QUOTE ? "text" : shape_name(value.shape));
        } else if (literal_constant(p, &value, slot, type, &constant)) {
            emit2(p, opcode, FNB_VALUE_CONSTANT, slot, constant);
        }
    }
}

/* write <read> to file <path>, write <read> to memory N, and the same
 * for append (specification.md 3.8). */
static void statement_write(Phase2 *p, Keyword verb)
{
    const char *word = keyword_text(verb);
    /* The slot to write is a read, `get memory N as <type>`, so its `to`
     * comes after at least five tokens. */
    size_t to = p->count;
    for (size_t i = 5; i < p->count; i++) {
        if (word_at(p, i, "to")) {
            to = i;
            break;
        }
    }
    uint32_t slot = 0, target = 0;
    SlotType type = TYPE_NONE, target_type = TYPE_NONE;
    if (to == p->count) {
        if (p->count >= 3 && slot_at(p, 1, &slot)) {
            error(p, ".festl reads a slot with \"get memory %lu as <type>\".",
                  (unsigned long)slot);
        } else {
            error(p, "\"%s\" needs a slot to write, then \"to\".", word);
        }
        return;
    }
    int got = read_get(p, p->line, p->tokens, 1, to, &slot, &type);
    if (got == 0) {
        error(p, "\"%s\" needs a slot to write, then \"to\".", word);
    }
    if (got <= 0) {
        return;
    }
    bool to_path = word_at(p, to + 1, "file");
    if (!to_path && !(slot_at(p, to + 1, &target) && to + 3 == p->count)) {
        error(p, "\"%s\" needs \"file\" and a path, or a file slot, after \"to\".", word);
        return;
    }
    if (to_path && to + 2 >= p->count) {
        error(p, "\"%s\" needs a path after \"file\".", word);
        return;
    }
    if (type != TYPE_TEXT && type != TYPE_INTEGER && type != TYPE_DECIMAL &&
        type != TYPE_BOOLEAN) {
        error(p, "memory %lu is %s and can't be written. Copy its contents into a text slot "
                 "first.",
              (unsigned long)slot, type_name(type));
        return;
    }
    unsigned opcode = (unsigned)OP_FILE +
                      (verb == KW_WRITE ? (unsigned)FNB_WRITE : (unsigned)FNB_APPEND) * 16u +
                      code_of(type);
    if (to_path) {
        Value path = {VALUE_LITERAL, 0, TYPE_NONE, LITERAL_TEXT, to + 2, p->count, 0, false, 0, 0};
        emit2(p, opcode, FNB_VALUE_CONSTANT, literal_text(p, &path), slot);
        return;
    }
    if (!live_type(p, target, &target_type)) {
        return;
    }
    if (target_type != TYPE_FILE) {
        error(p, "\"%s\" needs a file slot after \"to\", but memory %lu is %s.", word,
              (unsigned long)target, type_name(target_type));
        return;
    }
    use_file(p, target, verb == KW_WRITE ? FNB_FILE_WRITE : FNB_FILE_APPEND);
    emit2(p, opcode, 0, target, slot);
}

static void statement_release(Phase2 *p, Keyword verb)
{
    uint32_t slot;
    SlotType type;
    if (p->count != 3 || !slot_at(p, 1, &slot)) {
        error(p, "\"%s\" needs one slot, such as $name or memory 1.", keyword_text(verb));
        return;
    }
    if (!live_type(p, slot, &type)) {
        return;
    }
    if (!flow_owned(&p->flow, slot)) {
        char name[128];
        error(p, "%s was assigned outside this block, so it can't be freed or assigned again "
                 "inside it.",
              slot_text(p, slot, name, sizeof name));
        return;
    }
    if (type == TYPE_GROUP && !not_looped_over(p, slot)) {
        return;
    }
    /* A slot that shows one of the group's things goes before the group. */
    uint32_t shown;
    while (type == TYPE_GROUP && borrows_take(&p->borrows, slot, &shown)) {
        if (flow_get(&p->flow, shown).status == FLOW_LIVE) {
            char name[128], group[128];
            error(p, "%s shows a thing of %s, so free it before the group.",
                  slot_text(p, shown, name, sizeof name),
                  slot_text(p, slot, group, sizeof group));
            return;
        }
    }
    borrows_set(&p->borrows, slot, 0);
    flow_set(&p->flow, slot, FLOW_NONE, 0);
    emit1(p, verb == KW_FREE ? OP_MEMORY_FREE : OP_MEMORY_CLEAR, 0, slot);
}

/* The label in tokens[at], in lowercase. */
static void read_label(const Phase2 *p, const Token *token, char label[64])
{
    size_t length = token->length < 63 ? token->length : 63;
    for (size_t i = 0; i < length; i++) {
        char c = p->line[token->start + i];
        label[i] = (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
    }
    label[length] = '\0';
}

static const struct BlockLabel *find_label(const Phase2 *p, const char *label)
{
    for (size_t i = 0; i < p->label_count; i++) {
        if (strcmp(p->labels[i].label, label) == 0) {
            return &p->labels[i];
        }
    }
    return NULL;
}

/* The line an error names for .festl line `line`. */
static size_t source_line(const Phase2 *p, size_t line)
{
    return p->line_map != NULL && line >= 1 && line <= p->line_count ? p->line_map[line - 1]
                                                                    : line;
}

/* ---- Attempts (specification.md 3.22) ---- */

/* The instruction that opens the context this line is in; SIZE_MAX for
 * the main program. */
static size_t context_now(const Phase2 *p)
{
    for (size_t i = p->open_count; i > 0; i--) {
        if (p->open[i - 1].kind == OPEN_CONTEXT) {
            return p->open[i - 1].instruction;
        }
    }
    return SIZE_MAX;
}

static bool inside_attempt(const Phase2 *p)
{
    for (size_t i = p->open_count; i > 0 && p->open[i - 1].kind != OPEN_CONTEXT; i--) {
        if (p->open[i - 1].kind == OPEN_ATTEMPT) {
            return true;
        }
    }
    return false;
}

/* `attempt`, whose label, if it has one, is tokens[from]. */
static void open_attempt(Phase2 *p, const Token *tokens, size_t from, size_t to)
{
    char label[64] = "";
    if (from < to) {
        read_label(p, &tokens[from], label);
        for (size_t i = 0; i < p->attempt_count; i++) {
            if (strcmp(p->attempts[i].label, label) == 0) {
                error(p, "the label \"%s\" is already used by the attempt on line %lu.", label,
                      (unsigned long)p->attempts[i].line);
                label[0] = '\0';
                break;
            }
        }
    }
    if (p->attempt_count == p->attempt_capacity) {
        size_t capacity = p->attempt_capacity ? p->attempt_capacity * 2 : 8;
        struct AttemptLabel *attempts = realloc(p->attempts, capacity * sizeof *attempts);
        if (attempts == NULL) {
            p->out_of_memory = true;
            return;
        }
        p->attempts = attempts;
        p->attempt_capacity = capacity;
    }
    struct AttemptLabel *made = &p->attempts[p->attempt_count++];
    memcpy(made->label, label, sizeof made->label);
    made->instruction = fnb_instruction_count(&p->writer);
    made->context = context_now(p);
    made->line = p->line_number;
    made->closed = false;
    open_push(p, OPEN_ATTEMPT, 0, 0, 0);
    emit(p, OP_ATTEMPT, 0, NULL, 0);
    flow_attempt(&p->flow);
}

/* The attempt that tokens[from..to) names: the one with that label, or
 * with no label the last one to end above this line. Its statements must
 * be over, and it must be in this line's context, where what it caught is
 * kept. Returns false after reporting an error. */
static bool read_attempt(Phase2 *p, size_t from, size_t to, uint64_t *instruction)
{
    const struct AttemptLabel *found = NULL;
    size_t context = context_now(p);
    if (to > from + 1) {
        error(p, "an attempt is named by one label, as in \"attempt load failed\".");
        return false;
    }
    if (from == to) {
        for (size_t i = 0; i < p->attempt_count; i++) {
            /* The last to end: around an attempt inside it, the outer one. */
            if (p->attempts[i].closed && p->attempts[i].context == context &&
                (found == NULL || p->attempts[i].ended > found->ended)) {
                found = &p->attempts[i];
            }
        }
        if (found == NULL) {
            error(p, "no attempt ends above this line in the same context.");
            return false;
        }
        *instruction = found->instruction;
        return true;
    }
    char label[64];
    read_label(p, &p->tokens[from], label);
    for (size_t i = 0; i < p->attempt_count; i++) {
        if (strcmp(p->attempts[i].label, label) == 0) {
            found = &p->attempts[i];
        }
    }
    if (found == NULL) {
        error(p, "no attempt labeled \"%s\" starts above this line.", label);
        return false;
    }
    if (!found->closed) {
        error(p, "the attempt \"%s\" has not ended here, so there is nothing to read yet.",
              label);
        return false;
    }
    if (found->context != context) {
        error(p, "the attempt \"%s\" is in another context, and only its own can read it.",
              label);
        return false;
    }
    *instruction = found->instruction;
    return true;
}

/* Whether tokens[at..count) are `message of attempt` or `line of attempt`,
 * with a label or none; `*line` says which. */
static bool reads_attempt(const Phase2 *p, size_t at, bool *line)
{
    if ((p->count != at + 3 && p->count != at + 4) || !word_at(p, at + 1, "of") ||
        !word_at(p, at + 2, "attempt")) {
        return false;
    }
    *line = word_at(p, at, "line");
    return *line || word_at(p, at, "message");
}

/* `without blocking`, whose label, if it has one, is tokens[from]. */
static void open_nonblocking(Phase2 *p, const Token *tokens, size_t from, size_t to)
{
    size_t instruction = fnb_instruction_count(&p->writer);
    if (from < to) {
        char label[64];
        read_label(p, &tokens[from], label);
        const struct BlockLabel *earlier = find_label(p, label);
        if (earlier != NULL) {
            error(p, "the label \"%s\" is already used by the non-blocking block on line %lu.",
                  label, (unsigned long)earlier->line);
        } else {
            if (p->label_count == p->label_capacity) {
                size_t capacity = p->label_capacity ? p->label_capacity * 2 : 8;
                struct BlockLabel *labels = realloc(p->labels, capacity * sizeof *labels);
                if (labels == NULL) {
                    p->out_of_memory = true;
                    return;
                }
                p->labels = labels;
                p->label_capacity = capacity;
            }
            struct BlockLabel *made = &p->labels[p->label_count++];
            memcpy(made->label, label, sizeof made->label);
            made->instruction = instruction;
            made->line = source_line(p, p->line_number);
        }
    }
    open_push(p, OPEN_CONTEXT, 0, 0, 0);
    emit(p, OP_NONBLOCKING, 0, NULL, 0);
    flow_block(&p->flow);
}

/* `on route <path> start`: the path is tokens[at], in single quotes. */
static void open_route(Phase2 *p, const Token *tokens, size_t at)
{
    static const char needs[] = "\"on route\" needs a path in single quotes, then \"start\".";
    if (tokens[at].kind != TOKEN_QUOTED) {
        error(p, "%s", needs);
    } else {
        Value path = {VALUE_LITERAL, 0, TYPE_TEXT, LITERAL_TEXT, at, at + 1, 0, false, 0, 0};
        const Token *saved = p->tokens;
        p->tokens = tokens;
        uint64_t packed = literal_text(p, &path);
        p->tokens = saved;
        /* The text as stored: quotes off, and '' as one apostrophe. */
        size_t length = (size_t)(packed >> 32);
        const char *text = (const char *)p->writer.constants + (size_t)(packed & 0xFFFFFFFFu);
        size_t other = 0;
        char piece[64];
        size_t line = source_line(p, p->line_number);
        switch (p->out_of_memory ? ROUTE_OK
                                 : routes_add(&p->routes, text, length, line, &other, piece)) {
        case ROUTE_OK:
            break;
        case ROUTE_NO_SLASH:
            error(p, "a route's path starts with \"/\", as in '/users/:id'.");
            break;
        case ROUTE_EMPTY_PIECE:
            error(p, "a route's path can't have an empty piece, as in '/users//list'.");
            break;
        case ROUTE_BAD_NAME:
            error(p, "\"%s\" can't be a parameter: after the colon comes a name of letters, "
                     "digits and underscores that starts with a letter.",
                  piece);
            break;
        case ROUTE_NAME_TWICE:
            error(p, "the parameter \"%s\" is named twice in this route.", piece);
            break;
        case ROUTE_BAD_TEXT:
            error(p, "a route's path can't hold \"?\", \"#\" or a tab.");
            break;
        case ROUTE_SAME_SHAPE:
            error(p, "this route has the same shape as the one on line %lu.", (unsigned long)other);
            break;
        }
        if (p->routes.out_of_memory) {
            p->out_of_memory = true;
        }
        emit1(p, OP_ON_ROUTE, 0, packed);
        open_push(p, OPEN_CONTEXT, 0, 0, 0);
        flow_block(&p->flow);
        return;
    }
    /* The block is still opened, so that its `end` is matched. */
    emit1(p, OP_ON_ROUTE, 0, fnb_text(&p->writer, "/", 1));
    open_push(p, OPEN_CONTEXT, 0, 0, 0);
    flow_block(&p->flow);
}

static void statement_wait(Phase2 *p)
{
    if (p->count != 3 || p->tokens[2].kind != TOKEN_WORD) {
        error(p, "\"wait for\" needs the label of one non-blocking block.");
        return;
    }
    char label[64];
    read_label(p, &p->tokens[2], label);
    const struct BlockLabel *block = find_label(p, label);
    if (block == NULL) {
        error(p, "no non-blocking block labeled \"%s\" starts above this line.", label);
        return;
    }
    emit1(p, OP_WAIT, 0, block->instruction);
}

static void statement_lock(Phase2 *p, Keyword verb)
{
    Operands slots = {NULL, 0, 0};
    size_t at = 1;
    bool ok = true;
    for (;;) {
        uint32_t slot;
        SlotType type;
        if (!slot_at(p, at, &slot)) {
            error(p, "\"%s\" needs a slot, or slots joined by \"and\".", keyword_text(verb));
            ok = false;
            break;
        }
        if (!live_type(p, slot, &type) || !push(p, &slots, slot)) {
            ok = false;
            break;
        }
        at += 2;
        if (at == p->count) {
            break;
        }
        if (!word_at(p, at, "and")) {
            error(p, "\"%s\" needs a slot, or slots joined by \"and\".", keyword_text(verb));
            ok = false;
            break;
        }
        at++;
    }
    if (ok && slots.count > UINT16_MAX) {
        error(p, "\"%s\" can't take this many slots.", keyword_text(verb));
    } else if (ok) {
        emit(p, verb == KW_LOCK ? OP_LOCK : OP_UNLOCK, 0, slots.items, slots.count);
    }
    free(slots.items);
}

/* Reads one side of a comparison: its type, and whether it is a constant. */
static bool read_compared(Phase2 *p, size_t from, size_t to, Value *value, SlotType *type)
{
    *value = read_value(p, from, to, false);
    switch (value->kind) {
    case VALUE_READ:
    case VALUE_ENV:
        *type = value->type;
        return true;
    case VALUE_LITERAL:
        if (value->shape == LITERAL_TEXT &&
            (to - from != 1 || p->tokens[from].kind != TOKEN_QUOTED)) {
            error(p, "text in a condition needs single quotes, as in 'Bob'.");
            return false;
        }
        *type = shape_type(value->shape);
        return true;
    case VALUE_BAD:
        return false; /* already reported */
    default:
        error(p, "text in a condition needs single quotes, as in 'Bob'.");
        return false;
    }
}

/* One side's operand in a comparison of `type`: a slot, or a constant. */
static bool compared_operand(Phase2 *p, const Value *value, SlotType type, uint64_t *operand)
{
    if (value->kind == VALUE_READ) {
        *operand = value->slot;
        return true;
    }
    if (value->kind == VALUE_ENV) {
        *operand = env_name(p, value);
        return true;
    }
    switch (type) {
    case TYPE_TEXT:
        *operand = literal_text(p, value);
        return true;
    case TYPE_BOOLEAN:
        *operand = word_at(p, value->from, "true") ? 1 : 0;
        return true;
    default:
        return literal_number(p, value, type == TYPE_DECIMAL, operand);
    }
}

/* Emits IF or WHILE with the condition in tokens[from..to) (5.4). */
static void emit_condition(Phase2 *p, unsigned opcode, size_t from, size_t to)
{
    Operands operands = {NULL, 0, 0};
    size_t at = from;
    size_t terms = 0;
    ConditionTerm term;
    bool ok = true;
    do {
        size_t at_start = at;
        bool valueless = false;
        switch (next_condition(p->line, p->tokens, &at, to, &term)) {
        case CONDITION_MISSING:
            error(p, "a condition is missing.");
            ok = false;
            break;
        case CONDITION_NO_COMPARISON:
            error(p, "this condition needs a comparison, such as \"equals\".");
            ok = false;
            break;
        case CONDITION_ONE_SIDED:
            error(p, "\"%s\" needs a value on each side.", keyword_text(term.comparison));
            ok = false;
            break;
        case CONDITION_LATER:
            error(p, "this condition can't be compiled yet.");
            ok = false;
            break;
        case CONDITION_ENV_HAS_SHAPE:
            error(p, "\"env has\" needs one name.");
            ok = false;
            break;
        case CONDITION_INPUT_SHAPE:
            error(p, "\"input remains\" takes nothing else.");
            ok = false;
            break;
        case CONDITION_ENV_HAS:
        case CONDITION_INPUT_REMAINS:
            valueless = true;
            break;
        case CONDITION_ATTEMPT_FAILED: {
            /* attempt [label] failed: the opcode, the attempt, and zero. */
            uint64_t attempt = 0;
            if (!read_attempt(p, term.left_from, term.left_to, &attempt)) {
                ok = false;
            } else if (++terms > FNB_MAX_CONDITIONS) {
                error(p, "this condition has too many comparisons.");
                ok = false;
            } else {
                ok = push(p, &operands, OP_ATTEMPT_FAILED) && push(p, &operands, attempt) &&
                     push(p, &operands, 0);
            }
            if (ok) {
                continue;
            }
            break;
        }
        case CONDITION_THING_HAS:
        case CONDITION_THING_EMPTY: {
            /* memory N has <name>, memory N is empty: the opcode, the
             * property or the thing's slot, and zero (5.4). */
            uint32_t thing;
            SlotType held;
            bool has = term.right_from < to && word_at(p, term.left_to, "has");
            if (term.left_to - term.left_from != 2 || !slot_at(p, term.left_from, &thing)) {
                error(p, has ? "\"has\" needs a thing before it, such as memory 1."
                             : "\"is empty\" needs a thing or a group before it, such as "
                               "memory 1.");
                ok = false;
            } else if (!live_type(p, thing, &held)) {
                ok = false;
            } else if (held != TYPE_THING && (has || held != TYPE_GROUP)) {
                error(p, "memory %lu is %s, and only a thing %s.", (unsigned long)thing,
                      type_name(held), has ? "has properties" : "or a group can be empty");
                ok = false;
            } else if (has && !property_word(p, term.right_from)) {
                ok = false;
            } else if (++terms > FNB_MAX_CONDITIONS) {
                error(p, "this condition has too many comparisons.");
                ok = false;
            } else {
                const Token *name = &p->tokens[term.right_from < to ? term.right_from : 0];
                ok = push(p, &operands, has ? OP_HAS_PROPERTY : OP_IS_EMPTY) &&
                     push(p, &operands,
                          has ? fnb_property(&p->writer, thing, p->line + name->start,
                                             name->length)
                              : thing) &&
                     push(p, &operands, 0);
            }
            if (ok) {
                continue;
            }
            break;
        }
        case CONDITION_OK:
            break;
        }
        if (ok && valueless) {
            /* A condition that compares nothing: its opcode, a name or
             * zero, and zero (5.4). */
            uint64_t name = 0;
            uint64_t condition = OP_INPUT_REMAINS;
            if (word_at(p, at_start, "env")) {
                const Token *token = &p->tokens[term.left_from];
                name = fnb_text(&p->writer, p->line + token->start, token->length);
                condition = OP_ENV_HAS;
            }
            if (++terms > FNB_MAX_CONDITIONS) {
                error(p, "this condition has too many comparisons.");
                ok = false;
                break;
            }
            ok = push(p, &operands, condition) && push(p, &operands, name) &&
                 push(p, &operands, 0);
            continue;
        }
        Value left, right;
        SlotType left_type = TYPE_NONE, right_type = TYPE_NONE;
        ok = ok && read_compared(p, term.left_from, term.left_to, &left, &left_type) &&
             read_compared(p, term.right_from, term.right_to, &right, &right_type);
        if (!ok) {
            break;
        }
        switch (check_comparison(left_type, right_type, term.comparison)) {
        case COMPARE_TYPES:
            error(p, "can't compare %s with %s.", type_name(left_type), type_name(right_type));
            ok = false;
            break;
        case COMPARE_BOOLEAN_ORDER:
            error(p, "booleans can only be compared with \"equals\" or \"does not equal\".");
            ok = false;
            break;
        case COMPARE_OK:
            break;
        }
        if (!ok) {
            break;
        }
        if (++terms > FNB_MAX_CONDITIONS) {
            error(p, "this condition has too many comparisons.");
            ok = false;
            break;
        }
        /* An integer beside a decimal is compared as a decimal. */
        SlotType type = left_type;
        if (left_type == TYPE_DECIMAL || right_type == TYPE_DECIMAL) {
            type = TYPE_DECIMAL;
        }
        uint64_t comparison =
            OP_COMPARE_AS((uint64_t)(term.comparison - KW_EQUALS + FNB_EQUALS), code_of(type));
        uint64_t left_operand = 0, right_operand = 0;
        ok = compared_operand(p, &left, type, &left_operand) &&
             compared_operand(p, &right, type, &right_operand);
        if (left.kind == VALUE_ENV) {
            comparison |= (uint64_t)left.source << FNB_LEFT_SOURCE_SHIFT;
        } else if (left.kind != VALUE_READ) {
            comparison |= FNB_LEFT_CONSTANT;
        } else if (left_type != type) {
            comparison |= FNB_LEFT_WIDEN;
        }
        if (right.kind == VALUE_ENV) {
            comparison |= (uint64_t)right.source << FNB_RIGHT_SOURCE_SHIFT;
        } else if (right.kind != VALUE_READ) {
            comparison |= FNB_RIGHT_CONSTANT;
        } else if (right_type != type) {
            comparison |= FNB_RIGHT_WIDEN;
        }
        ok = ok && push(p, &operands, comparison) && push(p, &operands, left_operand) &&
             push(p, &operands, right_operand);
    } while (ok && term.more);
    if (ok) {
        emit(p, (uint16_t)opcode, 0, operands.items, operands.count);
    }
    free(operands.items);
}

/* A problem where the paths of an `if` or a loop meet. */
static void state_problem(void *context, FlowProblem problem, uint32_t slot, uint32_t first,
                          uint32_t second)
{
    Phase2 *p = context;
    unsigned long number = slot;
    char name[128];
    switch (problem) {
    case FLOW_CONFLICT:
        if ((first & 0xFF) == TYPE_FILE && (second & 0xFF) == TYPE_FILE) {
            /* Two file assigns that meet are one handle from here on, and
             * open the same way. */
            size_t a = handle_root(p, first >> 8), b = handle_root(p, second >> 8);
            if (a != b) {
                p->handles[a].parent = b;
                p->handles[b].uses |= p->handles[a].uses;
            }
            break;
        }
        error(p, "memory %lu is %s in one branch but %s in the other.", number,
              type_name((SlotType)(first & 0xFF)), type_name((SlotType)(second & 0xFF)));
        break;
    case FLOW_LOOP_ASSIGNED:
        error(p, "memory %lu is assigned inside the loop but not freed before it repeats.",
              number);
        break;
    case FLOW_LOOP_FREED:
        error(p, "memory %lu is freed inside the loop, so it is missing when the loop repeats.",
              number);
        break;
    case FLOW_LOOP_MAYBE:
        error(p, "memory %lu might not be assigned when the loop repeats.", number);
        break;
    case FLOW_BLOCK_ASSIGNED:
        error(p, "%s is assigned inside the block but not freed before it ends.",
              slot_text(p, slot, name, sizeof name));
        break;
    case FLOW_BLOCK_FREED:
        error(p, "%s was assigned outside this block, so it can't be freed or assigned again "
                 "inside it.",
              slot_text(p, slot, name, sizeof name));
        break;
    case FLOW_BLOCK_MAYBE:
        error(p, "%s might not be assigned when the block ends.",
              slot_text(p, slot, name, sizeof name));
        break;
    }
}

/* A rule about contexts was broken (3.15). */
static void context_problem(void *context, ContextProblem problem, size_t index, uint32_t slot,
                            uint32_t other_slot, size_t other_index)
{
    Phase2 *p = context;
    char name[128], other[128];
    size_t line = index < p->writer.line_count ? p->writer.lines[index] : p->writer.current_line;
    slot_text(p, slot, name, sizeof name);
    slot_text(p, other_slot, other, sizeof other);
    switch (problem) {
    case CONTEXT_WAIT_UNKNOWN:
        break; /* `wait for` only ever names a block it has found */
    case CONTEXT_WAIT_OTHER: {
        const char *label = "";
        for (size_t i = 0; i < p->label_count; i++) {
            if (p->labels[i].instruction == other_index) {
                label = p->labels[i].label;
            }
        }
        diagnostics_add(p->out, p->file, line,
                        "only the context that started \"%s\" can wait for it.", label);
        break;
    }
    case CONTEXT_WAIT_LOCKED:
        diagnostics_add(p->out, p->file, line, "unlock %s before waiting for a block.", name);
        break;
    case CONTEXT_LOCK_HELD:
        diagnostics_add(p->out, p->file, line,
                        "unlock %s first, or lock both at once with \"lock %s and %s\".", name,
                        name, other);
        break;
    case CONTEXT_LOCK_TWICE:
        diagnostics_add(p->out, p->file, line, "%s is named twice.", name);
        break;
    case CONTEXT_UNLOCK_NOT_HELD:
        diagnostics_add(p->out, p->file, line, "%s isn't locked here.", name);
        break;
    case CONTEXT_UNLOCK_OUTSIDE:
        diagnostics_add(p->out, p->file, line,
                        "%s was locked outside this block, so it must be unlocked outside it.",
                        name);
        break;
    case CONTEXT_LOCK_LEFT:
        diagnostics_add(p->out, p->file, line, "%s is still locked where this block ends.",
                        name);
        break;
    case CONTEXT_LOCK_NEVER:
        diagnostics_add(p->out, p->file, line, "%s is locked on line %lu and never unlocked.",
                        name, (unsigned long)line);
        break;
    case CONTEXT_NEEDS_LOCK:
        diagnostics_add(p->out, p->file, line,
                        "%s can be used by another context at the same time, so lock it first.",
                        name);
        break;
    case CONTEXT_FREED_IN_USE:
        diagnostics_add(p->out, p->file, line,
                        "a block that uses %s may still be running; wait for it first.", name);
        break;
    case CONTEXT_THE_OUTSIDE:
        diagnostics_add(p->out, p->file, line,
                        "a request's properties, such as \"the path\", can only be read inside "
                        "\"on request\".");
        break;
    case CONTEXT_RESPOND_OUTSIDE:
        diagnostics_add(p->out, p->file, line, "\"respond\" only works inside \"on request\".");
        break;
    case CONTEXT_SET_OUTSIDE:
        diagnostics_add(p->out, p->file, line,
                        "the http code and headers can only be set inside \"on request\".");
        break;
    case CONTEXT_RESPOND_IN_BLOCK:
        diagnostics_add(p->out, p->file, line,
                        "\"respond\" can't be inside a non-blocking block: the request's own "
                        "block responds.");
        break;
    case CONTEXT_SET_IN_BLOCK:
        diagnostics_add(p->out, p->file, line,
                        "the http code and headers can't be set inside a non-blocking block.");
        break;
    case CONTEXT_RESPOND_TWICE:
        diagnostics_add(p->out, p->file, line, "this request has already been responded to.");
        break;
    case CONTEXT_RESPOND_MAYBE_TWICE:
        diagnostics_add(p->out, p->file, line,
                        "this request might already have been responded to.");
        break;
    case CONTEXT_RESPOND_IN_LOOP:
        diagnostics_add(p->out, p->file, line,
                        "a \"respond\" inside a loop could run more than once, or not at all.");
        break;
    case CONTEXT_RESPOND_MISSING:
        diagnostics_add(p->out, p->file, line, "\"%s\" doesn't respond on every path.",
                        other_index != 0 ? "on route" : "on request");
        break;
    case CONTEXT_ROUTE_INSIDE:
        diagnostics_add(p->out, p->file, line, "\"on route\" can't be inside another block.");
        break;
    case CONTEXT_USE_ROUTE_OUTSIDE:
        diagnostics_add(p->out, p->file, line,
                        "\"use route\" only works inside \"on request\", and not in a block "
                        "inside it.");
        break;
    case CONTEXT_USE_WITHOUT_ROUTES:
        diagnostics_add(p->out, p->file, line,
                        "\"use route\" needs \"on route\" blocks to choose from.");
        break;
    case CONTEXT_ROUTES_UNUSED:
        diagnostics_add(p->out, p->file, line,
                        "no \"use route\" hands requests to the routes: add one inside \"on "
                        "request\".");
        break;
    case CONTEXT_SET_AFTER_RESPONSE:
        diagnostics_add(p->out, p->file, line,
                        "the http code and headers must be set before the response.");
        break;
    case CONTEXT_REQUEST_TWICE: {
        size_t first = other_index < p->writer.line_count ? p->writer.lines[other_index] : 0;
        diagnostics_add(p->out, p->file, line,
                        "a program has one \"on request\" block, and it is on line %lu.",
                        (unsigned long)first);
        break;
    }
    case CONTEXT_REQUEST_INSIDE:
        diagnostics_add(p->out, p->file, line, "\"on request\" can't be inside another block.");
        break;
    case CONTEXT_ERROR_TWICE: {
        size_t first = other_index < p->writer.line_count ? p->writer.lines[other_index] : 0;
        diagnostics_add(p->out, p->file, line,
                        "a program has one \"on error\" block, and it is on line %lu.",
                        (unsigned long)first);
        break;
    }
    case CONTEXT_ERROR_INSIDE:
        diagnostics_add(p->out, p->file, line, "\"on error\" can't be inside another block.");
        break;
    case CONTEXT_ERROR_OUTSIDE:
        diagnostics_add(p->out, p->file, line,
                        "\"the message\" and \"the line\" are a failure's, and can only be "
                        "read inside \"on error\", outside any block inside it.");
        break;
    case CONTEXT_PORT_UNANSWERED:
        diagnostics_add(p->out, p->file, line,
                        "a program that opens a port needs an \"on request\" block to answer "
                        "what arrives.");
        break;
    }
}

/* Compiles one statement, whose tokens the line now holds. Reads its block
 * quote, if it opens one, from `reader`. */
static void compile_statement(Phase2 *p, LineReader *reader, TokenList *scratch)
{
    KeywordMatch match;
    if (p->count == 0 || !registry_match(p->line, p->tokens, p->count, 0, &match)) {
        return;
    }
    uint32_t target = 0;
    bool block_quote = false;
    p->quote_base = 0;
    p->scratch = scratch;
    switch (match.keyword) {
    case KW_CONNECT:
        statement_connect(p);
        break;
    case KW_DISCONNECT:
        if (p->count != 1) {
            error(p, "\"disconnect\" stands alone.");
        } else {
            emit(p, OP_DISCONNECT, 0, NULL, 0);
        }
        break;
    case KW_QUERY:
        emit_query(p, 0, false, 0);
        break;
    case KW_UNSAFE_QUERY:
        emit_query(p, 1, true, 0);
        break;
    case KW_REQUEST:
        emit_request(p, 0, 0);
        break;
    case KW_ASSIGN:
        statement_assign(p);
        break;
    case KW_SET:
        block_quote = statement_set(p, &target);
        break;
    case KW_PRINT: {
        bool line = false;
        uint64_t attempt = 0;
        if (reads_attempt(p, 1, &line)) {
            /* print message of attempt, print line of attempt */
            if (read_attempt(p, 4, p->count, &attempt)) {
                emit1(p, line ? OP_PRINT_ATTEMPT_LINE : OP_PRINT_ATTEMPT_MESSAGE, 0, attempt);
            }
            break;
        }
        block_quote = statement_show(p, 1, 0);
        break;
    }
    case KW_OPEN:
        statement_open(p);
        break;
    case KW_RESPOND:
        if (inside_attempt(p)) {
            error(p, "\"respond\" can't be inside an attempt. Respond after it, so that no "
                     "failure can come after the response.");
            break;
        }
        block_quote = statement_respond(p);
        break;
    case KW_USE_ROUTE:
        if (inside_attempt(p)) {
            error(p, "\"use route\" can't be inside an attempt, since the route responds.");
            break;
        }
        if (p->count != 2) {
            error(p, "\"use route\" stands alone: the request itself says which route.");
        } else {
            emit(p, OP_USE_ROUTE, 0, NULL, 0);
        }
        break;
    case KW_ADD:
    case KW_SUBTRACT:
    case KW_MULTIPLY:
    case KW_DIVIDE:
        statement_arithmetic(p, match.keyword);
        break;
    case KW_WRITE:
    case KW_APPEND:
        statement_write(p, match.keyword);
        break;
    case KW_FREE:
    case KW_CLEAR:
        statement_release(p, match.keyword);
        break;
    case KW_REMOVE:
        statement_remove(p);
        break;
    case KW_EXTRACT:
        statement_extract(p);
        break;
    case KW_STOP_LOOP:
        statement_stop(p);
        break;
    case KW_WAIT_FOR:
        statement_wait(p);
        break;
    case KW_LOCK:
    case KW_UNLOCK:
        statement_lock(p, match.keyword);
        break;
    default:
        not_yet(p, keyword_text(match.keyword));
        block_quote = tokens_open_block_quote(p->line, p->tokens, p->count);
        target = UINT32_MAX; /* read past the block, emit nothing */
        break;
    }
    if (block_quote) {
        Operands parts = {NULL, 0, 0};
        size_t errors = p->out->count;
        if (read_block_quote(p, reader, scratch, &parts) && p->out->count == errors &&
            target != UINT32_MAX) {
            emit_block_quote(p, target, &parts);
        }
        free(parts.items);
    }
}

/* Follows the blocks a line opens and closes, in the order FNB stores
 * them, and compiles its statement. */
static void compile_events(Phase2 *p, const BlockTracker *blocks, const Token *tokens,
                           size_t count, LineReader *reader, TokenList *scratch)
{
    FlowHandler handler = {p, state_problem, NULL};
    size_t line_number = p->line_number;
    for (size_t i = 0; i < blocks->event_count && !p->out_of_memory; i++) {
        const BlockEvent *event = &blocks->events[i];
        p->tokens = tokens;
        p->count = count;
        switch (event->kind) {
        case BLOCK_IF:
            open_push(p, OPEN_IF, 0, 0, 0);
            emit_condition(p, OP_IF, event->from, event->to);
            flow_if(&p->flow);
            break;
        case BLOCK_WHILE:
            open_push(p, OPEN_LOOP, 0, 0, 0);
            emit_condition(p, OP_WHILE, event->from, event->to);
            flow_while(&p->flow);
            break;
        case BLOCK_FOR:
            open_for_each(p, event->from, event->to);
            break;
        case BLOCK_ELSE:
            emit(p, OP_ELSE, 0, NULL, 0);
            flow_else(&p->flow, &handler);
            break;
        case BLOCK_NONBLOCKING:
            open_nonblocking(p, tokens, event->from, event->to);
            break;
        case BLOCK_ATTEMPT:
            open_attempt(p, tokens, event->from, event->to);
            break;
        case BLOCK_REQUEST:
        case BLOCK_ERROR:
            open_push(p, OPEN_CONTEXT, 0, 0, 0);
            emit(p, event->kind == BLOCK_ERROR ? OP_ON_ERROR : OP_ON_REQUEST, 0, NULL, 0);
            flow_block(&p->flow);
            break;
        case BLOCK_ROUTE:
            open_route(p, tokens, event->from);
            break;
        case BLOCK_CLOSE_IF:
        case BLOCK_CLOSE_WHILE:
        case BLOCK_CLOSE_FOR:
        case BLOCK_CLOSE_NONBLOCKING:
        case BLOCK_CLOSE_ATTEMPT:
        case BLOCK_CLOSE_REQUEST:
        case BLOCK_CLOSE_ERROR:
        case BLOCK_CLOSE_ROUTE: {
            size_t written = p->writer.current_line;
            p->line_number = event->line; /* where the block ended */
            p->writer.current_line = source_line(p, event->line);
            emit(p, OP_END, 0, NULL, 0);
            flow_end(&p->flow, &handler);
            if (p->open_count > 0) {
                struct Open closed = p->open[--p->open_count];
                for (size_t k = 0; closed.kind == OPEN_ATTEMPT && k < p->attempt_count; k++) {
                    if (p->attempts[k].instruction == closed.instruction) {
                        p->attempts[k].closed = true;
                        p->attempts[k].ended = ++p->attempts_ended;
                    }
                }
                if (closed.item != 0) {
                    flow_set(&p->flow, closed.item, FLOW_NONE, 0);
                    flow_set(&p->flow, closed.index, FLOW_NONE, 0);
                }
            }
            p->line_number = line_number;
            p->writer.current_line = written;
            break;
        }
        case BLOCK_OTHER:
            p->count = 1;
            compile_statement(p, reader, scratch);
            break;
        case BLOCK_STATEMENT:
            p->tokens = tokens + event->from;
            p->count = count - event->from;
            compile_statement(p, reader, scratch);
            break;
        default:
            break;
        }
    }
}

bool transpile_phase2(const char *file, const char *festl, size_t length,
                      const size_t *line_map, size_t line_count, uint8_t **fnb,
                      size_t *fnb_length, Diagnostics *out)
{
    size_t *lines = NULL;
    bool ok = transpile_phase2_located(file, festl, length, line_map, line_count, fnb,
                                       fnb_length, &lines, out);
    free(lines);
    return ok;
}

static bool run(const char *file, const char *festl, size_t length, const size_t *line_map,
                size_t line_count, const VariableRegistry *names, uint8_t **fnb,
                size_t *fnb_length, size_t **instruction_lines, Diagnostics *out);

bool transpile_phase2_located(const char *file, const char *festl, size_t length,
                              const size_t *line_map, size_t line_count, uint8_t **fnb,
                              size_t *fnb_length, size_t **instruction_lines,
                              Diagnostics *out)
{
    return run(file, festl, length, line_map, line_count, NULL, fnb, fnb_length,
               instruction_lines, out);
}

bool transpile_phase2_check(const char *file, const char *festl, size_t length,
                            const size_t *line_map, size_t line_count,
                            const VariableRegistry *names, Diagnostics *out)
{
    uint8_t *fnb = NULL;
    size_t fnb_length = 0;
    size_t *lines = NULL;
    bool ok = run(file, festl, length, line_map, line_count, names, &fnb, &fnb_length, &lines,
                  out);
    free(fnb);
    free(lines);
    return ok;
}

static bool run(const char *file, const char *festl, size_t length, const size_t *line_map,
                size_t line_count, const VariableRegistry *names, uint8_t **fnb,
                size_t *fnb_length, size_t **instruction_lines, Diagnostics *out)
{
    *fnb = NULL;
    *fnb_length = 0;
    *instruction_lines = NULL;
    size_t before = out->count;

    Phase2 p;
    memset(&p, 0, sizeof p);
    p.file = file;
    p.line_map = line_map;
    p.line_count = line_count;
    p.out = out;
    p.names = names;
    fnb_writer_init(&p.writer);
    flow_init(&p.flow);
    contexts_init(&p.contexts, context_problem, &p);

    /* Text that phase 1 wrote already passed these checks, in its own
     * line numbers. */
    if (line_map == NULL) {
        check_lines(file, festl, length, SOURCE_FESTL, out);
    }

    if (out->count == before) {
        TokenList tokens, scratch;
        token_list_init(&tokens);
        token_list_init(&scratch);
        BlockTracker blocks;
        blocks_init(&blocks, file, NULL);
        LineReader reader;
        line_reader_init(&reader, festl, length);
        const char *text;
        size_t text_length;
        while (!diagnostics_full(out) && !p.out_of_memory &&
               next_line(&reader, &text, &text_length)) {
            if (lex_line(text, text_length, &tokens) != LEX_OK || tokens.count == 0) {
                continue;
            }
            p.line = text;
            p.line_length = text_length;
            p.line_number = reader.number;
            p.writer.current_line =
                line_map != NULL && reader.number <= line_count ? line_map[reader.number - 1]
                                                                : reader.number;
            blocks_line(&blocks, reader.number, text, tokens.items, tokens.count);
            compile_events(&p, &blocks, tokens.items, tokens.count, &reader, &scratch);
        }
        blocks_finish(&blocks);
        compile_events(&p, &blocks, NULL, 0, &reader, &scratch);
        /* With other errors the instructions have gaps, and what the
         * contexts' rules would say about the whole program means little. */
        if (out->count == before) {
            contexts_finish(&p.contexts, fnb_instruction_count(&p.writer));
        }
        if (blocks.out_of_memory || p.flow.out_of_memory || p.contexts.out_of_memory) {
            p.out_of_memory = true;
        }
        blocks_free(&blocks);
        token_list_free(&tokens);
        token_list_free(&scratch);
    }

    /* Each file assign now knows everything its handle is used for. */
    for (size_t i = 0; i < p.handle_count; i++) {
        fnb_set_flags(&p.writer, p.handles[i].instruction, p.handles[handle_root(&p, i)].uses);
    }
    free(p.handles);
    free(p.labels);
    free(p.attempts);
    free(p.open);
    borrows_free(&p.borrows);
    routes_free(&p.routes);
    contexts_free(&p.contexts);
    bool ok = out->count == before && !p.out_of_memory && !out->out_of_memory;
    if (ok && !fnb_finish(&p.writer, fnb, fnb_length)) {
        ok = false;
        if (p.writer.too_large) {
            p.line_number = 1;
            p.line_map = NULL;
            error(&p, "this program is too large for one .fnb file.");
        }
    }
    if (p.out_of_memory || p.writer.out_of_memory) {
        out->out_of_memory = true;
    }
    if (ok) {
        *instruction_lines = p.writer.lines;
        p.writer.lines = NULL;
    }
    fnb_writer_free(&p.writer);
    flow_free(&p.flow);
    return ok;
}
