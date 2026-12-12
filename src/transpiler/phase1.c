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
    const VariableRegistry *registry;
    const TypeTable *types;
    Diagnostics *out;
    Buffer buffer;
    /* The line being read. */
    const char *line;
    const Token *tokens;
    size_t count;
    size_t line_number;
    /* The program has a non-blocking block, a wait or a lock, so the rules
     * about contexts apply to it (3.15). */
    bool concurrent;
} Phase1;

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
static bool put_value(Phase1 *p, ValueShape shape, uint32_t slot, size_t from, size_t to)
{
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
                if (variable == NULL || !live_type(p, variable->id, &type)) {
                    continue;
                }
                if (type == TYPE_FILE) {
                    char name[128];
                    error(p,
                          "%s is a file and can't be put into text. Copy its contents into a "
                          "text slot first.",
                          slot_text(p, variable->id, name, sizeof name));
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
    if (from < p->count && p->tokens[from].kind == TOKEN_WORD &&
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
    const SlotDefinition *definition = types_find(p->types, slot, p->line_number);
    if (definition == NULL) {
        return;
    }
    if (definition->type == TYPE_NONE) {
        error(p, "this value can't be transpiled yet.");
        return;
    }
    if (definition->declared == TYPE_GROUP && p->count > 1 + used + 3) {
        not_yet(p, "a group of");
        return;
    }
    put_text(&p->buffer, "assign ");
    put_slot(&p->buffer, slot);
    put_text(&p->buffer, " as ");
    put_text(&p->buffer, type_name(definition->type));
    put_text(&p->buffer, "\n");
}

/* Returns true when the statement opened a block quote. */
static void statement_set_the(Phase1 *p);

static bool statement_set(Phase1 *p)
{
    uint32_t slot, source = 0;
    size_t used;
    if (!slot_at(p, 1, &slot, &used)) {
        if (word_at(p, 1, "the")) {
            statement_set_the(p);
        } else {
            not_yet(p, "set"); /* `set name of …` */
        }
        return false;
    }
    size_t connector = 1 + used;
    bool from = word_at(p, connector, "from");
    SlotType type;
    if (!live_type(p, slot, &type)) {
        return false;
    }
    ValueShape shape = value_shape(p->registry, p->line, p->tokens, connector + 1, p->count,
                                   from, &source);
    if (shape == SHAPE_LATER) {
        value_not_yet(p, connector + 1);
        return false;
    }
    if (shape == SHAPE_INPUT && type == TYPE_FILE) {
        error(p, "input can't go into a file slot. Read it into text first.");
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
static void statement_open(Phase1 *p)
{
    if (!word_at(p, 1, "port")) {
        not_yet(p, "open");
        return;
    }
    for (size_t i = 2; i < p->count; i++) {
        if (word_at(p, i, "with")) {
            not_yet(p, "open port with certificate");
            return;
        }
    }
    size_t mark = p->buffer.length;
    p->concurrent = true;
    put_text(&p->buffer, "open port ");
    if (put_number(p, 2, "\"open port\"")) {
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
    default:
        error(p, "this value can't be transpiled yet.");
        return false;
    }
    put(&p->buffer, p->line + p->tokens[from].start, p->tokens[from].length);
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
        case CONDITION_OK: {
            SlotType left, right;
            if (!put_compared(p, term.left_from, term.left_to, &left)) {
                return;
            }
            put_text(&p->buffer, " ");
            put_text(&p->buffer, keyword_text(term.comparison));
            put_text(&p->buffer, " ");
            if (!put_compared(p, term.right_from, term.right_to, &right)) {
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
        return statement_show(p, "print ", 1);
    case KW_OPEN:
        statement_open(p);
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
                case BLOCK_IF:
                case BLOCK_WHILE:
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
                    p.concurrent = true;
                    put_text(&p.buffer, "on request start\n");
                    break;
                case BLOCK_NONBLOCKING:
                    p.concurrent = true;
                    put_text(&p.buffer, "without blocking ");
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
