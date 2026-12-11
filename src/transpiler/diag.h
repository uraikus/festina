/* Error collection in the "file, line N: message" form (specification.md 5.7). */
#ifndef FESTINA_DIAG_H
#define FESTINA_DIAG_H

#include <stdbool.h>
#include <stddef.h>

/* The transpiler reports up to this many errors, then stops. */
#define DIAG_LIMIT 20

typedef struct {
    char *items[DIAG_LIMIT];
    size_t count;
    bool out_of_memory;
} Diagnostics;

void diagnostics_init(Diagnostics *diagnostics);
void diagnostics_free(Diagnostics *diagnostics);
bool diagnostics_full(const Diagnostics *diagnostics);

/* Adds "file, line N: <formatted message>"; does nothing once full. */
void diagnostics_add(Diagnostics *diagnostics, const char *file, size_t line,
                     const char *format, ...)
#if defined(__GNUC__)
    __attribute__((format(printf, 4, 5)))
#endif
    ;

/* Adds the formatted message as it stands; does nothing once full. */
void diagnostics_add_plain(Diagnostics *diagnostics, const char *format, ...)
#if defined(__GNUC__)
    __attribute__((format(printf, 2, 3)))
#endif
    ;

#endif
