#include "lines.h"

void line_reader_init(LineReader *reader, const char *source, size_t length)
{
    reader->source = source;
    reader->length = length;
    reader->position = 0;
    reader->number = 0;
}

bool next_line(LineReader *reader, const char **text, size_t *length)
{
    if (reader->position >= reader->length) {
        return false;
    }
    size_t end = reader->position;
    while (end < reader->length && reader->source[end] != '\n') {
        end++;
    }
    *text = reader->source + reader->position;
    *length = end - reader->position;
    if (*length > 0 && (*text)[*length - 1] == '\r') {
        (*length)--;
    }
    reader->position = end < reader->length ? end + 1 : end;
    reader->number++;
    return true;
}

bool line_is_end_quote(const char *line, size_t length, TokenList *scratch)
{
    if (lex_line(line, length, scratch) != LEX_OK || scratch->count != 2) {
        return false;
    }
    return token_is(line, &scratch->items[0], "end") &&
           token_is(line, &scratch->items[1], "quote");
}

bool tokens_open_block_quote(const char *line, const Token *t, size_t n)
{
    if (n < 3) {
        return false;
    }
    return token_is(line, &t[n - 2], "block") && token_is(line, &t[n - 1], "quote") &&
           (token_is(line, &t[n - 3], "to") || token_is(line, &t[n - 3], "print") ||
            token_is(line, &t[n - 3], "with"));
}
