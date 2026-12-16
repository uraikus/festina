#include "phase1.h"

#include "fnb.h"
#include "phase2.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "blocks.h"
#include "first_word.h"
#include "lexer.h"
#include "lines.h"
#include "registry.h"
#include "types.h"
#include "values.h"
#include "borrows.h"
#include "variables.h"

typedef struct {
    char *data;
    size_t length;
    size_t capacity;
    bool failed;
    /* The source line of each line written so far. */
    size_t *map;
    size_t map_count;
    size_t map_capacity;
    size_t source_line;
} Buffer;

typedef struct {
    const char *file;
    VariableRegistry *registry;
    const TypeTable *types;
    Diagnostics *out;
    Buffer buffer;
    /* The blocks that are open, innermost last, so `stop loop` can find
     * its loop and `this` its item (3.19). */
    struct Open *open;
    size_t open_count, open_capacity;
    uint32_t loops_seen; /* how many `for each` loops the file has had */
    SlotType wanted;     /* the type a property is read as where it stands; text
                            unless the statement says otherwise */
    Borrows borrows;     /* the slots that show a thing some group holds (3.19) */
    /* The line being read. */
    const char *line;
    size_t line_length;
    const Token *tokens;
    size_t count;
    size_t line_number;
    /* The program has a non-blocking block, a wait or a lock, so the rules
     * about contexts apply to it (3.15). */
    bool concurrent;
} Phase1;

struct Open {
    enum { OPEN_IF, OPEN_LOOP, OPEN_CONTEXT, OPEN_ATTEMPT } kind;
    char label[64];       /* a loop's, in lowercase; empty for none */
    uint32_t item, index; /* a `for each` loop's own slots; 0 for others */
};

static void put(Buffer *buffer, const char *text, size_t length)
{
    if (buffer->failed) {
        return;
    }
    if (buffer->length + length + 1 > buffer->capacity) {
        size_t capacity = buffer->capacity ? buffer->capacity * 2 : 256;
        while (capacity < buffer->length + length + 1) {
            capacity *= 2;
        }
        char *data = realloc(buffer->data, capacity);
        if (data == NULL) {
            buffer->failed = true;
            return;
        }
        buffer->data = data;
        buffer->capacity = capacity;
    }
    memcpy(buffer->data + buffer->length, text, length);
    buffer->length += length;
    buffer->data[buffer->length] = '\0';
    for (size_t i = 0; i < length; i++) {
        if (text[i] != '\n') {
            continue;
        }
        if (buffer->map_count == buffer->map_capacity) {
            size_t capacity = buffer->map_capacity ? buffer->map_capacity * 2 : 64;
            size_t *map = realloc(buffer->map, capacity * sizeof *map);
            if (map == NULL) {
                buffer->failed = true;
                return;
            }
            buffer->map = map;
            buffer->map_capacity = capacity;
        }
        buffer->map[buffer->map_count++] = buffer->source_line;
    }
}

static void put_text(Buffer *buffer, const char *text)
{
    put(buffer, text, strlen(text));
}

/* .festl indents the statements of a block by 4 spaces for each `start`
 * they are inside (specification.md 3 and 8). */
static void put_indent(Buffer *buffer, size_t depth)
{
    for (size_t i = 0; i < depth; i++) {
        put_text(buffer, "    ");
    }
}

static void put_slot(Buffer *buffer, uint32_t slot)
{
    char text[32];
    snprintf(text, sizeof text, "memory %lu", (unsigned long)slot);
    put_text(buffer, text);
}

/* A read, as .festl spells it: get memory N as <type>. */
static void put_read(Buffer *buffer, uint32_t slot, SlotType type)
{
    put_text(buffer, "get ");
    put_slot(buffer, slot);
    put_text(buffer, " as ");
    put_text(buffer, type_name(type));
}

static void error(Phase1 *p, const char *format, ...)
#if defined(__GNUC__)
    __attribute__((format(printf, 2, 3)))
#endif
    ;

static void error(Phase1 *p, const char *format, ...)
{
    char message[512];
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(message, sizeof message, format, arguments);
    va_end(arguments);
    diagnostics_add(p->out, p->file, p->line_number, "%s", message);
}

static const char *slot_text(const Phase1 *p, uint32_t slot, char *buffer, size_t size)
{
    const Variable *variable = variables_find_id(p->registry, slot);
    if (variable != NULL) {
        snprintf(buffer, size, "$%s", variable->name);
    } else if (slot > p->registry->highest_id) {
        /* The slots a `for each` loop has for its item and its index. */
        snprintf(buffer, size, "%s",
                 (slot - p->registry->highest_id) % 2 == 1 ? "\"this\"" : "\"this index\"");
    } else {
        snprintf(buffer, size, "memory %lu", (unsigned long)slot);
    }
    return buffer;
}

static bool word_at(const Phase1 *p, size_t at, const char *word)
{
    return at < p->count && token_is(p->line, &p->tokens[at], word);
}

static bool slot_at(const Phase1 *p, size_t at, uint32_t *slot, size_t *used)
{
    return read_slot(p->registry, p->line, p->tokens, p->count, at, slot, used);
}

/* The type the slot has on this line. Reports an error and returns false
 * when it has no assign, or a type this build can't work out yet. */
static bool live_type(Phase1 *p, uint32_t slot, SlotType *type)
{
    char name[128];
    const SlotDefinition *definition = NULL;
    SlotStatus status = types_state(p->types, slot, p->line_number, &definition);
    if (status != SLOT_LIVE) {
        error(p, status == SLOT_MAYBE ? "%s might not be assigned here." : "%s isn't assigned.",
              slot_text(p, slot, name, sizeof name));
        return false;
    }
    if (definition->type == TYPE_NONE) {
        error(p, "this value can't be transpiled yet.");
        return false;
    }
    *type = definition->type;
    return true;
}

