#include "first_word.h"

#include <stdarg.h>
#include <stdio.h>

#include "blocks.h"
#include "lexer.h"
#include "lines.h"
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

size_t statement_start(const char *line, const Token *tokens, size_t count,
                       KeywordMatch *match)
{
    Line l = {NULL, 0, line, tokens, count, NULL};
    size_t at = 0;
    while (at < count && registry_match(line, tokens, count, at, match)) {
        const char *connector = NULL;
        switch (match->keyword) {
        case KW_IF:
            connector = "then";
            break;
        case KW_WHILE:
        case KW_FOR_EACH:
            connector = "do";
            break;
        case KW_ELSE:
        case KW_ATTEMPT:
        case KW_WITHOUT_BLOCKING:
            break;
        default:
            return at;
        }
        at += match->word_count;
        if (connector != NULL) {
            at = find_word(&l, at, connector);
            if (at < count) {
                at++;
            }
        }
    }
    return count;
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
    return tokens_open_block_quote(l->line, l->tokens, l->count);
}

size_t check_lines(const char *file, const char *source, size_t length, SourceForm form,
                   Diagnostics *out)
{
    size_t before = out->count;
    TokenList tokens;
    token_list_init(&tokens);

    bool in_block_quote = false;
    size_t block_quote_line = 0;
    BlockTracker blocks;
    blocks_init(&blocks, file, out);
    LineReader reader;
    line_reader_init(&reader, source, length);
    const char *text;
    size_t text_length;

    while (!diagnostics_full(out) && next_line(&reader, &text, &text_length)) {
        size_t line_number = reader.number;

        if (in_block_quote) {
            if (line_is_end_quote(text, text_length, &tokens)) {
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
        if (!token_is(text, &tokens.items[0], "comment")) {
            blocks_line(&blocks, line_number, text, tokens.items, tokens.count);
        }
    }

    blocks_finish(&blocks);
    if (blocks.out_of_memory) {
        out->out_of_memory = true;
    }
    blocks_free(&blocks);
    if (in_block_quote) {
        Line line = {file, block_quote_line, NULL, NULL, 0, out};
        error(&line, "\"block quote\" has no \"end quote\".");
    }

    token_list_free(&tokens);
    return out->count - before;
}
