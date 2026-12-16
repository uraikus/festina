#include "values.h"

#include <string.h>

#include "fnb.h"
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
    /* Inside a loop, `this` is the item and `this index` its position. */
    if (registry != NULL && registry->this_slot != 0 && word_at(line, tokens, count, at, "this")) {
        bool index = word_at(line, tokens, count, at + 1, "index");
        *slot = index ? registry->this_index : registry->this_slot;
        *used = index ? 2 : 1;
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
    if (after_from && token_is(line, first, "file")) {
        return SHAPE_FILE_PATH;
    }
    if (n == 2 && token_is(line, first, "block") && token_is(line, &tokens[from + 1], "quote")) {
        return SHAPE_BLOCK_QUOTE;
    }

    size_t name;
    if (value_source(line, tokens, from, to, &name) != 0) {
        return SHAPE_ENV;
    }
    if (is_random_read(line, tokens, from, to)) {
        return SHAPE_RANDOM;
    }

    /* Inside a loop over things, `this <name>` is a property of the item. */
    if (n == 2 && registry != NULL && registry->this_slot != 0 && token_is(line, first, "this") &&
        tokens[from + 1].kind == TOKEN_WORD && !token_is(line, &tokens[from + 1], "index")) {
        *slot = registry->this_slot;
        return SHAPE_PROPERTY;
    }
    /* `<name> of <slot>` is a property, whatever the name; `count of` a
     * group is told apart by the slot's type, where types are known. */
    size_t thing_at, thing_used;
    if (is_property_read(line, tokens, from, to, &thing_at) &&
        read_slot(registry, line, tokens, to, thing_at, slot, &thing_used) &&
        thing_at + thing_used == to) {
        return SHAPE_PROPERTY;
    }
    KeywordMatch match;
    if (registry_match(line, tokens, to, from, &match)) {
        switch (match.keyword) {
        case KW_GET:
        case KW_INDEX:
        case KW_THIS: /* outside a loop, or with a property */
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
         word_at(line, tokens, to, from + 2, "of"))) {
        return SHAPE_LATER;
    }
    return SHAPE_TEXT;
}

SlotType item_type_from_word(const char *line, const Token *token)
{
    static const struct {
        const char *one, *many;
        SlotType type;
    } items[] = {{"text", "text", TYPE_TEXT},
                 {"integer", "integers", TYPE_INTEGER},
                 {"decimal", "decimals", TYPE_DECIMAL},
                 {"boolean", "booleans", TYPE_BOOLEAN},
                 {"thing", "things", TYPE_THING}};
    for (size_t i = 0; i < sizeof items / sizeof items[0]; i++) {
        if (token_is(line, token, items[i].one) || token_is(line, token, items[i].many)) {
            return items[i].type;
        }
    }
    return TYPE_NONE;
}

const char *item_type_plural(SlotType type)
{
    return type == TYPE_INTEGER   ? "integers"
           : type == TYPE_DECIMAL ? "decimals"
           : type == TYPE_BOOLEAN ? "booleans"
           : type == TYPE_THING   ? "things"
                                  : "text";
}

const char *item_type_word(SlotType type)
{
    return type == TYPE_INTEGER   ? "integer"
           : type == TYPE_DECIMAL ? "decimal"
           : type == TYPE_BOOLEAN ? "boolean"
           : type == TYPE_THING   ? "thing"
                                  : "text";
}

size_t property_name_width(const char *line, const Token *tokens, size_t at, size_t to)
{
    return at + 2 < to && token_is(line, &tokens[at + 1], "header") &&
                   token_is(line, &tokens[at + 2], "of")
               ? 3
               : 2;
}

bool is_property_read(const char *line, const Token *tokens, size_t from, size_t to,
                      size_t *slot_from)
{
    size_t at = from;
    while (at + 2 < to && tokens[at].kind == TOKEN_WORD &&
           !token_is(line, &tokens[at], "memory")) {
        size_t width = property_name_width(line, tokens, at, to);
        if (width == 2 && !token_is(line, &tokens[at + 1], "of")) {
            break;
        }
        if (at + width >= to) {
            break; /* nothing is left to be the thing */
        }
        at += width;
    }
    if (at == from) {
        return false;
    }
    *slot_from = at;
    return true;
}