static bool is_name_start(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

/* Writes the unquoted or quoted text in tokens[from..to) as it stands, with
 * `$$` outside quotes turned into `$`. A `$name` outside quotes is an error
 * (specification.md 3.7). */
static bool put_literal(Phase1 *p, size_t from, size_t to)
{
    for (size_t i = from; i < to; i++) {
        const Token *token = &p->tokens[i];
        const char *text = p->line + token->start;
        if (i > from) {
            const Token *previous = &p->tokens[i - 1];
            size_t gap = previous->start + previous->length;
            put(&p->buffer, p->line + gap, token->start - gap);
        }
        if (token->kind == TOKEN_QUOTED) {
            put(&p->buffer, text, token->length);
            continue;
        }
        for (size_t c = 0; c < token->length; c++) {
            if (text[c] == '$' && c + 1 < token->length) {
                if (text[c + 1] == '$') {
                    c++;
                } else if (is_name_start(text[c + 1])) {
                    error(p, "use a block quote to insert values.");
                    return false;
                }
            }
            put(&p->buffer, text + c, 1);
        }
    }
    return true;
}

/* Writes a value that is a whole slot or a literal. */
/* Whether tokens[at] can name a property; reports it when not. */
static bool property_word(Phase1 *p, size_t at)
{
    if (fnb_property_word(p->line + p->tokens[at].start, p->tokens[at].length) &&
        memchr(p->line + p->tokens[at].start, '.', p->tokens[at].length) == NULL) {
        return true;
    }
    error(p, "a property's name is one word of letters, digits, \"_\" and \"-\", and not a "
             "word that conditions use, such as \"and\".");
    return false;
}

/* Whether the names in tokens[from..end), with `of` after each, make a
 * path a property can have; reports it when not. */
static bool property_names(Phase1 *p, size_t from, size_t end)
{
    char path[256];
    for (size_t at = from; at < end; at += property_name_width(p->line, p->tokens, at, end)) {
        if (!property_word(p, at)) {
            return false;
        }
    }
    if (property_path(p->line, p->tokens, from, end, path) == 0) {
        error(p, "the names of a property of a property are 255 bytes at most together.");
        return false;
    }
    return true;
}

/* Writes those names as .festl has them: `city of address of `. */
static void put_names(Phase1 *p, size_t from, size_t end)
{
    for (size_t at = from; at < end;) {
        size_t width = property_name_width(p->line, p->tokens, at, end);
        put(&p->buffer, p->line + p->tokens[at].start, p->tokens[at].length);
        put_text(&p->buffer, width == 3 ? " of header of " : " of ");
        at += width;
    }
}

/* A read of the property tokens[from] names on the thing in `slot`, as
 * `type`: get <name> of memory N as <type>. */
static bool put_property(Phase1 *p, uint32_t slot, size_t from, SlotType type)
{
    SlotType held;
    char name[128];
    bool on_item = word_at(p, from, "this") && !word_at(p, from + 1, "of");
    if (on_item) {
        from++; /* `this <name>`, on a loop's item */
    }
    if (!live_type(p, slot, &held)) {
        return false;
    }
    if (held == TYPE_GROUP && word_at(p, from, "count")) {
        error(p, "\"count of\" can't be transpiled yet anywhere but after \"set … to\".");
        return false;
    }
    if (held != TYPE_THING) {
        error(p, "%s is %s, and only a thing has properties.",
              slot_text(p, slot, name, sizeof name), type_name(held));
        return false;
    }
    /* One name, or the names of a property of a property. */
    size_t end = from + 2;
    if (!on_item) {
        is_property_read(p->line, p->tokens, from, p->count, &end);
    }
    if (!property_names(p, from, end)) {
        return false;
    }
    put_text(&p->buffer, "get ");
    put_names(p, from, end);
    put_slot(&p->buffer, slot);
    put_text(&p->buffer, " as ");
    put_text(&p->buffer, type_name(type));
    return true;
}

static bool is_plain(SlotType type)
{
    return type == TYPE_TEXT || type == TYPE_INTEGER || type == TYPE_DECIMAL ||
           type == TYPE_BOOLEAN;
}

/* Writes one bound of a random value, or its count of characters, from
 * tokens[from..to): a number as it stands, or a number slot as a read.
 * `*decimal` says whether it is a decimal. */
static bool put_random_bound(Phase1 *p, size_t from, size_t to, bool *decimal)
{
    uint32_t slot = 0;
    SlotType type;
    char name[128];
    switch (value_shape(p->registry, p->line, p->tokens, from, to, false, &slot)) {
    case SHAPE_INTEGER:
    case SHAPE_DECIMAL:
        *decimal = memchr(p->line + p->tokens[from].start, '.', p->tokens[from].length) != NULL;
        put(&p->buffer, p->line + p->tokens[from].start, p->tokens[from].length);
        return true;
    case SHAPE_SLOT:
        if (!live_type(p, slot, &type)) {
            return false;
        }
        if (type != TYPE_INTEGER && type != TYPE_DECIMAL) {
            error(p, "a random value takes numbers, but %s is %s.",
                  slot_text(p, slot, name, sizeof name), type_name(type));
            return false;
        }
        *decimal = type == TYPE_DECIMAL;
        put_read(&p->buffer, slot, type);
        return true;
    default:
        error(p, "a random value takes a number written out, or a slot that holds one.");
        return false;
    }
}

/* Writes the random value in tokens[from..to) (3.20), with each slot as a
 * read, and gives its type: text, an integer or a decimal. What its
 * numbers may be is checked on the text written, by the pass that follows. */
static bool put_random(Phase1 *p, size_t from, size_t to, SlotType *type)
{
    RandomRead read;
    bool first = false, second = false;
    if (!read_random(p->line, p->tokens, from, to, &read)) {
        error(p, "\"get random\" goes on as \"text of 8 characters\", \"uuid\", \"uuid7\", "
                 "\"number between 1 and 6\" or \"decimal between 0 and 1\".");
        return false;
    }
    p->concurrent = true;
    *type = TYPE_TEXT;
    switch (read.kind) {
    case FNB_RANDOM_UUID:
        put_text(&p->buffer, "get random uuid");
        return true;
    case FNB_RANDOM_UUID7:
        put_text(&p->buffer, "get random uuid7");
        return true;
    case FNB_RANDOM_TEXT:
        put_text(&p->buffer, "get random text of ");
        if (!put_random_bound(p, read.first_from, read.first_to, &first)) {
            return false;
        }
        if (first) {
            error(p, "random text has a whole number of characters.");
            return false;
        }
        put_text(&p->buffer, " characters");
        return true;
    default:
        put_text(&p->buffer, read.kind == FNB_RANDOM_DECIMAL ? "get random decimal between "
                                                             : "get random number between ");
        if (!put_random_bound(p, read.first_from, read.first_to, &first)) {
            return false;
        }
        put_text(&p->buffer, " and ");
        if (!put_random_bound(p, read.second_from, read.second_to, &second)) {
            return false;
        }
        *type = read.kind == FNB_RANDOM_DECIMAL || first || second ? TYPE_DECIMAL : TYPE_INTEGER;
        return true;
    }
}

/* Whether tokens[from..to) are a random number, which a place that takes
 * typed values can't read yet; reports it when so. */
static bool random_number_here(Phase1 *p, size_t from, size_t to, const char *where)
{
    RandomRead read;
    if (read_random(p->line, p->tokens, from, to, &read) &&
        (read.kind == FNB_RANDOM_INTEGER || read.kind == FNB_RANDOM_DECIMAL)) {
        error(p, "a random number can't go straight into %s yet: set a slot to it first.",
              where);
        return true;
    }
    return false;
}

static bool put_value(Phase1 *p, ValueShape shape, uint32_t slot, size_t from, size_t to)
{
    if (shape == SHAPE_RANDOM) {
        SlotType made;
        return put_random(p, from, to, &made);
    }
    if (shape == SHAPE_PROPERTY) {
        return put_property(p, slot, from, p->wanted);
    }
    if (shape == SHAPE_SLOT) {
        SlotType type;
        if (!live_type(p, slot, &type)) {
            return false;
        }
        put_read(&p->buffer, slot, type);
        return true;
    }
    return put_literal(p, from, to);
}

/* Writes text[i..length) in .festl form: each `$name` as a read between
 * braces, `$$` as one `$`, and literal braces doubled. In a query a value
 * is text, a number or a boolean. Returns false after reporting an error. */
static bool put_quoted_line(Phase1 *p, const char *text, size_t i, size_t length, bool query)
{
    bool ok = true;
    while (i < length) {
        char c = text[i];
        if (c == '{' || c == '}') {
            put(&p->buffer, text + i, 1);
            put(&p->buffer, text + i, 1);
            i++;
        } else if (c == '$' && i + 1 < length && text[i + 1] == '$') {
            put_text(&p->buffer, "$");
            i += 2;
        } else if (c == '$' && i + 1 < length && is_name_start(text[i + 1])) {
            size_t start = ++i;
            while (i < length && (is_name_start(text[i]) || (text[i] >= '0' && text[i] <= '9'))) {
                i++;
            }
            const Variable *variable = variables_find(p->registry, text + start, i - start);
            SlotType type;
            char name[128];
            if (variable == NULL || !live_type(p, variable->id, &type)) {
                ok = false;
                continue;
            }
            if (query && !is_plain(type)) {
                error(p, "a query's values are text, numbers and booleans, but %s is %s.",
                      slot_text(p, variable->id, name, sizeof name), type_name(type));
                ok = false;
                continue;
            }
            if (type == TYPE_FILE) {
                error(p,
                      "%s is a file and can't be put into text. Copy its contents into a "
                      "text slot first.",
                      slot_text(p, variable->id, name, sizeof name));
                ok = false;
                continue;
            }
            if (!is_plain(type)) {
                /* A thing or a group has no one way to stand in text. */
                error(p,
                      "%s is %s and can't be put into text. Set a text slot from it first, "
                      "which gives its JSON.",
                      slot_text(p, variable->id, name, sizeof name), type_name(type));
                ok = false;
                continue;
            }
            put_text(&p->buffer, "{");
            put_read(&p->buffer, variable->id, type);
            put_text(&p->buffer, "}");
        } else {
            put(&p->buffer, text + i, 1);
            i++;
        }
    }
    return ok;
}

/* Copies a block quote's lines, up to its `end quote`, into .festl form:
 * indentation removed, values in braces, literal braces doubled
 * (specification.md 3.4). The first-word pass has checked it is closed. */
static void put_block_quote(Phase1 *p, LineReader *reader, TokenList *scratch, size_t depth)
{
    LineReader body = *reader;
    const char *text;
    size_t length;
    size_t indentation = 0;
    while (next_line(reader, &text, &length)) {
        if (line_is_end_quote(text, length, scratch)) {
            while (indentation < length && (text[indentation] == ' ' || text[indentation] == '\t')) {
                indentation++;
            }
            break;
        }
    }

    while (next_line(&body, &text, &length) && body.number < reader->number) {
        size_t i = 0;
        p->buffer.source_line = body.number;
        put_indent(&p->buffer, depth);
        while (i < indentation && i < length && (text[i] == ' ' || text[i] == '\t')) {
            i++;
        }
        put_quoted_line(p, text, i, length, false);
        put_text(&p->buffer, "\n");
    }
    p->buffer.source_line = reader->number;
    put_indent(&p->buffer, depth);
    put_text(&p->buffer, "end quote\n");
}

/* A value phase 1 can't write yet. Most often it is plain text that
 * happens to start with a word of the language, so the message names the
 * word and says how to write the text. */
static void value_not_yet(Phase1 *p, size_t from)
{
    KeywordMatch match;
    if (word_at(p, from, "this") && p->registry->this_slot == 0) {
        error(p, "\"this\" is read inside a \"for each\" loop. If it is meant as text, put "
                 "the text in single quotes.");
    } else if (word_at(p, from, "this")) {
        error(p, "a loop's item is read with \"this\", and its place with \"this index\"; "
                 "\"this\" with a property can't be transpiled yet.");
    } else if (from < p->count && p->tokens[from].kind == TOKEN_WORD &&
        registry_match(p->line, p->tokens, p->count, from, &match)) {
        error(p,
              "\"%s\" starts a kind of value that can't be transpiled yet. If it is meant "
              "as text, put the text in single quotes.",
              keyword_text(match.keyword));
    } else {
        error(p, "this value can't be transpiled yet.");
    }
}

static void not_yet(Phase1 *p, const char *what)
{
    error(p, "\"%s\" can't be transpiled yet.", what);
}

/* The words of the keyword that starts the line. */
static const char *text_of_first(const Phase1 *p)
{
    KeywordMatch match;
    return registry_match(p->line, p->tokens, p->count, 0, &match) ? keyword_text(match.keyword)
                                                                    : "this";
}

static void statement_assign(Phase1 *p)
{
    uint32_t slot;
    size_t used;
    if (!slot_at(p, 1, &slot, &used)) {
        return; /* reported by type inference */
    }
    borrows_set(&p->borrows, slot, 0);
    const SlotDefinition *definition = types_find(p->types, slot, p->line_number);
    if (definition == NULL) {
        return;
    }
    if (definition->type == TYPE_NONE) {
        error(p, "this value can't be transpiled yet.");
        return;
    }
    if (definition->type == TYPE_GROUP && definition->item == TYPE_NONE) {
        if (p->count > 1 + used + 3) {
            not_yet(p, "a group of groups");
        } else {
            error(p, "say what the group holds, as in \"a group of text\": a group that takes "
                     "its type from its first item can't be transpiled yet.");
        }
        return;
    }
    put_text(&p->buffer, "assign ");
    put_slot(&p->buffer, slot);
    put_text(&p->buffer, " as ");
    put_text(&p->buffer, type_name(definition->type));
    if (definition->type == TYPE_GROUP) {
        put_text(&p->buffer, " of ");
        put_text(&p->buffer, item_type_plural(definition->item));
    }
    put_text(&p->buffer, "\n");
}

/* Returns true when the statement opened a block quote. */
static void statement_set_the(Phase1 *p);
static bool group_of_things(Phase1 *p, uint32_t group, const char *what);
static bool put_query(Phase1 *p, size_t at, bool unsafe);
static bool reads_attempt(const Phase1 *p, size_t at);
static void put_attempt_read(Phase1 *p, size_t at);

/* Writes text in lowercase: a label, which .festl keeps that way. */
static void put_lower(Buffer *buffer, const char *text, size_t length)
{
    for (size_t i = 0; i < length; i++) {
        char c = (text[i] >= 'A' && text[i] <= 'Z') ? (char)(text[i] - 'A' + 'a') : text[i];
        put(buffer, &c, 1);
    }
}
static bool put_place(Phase1 *p, size_t from, size_t to, const char *what, uint32_t *group);

static bool put_request(Phase1 *p, size_t at);

/* set <name> of <thing> to <value>, or from <value>: the property takes
 * the value's own type (3.19). .festl names that type:
 * set <name> of memory N as <type> to <value>. */
static void statement_set_property(Phase1 *p)
{
    uint32_t thing = 0, source = 0;
    size_t thing_at, used = 0;
    SlotType held, type = TYPE_TEXT;
    char name[128];
    if (!is_property_read(p->line, p->tokens, 1, p->count, &thing_at) ||
        !slot_at(p, thing_at, &thing, &used)) {
        error(p, "\"set\" needs a slot or a property, as in \"set $name to Bob\" or \"set "
                 "name of $user to Bob\".");
        return;
    }
    size_t connector = thing_at + used;
    bool from = word_at(p, connector, "from");
    if (!from && !word_at(p, connector, "to")) {
        error(p, "\"set\" needs \"to\" or \"from\" after the property.");
        return;
    }
    if (connector + 1 >= p->count) {
        error(p, "\"set\" needs a value after \"%s\".", from ? "from" : "to");
        return;
    }
    if (!live_type(p, thing, &held)) {
        return;
    }
    if (held != TYPE_THING) {
        error(p, "%s is %s, and only a thing has properties.",
              slot_text(p, thing, name, sizeof name), type_name(held));
        return;
    }
    if (!property_names(p, 1, thing_at)) {
        return;
    }
    ValueShape shape = value_shape(p->registry, p->line, p->tokens, connector + 1, p->count,
                                   from, &source);
    switch (shape) {
    case SHAPE_SLOT:
        if (!live_type(p, source, &type)) {
            return;
        }
        if (!is_plain(type) && type != TYPE_THING && type != TYPE_GROUP) {
            error(p, "a property holds text, a number, a boolean, a thing or a group, but %s "
                     "is %s.",
                  slot_text(p, source, name, sizeof name), type_name(type));
            return;
        }
        break;
    case SHAPE_INTEGER:
        type = TYPE_INTEGER;
        break;
    case SHAPE_DECIMAL:
        type = TYPE_DECIMAL;
        break;
    case SHAPE_BOOLEAN:
        type = TYPE_BOOLEAN;
        break;
    case SHAPE_TEXT:
    case SHAPE_ENV:
        break;
    case SHAPE_RANDOM:
        if (random_number_here(p, connector + 1, p->count, "a property")) {
            return;
        }
        break;
    case SHAPE_PROPERTY:
        not_yet(p, "a property set from a property");
        return;
    case SHAPE_LATER:
        value_not_yet(p, connector + 1);
        return;
    default:
        error(p, "a property takes a value on one line: text, a number, a boolean or a slot.");
        return;
    }
    size_t mark = p->buffer.length;
    put_text(&p->buffer, "set ");
    put_names(p, 1, thing_at);
    put_slot(&p->buffer, thing);
    put_text(&p->buffer, " as ");
    put_text(&p->buffer, type_name(type));
    put_text(&p->buffer, " to ");
    bool ok = true;
    if (shape == SHAPE_BOOLEAN) {
        put_text(&p->buffer, word_at(p, connector + 1, "true") ? "true" : "false");
    } else {
        ok = put_value(p, shape, source, connector + 1, p->count);
    }
    if (ok) {
        put_text(&p->buffer, "\n");
    } else {
        p->buffer.length = mark;
    }
}

static bool statement_set(Phase1 *p)
{
    uint32_t slot, source = 0;
    size_t used;
    if (!slot_at(p, 1, &slot, &used)) {
        if (word_at(p, 1, "the")) {
            statement_set_the(p);
        } else {
            statement_set_property(p);
        }
        return false;
    }
    size_t connector = 1 + used;
    bool from = word_at(p, connector, "from");
    SlotType type;
    if (!live_type(p, slot, &type)) {
        return false;
    }
    uint32_t counted = 0;
    size_t counted_used = 0;
    const SlotDefinition *counted_type =
        slot_at(p, connector + 3, &counted, &counted_used)
            ? types_live(p->types, counted, p->line_number)
            : NULL;
    bool of_thing = counted_type != NULL && counted_type->type == TYPE_THING;
    if (!from && !of_thing && word_at(p, connector + 1, "count") &&
        word_at(p, connector + 2, "of")) {
        /* set <integer slot> to count of <group> (3.19); of a thing, `count`
         * is a property like any other */
        uint32_t group;
        size_t group_used;
        SlotType group_type;
        if (!slot_at(p, connector + 3, &group, &group_used) ||
            connector + 3 + group_used != p->count) {
            error(p, "\"count of\" needs one group, such as $names.");
        } else if (live_type(p, group, &group_type)) {
            char name[128];
            if (group_type != TYPE_GROUP) {
                error(p, "\"count of\" needs a group, but %s is %s.",
                      slot_text(p, group, name, sizeof name), type_name(group_type));
            } else if (type != TYPE_INTEGER) {
                error(p, "\"count of\" gives an integer, but %s is %s.",
                      slot_text(p, slot, name, sizeof name), type_name(type));
            } else {
                put_text(&p->buffer, "set ");
                put_slot(&p->buffer, slot);
                put_text(&p->buffer, " to count of ");
                put_slot(&p->buffer, group);
                put_text(&p->buffer, "\n");
            }
        }
        return false;
    }
    if (!from && reads_attempt(p, connector + 1)) {
        /* set <text> to message of attempt, set <integer> to line of attempt */
        bool line = word_at(p, connector + 1, "line");
        char name[128];
        if (type != (line ? TYPE_INTEGER : TYPE_TEXT)) {
            error(p, line ? "an attempt's line is an integer, but %s is %s."
                          : "an attempt's message is text, but %s is %s.",
                  slot_text(p, slot, name, sizeof name), type_name(type));
        } else {
            put_text(&p->buffer, "set ");
            put_slot(&p->buffer, slot);
            put_text(&p->buffer, " to ");
            put_attempt_read(p, connector + 1);
            put_text(&p->buffer, "\n");
        }
        return false;
    }
    if (!from && connector + 3 == p->count && word_at(p, connector + 1, "changed") &&
        word_at(p, connector + 2, "rows")) {
        /* set <integer> to changed rows */
        char name[128];
        if (type != TYPE_INTEGER) {
            error(p, "\"changed rows\" gives an integer, but %s is %s.",
                  slot_text(p, slot, name, sizeof name), type_name(type));
        } else {
            put_text(&p->buffer, "set ");
            put_slot(&p->buffer, slot);
            put_text(&p->buffer, " to changed rows\n");
        }
        return false;
    }
    bool unsafe = from && word_at(p, connector + 1, "unsafe") &&
                  word_at(p, connector + 2, "query");
    if (unsafe || (from && word_at(p, connector + 1, "query"))) {
        /* set <group of things> from query <sql>: one thing for each row */
        size_t mark = p->buffer.length;
        p->concurrent = true; /* a loop over the group is checked */
        if (!group_of_things(p, slot, "a query")) {
            return false;
        }
        put_text(&p->buffer, "set ");
        put_slot(&p->buffer, slot);
        put_text(&p->buffer, " from ");
        if (put_query(p, connector + (unsafe ? 2 : 1), unsafe)) {
            put_text(&p->buffer, "\n");
        } else {
            p->buffer.length = mark;
        }
        return false;
    }
    if (from && word_at(p, connector + 1, "request")) {
        /* set <thing> from request <method> <address> …: the reply */
        size_t mark = p->buffer.length;
        put_text(&p->buffer, "set ");
        put_slot(&p->buffer, slot);
        put_text(&p->buffer, " from ");
        if (put_request(p, connector + 1)) {
            put_text(&p->buffer, "\n");
        } else {
            p->buffer.length = mark;
        }
        return false;
    }
    if (word_at(p, connector + 1, "index")) {
        /* set <thing> from index <place> of <group>: the slot shows the
         * group's thing (3.19) */
        uint32_t group = 0;
        char name[128];
        if (type != TYPE_THING) {
            error(p, "\"index … of\" gives a thing, but %s is %s.",
                  slot_text(p, slot, name, sizeof name), type_name(type));
            return false;
        }
        size_t mark = p->buffer.length;
        put_text(&p->buffer, "set ");
        put_slot(&p->buffer, slot);
        put_text(&p->buffer, " from ");
        if (put_place(p, connector + 1, p->count, "index … of", &group)) {
            put_text(&p->buffer, "\n");
            if (!borrows_set(&p->borrows, slot, group)) {
                p->buffer.failed = true;
            }
        } else {
            p->buffer.length = mark;
        }
        return false;
    }
    if (!from && word_at(p, connector + 1, "position") && word_at(p, connector + 2, "of")) {
        /* set <integer slot> to position of <thing> in <group> */
        uint32_t thing = 0, group = 0;
        size_t thing_used = 0, group_used = 0;
        SlotType held;
        char name[128];
        if (!slot_at(p, connector + 3, &thing, &thing_used) ||
            !word_at(p, connector + 3 + thing_used, "in") ||
            !slot_at(p, connector + 4 + thing_used, &group, &group_used) ||
            connector + 4 + thing_used + group_used != p->count) {
            error(p, "\"position of\" needs a thing and a group, as in \"position of $user in "
                     "$users\".");
        } else if (type != TYPE_INTEGER) {
            error(p, "\"position of\" gives an integer, but %s is %s.",
                  slot_text(p, slot, name, sizeof name), type_name(type));
        } else if (live_type(p, thing, &held) && group_of_things(p, group, "position of")) {
            if (held != TYPE_THING) {
                error(p, "\"position of\" needs a thing, but %s is %s.",
                      slot_text(p, thing, name, sizeof name), type_name(held));
            } else {
                put_text(&p->buffer, "set ");
                put_slot(&p->buffer, slot);
                put_text(&p->buffer, " to position of ");
                put_slot(&p->buffer, thing);
                put_text(&p->buffer, " in ");
                put_slot(&p->buffer, group);
                put_text(&p->buffer, "\n");
            }
        }
        return false;
    }
    ValueShape shape = value_shape(p->registry, p->line, p->tokens, connector + 1, p->count,
                                   from, &source);
    if (shape == SHAPE_LATER) {
        value_not_yet(p, connector + 1);
        return false;
    }
    if (type == TYPE_THING || type == TYPE_GROUP) {
        /* A thing or a group is read from JSON text with `from`, or from a
         * property that holds one (3.21). */
        SlotType given = TYPE_TEXT;
        bool reads = from && (shape == SHAPE_TEXT || shape == SHAPE_ENV ||
                              shape == SHAPE_PROPERTY ||
                              (shape == SHAPE_SLOT && live_type(p, source, &given) &&
                               given == TYPE_TEXT));
        if (!reads && type == TYPE_THING) {
            error(p, "a thing takes its properties one at a time, as in \"set name of $user to "
                     "Bob\", comes from \"index … of\" a group, or is read from JSON text with "
                     "\"from\".");
            return false;
        }
        if (!reads) {
            error(p, "a group takes its items one at a time, with \"add\", or is read from "
                     "JSON text with \"from\".");
            return false;
        }
        p->concurrent = p->concurrent || type == TYPE_GROUP; /* a loop over it is checked */
    }
    if (shape == SHAPE_INPUT && type == TYPE_FILE) {
        error(p, "input can't go into a file slot. Read it into text first.");
        return false;
    }
    if (shape == SHAPE_PROPERTY) {
        /* A property is read as the slot's type, and converted when the
         * program runs (3.19). */
        char name[128];
        if (!is_plain(type) && type != TYPE_THING && type != TYPE_GROUP) {
            error(p, "a property is read into text, a number, a boolean, a thing or a group, "
                     "but %s is %s.",
                  slot_text(p, slot, name, sizeof name), type_name(type));
            return false;
        }
        size_t start = p->buffer.length;
        put_text(&p->buffer, "set ");
        put_slot(&p->buffer, slot);
        put_text(&p->buffer, from ? " from " : " to ");
        if (put_property(p, source, connector + 1, type)) {
            put_text(&p->buffer, "\n");
        } else {
            p->buffer.length = start;
        }
        return false;
    }
    if (shape == SHAPE_RANDOM) {
        /* A random value has a type of its own: `to` needs a slot of it,
         * where a whole number fits a decimal too, and `from` converts. */
        char name[128];
        SlotType made = TYPE_TEXT;
        size_t start = p->buffer.length;
        put_text(&p->buffer, "set ");
        put_slot(&p->buffer, slot);
        put_text(&p->buffer, from ? " from " : " to ");
        if (!put_random(p, connector + 1, p->count, &made)) {
            p->buffer.length = start;
            return false;
        }
        bool fits = made == TYPE_TEXT ? type == TYPE_TEXT || (from && is_plain(type))
                                      : type == made || type == TYPE_DECIMAL ||
                                            (from && type == TYPE_TEXT);
        if (!fits) {
            p->buffer.length = start;
            error(p, "%s is %s but received %s.", slot_text(p, slot, name, sizeof name),
                  type_name(type), type_name(made));
            return false;
        }
        put_text(&p->buffer, "\n");
        return false;
    }
    if (shape == SHAPE_FILE_PATH && connector + 2 >= p->count) {
        error(p, "\"set\" needs a path after \"file\".");
        return false;
    }
    if (shape == SHAPE_FILE_PATH && type != TYPE_TEXT) {
        error(p, "can't convert a file to %s.", type_name(type));
        return false;
    }
    size_t mark = p->buffer.length;
    put_text(&p->buffer, "set ");
    put_slot(&p->buffer, slot);
    put_text(&p->buffer, from ? " from " : " to ");
    if (shape == SHAPE_FILE_PATH) {
        put_text(&p->buffer, "file ");
        if (put_literal(p, connector + 2, p->count)) {
            put_text(&p->buffer, "\n");
        } else {
            p->buffer.length = mark;
        }
        return false;
    }
    if (shape == SHAPE_BLOCK_QUOTE) {
        put_text(&p->buffer, "block quote\n");
        return true;
    }
    bool ok = true;
    if (shape == SHAPE_INPUT) {
        put_text(&p->buffer, "input");
    } else if (shape == SHAPE_BOOLEAN && type == TYPE_BOOLEAN) {
        put_text(&p->buffer, word_at(p, connector + 1, "true") ? "true" : "false");
    } else {
        ok = put_value(p, shape, source, connector + 1, p->count);
    }
    if (ok) {
        put_text(&p->buffer, "\n");
    } else {
        p->buffer.length = mark;
    }
    return false;
}

/* `print <value>`, and `respond with <value>`, which reads its value the
 * same way (3.16): `words` is what .festl writes before the value, which
 * starts at tokens[at]. Returns true when the statement opened a block
 * quote. */
static bool statement_show(Phase1 *p, const char *words, size_t at)
{
    if (p->count <= at) {
        error(p, at == 1 ? "\"print\" needs a value." : "\"respond with\" needs a value.");
        return false;
    }
    uint32_t slot = 0;
    ValueShape shape = value_shape(p->registry, p->line, p->tokens, at, p->count, false, &slot);
    if (shape == SHAPE_LATER || word_at(p, at, "from")) {
        value_not_yet(p, at); /* `print from input` too */
        return false;
    }
    if (shape == SHAPE_BLOCK_QUOTE) {
        put_text(&p->buffer, words);
        put_text(&p->buffer, "block quote\n");
        return true;
    }
    if (shape == SHAPE_SLOT) {
        const SlotDefinition *definition = types_live(p->types, slot, p->line_number);
        if (definition != NULL && definition->type == TYPE_FILE) {
            char name[128];
            error(p,
                  at == 1 ? "%s is a file and can't be printed. Copy its contents into a text "
                            "slot first."
                          : "%s is a file slot. To send a file, use \"respond with file\" and "
                            "its path.",
                  slot_text(p, slot, name, sizeof name));
            return false;
        }
    }
    size_t mark = p->buffer.length;
    put_text(&p->buffer, words);
    if (put_value(p, shape, slot, at, p->count)) {
        put_text(&p->buffer, "\n");
    } else {
        p->buffer.length = mark;
    }
    return false;
}

/* A whole number in tokens[from..]: a literal, an integer slot, or text
 * read from the environment or the request, which is converted when the
 * program runs. `what` names the statement for the error. */
static bool put_number(Phase1 *p, size_t from, const char *what)
{
    uint32_t slot = 0;
    if (from >= p->count) {
        error(p, "%s needs a whole number.", what);
        return false;
    }
    switch (value_shape(p->registry, p->line, p->tokens, from, p->count, false, &slot)) {
    case SHAPE_INTEGER:
    case SHAPE_ENV:
        return put_literal(p, from, p->count);
    case SHAPE_RANDOM:
        return put_value(p, SHAPE_RANDOM, 0, from, p->count);
    case SHAPE_SLOT: {
        SlotType type;
        char name[128];
        if (!live_type(p, slot, &type)) {
            return false;
        }
        if (type != TYPE_INTEGER) {
            error(p, "%s needs a whole number, but %s is %s.", what,
                  slot_text(p, slot, name, sizeof name), type_name(type));
            return false;
        }
        put_read(&p->buffer, slot, type);
        return true;
    }
    default:
        error(p, "%s needs a whole number.", what);
        return false;
    }
}

/* `open port <number>` (3.16). */
/* Writes a path of `open port … with certificate` from tokens[from..to):
 * written out, a text slot, or read from the environment. */
static bool put_path(Phase1 *p, size_t from, size_t to)
{
    uint32_t slot = 0;
    SlotType type;
    char name[128];
    switch (value_shape(p->registry, p->line, p->tokens, from, to, false, &slot)) {
    case SHAPE_TEXT:
    case SHAPE_INTEGER:
    case SHAPE_DECIMAL:
    case SHAPE_BOOLEAN:
    case SHAPE_ENV:
        return put_literal(p, from, to);
    case SHAPE_SLOT:
        if (!live_type(p, slot, &type)) {
            return false;
        }
        if (type != TYPE_TEXT) {
            error(p, "a path is text, but %s is %s.", slot_text(p, slot, name, sizeof name),
                  type_name(type));
            return false;
        }
        put_read(&p->buffer, slot, type);
        return true;
    default:
        error(p, "a certificate's path and its key's are written out, read from a text "
                 "slot, or read from the environment.");
        return false;
    }
}

static void statement_open(Phase1 *p)
{
    if (!word_at(p, 1, "port")) {
        not_yet(p, "open");
        return;
    }
    /* `with certificate <path> and key <path>` makes the port serve HTTPS. */
    size_t with = 0, and = 0, count = p->count;
    for (size_t i = 2; i + 1 < count && with == 0; i++) {
        if (word_at(p, i, "with") && word_at(p, i + 1, "certificate")) {
            with = i;
        }
    }
    for (size_t i = with + 3; with != 0 && i + 1 < count && and == 0; i++) {
        if (word_at(p, i, "and") && word_at(p, i + 1, "key")) {
            and = i;
        }
    }
    if (with != 0 && (and == 0 || and + 2 >= count)) {
        error(p, "a port that serves HTTPS reads \"open port 443 with certificate cert.pem and "
                 "key key.pem\".");
        return;
    }
    size_t mark = p->buffer.length;
    p->concurrent = true;
    put_text(&p->buffer, "open port ");
    p->count = with != 0 ? with : count; /* the number ends where the certificate starts */
    bool written = put_number(p, 2, "\"open port\"");
    p->count = count;
    if (written && with != 0) {
        put_text(&p->buffer, " with certificate ");
        written = put_path(p, with + 2, and);
        if (written) {
            put_text(&p->buffer, " and key ");
            written = put_path(p, and + 2, count);
        }
    }
    if (written) {
        put_text(&p->buffer, "\n");
    } else {
        p->buffer.length = mark;
    }
}

/* ---- Attempts (specification.md 3.22) ---- */

/* Whether tokens[at..count) are `message of attempt` or `line of attempt`,
 * with a label or none. */
static bool reads_attempt(const Phase1 *p, size_t at)
{
    return (p->count == at + 3 || p->count == at + 4) && word_at(p, at + 1, "of") &&
           word_at(p, at + 2, "attempt") &&
           (word_at(p, at, "message") || word_at(p, at, "line"));
}

/* Writes them in lowercase, as .festl keeps its words. Which attempt it
 * is, and whether this line may read it, the pass that follows checks. */
static void put_attempt_read(Phase1 *p, size_t at)
{
    p->concurrent = true;
    for (size_t k = at; k < p->count; k++) {
        put_lower(&p->buffer, p->line + p->tokens[k].start, p->tokens[k].length);
        if (k + 1 < p->count) {
            put_text(&p->buffer, " ");
        }
    }
}

/* ---- Databases (specification.md 3.18) ---- */

/* `connect to sqlite <path>` and `connect to postgres <connection string>`,
 * which may end `with <number> connections`: the value is text, a text
 * slot, or a source such as `get DATABASE_URL from env`. */
static void statement_connect(Phase1 *p)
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
    /* The pool's size, when the line ends with one. */
    size_t end = p->count;
    bool sized = true;
    if (postgres && p->count >= 6 && word_at(p, p->count - 3, "with") &&
        word_at(p, p->count - 1, "connections")) {
        const Token *number = &p->tokens[p->count - 2];
        int value = 0;
        sized = number->length > 0 && number->length <= 4;
        for (size_t i = 0; sized && i < number->length; i++) {
            char c = p->line[number->start + i];
            sized = c >= '0' && c <= '9';
            value = value * 10 + (c - '0');
        }
        sized = sized && value >= 1 && value <= 1000;
        end = p->count - 3;
    }
    if (end <= 3) {
        error(p, postgres ? "\"connect to postgres\" needs a connection string, as in "
                            "\"connect to postgres postgres://localhost/app\"."
                          : "\"connect to sqlite\" needs the path of a database file.");
        return;
    }
    if (!sized) {
        error(p, "a pool holds from 1 to 1000 connections, as in \"with 20 connections\".");
        return;
    }
    uint32_t slot = 0;
    ValueShape shape = value_shape(p->registry, p->line, p->tokens, 3, end, false, &slot);
    SlotType type = TYPE_TEXT;
    char shown[128];
    if (shape == SHAPE_SLOT && !live_type(p, slot, &type)) {
        return;
    }
    if (shape == SHAPE_LATER || shape == SHAPE_BLOCK_QUOTE) {
        value_not_yet(p, 3);
        return;
    }
    if (type != TYPE_TEXT) {
        error(p, "%s is text, but %s is %s.",
              postgres ? "a connection string" : "a database's path",
              slot_text(p, slot, shown, sizeof shown), type_name(type));
        return;
    }
    size_t mark = p->buffer.length;
    put_text(&p->buffer, postgres ? "connect to postgres " : "connect to sqlite ");
    if (!put_value(p, shape, slot, 3, end)) {
        p->buffer.length = mark;
        return;
    }
    for (size_t i = end; i < p->count; i++) {
        put_text(&p->buffer, " ");
        put_lower(&p->buffer, p->line + p->tokens[i].start, p->tokens[i].length);
    }
    put_text(&p->buffer, "\n");
}

