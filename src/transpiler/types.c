#include "types.h"

#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "first_word.h"
#include "lexer.h"
#include "lines.h"
#include "registry.h"

/* One assign while it is being worked out. `kind` is the declared type, or
 * the type the first value gave an untyped slot; TYPE_NUMBER means the slot
 * is still to be resolved to an integer or a decimal. */
typedef struct {
    uint32_t slot;
    size_t line;
    SlotType declared;
    SlotType kind;
    bool decimal; /* a TYPE_NUMBER slot that must be a decimal */
    bool unknown; /* its first value is a form this pass can't type yet */
} Definition;

/* `destination` receives the value of `source`, a TYPE_NUMBER definition.
 * A strict edge ends at an integer, which can't take a decimal. */
typedef struct {
    size_t source;
    size_t destination;
    size_t line;
    bool strict;
} Edge;

typedef struct {
    uint32_t slot;
    size_t definition;
    bool live;
} Current;

typedef enum { VALUE_UNKNOWN, VALUE_LITERAL, VALUE_SLOT, VALUE_INPUT } ValueKind;

typedef struct {
    ValueKind kind;
    SlotType type;     /* VALUE_LITERAL: text, integer, decimal or boolean */
    size_t definition; /* VALUE_SLOT */
} Value;

typedef struct {
    const char *file;
    const VariableRegistry *registry;
    Diagnostics *out;
    Definition *definitions;
    size_t definition_count, definition_capacity;
    Edge *edges;
    size_t edge_count, edge_capacity;
    Current *current;
    size_t current_count, current_capacity;
    bool out_of_memory;
    /* The line being read. */
    const char *line;
    const Token *tokens;
    size_t count;
    size_t line_number;
} State;

void types_init(TypeTable *table)
{
    table->items = NULL;
    table->count = 0;
    table->capacity = 0;
}