size_t property_path(const char *line, const Token *tokens, size_t from, size_t slot_from,
                     char path[256])
{
    /* The names as written run from the innermost outward, and a path
     * from the outermost in; `<name> header` is the name inside `header`. */
    const char *names[128];
    size_t lengths[128], count = 0, length = 0;
    for (size_t at = from; at < slot_from;) {
        size_t width = property_name_width(line, tokens, at, slot_from);
        const Token *name = &tokens[at];
        if (count + 2 > sizeof names / sizeof names[0] ||
            !fnb_property_word(line + name->start, name->length) ||
            memchr(line + name->start, '.', name->length) != NULL) {
            return 0;
        }
        names[count] = line + name->start;
        lengths[count++] = name->length;
        if (width == 3) {
            names[count] = "header";
            lengths[count++] = 6;
        }
        at += width;
    }
    for (size_t i = count; i > 0; i--) {
        if (length + lengths[i - 1] + 1 > 255) {
            return 0;
        }
        if (length > 0) {
            path[length++] = '.';
        }
        memcpy(path + length, names[i - 1], lengths[i - 1]);
        length += lengths[i - 1];
    }
    return length;
}

bool is_env_read(const char *line, const Token *tokens, size_t from, size_t to)
{
    return to - from == 4 && token_is(line, &tokens[from], "get") &&
           tokens[from + 1].kind == TOKEN_WORD && token_is(line, &tokens[from + 2], "from") &&
           token_is(line, &tokens[from + 3], "env");
}

unsigned value_source(const char *line, const Token *tokens, size_t from, size_t to,
                      size_t *name)
{
    static const struct {
        const char *word;
        unsigned source;
    } properties[] = {{"method", FNB_SOURCE_METHOD},     {"path", FNB_SOURCE_PATH},
                      {"query", FNB_SOURCE_QUERY},       {"protocol", FNB_SOURCE_PROTOCOL},
                      {"body", FNB_SOURCE_BODY},         {"address", FNB_SOURCE_ADDRESS},
                      {"port", FNB_SOURCE_PORT},
                      /* Inside `on error`: the failure it runs for (3.22). */
                      {"message", FNB_SOURCE_ERROR_MESSAGE},
                      {"line", FNB_SOURCE_ERROR_LINE}};
    *name = to;
    if (is_env_read(line, tokens, from, to)) {
        *name = from + 1;
        return FNB_SOURCE_ENV;
    }
    if (to - from < 2 || !token_is(line, &tokens[from], "the")) {
        return 0;
    }
    if (to - from == 2) {
        for (size_t i = 0; i < sizeof properties / sizeof properties[0]; i++) {
            if (token_is(line, &tokens[from + 1], properties[i].word)) {
                return properties[i].source;
            }
        }
        return 0;
    }
    const Token *named = &tokens[from + 1];
    if (to - from == 3 && fnb_request_name(line + named->start, named->length) &&
        named->kind != TOKEN_QUOTED) {
        *name = from + 1;
        if (token_is(line, &tokens[from + 2], "parameter")) {
            return FNB_SOURCE_PARAMETER;
        }
        if (token_is(line, &tokens[from + 2], "header")) {
            return FNB_SOURCE_HEADER;
        }
    }
    return 0;
}

bool is_random_read(const char *line, const Token *tokens, size_t from, size_t to)
{
    return to - from >= 2 && token_is(line, &tokens[from], "get") &&
           token_is(line, &tokens[from + 1], "random");
}

bool read_random(const char *line, const Token *tokens, size_t from, size_t to,
                 RandomRead *read)
{
    size_t n = to - from;
    *read = (RandomRead){0, to, to, to, to};
    if (!is_random_read(line, tokens, from, to) || n < 3) {
        return false;
    }
    const Token *what = &tokens[from + 2];
    if (n == 3 && (token_is(line, what, "uuid") || token_is(line, what, "uuid7"))) {
        read->kind = token_is(line, what, "uuid") ? FNB_RANDOM_UUID : FNB_RANDOM_UUID7;
        return true;
    }
    if (token_is(line, what, "text")) {
        if (n < 6 || !token_is(line, &tokens[from + 3], "of") ||
            !(token_is(line, &tokens[to - 1], "characters") ||
              token_is(line, &tokens[to - 1], "character"))) {
            return false;
        }
        read->kind = FNB_RANDOM_TEXT;
        read->first_from = from + 4;
        read->first_to = to - 1;
        return true;
    }
    bool decimal = token_is(line, what, "decimal");
    if (!decimal && !token_is(line, what, "number")) {
        return false;
    }
    if (n < 7 || !token_is(line, &tokens[from + 3], "between")) {
        return false;
    }
    read->kind = decimal ? FNB_RANDOM_DECIMAL : FNB_RANDOM_INTEGER;
    read->first_from = from + 4;
    for (size_t i = from + 5; i + 1 < to; i++) {
        if (token_is(line, &tokens[i], "and")) {
            read->first_to = i;
            read->second_from = i + 1;
            read->second_to = to;
            return true;
        }
    }
    return false;
}

