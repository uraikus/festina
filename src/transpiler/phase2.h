/* Phase 2: turns .festl into FNB (specification.md 5.1, 5.3 and 5.6). */
#ifndef FESTINA_PHASE2_H
#define FESTINA_PHASE2_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "diag.h"
#include "variables.h"

/* Checks .festl text and writes its FNB form into a new buffer the caller
 * frees. Returns false, with `*fnb` NULL, when there are errors.
 *
 * `line_map`, when not NULL, holds for each .festl line (from index 0) the
 * line of the source it came from, so errors name that line of `file`. */
bool transpile_phase2(const char *file, const char *festl, size_t length,
                      const size_t *line_map, size_t line_count, uint8_t **fnb,
                      size_t *fnb_length, Diagnostics *out);

/* The same, and also gives each instruction's source line (through
 * `line_map` when there is one), in a new array the caller frees. */
bool transpile_phase2_located(const char *file, const char *festl, size_t length,
                              const size_t *line_map, size_t line_count, uint8_t **fnb,
                              size_t *fnb_length, size_t **instruction_lines,
                              Diagnostics *out);

/* Checks .festl that phase 1 wrote for the rules only whole instructions
 * show: which context may wait for which block, how locks pair up, and
 * which shared slots need one (3.15). Errors name slots as `names` does. */
bool transpile_phase2_check(const char *file, const char *festl, size_t length,
                            const size_t *line_map, size_t line_count,
                            const VariableRegistry *names, Diagnostics *out);

#endif