void types_free(TypeTable *table)
{
    free(table->items);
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

/* Reads `$name` or `memory N` at tokens[at]. Sets how many tokens it used. */
static bool slot_at(const State *s, size_t at, uint32_t *slot, size_t *used)
{
    if (at >= s->count) {
        return false;
    }
    const Token *token = &s->tokens[at];
    if (token->kind == TOKEN_NAME) {
        const Variable *variable =
            variables_find(s->registry, s->line + token->start + 1, token->length - 1);
        if (variable == NULL) {
            return false;
        }
        *slot = variable->id;
        *used = 1;
        return true;
    }
    if (word_at(s, at, "memory") && at + 1 < s->count &&
        s->tokens[at + 1].kind == TOKEN_NUMBER) {
        const Token *number = &s->tokens[at + 1];
        *slot = slot_number(s->line + number->start, number->length);
        *used = 2;
        return *slot != 0;
    }
    return false;
}

static Current *current_of(State *s, uint32_t slot)
{
    for (size_t i = 0; i < s->current_count; i++) {
        if (s->current[i].slot == slot) {
            return &s->current[i];
        }
    }
    return NULL;
}

/* The slot's live definition, or false when it has none. */
static bool live_definition(State *s, uint32_t slot, size_t *definition)
{
    Current *current = current_of(s, slot);
    if (current == NULL || !current->live) {
        return false;
    }
    *definition = current->definition;
    return true;
}

static void define(State *s, uint32_t slot, SlotType declared)
{
    if (!grow(s, (void **)&s->definitions, s->definition_count, &s->definition_capacity,
              sizeof *s->definitions)) {
        return;
    }
    Current *current = current_of(s, slot);
    if (current == NULL) {
        if (!grow(s, (void **)&s->current, s->current_count, &s->current_capacity,
                  sizeof *s->current)) {
            return;
        }
        current = &s->current[s->current_count++];
        current->slot = slot;
    }
    current->definition = s->definition_count;
    current->live = true;
    s->definitions[s->definition_count++] =
        (Definition){slot, s->line_number, declared, declared, false, false};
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

/* Reads the value in tokens[from..to): a whole slot, a literal by its shape
 * (specification.md 3.5), `input` after `from`, or a form later build steps
 * add, which is left unknown. */
static Value classify(State *s, size_t from, size_t to, bool after_from)
{
    Value value = {VALUE_UNKNOWN, TYPE_NONE, 0};
    size_t n = to - from;
    const Token *first = &s->tokens[from];

    uint32_t slot;
    size_t used;
    if (slot_at(s, from, &slot, &used) && used == n) {
        if (live_definition(s, slot, &value.definition)) {
            value.kind = VALUE_SLOT;
        }
        return value;
    }
    if (first->kind == TOKEN_NAME && n == 1) {
        return value;
    }

    value.kind = VALUE_LITERAL;
    value.type = TYPE_TEXT;
    if (n == 1) {
        if (first->kind == TOKEN_NUMBER) {
            bool point = memchr(s->line + first->start, '.', first->length) != NULL;
            value.type = point ? TYPE_DECIMAL : TYPE_INTEGER;
            return value;
        }
        if (first->kind == TOKEN_QUOTED) {
            return value;
        }
        if (word_at(s, from, "true") || word_at(s, from, "false")) {
            value.type = TYPE_BOOLEAN;
            return value;
        }
        if (after_from && word_at(s, from, "input")) {
            value.kind = VALUE_INPUT;
            return value;
        }
    }
    if (n == 2 && word_at(s, from, "block") && word_at(s, from + 1, "quote")) {
        return value;
    }

    KeywordMatch match;
    bool later_form = false;
    if (registry_match(s->line, s->tokens, to, from, &match)) {
        switch (match.keyword) {
        case KW_GET:
        case KW_INDEX:
        case KW_THE:
        case KW_THIS:
        case KW_QUERY:
        case KW_UNSAFE_QUERY:
        case KW_REQUEST:
        case KW_COUNT_OF:
        case KW_POSITION_OF:
        case KW_CHANGED_ROWS:
            later_form = true;
            break;
        default:
            break;
        }
    }
    if ((n >= 3 && word_at(s, from + 1, "of")) ||
        (n >= 4 && word_at(s, from + 1, "header") && word_at(s, from + 2, "of")) ||
        (after_from && word_at(s, from, "file"))) {
        later_form = true;
    }
    if (later_form) {
        value.kind = VALUE_UNKNOWN;
    }
    return value;
}

/* An untyped slot takes its type from its first value. */
static void adopt(State *s, size_t destination, const Value *value)
{
    Definition *d = &s->definitions[destination];
    if (value->kind == VALUE_INPUT) {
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
    if (value->kind == VALUE_LITERAL) {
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
    size_t first = next + 1;
    size_t n = s->count - first;
    SlotType type = TYPE_NONE;
    if (n == 1 && word_at(s, first, "text")) {
        type = TYPE_TEXT;
    } else if (n >= 2) {
        for (size_t i = 0; i < sizeof types / sizeof types[0]; i++) {
            if (word_at(s, first, types[i].article) && word_at(s, first + 1, types[i].word)) {
                type = types[i].type;
            }
        }
        /* Only a group says more: `a group of <type>`. */
        if (n > 2 && !(type == TYPE_GROUP && n >= 4 && word_at(s, first + 2, "of"))) {
            type = TYPE_NONE;
        }
    }
    if (type == TYPE_NONE) {
        error(s, s->line_number,
              "\"as\" needs a type: text, a number, an integer, a decimal, a boolean, a "
              "file, a thing or a group.");
        return;
    }
    define(s, slot, type);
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
    Value value = classify(s, connector + 1, s->count, from);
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

static void read_line(State *s)
{
    KeywordMatch match;
    size_t at = statement_start(s->line, s->tokens, s->count, &match);
    if (at == s->count) {
        return;
    }
    uint32_t slot;
    size_t used;
    switch (match.keyword) {
    case KW_ASSIGN:
        statement_assign(s, at);
        break;
    case KW_SET:
        statement_set(s, at);
        break;
    case KW_ADD:
    case KW_SUBTRACT:
    case KW_MULTIPLY:
    case KW_DIVIDE:
        statement_arithmetic(s, at, match.keyword);
        break;
    case KW_FREE:
    case KW_CLEAR:
        if (slot_at(s, at + 1, &slot, &used)) {
            Current *current = current_of(s, slot);
            if (current != NULL) {
                current->live = false;
            }
        }
        break;
    default:
        break;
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
                   const VariableRegistry *registry, TypeTable *table, Diagnostics *out)
{
    size_t before = out->count;
    types_free(table);

    State s;
    memset(&s, 0, sizeof s);
    s.file = file;
    s.registry = registry;
    s.out = out;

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
        s.tokens = tokens.items;
        s.count = tokens.count;
        s.line_number = reader.number;
        read_line(&s);
        in_block_quote = tokens_open_block_quote(text, tokens.items, tokens.count);
    }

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
            table->items[table->count++] = (SlotDefinition){d->slot, d->line, d->declared, type};
        }
    }

    if (s.out_of_memory) {
        out->out_of_memory = true;
    }
    free(s.definitions);
    free(s.edges);
    free(s.current);
    token_list_free(&tokens);
    return out->count - before;
}