static bool is_comparison(Keyword keyword)
{
    return keyword >= KW_EQUALS && keyword <= KW_LESS_EQUAL;
}

ConditionResult next_condition(const char *line, const Token *tokens, size_t *at, size_t to,
                               ConditionTerm *term)
{
    size_t start = *at;
    size_t end = to;
    KeywordMatch match;
    term->more = false;
    bool between = false; /* inside `get random … between`, whose `and` is its own */
    for (size_t i = start; i < to; i++) {
        if (i >= start + 3 && token_is(line, &tokens[i], "between") &&
            token_is(line, &tokens[i - 2], "random") && token_is(line, &tokens[i - 3], "get")) {
            between = true;
        } else if (registry_match(line, tokens, to, i, &match) && match.keyword == KW_AND) {
            if (between) {
                between = false;
                continue;
            }
            end = i;
            term->more = true;
            break;
        }
    }
    *at = term->more ? end + 1 : to;
    if (start == end) {
        return CONDITION_MISSING;
    }
    /* The two conditions that compare nothing (specification.md 3.14, 3.17). */
    if (end - start >= 2 && token_is(line, &tokens[start], "env") &&
        token_is(line, &tokens[start + 1], "has")) {
        term->left_from = start + 2;
        return end - start == 3 && tokens[start + 2].kind == TOKEN_WORD ? CONDITION_ENV_HAS
                                                                         : CONDITION_ENV_HAS_SHAPE;
    }
    if (end - start >= 2 && token_is(line, &tokens[start], "input") &&
        token_is(line, &tokens[start + 1], "remains")) {
        return end - start == 2 ? CONDITION_INPUT_REMAINS : CONDITION_INPUT_SHAPE;
    }
    if ((end - start == 2 || end - start == 3) && token_is(line, &tokens[start], "attempt") &&
        token_is(line, &tokens[end - 1], "failed")) {
        term->left_from = start + 1;
        term->left_to = end - 1;
        return CONDITION_ATTEMPT_FAILED;
    }
    for (size_t i = start; i < end; i++) {
        if (registry_match(line, tokens, end, i, &match) && is_comparison(match.keyword)) {
            term->comparison = match.keyword;
            term->left_from = start;
            term->left_to = i;
            term->right_from = i + match.word_count;
            term->right_to = end;
            return term->left_from == term->left_to || term->right_from >= term->right_to
                       ? CONDITION_ONE_SIDED
                       : CONDITION_OK;
        }
    }
    /* The two conditions about a thing (3.19). */
    if (end - start >= 3 && token_is(line, &tokens[end - 2], "has") &&
        tokens[end - 1].kind == TOKEN_WORD) {
        term->left_from = start;
        term->left_to = end - 2;
        term->right_from = end - 1;
        return CONDITION_THING_HAS;
    }
    if (end - start >= 3 && token_is(line, &tokens[end - 2], "is") &&
        token_is(line, &tokens[end - 1], "empty")) {
        term->left_from = start;
        term->left_to = end - 2;
        term->right_from = end;
        return CONDITION_THING_EMPTY;
    }
    for (size_t i = start; i < end; i++) {
        if (token_is(line, &tokens[i], "has") || token_is(line, &tokens[i], "empty") ||
            token_is(line, &tokens[i], "remains") || token_is(line, &tokens[i], "failed")) {
            return CONDITION_LATER;
        }
    }
    return CONDITION_NO_COMPARISON;
}

CompareCheck check_comparison(SlotType left, SlotType right, Keyword comparison)
{
    bool left_number = left == TYPE_NUMBER || left == TYPE_INTEGER || left == TYPE_DECIMAL;
    bool right_number = right == TYPE_NUMBER || right == TYPE_INTEGER || right == TYPE_DECIMAL;
    if ((left_number && right_number) || (left == TYPE_TEXT && right == TYPE_TEXT)) {
        return COMPARE_OK;
    }
    if (left == TYPE_BOOLEAN && right == TYPE_BOOLEAN) {
        return comparison == KW_EQUALS || comparison == KW_DOES_NOT_EQUAL
                   ? COMPARE_OK
                   : COMPARE_BOOLEAN_ORDER;
    }
    return COMPARE_TYPES;
}
