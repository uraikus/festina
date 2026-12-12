/* Walking a source file line by line, with the block quote rules every
 * pass shares (specification.md 3.4). */
#ifndef FESTINA_LINES_H
#define FESTINA_LINES_H

#include <stdbool.h>
#include <stddef.h>

#include "lexer.h"

typedef struct {
    const char *source;
    size_t length;
    size_t position;
    size_t number; /* the line last returned, counting from 1 */
} LineReader;

void line_reader_init(LineReader *reader, const char *source, size_t length);

/* Gives the next line without its line break (\n or \r\n). */
bool next_line(LineReader *reader, const char **text, size_t *length);

/* A line that is exactly "end quote", in any case, with any spaces. */
bool line_is_end_quote(const char *line, size_t length, TokenList *scratch);

/* True when the line ends in a `block quote` that opens a block: a whole
 * value after `set … to`, `print` or `respond with`. */
bool tokens_open_block_quote(const char *line, const Token *tokens, size_t count);

#endif
