#include "variables.h"

#include <stdlib.h>
#include <string.h>

#include "lexer.h"
#include "lines.h"

static bool is_name_start(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

static bool is_name_char(char c)
{
    return is_name_start(c) || (c >= '0' && c <= '9');
}

static char lower(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

void variables_init(VariableRegistry *registry)
{
    memset(registry, 0, sizeof *registry);
}

void variables_free(VariableRegistry *registry)
{
    for (size_t i = 0; i < registry->count; i++) {
        free(registry->items[i].name);
    }
    free(registry->items);
    free(registry->reserved);
    variables_init(registry);
}

static Variable *find(const VariableRegistry *registry, const char *name, size_t length)
{
    for (size_t i = 0; i < registry->count; i++) {
        const char *have = registry->items[i].name;
        size_t j = 0;
        while (j < length && have[j] != '\0' && lower(have[j]) == lower(name[j])) {
            j++;
        }
        if (j == length && have[j] == '\0') {
            return &registry->items[i];
        }
    }
    return NULL;
}

const Variable *variables_find(const VariableRegistry *registry, const char *name,
                               size_t length)
{
    return find(registry, name, length);
}

const Variable *variables_find_id(const VariableRegistry *registry, uint32_t id)
{
    for (size_t i = 0; i < registry->count; i++) {
        if (registry->items[i].id == id) {
            return &registry->items[i];
        }
    }
    return NULL;
}

bool variables_is_reserved(const VariableRegistry *registry, uint32_t id)
{
    size_t low = 0;
    size_t high = registry->reserved_count;
    while (low < high) {
        size_t middle = low + (high - low) / 2;
        if (registry->reserved[middle] < id) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }
    return low < registry->reserved_count && registry->reserved[low] == id;
}

/* Records a name's first use; later uses change nothing. */
static bool add_name(VariableRegistry *registry, const char *name, size_t length, size_t line)
{
    if (find(registry, name, length) != NULL) {
        return true;
    }
    if (registry->count == registry->capacity) {
        size_t capacity = registry->capacity ? registry->capacity * 2 : 16;
        Variable *items = realloc(registry->items, capacity * sizeof *items);
        if (items == NULL) {
            return false;
        }
        registry->items = items;
        registry->capacity = capacity;
    }
    char *copy = malloc(length + 1);
    if (copy == NULL) {
        return false;
    }
    memcpy(copy, name, length);
    copy[length] = '\0';
    registry->items[registry->count++] = (Variable){copy, 0, line};
    return true;
}

static bool reserve(VariableRegistry *registry, uint32_t id)
{
    if (registry->reserved_count == registry->reserved_capacity) {
        size_t capacity = registry->reserved_capacity ? registry->reserved_capacity * 2 : 16;
        uint32_t *items = realloc(registry->reserved, capacity * sizeof *items);
        if (items == NULL) {
            return false;
        }
        registry->reserved = items;
        registry->reserved_capacity = capacity;
    }
    registry->reserved[registry->reserved_count++] = id;
    return true;
}

/* Finds every $name in a stretch of text. `$$` is a literal `$`, and a name
 * starts with a letter or an underscore (specification.md 3.1). */
static bool scan_names(VariableRegistry *registry, const char *text, size_t length,
                       size_t line)
{
    size_t i = 0;
    while (i < length) {
        if (text[i] != '$') {
            i++;
        } else if (i + 1 < length && text[i + 1] == '$') {
            i += 2;
        } else if (i + 1 < length && is_name_start(text[i + 1])) {
            size_t start = ++i;
            while (i < length && is_name_char(text[i])) {
                i++;
            }
            if (!add_name(registry, text + start, i - start, line)) {
                return false;
            }
        } else {
            i++;
        }
    }
    return true;
}

uint32_t slot_number(const char *text, size_t length)
{
    uint64_t value = 0;
    for (size_t i = 0; i < length; i++) {
        if (text[i] < '0' || text[i] > '9') {
            return 0;
        }
        value = value * 10 + (uint64_t)(text[i] - '0');
        if (value > SLOT_ID_MAX) {
            return 0;
        }
    }
    return (uint32_t)value;
}

static int compare_ids(const void *a, const void *b)
{
    uint32_t x = *(const uint32_t *)a;
    uint32_t y = *(const uint32_t *)b;
    return (x > y) - (x < y);
}

/* Sorts the reserved numbers and drops repeats. */
static void tidy_reserved(VariableRegistry *registry)
{
    if (registry->reserved_count == 0) {
        return;
    }
    qsort(registry->reserved, registry->reserved_count, sizeof *registry->reserved,
          compare_ids);
    size_t kept = 1;
    for (size_t i = 1; i < registry->reserved_count; i++) {
        if (registry->reserved[i] != registry->reserved[kept - 1]) {
            registry->reserved[kept++] = registry->reserved[i];
        }
    }
    registry->reserved_count = kept;
}

/* Gives each name the lowest unused ID, in first-use order. Both lists are
 * in rising order, so one walk through the reserved numbers is enough. */
static void assign_ids(VariableRegistry *registry, const char *file, Diagnostics *out)
{
    uint64_t candidate = 1;
    size_t r = 0;
    for (size_t i = 0; i < registry->count; i++) {
        while (r < registry->reserved_count && registry->reserved[r] == candidate) {
            r++;
            candidate++;
        }
        if (candidate > SLOT_ID_MAX) {
            diagnostics_add(out, file, registry->items[i].line,
                            "this file needs more than %lu slots.",
                            (unsigned long)SLOT_ID_MAX);
            registry->count = i;
            break;
        }
        registry->items[i].id = (uint32_t)candidate++;
    }

    registry->highest_id = 0;
    if (registry->reserved_count > 0) {
        registry->highest_id = registry->reserved[registry->reserved_count - 1];
    }
    if (registry->count > 0 && registry->items[registry->count - 1].id > registry->highest_id) {
        registry->highest_id = registry->items[registry->count - 1].id;
    }
}

size_t register_variables(const char *file, const char *source, size_t length,
                          VariableRegistry *registry, Diagnostics *out)
{
    size_t before = out->count;
    variables_free(registry);

    TokenList tokens;
    token_list_init(&tokens);
    LineReader reader;
    line_reader_init(&reader, source, length);
    const char *text;
    size_t text_length;
    bool in_block_quote = false;
    bool ok = true;

    while (ok && next_line(&reader, &text, &text_length)) {
        if (in_block_quote) {
            if (line_is_end_quote(text, text_length, &tokens)) {
                in_block_quote = false;
            } else {
                ok = scan_names(registry, text, text_length, reader.number);
            }
            continue;
        }

        /* A line with an open quote still gives the tokens before it. */
        if (lex_line(text, text_length, &tokens) == LEX_OUT_OF_MEMORY) {
            ok = false;
            break;
        }
        if (tokens.count == 0 || token_is(text, &tokens.items[0], "comment")) {
            continue;
        }

        for (size_t i = 0; ok && i < tokens.count; i++) {
            const Token *token = &tokens.items[i];
            if (token->kind == TOKEN_QUOTED) {
                continue;
            }
            if (token->kind != TOKEN_NUMBER) {
                ok = scan_names(registry, text + token->start, token->length, reader.number);
            }
            if (token_is(text, token, "memory") && i + 1 < tokens.count &&
                tokens.items[i + 1].kind == TOKEN_NUMBER) {
                const Token *number = &tokens.items[i + 1];
                uint32_t id = slot_number(text + number->start, number->length);
                if (id == 0) {
                    diagnostics_add(out, file, reader.number,
                                    "\"memory %.*s\" isn't a slot. Slots are numbered from 1 "
                                    "to %lu.",
                                    (int)number->length, text + number->start,
                                    (unsigned long)SLOT_ID_MAX);
                } else if (!reserve(registry, id)) {
                    ok = false;
                }
            }
        }
        in_block_quote = tokens_open_block_quote(text, tokens.items, tokens.count);
    }

    if (!ok) {
        out->out_of_memory = true;
    }
    tidy_reserved(registry);
    assign_ids(registry, file, out);
    token_list_free(&tokens);
    return out->count - before;
}
