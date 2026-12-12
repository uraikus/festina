#include "lexer.h"

#include <stdlib.h>

static bool is_space(char c)
{
    return c == ' ' || c == '\t';
}

static bool is_digit(char c)
{
    return c >= '0' && c <= '9';
}

static bool is_name_start(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

static bool is_name_char(char c)
{
    return is_name_start(c) || is_digit(c);
}

static char lower(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

void token_list_init(TokenList *list)
{
    list->items = NULL;
    list->count = 0;
    list->capacity = 0;
}

void token_list_free(TokenList *list)
{
    free(list->items);
    token_list_init(list);
}

static bool push(TokenList *list, TokenKind kind, size_t start, size_t length)
{
    if (list->count == list->capacity) {
        size_t capacity = list->capacity ? list->capacity * 2 : 16;
        Token *items = realloc(list->items, capacity * sizeof *items);
        if (items == NULL) {
            return false;
        }
        list->items = items;
        list->capacity = capacity;
    }
    list->items[list->count++] = (Token){kind, start, length};
    return true;
}

/* -?digits(.digits)? and nothing else. */
static bool is_number(const char *text, size_t length)
{
    size_t i = 0;
    if (i < length && text[i] == '-') {
        i++;
    }
    size_t digits = i;
    while (i < length && is_digit(text[i])) {
        i++;
    }
    if (i == digits) {
        return false;
    }
    if (i < length && text[i] == '.') {
        i++;
        size_t fraction = i;
        while (i < length && is_digit(text[i])) {
            i++;
        }
        if (i == fraction) {
            return false;
        }
    }
    return i == length;
}

LexResult lex_line(const char *line, size_t length, TokenList *out)
{
    out->count = 0;
    size_t i = 0;
    while (i < length) {
        if (is_space(line[i])) {
            i++;
            continue;
        }
        size_t start = i;

        if (line[i] == '\'' && (i == 0 || is_space(line[i - 1]))) {
            /* A quote opens only at the start of a word (specification.md 3.4).
             * It closes at a quote that isn't doubled. */
            i++;
            for (;;) {
                if (i >= length) {
                    return LEX_UNCLOSED_QUOTE;
                }
                if (line[i] == '\'') {
                    if (i + 1 < length && line[i + 1] == '\'') {
                        i += 2;
                        continue;
                    }
                    i++;
                    break;
                }
                i++;
            }
            if (!push(out, TOKEN_QUOTED, start, i - start)) {
                return LEX_OUT_OF_MEMORY;
            }
            continue;
        }

        if (line[i] == '$' && i + 1 < length && is_name_start(line[i + 1])) {
            i++;
            while (i < length && is_name_char(line[i])) {
                i++;
            }
            if (!push(out, TOKEN_NAME, start, i - start)) {
                return LEX_OUT_OF_MEMORY;
            }
            continue;
        }

        /* A word runs to a space or a tab; an apostrophe inside it is part of it. */
        while (i < length && !is_space(line[i])) {
            i++;
        }
        TokenKind kind = is_number(line + start, i - start) ? TOKEN_NUMBER : TOKEN_WORD;
        if (!push(out, kind, start, i - start)) {
            return LEX_OUT_OF_MEMORY;
        }
    }
    return LEX_OK;
}

bool token_is(const char *line, const Token *token, const char *word)
{
    if (token->kind != TOKEN_WORD) {
        return false;
    }
    size_t i = 0;
    for (; word[i] != '\0'; i++) {
        if (i >= token->length || lower(line[token->start + i]) != word[i]) {
            return false;
        }
    }
    return i == token->length;
}
