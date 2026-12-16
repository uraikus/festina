#include "diag.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

void diagnostics_init(Diagnostics *diagnostics)
{
    diagnostics->count = 0;
    diagnostics->out_of_memory = false;
}

void diagnostics_free(Diagnostics *diagnostics)
{
    for (size_t i = 0; i < diagnostics->count; i++) {
        free(diagnostics->items[i]);
    }
    diagnostics_init(diagnostics);
}

bool diagnostics_full(const Diagnostics *diagnostics)
{
    return diagnostics->count >= DIAG_LIMIT;
}

void diagnostics_add(Diagnostics *diagnostics, const char *file, size_t line,
                     const char *format, ...)
{
    if (diagnostics_full(diagnostics)) {
        return;
    }

    va_list arguments;
    va_start(arguments, format);
    int message_length = vsnprintf(NULL, 0, format, arguments);
    va_end(arguments);

    int prefix_length = snprintf(NULL, 0, "%s, line %zu: ", file, line);
    if (message_length < 0 || prefix_length < 0) {
        diagnostics->out_of_memory = true;
        return;
    }

    size_t size = (size_t)prefix_length + (size_t)message_length + 1;
    char *text = malloc(size);
    if (text == NULL) {
        diagnostics->out_of_memory = true;
        return;
    }
    snprintf(text, size, "%s, line %zu: ", file, line);
    va_start(arguments, format);
    vsnprintf(text + prefix_length, size - (size_t)prefix_length, format, arguments);
    va_end(arguments);

    diagnostics->items[diagnostics->count++] = text;
}

void diagnostics_add_plain(Diagnostics *diagnostics, const char *format, ...)
{
    if (diagnostics_full(diagnostics)) {
        return;
    }
    va_list arguments;
    va_start(arguments, format);
    int length = vsnprintf(NULL, 0, format, arguments);
    va_end(arguments);
    char *text = length >= 0 ? malloc((size_t)length + 1) : NULL;
    if (text == NULL) {
        diagnostics->out_of_memory = true;
        return;
    }
    va_start(arguments, format);
    vsnprintf(text, (size_t)length + 1, format, arguments);
    va_end(arguments);
    diagnostics->items[diagnostics->count++] = text;
}