/* Writes the SQL of a query whose word `query` is tokens[at]: the rest of
 * the line, each `$name` in it a value of the query. Returns false after
 * reporting an error. */
static bool put_query(Phase1 *p, size_t at, bool unsafe)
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
        return false;
    }
    put_text(&p->buffer, unsafe ? "unsafe query " : "query ");
    return put_quoted_line(p, p->line, from, end, true);
}

/* Writes a request whose word `request` is tokens[at] (3.21): the method,
 * the address, and what follows `with`. Phase 2 reads what is written and
 * checks the types. Returns false after reporting an error. */
static bool put_request(Phase1 *p, size_t at)
{
    static const char *const address_shape =
        "a request's address starts with http:// or https://, or is a text slot or read from "
        "the environment.";
    unsigned method = at + 1 < p->count && p->tokens[at + 1].kind == TOKEN_WORD
                          ? fnb_method(p->line + p->tokens[at + 1].start,
                                       p->tokens[at + 1].length)
                          : 0;
    p->concurrent = true; /* phase 2 checks what the request is given */
    if (method == 0) {
        error(p, "\"request\" needs a method after it: get, post, put, patch, delete, head or "
                 "options.");
        return false;
    }
    if (at + 2 >= p->count) {
        error(p, "a request needs an address after its method, as in \"request get "
                 "https://example.com/users\".");
        return false;
    }
    put_text(&p->buffer, "request ");
    put_text(&p->buffer, fnb_method_word(method));
    put_text(&p->buffer, " ");
    const Token *first = &p->tokens[at + 2];
    size_t next = at + 3;
    uint32_t slot = 0;
    size_t used = 0;
    SlotType type;
    char shown[128];
    if (slot_at(p, at + 2, &slot, &used)) {
        /* One slot is the whole address. A name with more after it and no
         * space between is neither that nor a written address. */
        next = at + 2 + used;
        if (next < p->count &&
            p->tokens[next].start == p->tokens[next - 1].start + p->tokens[next - 1].length) {
            error(p, "%s", address_shape);
            return false;
        }
        if (!live_type(p, slot, &type)) {
            return false;
        }
        put_read(&p->buffer, slot, type);
    } else if (word_at(p, at + 2, "get")) {
        next = at + 6 <= p->count ? at + 6 : p->count;
        if (value_shape(p->registry, p->line, p->tokens, at + 2, next, false, &slot) !=
            SHAPE_ENV) {
            error(p, "%s", address_shape);
            return false;
        }
        if (!put_literal(p, at + 2, next)) {
            return false;
        }
    } else {
        size_t scheme = fnb_address_scheme(p->line + first->start, first->length);
        if (first->kind != TOKEN_WORD || scheme == 0 ||
            memchr(p->line + first->start, '$', scheme) != NULL) {
            error(p, "%s", address_shape);
            return false;
        }
        if (!put_quoted_line(p, p->line, first->start, first->start + first->length, false)) {
            return false;
        }
    }
    /* What follows: `with`, and the options with `and` between them. */
    for (size_t i = next; i < p->count; i++) {
        put_text(&p->buffer, " ");
        if (slot_at(p, i, &slot, &used)) {
            if (!live_type(p, slot, &type)) {
                return false;
            }
            if (type == TYPE_FILE) {
                error(p, "%s is a file, and a request takes text, things, groups and numbers.",
                      slot_text(p, slot, shown, sizeof shown));
                return false;
            }
            put_read(&p->buffer, slot, type);
            i += used - 1;
        } else {
            put_lower(&p->buffer, p->line + p->tokens[i].start, p->tokens[i].length);
        }
    }
    return true;
}

