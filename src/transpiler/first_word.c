#include "first_word.h"

#include <stdarg.h>
#include <stdio.h>

#include "lexer.h"
#include "registry.h"

typedef struct {
    const char *file;
    size_t line_number;
    const char *line;
    const Token *tokens;
    size_t count;
    Diagnostics *out;
} Line;

static void error(Line *l, const char *format, ...)
#if defined(__GNUC__)
    __attribute__((format(printf, 2, 3)))
#endif
    ;

static void error(Line *l, const char *format, ...)
{
    char message[512];
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(message, sizeof message, format, arguments);
    va_end(arguments);
    diagnostics_add(l->out, l->file, l->line_number, "%s", message);
}

/* The words of a phrase as error messages quote them: the registry's
 * spelling for a known phrase, otherwise the token as written. */
static void quoted_words(const Line *l, size_t at, char *buffer, size_t size)
{
    KeywordMatch match;
    if (registry_match(l->line, l->tokens, l->count, at, &match)) {
        snprintf(buffer, size, "%s", keyword_text(match.keyword));
    } else {
        const Token *token = &l->tokens[at];
        snprintf(buffer, size, "%.*s", (int)token->length, l->line + token->start);
    }
}

/* The first bare `word` at or after `from`, or l->count when there is none.
 * Text in a condition is quoted, so a bare word ends it (specification.md 4). */
static size_t find_word(const Line *l, size_t from, const char *word)
{
    for (size_t i = from; i < l->count; i++) {
        if (token_is(l->line, &l->tokens[i], word)) {
            return i;
        }
    }
    return l->count;
}

static void check_statement(Line *l, size_t at, const KeywordMatch *match);

/* What may follow then, do, else, attempt and without blocking: start, or a
 * dual opcode, which is `if` only after else. */
static void check_follower(Line *l, size_t at, const char *after, bool allow_if)
{
    if (at >= l->count) {
        error(l, "nothing follows \"%s\".", after);
        return;
    }
    if (token_is(l->line, &l->tokens[at], "start")) {
        return;
    }
    KeywordMatch match;
    if (!registry_match(l->line, l->tokens, l->count, at, &match) ||
        match.category != OPCAT_DUAL) {
        char words[128];
        quoted_words(l, at, words, sizeof words);
        error(l, "\"%s\" can't follow \"%s\".", words, after);
        return;
    }
    if (match.keyword == KW_IF && !allow_if) {
        error(l, "\"if\" can't follow \"%s\". Put it inside a start block.", after);
        return;
    }
    check_statement(l, at, &match);
}

/* Applies the rules for the statement whose opcode starts at tokens[at]. */
static void check_statement(Line *l, size_t at, const KeywordMatch *match)
{
    size_t next = at + match->word_count;
    size_t found;
    switch (match->keyword) {
    case KW_IF:
        found = find_word(l, next, "then");
        if (found == l->count) {
            error(l, "\"if\" needs \"then\".");
        } else {
            check_follower(l, found + 1, "then", false);
        }
        break;
    case KW_WHILE:
    case KW_FOR_EACH:
        found = find_word(l, next, "do");
        if (found == l->count) {
            error(l, "\"%s\" needs \"do\".", keyword_text(match->keyword));
        } else {
            check_follower(l, found + 1, "do", false);
        }
        break;
    case KW_ELSE:
        check_follower(l, next, "else", true);
        break;
    case KW_ATTEMPT:
    case KW_WITHOUT_BLOCKING:
        check_follower(l, next, keyword_text(match->keyword), false);
        break;
    default:
        break;
    }
}

/* A line that is exactly "end quote", in any case, with any spaces. */
static bool is_end_quote(const char *line, size_t length, TokenList *scratch)
{
    if (lex_line(line, length, scratch) != LEX_OK || scratch->count != 2) {
        return false;
    }
    return token_is(line, &scratch->items[0], "end") &&
           token_is(line, &scratch->items[1], "quote");
}

/* `block quote` opens a block only as a whole value at the end of its line:
 * after `set … to`, `print` or `respond with` (specification.md 3.4). */
static bool opens_block_quote(const Line *l)
{
    if (l->count < 3) {
        return false;
    }
    const Token *t = l->tokens;
    size_t n = l->count;
    return token_is(l->line, &t[n - 2], "block") && token_is(l->line, &t[n - 1], "quote") &&
           (token_is(l->line, &t[n - 3], "to") || token_is(l->line, &t[n - 3], "print") ||
            token_is(l->line, &t[n - 3], "with"));
}

/* Checks one line that has tokens. Returns true when it opens a block quote. */
static bool check_line(Line *l, SourceForm form)
{
    const Token *first = &l->tokens[0];
    KeywordMatch match;
    bool matched = registry_match(l->line, l->tokens, l->count, 0, &match);

    if (matched && match.keyword == KW_COMMENT) {
        if (form == SOURCE_FESTL) {
            error(l, ".festl can't have comments.");
        }
        return false;
    }

    if (first->kind != TOKEN_WORD || (matched && match.category == OPCAT_INNER)) {
        error(l, "\"%.*s\" can't start a line.", (int)first->length, l->line + first->start);
    } else if (!matched) {
        const char *hint = registry_suggest(l->line + first->start, first->length);
        if (hint != NULL) {
            error(l, "\"%.*s\" isn't a statement. Did you mean \"%s\"?", (int)first->length,
                  l->line + first->start, hint);
        } else {
            error(l, "\"%.*s\" isn't a statement.", (int)first->length,
                  l->line + first->start);
        }
    } else if (match.keyword == KW_END_QUOTE) {
        error(l, "\"end quote\" has no block quote to close.");
        return false;
    } else {
        check_statement(l, 0, &match);
    }

    /* Even after an error, a line ending in a block quote opens one, so its
     * text isn't reported line by line as statements. */
    return opens_block_quote(l);
}

size_t check_lines(const char *file, const char *source, size_t length, SourceForm form,
                   Diagnostics *out)
{
    size_t before = out->count;
    TokenList tokens;
    token_list_init(&tokens);

    bool in_block_quote = false;
    size_t block_quote_line = 0;
    size_t line_number = 0;
    size_t position = 0;

    while (position < length && !diagnostics_full(out)) {
        size_t end = position;
        while (end < length && source[end] != '\n') {
            end++;
        }
        const char *text = source + position;
        size_t text_length = end - position;
        if (text_length > 0 && text[text_length - 1] == '\r') {
            text_length--;
        }
        position = end < length ? end + 1 : end;
        line_number++;

        if (in_block_quote) {
            if (is_end_quote(text, text_length, &tokens)) {
                in_block_quote = false;
            }
            continue;
        }

        Line line = {file, line_number, text, NULL, 0, out};
        LexResult result = lex_line(text, text_length, &tokens);
        if (result == LEX_OUT_OF_MEMORY) {
            out->out_of_memory = true;
            break;
        }
        if (result == LEX_UNCLOSED_QUOTE) {
            error(&line, "a quote isn't closed.");
            continue;
        }
        if (tokens.count == 0) {
            if (form == SOURCE_FESTL) {
                error(&line, ".festl can't have blank lines.");
            }
            continue;
        }

        line.tokens = tokens.items;
        line.count = tokens.count;
        if (check_line(&line, form)) {
            in_block_quote = true;
            block_quote_line = line_number;
        }
    }

    if (in_block_quote) {
        Line line = {file, block_quote_line, NULL, NULL, 0, out};
        error(&line, "\"block quote\" has no \"end quote\".");
    }

    token_list_free(&tokens);
    return out->count - before;
}
