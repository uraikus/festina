/* Reverse transpilation: FNB back to literal .festl (specification.md 8). */
#ifndef FESTINA_REVERSE_H
#define FESTINA_REVERSE_H

#include <stdbool.h>
#include <stddef.h>

#include "diag.h"
#include "fnb.h"

/* Writes the .festl of a program the loader has verified, into a new
 * buffer the caller frees. `file` names the .fnb in error messages.
 * Returns false after reporting text that .festl can't spell. */
bool reverse_transpile(const char *file, const FnbProgram *program, char **festl,
                       size_t *length, Diagnostics *out);

/* Writes a decimal in full, never in scientific form, with a decimal point
 * and the fewest digits that read back as the same number. `buffer` holds
 * at least REVERSE_DECIMAL_SIZE bytes. */
#define REVERSE_DECIMAL_SIZE 512
void reverse_format_decimal(double value, char *buffer);

#endif