static void statement_request(Phase1 *p)
{
    size_t mark = p->buffer.length;
    if (put_request(p, 0)) {
        put_text(&p->buffer, "\n");
    } else {
        p->buffer.length = mark;
    }
}

static void statement_query(Phase1 *p, bool unsafe)
{
    size_t mark = p->buffer.length;
    if (put_query(p, unsafe ? 1 : 0, unsafe)) {
        put_text(&p->buffer, "\n");
    } else {
        p->buffer.length = mark;
    }
}

/* `respond with <value>`, `respond with status <number>` and `respond
 * with file <path>`. Returns true when it opened a block quote. */
static bool statement_respond(Phase1 *p)
{
    p->concurrent = true;
    if (!word_at(p, 1, "with")) {
        error(p, "\"respond\" needs \"with\": a value, \"status\" and a number, or \"file\" "
                 "and a path.");
        return false;
    }
    size_t mark = p->buffer.length;
    bool written;
    if (word_at(p, 2, "status")) {
        put_text(&p->buffer, "respond with status ");
        written = put_number(p, 3, "\"respond with status\"");
    } else if (word_at(p, 2, "file")) {
        put_text(&p->buffer, "respond with file ");
        written = p->count > 3 && put_literal(p, 3, p->count);
        if (p->count <= 3) {
            error(p, "\"respond with file\" needs a path.");
        }
    } else {
        return statement_show(p, "respond with ", 2);
    }
    if (written) {
        put_text(&p->buffer, "\n");
    } else {
        p->buffer.length = mark;
    }
    return false;
}

