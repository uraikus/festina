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

#endif
