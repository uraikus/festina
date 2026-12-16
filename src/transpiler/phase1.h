/* Phase 1: turns .fest into .festl, the literal form with numbered slots,
 * written types and spelled-out reads (specification.md 3 and 5.1). */
#ifndef FESTINA_PHASE1_H
#define FESTINA_PHASE1_H

#include <stdbool.h>
#include <stddef.h>

#include "diag.h"

/* Checks `source` and writes its .festl form into a new string the caller
 * frees. Returns false, with `*festl` NULL, when there are errors. */
bool transpile_phase1(const char *file, const char *source, size_t length, char **festl,
                      size_t *festl_length, Diagnostics *out);

/* The same, and also gives, for each line of the .festl text (from index
 * 0), the source line it came from, in a new array the caller frees. */
bool transpile_phase1_mapped(const char *file, const char *source, size_t length,
                             char **festl, size_t *festl_length, size_t **line_map,
                             size_t *line_count, Diagnostics *out);

#endif