/* `set the http code to <number>` and `set the <name> header to <value>`,
 * which shape the response before it is sent (3.16). */
static void statement_set_the(Phase1 *p)
{
    size_t mark = p->buffer.length;
    bool written = false;
    p->concurrent = true;
    if (word_at(p, 2, "http") && word_at(p, 3, "code") && word_at(p, 4, "to")) {
        put_text(&p->buffer, "set the http code to ");
        written = put_number(p, 5, "\"set the http code\"");
    } else if (p->count > 5 && word_at(p, 3, "header") && word_at(p, 4, "to")) {
        const Token *name = &p->tokens[2];
        uint32_t slot = 0;
        ValueShape shape = value_shape(p->registry, p->line, p->tokens, 5, p->count, false, &slot);
        SlotType type = TYPE_TEXT;
        char shown[128];
        bool live = shape != SHAPE_SLOT || live_type(p, slot, &type);
        if (!live) {
            /* reported */
        } else if (name->kind == TOKEN_QUOTED || !fnb_request_name(p->line + name->start, name->length)) {
            error(p, "\"%.*s\" can't be a header's name.", (int)(name->length < 64 ? name->length : 64),
                  p->line + name->start);
        } else if (shape == SHAPE_LATER || shape == SHAPE_BLOCK_QUOTE) {
            value_not_yet(p, 5);
        } else if (type != TYPE_TEXT) {
            error(p, "a header's value is text, but %s is %s.",
                  slot_text(p, slot, shown, sizeof shown), type_name(type));
        } else {
            put_text(&p->buffer, "set the ");
            put(&p->buffer, p->line + name->start, name->length);
            put_text(&p->buffer, " header to ");
            written = put_value(p, shape, slot, 5, p->count);
        }
    } else {
        not_yet(p, "set"); /* `set the …` of later steps */
    }
    if (written) {
        put_text(&p->buffer, "\n");
    } else {
        p->buffer.length = mark;
    }
}

/* add <value> to <group>: the value is of the type the group holds; a
 * whole number may go into a group of decimals, and any literal is text
 * to a group of text (3.19). */
static void statement_group_add(Phase1 *p, uint32_t group, ValueShape shape, uint32_t source,
                                size_t from, size_t to)
{
    const SlotDefinition *definition = types_live(p->types, group, p->line_number);
    SlotType item = definition != NULL ? definition->item : TYPE_NONE;
    SlotType given = TYPE_NONE;
    const char *given_name = "text";
    char name[128];
    switch (shape) {
    case SHAPE_SLOT:
        if (!live_type(p, source, &given)) {
            return;
        }
        given_name = type_name(given);
        break;
    case SHAPE_INTEGER:
        given = item == TYPE_DECIMAL ? TYPE_DECIMAL : TYPE_INTEGER;
        given_name = "an integer";
        break;
    case SHAPE_DECIMAL:
        given = TYPE_DECIMAL;
        given_name = "a decimal";
        break;
    case SHAPE_BOOLEAN:
        given = TYPE_BOOLEAN;
        given_name = "a boolean";
        break;
    case SHAPE_TEXT:
        given = TYPE_TEXT;
        break;
    case SHAPE_RANDOM:
        if (item != TYPE_TEXT && random_number_here(p, from, to, "a group")) {
            return;
        }
        given = TYPE_TEXT;
        break;
    case SHAPE_PROPERTY:
        /* A property goes into a group of text as its text. */
        if (item != TYPE_TEXT) {
            not_yet(p, "a property added to a group of numbers or booleans");
            return;
        }
        given = TYPE_TEXT;
        break;
    default:
        error(p, "this value can't be transpiled yet.");
        return;
    }
    if (item == TYPE_TEXT && shape != SHAPE_SLOT) {
        given = TYPE_TEXT;
    }
    if (given != item) {
        error(p, "%s is a group of %s, so it can't take %s.",
              slot_text(p, group, name, sizeof name), item_type_plural(item), given_name);
        return;
    }
    size_t mark = p->buffer.length;
    put_text(&p->buffer, "add ");
    if (put_value(p, shape, source, from, to)) {
        put_text(&p->buffer, " to ");
        put_slot(&p->buffer, group);
        put_text(&p->buffer, "\n");
        if (item == TYPE_THING && !borrows_set(&p->borrows, source, group)) {
            p->buffer.failed = true; /* the slot shows the group's thing from here */
        }
    } else {
        p->buffer.length = mark;
    }
}

/* Whether the slot holds a group of things; reports it when not. */
static bool group_of_things(Phase1 *p, uint32_t group, const char *what)
{
    SlotType type;
    char name[128];
    if (!live_type(p, group, &type)) {
        return false;
    }
    const SlotDefinition *definition = types_live(p->types, group, p->line_number);
    if (type != TYPE_GROUP) {
        error(p, "\"%s\" needs a group of things, but %s is %s.", what,
              slot_text(p, group, name, sizeof name), type_name(type));
        return false;
    }
    if (definition == NULL || definition->item != TYPE_THING) {
        error(p, "\"%s\" needs a group of things, but %s is a group of %s.", what,
              slot_text(p, group, name, sizeof name),
              item_type_plural(definition != NULL ? definition->item : TYPE_TEXT));
        return false;
    }
    return true;
}

/* index <place> of <group>, where tokens[from] is `index` and the group
 * ends at tokens[to]: writes it in .festl form and gives the group. */
static bool put_place(Phase1 *p, size_t from, size_t to, const char *what, uint32_t *group)
{
    size_t used = 0, at = to;
    uint32_t source = 0;
    SlotType place = TYPE_INTEGER;
    /* The group is the last one or two tokens, after `of`. */
    if (to >= from + 4 && slot_at(p, to - 1, group, &used) && used == 1) {
        at = to - 1;
    } else if (to >= from + 5 && slot_at(p, to - 2, group, &used) && used == 2) {
        at = to - 2;
    }
    if (at == to || !word_at(p, at - 1, "of") || at - 1 == from + 1) {
        error(p, "\"%s\" needs a place and a group, as in \"index 1 of $users\".", what);
        return false;
    }
    if (!group_of_things(p, *group, what)) {
        return false;
    }
    ValueShape shape = value_shape(p->registry, p->line, p->tokens, from + 1, at - 1, false,
                                   &source);
    if (shape == SHAPE_SLOT && !live_type(p, source, &place)) {
        return false;
    }
    if ((shape != SHAPE_SLOT && shape != SHAPE_INTEGER) || place != TYPE_INTEGER) {
        error(p, "\"index\" needs a whole number, such as 1 or an integer slot.");
        return false;
    }
    put_text(&p->buffer, "index ");
    if (!put_value(p, shape, source, from + 1, at - 1)) {
        return false;
    }
    put_text(&p->buffer, " of ");
    put_slot(&p->buffer, *group);
    return true;
}

/* extract index <place> of <group> to <slot> (3.19). */
static void statement_extract(Phase1 *p)
{
    uint32_t thing = 0, group = 0;
    size_t used = 0, at = p->count;
    SlotType held;
    char name[128];
    if (p->count >= 7 && slot_at(p, p->count - 1, &thing, &used) && used == 1) {
        at = p->count - 1;
    } else if (p->count >= 8 && slot_at(p, p->count - 2, &thing, &used) && used == 2) {
        at = p->count - 2;
    }
    if (at == p->count || !word_at(p, 1, "index") || !word_at(p, at - 1, "to")) {
        error(p, "\"extract\" needs a place, a group and a slot, as in \"extract index 1 of "
                 "$users to $first\".");
        return;
    }
    if (!live_type(p, thing, &held)) {
        return;
    }
    if (held != TYPE_THING) {
        error(p, "\"extract\" gives a thing, but %s is %s.",
              slot_text(p, thing, name, sizeof name), type_name(held));
        return;
    }
    size_t mark = p->buffer.length;
    put_text(&p->buffer, "extract ");
    if (put_place(p, 1, at - 1, "extract", &group)) {
        put_text(&p->buffer, " to ");
        put_slot(&p->buffer, thing);
        put_text(&p->buffer, "\n");
        borrows_set(&p->borrows, thing, 0); /* the slot's own from here */
        p->concurrent = true;               /* a loop over the group is checked by name */
    } else {
        p->buffer.length = mark;
    }
}

