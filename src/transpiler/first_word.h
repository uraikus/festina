/* The first-word rule and the quote rules, applied to a whole file
 * (specification.md 3.4 and 4). */
#ifndef FESTINA_FIRST_WORD_H
#define FESTINA_FIRST_WORD_H

#include <stddef.h>

#include "diag.h"
#include "lexer.h"
#include "registry.h"

typedef enum {
    SOURCE_FEST, /* written by people: blank lines and comments allowed */
    SOURCE_FESTL /* literal source: neither allowed */
} SourceForm;

/* Checks every line of `source` and adds an error for each broken rule.
 * Returns how many errors were added. */
size_t check_lines(const char *file, const char *source, size_t length, SourceForm form,
                   Diagnostics *out);

/* Finds the statement a line runs: the opcode after any `if … then`,
 * `while … do`, `for each … do`, `else`, `attempt` or `without blocking`.
 * Returns its token index and fills `match`, or returns `count` when the
 * line has none. */
size_t statement_start(const char *line, const Token *tokens, size_t count,
                       KeywordMatch *match);

#endif
