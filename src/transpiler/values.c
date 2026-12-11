#include "values.h"

#include <string.h>

#include "registry.h"

static bool word_at(const char *line, const Token *tokens, size_t count, size_t at,
                    const char *word)
{
    return at < count && token_is(line, &tokens[at], word);
}

bool read_slot(const VariableRegistry *registry, const char *line, const Token *tokens,
               size_t count, size_t at, uint32_t *slot, size_t *used)
{
    if (at >= count) {
        return false;
    }
    const Token *token = &tokens[at];
    if (token->kind == TOKEN_NAME) {
        const Variable *variable =
            variables_find(registry, line + token->start + 1, token->length - 1);
        if (variable == NULL) {
            return false;
        }
        *slot = variable->id;
        *used = 1;
        return true;
    }
    if (word_at(line, tokens, count, at, "memory") && at + 1 < count &&
        tokens[at + 1].kind == TOKEN_NUMBER) {
        const Token *number = &tokens[at + 1];
        *slot = slot_number(line + number->start, number->length);
        *used = 2;
        return *slot != 0;
    }
    return false;
}

ValueShape value_shape(const VariableRegistry *registry, const char *line, const Token *tokens,
                       size_t from, size_t to, bool after_from, uint32_t *slot)
{
    size_t n = to - from;
    const Token *first = &tokens[from];

    size_t used;
    if (read_slot(registry, line, tokens, to, from, slot, &used) && used == n) {
        return SHAPE_SLOT;
    }
    if (n == 1) {
        if (first->kind == TOKEN_NUMBER) {
            bool point = memchr(line + first->start, '.', first->length) != NULL;
            return point ? SHAPE_DECIMAL : SHAPE_INTEGER;
        }
        if (first->kind == TOKEN_QUOTED) {
            return SHAPE_TEXT;
        }
        if (token_is(line, first, "true") || token_is(line, first, "false")) {
            return SHAPE_BOOLEAN;
        }
        if (after_from && token_is(line, first, "input")) {
            return SHAPE_INPUT;
        }
    }
    if (n == 2 && token_is(line, first, "block") && token_is(line, &tokens[from + 1], "quote")) {
        return SHAPE_BLOCK_QUOTE;
    }

    KeywordMatch match;
    if (registry_match(line, tokens, to, from, &match)) {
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
            return SHAPE_LATER;
        default:
            break;
        }
    }
    if ((n >= 3 && word_at(line, tokens, to, from + 1, "of")) ||
        (n >= 4 && word_at(line, tokens, to, from + 1, "header") &&
         word_at(line, tokens, to, from + 2, "of")) ||
        (after_from && token_is(line, first, "file"))) {
        return SHAPE_LATER;
    }
    return SHAPE_TEXT;
}