/* remove index <number> of <group> (3.19). */
static void statement_remove(Phase1 *p)
{
    size_t of = 2;
    while (of < p->count && !word_at(p, of, "of")) {
        of++;
    }
    uint32_t group = 0, source = 0;
    size_t used = 0;
    if (!word_at(p, 1, "index") || of == 2 || of >= p->count ||
        !slot_at(p, of + 1, &group, &used) || of + 1 + used != p->count) {
        error(p, "\"remove\" needs a place and a group, as in \"remove index 1 of $names\".");
        return;
    }
    SlotType type, place = TYPE_INTEGER;
    char name[128];
    if (!live_type(p, group, &type)) {
        return;
    }
    if (type != TYPE_GROUP) {
        error(p, "\"remove\" needs a group, but %s is %s.",
              slot_text(p, group, name, sizeof name), type_name(type));
        return;
    }
    ValueShape shape = value_shape(p->registry, p->line, p->tokens, 2, of, false, &source);
    if (shape == SHAPE_SLOT && !live_type(p, source, &place)) {
        return;
    }
    if ((shape != SHAPE_SLOT && shape != SHAPE_INTEGER) || place != TYPE_INTEGER) {
        error(p, "\"remove index\" needs a whole number, such as 1 or an integer slot.");
        return;
    }
    size_t mark = p->buffer.length;
    put_text(&p->buffer, "remove index ");
    if (put_value(p, shape, source, 2, of)) {
        put_text(&p->buffer, " of ");
        put_slot(&p->buffer, group);
        put_text(&p->buffer, "\n");
    } else {
        p->buffer.length = mark;
    }
}

/* stop loop, stop loop <label> (3.19). .festl has no labels, so it says
 * how many loops out the loop is when that isn't the innermost. */
static void statement_stop(Phase1 *p)
{
    char label[64] = "";
    if (p->count > 3 || (p->count == 3 && p->tokens[2].kind != TOKEN_WORD)) {
        error(p, "\"stop loop\" takes one label at most.");
        return;
    }
    if (p->count == 3) {
        size_t length = p->tokens[2].length < 63 ? p->tokens[2].length : 63;
        for (size_t i = 0; i < length; i++) {
            char c = p->line[p->tokens[2].start + i];
            label[i] = (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
        }
        label[length] = '\0';
    }
    size_t out = 0;
    bool found = false;
    for (size_t i = p->open_count; i > 0 && !found; i--) {
        const struct Open *open = &p->open[i - 1];
        if (open->kind == OPEN_CONTEXT) {
            break; /* a block that runs on its own can't end a loop outside it */
        }
        if (open->kind == OPEN_LOOP) {
            out++;
            found = label[0] == '\0' || strcmp(open->label, label) == 0;
        }
    }
    if (!found) {
        if (label[0] == '\0') {
            error(p, "\"stop loop\" has no loop around it.");
        } else {
            error(p, "no loop labeled \"%s\" is around this line.", label);
        }
        return;
    }
    /* What a stop leaves behind is checked with the rules about contexts. */
    p->concurrent = true;
    put_text(&p->buffer, "stop loop");
    if (out > 1) {
        char number[32];
        snprintf(number, sizeof number, " %lu", (unsigned long)out);
        put_text(&p->buffer, number);
    }
    put_text(&p->buffer, "\n");
}

static struct Open *open_push(Phase1 *p, int kind)
{
    if (p->open_count == p->open_capacity) {
        size_t capacity = p->open_capacity ? p->open_capacity * 2 : 16;
        struct Open *open = realloc(p->open, capacity * sizeof *open);
        if (open == NULL) {
            p->buffer.failed = true;
            return NULL;
        }
        p->open = open;
        p->open_capacity = capacity;
    }
    struct Open *open = &p->open[p->open_count++];
    memset(open, 0, sizeof *open);
    open->kind = kind;
    return open;
}

/* Sets what `this` reads to the innermost `for each` loop's slots. */
static void open_this(Phase1 *p)
{
    p->registry->this_slot = p->registry->this_index = 0;
    for (size_t i = p->open_count; i > 0; i--) {
        if (p->open[i - 1].item != 0) {
            p->registry->this_slot = p->open[i - 1].item;
            p->registry->this_index = p->open[i - 1].index;
            return;
        }
    }
}

static void open_pop(Phase1 *p)
{
    if (p->open_count > 0) {
        p->open_count--;
        open_this(p);
    }
}

/* A loop's label: the word after `do start`, where tokens[at] is `do`. */
static void loop_label(Phase1 *p, struct Open *open, size_t at)
{
    if (open == NULL || at + 2 >= p->count || !word_at(p, at + 1, "start")) {
        return;
    }
    const Token *label = &p->tokens[at + 2];
    size_t length = label->length < 63 ? label->length : 63;
    for (size_t i = 0; i < length; i++) {
        char c = p->line[label->start + i];
        open->label[i] = (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
    }
}

/* for each <type> in <group> do: tokens[from..to) are what stands between
 * `for each` and `do`. .festl names the two slots the loop gives the item
 * and its index: for each <type> in memory G as memory I at memory X do. */
static void open_for_each(Phase1 *p, size_t from, size_t to, bool starts)
{
    uint32_t base = p->registry->highest_id + 2 * p->loops_seen++;
    struct Open *open = open_push(p, OPEN_LOOP);
    /* What a loop may not do to its group is checked with the rules about
     * contexts, so the messages can use names. */
    p->concurrent = true;
    loop_label(p, open, to);
    uint32_t group = 0;
    size_t used = 0;
    SlotType type, item = from < to ? item_type_from_word(p->line, &p->tokens[from]) : TYPE_NONE;
    char name[128];
    /* The group is read before the loop's own `this` exists. */
    bool parsed = to >= from + 3 && word_at(p, from + 1, "in") &&
                  slot_at(p, from + 2, &group, &used) && from + 2 + used == to;
    if (open != NULL) {
        open->item = base + 1;
        open->index = base + 2;
        open_this(p);
    }
    if (!parsed) {
        error(p, "\"for each\" needs a type, \"in\" and a group, as in \"for each text in "
                 "$names do\".");
        return;
    }
    if (item == TYPE_NONE) {
        if (word_at(p, from, "group") || word_at(p, from, "groups")) {
            not_yet(p, "for each group");
        } else {
            error(p, "\"for each\" goes over text, integers, decimals, booleans or things.");
        }
        return;
    }
    if (!live_type(p, group, &type)) {
        return;
    }
    const SlotDefinition *definition = types_live(p->types, group, p->line_number);
    if (type != TYPE_GROUP) {
        error(p, "\"for each\" needs a group, but %s is %s.",
              slot_text(p, group, name, sizeof name), type_name(type));
        return;
    }
    if (definition == NULL || definition->item != item) {
        error(p, "%s is a group of %s, not of %s.", slot_text(p, group, name, sizeof name),
              item_type_plural(definition != NULL ? definition->item : TYPE_TEXT),
              item_type_plural(item));
        return;
    }
    put_text(&p->buffer, "for each ");
    put_text(&p->buffer, item_type_word(item));
    put_text(&p->buffer, " in ");
    put_slot(&p->buffer, group);
    put_text(&p->buffer, " as ");
    put_slot(&p->buffer, base + 1);
    put_text(&p->buffer, " at ");
    put_slot(&p->buffer, base + 2);
    put_text(&p->buffer, starts ? " do start\n" : " do ");
}

static void statement_arithmetic(Phase1 *p, Keyword verb)
{
    /* add <value> to <slot>, subtract <value> from <slot>,
     * multiply <slot> by <value>, divide <slot> by <value> */
    bool value_first = verb == KW_ADD || verb == KW_SUBTRACT;
    const char *connector = verb == KW_ADD ? "to" : verb == KW_SUBTRACT ? "from" : "by";
    uint32_t slot = 0, source = 0;
    size_t used = 0, value_from = 0, value_to = 0;
    bool parsed = false;
    if (value_first) {
        size_t slot_index = p->count;
        if (p->tokens[p->count - 1].kind == TOKEN_NAME) {
            slot_index = p->count - 1;
        } else if (p->count >= 2) {
            slot_index = p->count - 2;
        }
        parsed = slot_index >= 3 && slot_index < p->count &&
                 slot_at(p, slot_index, &slot, &used) && slot_index + used == p->count &&
                 word_at(p, slot_index - 1, connector);
        value_from = 1;
        value_to = parsed ? slot_index - 1 : 0;
    } else {
        parsed = slot_at(p, 1, &slot, &used) && word_at(p, 1 + used, connector) &&
                 2 + used < p->count;
        value_from = 2 + used;
        value_to = p->count;
    }
    SlotType type;
    if (!parsed) {
        not_yet(p, keyword_text(verb));
        return;
    }
    if (!live_type(p, slot, &type)) {
        return;
    }
    ValueShape shape =
        value_shape(p->registry, p->line, p->tokens, value_from, value_to, false, &source);
    if (type == TYPE_GROUP && verb == KW_ADD) {
        statement_group_add(p, slot, shape, source, value_from, value_to);
        return;
    }
    if (shape == SHAPE_RANDOM && type != TYPE_GROUP &&
        random_number_here(p, value_from, value_to, "arithmetic")) {
        return;
    }
    if (type == TYPE_GROUP || (shape != SHAPE_SLOT && shape != SHAPE_INTEGER &&
                               shape != SHAPE_DECIMAL)) {
        error(p, "this value can't be transpiled yet.");
        return;
    }

    size_t mark = p->buffer.length;
    put_text(&p->buffer, keyword_text(verb));
    put_text(&p->buffer, " ");
    bool ok = true;
    if (value_first) {
        ok = put_value(p, shape, source, value_from, value_to);
        put_text(&p->buffer, " ");
        put_text(&p->buffer, connector);
        put_text(&p->buffer, " ");
        put_slot(&p->buffer, slot);
    } else {
        put_slot(&p->buffer, slot);
        put_text(&p->buffer, " by ");
        ok = put_value(p, shape, source, value_from, value_to);
    }
    if (ok) {
        put_text(&p->buffer, "\n");
    } else {
        p->buffer.length = mark;
    }
}

/* write <slot> to file <path>, write <slot> to <file slot>, and the same
 * for append (specification.md 3.8). */
static void statement_write(Phase1 *p, Keyword verb)
{
    const char *word = keyword_text(verb);
    uint32_t slot = 0, target = 0;
    size_t used = 0, target_used = 0;
    if (!slot_at(p, 1, &slot, &used) || !word_at(p, 1 + used, "to")) {
        error(p, "\"%s\" needs a slot to write, then \"to\".", word);
        return;
    }
    size_t destination = 2 + used;
    bool to_path = word_at(p, destination, "file");
    if (!to_path && !(slot_at(p, destination, &target, &target_used) &&
                      destination + target_used == p->count)) {
        error(p, "\"%s\" needs \"file\" and a path, or a file slot, after \"to\".", word);
        return;
    }
    if (to_path && destination + 1 >= p->count) {
        error(p, "\"%s\" needs a path after \"file\".", word);
        return;
    }
    char name[128];
    SlotType type, target_type;
    if (!live_type(p, slot, &type)) {
        return;
    }
    if (type != TYPE_TEXT && type != TYPE_INTEGER && type != TYPE_DECIMAL &&
        type != TYPE_BOOLEAN) {
        error(p, "%s is %s and can't be written. Copy its contents into a text slot first.",
              slot_text(p, slot, name, sizeof name), type_name(type));
        return;
    }
    if (!to_path) {
        if (!live_type(p, target, &target_type)) {
            return;
        }
        if (target_type != TYPE_FILE) {
            error(p, "\"%s\" needs a file slot after \"to\", but %s is %s.", word,
                  slot_text(p, target, name, sizeof name), type_name(target_type));
            return;
        }
    }
    size_t mark = p->buffer.length;
    put_text(&p->buffer, word);
    put_text(&p->buffer, " ");
    put_read(&p->buffer, slot, type);
    put_text(&p->buffer, " to ");
    if (!to_path) {
        put_slot(&p->buffer, target);
        put_text(&p->buffer, "\n");
    } else {
        put_text(&p->buffer, "file ");
        if (put_literal(p, destination + 1, p->count)) {
            put_text(&p->buffer, "\n");
        } else {
            p->buffer.length = mark;
        }
    }
}

static void statement_release(Phase1 *p, Keyword verb)
{
    uint32_t slot;
    size_t used;
    if (!slot_at(p, 1, &slot, &used) || 1 + used != p->count) {
        error(p, "\"%s\" needs one slot, such as $name or memory 1.", keyword_text(verb));
        return;
    }
    SlotType type;
    if (!live_type(p, slot, &type)) {
        return;
    }
    /* The slots that show one of a group's things are freed with the
     * group (3.19), and .festl says so: each gets a line of its own
     * before the group's. */
    size_t start = p->buffer.length;
    while (start > 0 && p->buffer.data[start - 1] != '\n') {
        start--;
    }
    size_t indent = p->buffer.length - start;
    bool alone = true; /* nothing but the indent stands before the statement */
    for (size_t i = start; i < p->buffer.length; i++) {
        alone = alone && p->buffer.data[i] == ' ';
    }
    uint32_t shown;
    while (type == TYPE_GROUP && borrows_take(&p->borrows, slot, &shown)) {
        char name[128], group[128];
        if (types_live(p->types, shown, p->line_number) == NULL) {
            continue;
        }
        if (!alone) {
            error(p, "%s shows a thing of %s and is freed with it, which takes a line of its "
                     "own: free the group inside \"start\" and \"end\".",
                  slot_text(p, shown, name, sizeof name),
                  slot_text(p, slot, group, sizeof group));
            return;
        }
        put_text(&p->buffer, "free ");
        put_slot(&p->buffer, shown);
        put_text(&p->buffer, "\n");
        for (size_t i = 0; i < indent; i++) {
            put_text(&p->buffer, " ");
        }
    }
    borrows_set(&p->borrows, slot, 0);
    put_text(&p->buffer, keyword_text(verb));
    put_text(&p->buffer, " ");
    put_slot(&p->buffer, slot);
    put_text(&p->buffer, "\n");
}

/* `wait for <label>`: the label goes into .festl as it is, in lowercase. */
static void statement_wait(Phase1 *p)
{
    if (p->count != 3 || p->tokens[2].kind != TOKEN_WORD) {
        error(p, "\"wait for\" needs the label of one non-blocking block.");
        return;
    }
    p->concurrent = true;
    put_text(&p->buffer, "wait for ");
    for (size_t i = 0; i < p->tokens[2].length; i++) {
        char c = p->line[p->tokens[2].start + i];
        c = (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
        put(&p->buffer, &c, 1);
    }
    put_text(&p->buffer, "\n");
}

/* `lock` and `unlock`: a slot, or slots joined by `and`. */
static void statement_lock(Phase1 *p, Keyword verb)
{
    size_t at = 1;
    size_t mark = p->buffer.length;
    p->concurrent = true;
    put_text(&p->buffer, keyword_text(verb));
    for (;;) {
        uint32_t slot;
        size_t used;
        SlotType type;
        if (!slot_at(p, at, &slot, &used)) {
            error(p, "\"%s\" needs a slot, or slots joined by \"and\".", keyword_text(verb));
            break;
        }
        if (!live_type(p, slot, &type)) {
            break;
        }
        put_text(&p->buffer, " ");
        put_slot(&p->buffer, slot);
        at += used;
        if (at == p->count) {
            put_text(&p->buffer, "\n");
            return;
        }
        if (!word_at(p, at, "and")) {
            error(p, "\"%s\" needs a slot, or slots joined by \"and\".", keyword_text(verb));
            break;
        }
        put_text(&p->buffer, " and");
        at++;
    }
    p->buffer.length = mark; /* the line had an error, so nothing is written */
}

/* Writes one side of a comparison, and gives its type. */
static bool put_compared(Phase1 *p, size_t from, size_t to, SlotType *type)
{
    uint32_t slot = 0;
    switch (value_shape(p->registry, p->line, p->tokens, from, to, false, &slot)) {
    case SHAPE_SLOT:
        if (!live_type(p, slot, type)) {
            return false;
        }
        put_read(&p->buffer, slot, *type);
        return true;
    case SHAPE_INTEGER:
        *type = TYPE_INTEGER;
        break;
    case SHAPE_DECIMAL:
        *type = TYPE_DECIMAL;
        break;
    case SHAPE_BOOLEAN:
        *type = TYPE_BOOLEAN;
        put_text(&p->buffer, word_at(p, from, "true") ? "true" : "false");
        return true;
    case SHAPE_TEXT:
        if (to - from != 1 || p->tokens[from].kind != TOKEN_QUOTED) {
            error(p, "text in a condition needs single quotes, as in 'Bob'.");
            return false;
        }
        *type = TYPE_TEXT;
        break;
    case SHAPE_ENV:
        *type = TYPE_TEXT;
        return put_literal(p, from, to);
    case SHAPE_RANDOM:
        return put_random(p, from, to, type);
    case SHAPE_PROPERTY:
        /* Read as the type of what it is compared with. */
        *type = p->wanted;
        return put_property(p, slot, from, p->wanted);
    default:
        error(p, "this value can't be transpiled yet.");
        return false;
    }
    put(&p->buffer, p->line + p->tokens[from].start, p->tokens[from].length);
    return true;
}

/* Whether tokens[from..to) read a property. */
static bool reads_property(Phase1 *p, size_t from, size_t to)
{
    uint32_t slot = 0;
    return from < to &&
           value_shape(p->registry, p->line, p->tokens, from, to, false, &slot) == SHAPE_PROPERTY;
}

/* `<thing> has <name>` and `<thing> is empty` (3.19). */
static bool put_thing_condition(Phase1 *p, const ConditionTerm *term, bool has)
{
    uint32_t thing = 0;
    size_t used = 0;
    SlotType held;
    char name[128];
    if (!slot_at(p, term->left_from, &thing, &used) || term->left_from + used != term->left_to) {
        error(p, has ? "\"has\" needs a thing before it, as in \"$user has name\"."
                     : "\"is empty\" needs a thing or a group before it, as in \"$user is "
                       "empty\".");
        return false;
    }
    if (!live_type(p, thing, &held)) {
        return false;
    }
    if (held != TYPE_THING && (has || held != TYPE_GROUP)) {
        error(p, "%s is %s, and only a thing %s.", slot_text(p, thing, name, sizeof name),
              type_name(held), has ? "has properties" : "or a group can be empty");
        return false;
    }
    if (has && !property_word(p, term->right_from)) {
        return false;
    }
    put_slot(&p->buffer, thing);
    if (has) {
        put_text(&p->buffer, " has ");
        put(&p->buffer, p->line + p->tokens[term->right_from].start,
            p->tokens[term->right_from].length);
    } else {
        put_text(&p->buffer, " is empty");
    }
    return true;
}

/* Writes the condition in tokens[from..to): comparisons joined by `and`. */
static void put_condition(Phase1 *p, size_t from, size_t to)
{
    size_t at = from;
    ConditionTerm term;
    do {
        switch (next_condition(p->line, p->tokens, &at, to, &term)) {
        case CONDITION_MISSING:
            error(p, "a condition is missing.");
            return;
        case CONDITION_NO_COMPARISON:
            error(p, "this condition needs a comparison, such as \"equals\".");
            return;
        case CONDITION_ONE_SIDED:
            error(p, "\"%s\" needs a value on each side.", keyword_text(term.comparison));
            return;
        case CONDITION_LATER:
            error(p, "this condition can't be transpiled yet.");
            return;
        case CONDITION_ENV_HAS_SHAPE:
            error(p, "\"env has\" needs one name.");
            return;
        case CONDITION_INPUT_SHAPE:
            error(p, "\"input remains\" takes nothing else.");
            return;
        case CONDITION_ENV_HAS:
            put_text(&p->buffer, "env has ");
            put(&p->buffer, p->line + p->tokens[term.left_from].start,
                p->tokens[term.left_from].length);
            break;
        case CONDITION_INPUT_REMAINS:
            put_text(&p->buffer, "input remains");
            break;
        case CONDITION_ATTEMPT_FAILED:
            p->concurrent = true;
            put_text(&p->buffer, "attempt ");
            for (size_t k = term.left_from; k < term.left_to; k++) {
                put_lower(&p->buffer, p->line + p->tokens[k].start, p->tokens[k].length);
                put_text(&p->buffer, " ");
            }
            put_text(&p->buffer, "failed");
            break;
        case CONDITION_THING_HAS:
        case CONDITION_THING_EMPTY:
            if (!put_thing_condition(p, &term, term.right_from < to)) {
                return;
            }
            break;
        case CONDITION_OK: {
            SlotType left, right;
            /* A property has no type until the program runs, so it is read
             * as the type of the other side; two properties compare as
             * text. */
            bool left_property = reads_property(p, term.left_from, term.left_to);
            bool right_property = reads_property(p, term.right_from, term.right_to);
            SlotType left_wanted = TYPE_TEXT, right_wanted = TYPE_TEXT;
            if (left_property != right_property) {
                size_t mark = p->buffer.length;
                SlotType other;
                if (!put_compared(p, left_property ? term.right_from : term.left_from,
                                  left_property ? term.right_to : term.left_to, &other)) {
                    return;
                }
                p->buffer.length = mark;
                if (!is_plain(other)) {
                    error(p, "can't compare a property with %s.", type_name(other));
                    return;
                }
                left_wanted = right_wanted = other;
            }
            p->wanted = left_wanted;
            bool ok = put_compared(p, term.left_from, term.left_to, &left);
            p->wanted = TYPE_TEXT;
            if (!ok) {
                return;
            }
            put_text(&p->buffer, " ");
            put_text(&p->buffer, keyword_text(term.comparison));
            put_text(&p->buffer, " ");
            p->wanted = right_wanted;
            ok = put_compared(p, term.right_from, term.right_to, &right);
            p->wanted = TYPE_TEXT;
            if (!ok) {
                return;
            }
            switch (check_comparison(left, right, term.comparison)) {
            case COMPARE_TYPES:
                error(p, "can't compare %s with %s.", type_name(left), type_name(right));
                return;
            case COMPARE_BOOLEAN_ORDER:
                error(p,
                      "booleans can only be compared with \"equals\" or \"does not equal\".");
                return;
            case COMPARE_OK:
                break;
            }
            break;
        }
        }
        if (term.more) {
            put_text(&p->buffer, " and ");
        }
    } while (term.more);
}

/* Writes one statement line. Returns true when it opened a block quote. */
static bool write_line(Phase1 *p)
{
    KeywordMatch match;
    if (!registry_match(p->line, p->tokens, p->count, 0, &match)) {
        return false;
    }
    switch (match.keyword) {
    case KW_ASSIGN:
        statement_assign(p);
        return false;
    case KW_SET:
        return statement_set(p);
    case KW_PRINT:
        if (reads_attempt(p, 1)) {
            /* print message of attempt, print line of attempt */
            put_text(&p->buffer, "print ");
            put_attempt_read(p, 1);
            put_text(&p->buffer, "\n");
            return false;
        }
        return statement_show(p, "print ", 1);
    case KW_OPEN:
        statement_open(p);
        return false;
    case KW_CONNECT:
        statement_connect(p);
        return false;
    case KW_DISCONNECT:
        if (p->count != 1) {
            error(p, "\"disconnect\" stands alone.");
        } else {
            put_text(&p->buffer, "disconnect\n");
        }
        return false;
    case KW_QUERY:
        statement_query(p, false);
        return false;
    case KW_UNSAFE_QUERY:
        statement_query(p, true);
        return false;
    case KW_REQUEST:
        statement_request(p);
        return false;
    case KW_RESPOND:
        return statement_respond(p);
    case KW_USE_ROUTE:
        p->concurrent = true;
        if (p->count != 2) {
            error(p, "\"use route\" stands alone: the request itself says which route.");
        } else {
            put_text(&p->buffer, "use route\n");
        }
        return false;
    case KW_ADD:
    case KW_SUBTRACT:
    case KW_MULTIPLY:
    case KW_DIVIDE:
        statement_arithmetic(p, match.keyword);
        return false;
    case KW_WRITE:
    case KW_APPEND:
        statement_write(p, match.keyword);
        return false;
    case KW_FREE:
    case KW_CLEAR:
        statement_release(p, match.keyword);
        return false;
    case KW_REMOVE:
        statement_remove(p);
        return false;
    case KW_EXTRACT:
        statement_extract(p);
        return false;
    case KW_STOP_LOOP:
        statement_stop(p);
        return false;
    case KW_WAIT_FOR:
        statement_wait(p);
        return false;
    case KW_LOCK:
    case KW_UNLOCK:
        statement_lock(p, match.keyword);
        return false;
    default:
        not_yet(p, keyword_text(match.keyword));
        return tokens_open_block_quote(p->line, p->tokens, p->count);
    }
}

bool transpile_phase1(const char *file, const char *source, size_t length, char **festl,
                      size_t *festl_length, Diagnostics *out)
{
    size_t *line_map = NULL;
    size_t line_count = 0;
    bool ok = transpile_phase1_mapped(file, source, length, festl, festl_length, &line_map,
                                      &line_count, out);
    free(line_map);
    return ok;
}

bool transpile_phase1_mapped(const char *file, const char *source, size_t length,
                             char **festl, size_t *festl_length, size_t **line_map,
                             size_t *line_count, Diagnostics *out)
{
    *festl = NULL;
    *festl_length = 0;
    *line_map = NULL;
    *line_count = 0;
    size_t before = out->count;

    VariableRegistry registry;
    TypeTable types;
    variables_init(&registry);
    types_init(&types);
    check_lines(file, source, length, SOURCE_FEST, out);
    if (out->count == before) {
        register_variables(file, source, length, &registry, out);
        infer_types(file, source, length, &registry, &types, out);
    }

    Phase1 p;
    memset(&p, 0, sizeof p);
    p.wanted = TYPE_TEXT;
    p.file = file;
    p.registry = &registry;
    p.types = &types;
    p.out = out;

    if (out->count == before && !out->out_of_memory) {
        TokenList tokens, scratch;
        token_list_init(&tokens);
        token_list_init(&scratch);
        LineReader reader;
        line_reader_init(&reader, source, length);
        const char *text;
        size_t text_length;
        put(&p.buffer, "", 0);
        BlockTracker blocks;
        blocks_init(&blocks, file, NULL);
        size_t depth = 0; /* how many `start` blocks are open */
        /* The label each open `start` block keeps in .festl: a non-blocking
         * block's, which `wait for` names (3.15). Empty for none. */
        char (*labels)[64] = NULL;
        size_t label_capacity = 0;
        while (!diagnostics_full(out) && next_line(&reader, &text, &text_length)) {
            if (lex_line(text, text_length, &tokens) != LEX_OK || tokens.count == 0 ||
                token_is(text, &tokens.items[0], "comment")) {
                continue;
            }
            p.line = text;
            p.line_length = text_length;
            p.line_number = reader.number;
            p.buffer.source_line = reader.number;
            blocks_line(&blocks, reader.number, text, tokens.items, tokens.count);
            /* A request's property is only read inside `on request`, a rule
             * phase 2 checks with those about contexts. */
            for (size_t i = 0; i < tokens.count && !p.concurrent; i++) {
                p.concurrent = token_is(text, &tokens.items[i], "the");
            }
            bool indented = false;
            for (size_t i = 0; i < blocks.event_count; i++) {
                const BlockEvent *event = &blocks.events[i];
                p.tokens = tokens.items;
                p.count = tokens.count;
                if (event->kind == BLOCK_END_LINE && depth > 0) {
                    depth--;
                }
                if (event->starts && depth == label_capacity) {
                    size_t capacity = label_capacity ? label_capacity * 2 : 16;
                    char (*grown)[64] = realloc(labels, capacity * sizeof *labels);
                    if (grown == NULL) {
                        p.buffer.failed = true;
                        break;
                    }
                    labels = grown;
                    label_capacity = capacity;
                }
                if (event->starts) {
                    labels[depth][0] = '\0';
                }
                /* Closes write nothing, so the first event that writes
                 * starts the line. */
                if (!indented && event->kind <= BLOCK_END_LINE) {
                    put_indent(&p.buffer, depth);
                    indented = true;
                }
                if (event->starts) {
                    depth++;
                }
                switch (event->kind) {
                case BLOCK_CLOSE_IF:
                case BLOCK_CLOSE_WHILE:
                case BLOCK_CLOSE_FOR:
                case BLOCK_CLOSE_NONBLOCKING:
                case BLOCK_CLOSE_ATTEMPT:
                case BLOCK_CLOSE_REQUEST:
                case BLOCK_CLOSE_ERROR:
                case BLOCK_CLOSE_ROUTE:
                case BLOCK_CLOSE_OTHER:
                    open_pop(&p);
                    break;
                case BLOCK_FOR:
                    open_for_each(&p, event->from, event->to, event->starts);
                    break;
                case BLOCK_IF:
                case BLOCK_WHILE:
                    loop_label(&p, open_push(&p, event->kind == BLOCK_IF ? OPEN_IF : OPEN_LOOP),
                               event->kind == BLOCK_IF ? p.count : event->to);
                    put_text(&p.buffer, event->kind == BLOCK_IF ? "if " : "while ");
                    put_condition(&p, event->from, event->to);
                    put_text(&p.buffer, event->kind == BLOCK_IF ? " then " : " do ");
                    if (event->starts) {
                        put_text(&p.buffer, "start\n");
                    }
                    break;
                case BLOCK_ELSE:
                    put_text(&p.buffer, event->starts ? "else start\n" : "else ");
                    break;
                case BLOCK_END_LINE:
                    put_text(&p.buffer, "end");
                    if (depth < label_capacity && labels[depth][0] != '\0') {
                        put_text(&p.buffer, " ");
                        put_text(&p.buffer, labels[depth]);
                    }
                    put_text(&p.buffer, "\n");
                    break;
                case BLOCK_REQUEST:
                case BLOCK_ERROR:
                    p.concurrent = true;
                    open_push(&p, OPEN_CONTEXT);
                    put_text(&p.buffer, event->kind == BLOCK_ERROR ? "on error start\n"
                                                                   : "on request start\n");
                    break;
                case BLOCK_NONBLOCKING:
                case BLOCK_ATTEMPT:
                    /* An attempt's labels and what reads them are checked
                     * as .festl is, by the pass that knows the contexts. */
                    p.concurrent = true;
                    open_push(&p, event->kind == BLOCK_ATTEMPT ? OPEN_ATTEMPT : OPEN_CONTEXT);
                    put_text(&p.buffer,
                             event->kind == BLOCK_ATTEMPT ? "attempt " : "without blocking ");
                    if (!event->starts) {
                        break;
                    }
                    put_text(&p.buffer, "start");
                    if (event->from < event->to) {
                        const Token *label = &tokens.items[event->from];
                        size_t size = label->length < 63 ? label->length : 63;
                        for (size_t k = 0; k < size; k++) {
                            char c = text[label->start + k];
                            labels[depth - 1][k] = (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
                        }
                        labels[depth - 1][size] = '\0';
                        put_text(&p.buffer, " ");
                        put_text(&p.buffer, labels[depth - 1]);
                    }
                    put_text(&p.buffer, "\n");
                    break;
                case BLOCK_ROUTE:
                    p.concurrent = true;
                    open_push(&p, OPEN_CONTEXT);
                    if (tokens.items[event->from].kind != TOKEN_QUOTED) {
                        error(&p, "\"on route\" needs a path in single quotes, then \"start\".");
                        break;
                    }
                    put_text(&p.buffer, "on route ");
                    put(&p.buffer, text + tokens.items[event->from].start,
                        tokens.items[event->from].length);
                    put_text(&p.buffer, " start\n");
                    break;
                case BLOCK_OTHER:
                    open_push(&p, OPEN_CONTEXT);
                    if (tokens.count > 1 && token_is(text, &tokens.items[1], "route")) {
                        error(&p, "\"on route\" needs a path in single quotes, then \"start\".");
                    } else {
                        not_yet(&p, text_of_first(&p));
                    }
                    break;
                case BLOCK_STATEMENT:
                    p.tokens = tokens.items + event->from;
                    p.count = tokens.count - event->from;
                    if (write_line(&p)) {
                        /* The quote's lines come before anything the line closes. */
                        put_block_quote(&p, &reader, &scratch, depth);
                    }
                    break;
                default:
                    break;
                }
            }
        }
        if (blocks.out_of_memory) {
            out->out_of_memory = true;
        }
        free(labels);
        free(p.open);
        borrows_free(&p.borrows);
        registry.this_slot = registry.this_index = 0;
        blocks_free(&blocks);
        token_list_free(&tokens);
        token_list_free(&scratch);
    }

    if (p.buffer.failed) {
        out->out_of_memory = true;
    }
    /* Which context may wait for which block, how locks pair up and which
     * slots need one are rules about whole instructions, so phase 2 checks
     * them, on the text just written. */
    if (p.concurrent && out->count == before && !out->out_of_memory) {
        transpile_phase2_check(file, p.buffer.data, p.buffer.length, p.buffer.map,
                               p.buffer.map_count, &registry, out);
    }
    variables_free(&registry);
    types_free(&types);
    if (out->count != before || out->out_of_memory) {
        free(p.buffer.data);
        free(p.buffer.map);
        return false;
    }
    *festl = p.buffer.data;
    *festl_length = p.buffer.length;
    *line_map = p.buffer.map;
    *line_count = p.buffer.map_count;
    return true;
}
