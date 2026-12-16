/* The same program as text.fest, as a C programmer would write it: a
 * buffer that doubles when it fills. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(void)
{
    size_t length = 0, capacity = 64;
    char *text = malloc(capacity);
    if (text == NULL) {
        return 1;
    }
    for (long long i = 0; i < 2000000; i++) {
        char piece[32];
        int size = snprintf(piece, sizeof piece, "%lld,", i);
        if (length + (size_t)size > capacity) {
            capacity *= 2;
            char *bigger = realloc(text, capacity);
            if (bigger == NULL) {
                return 1;
            }
            text = bigger;
        }
        memcpy(text + length, piece, (size_t)size);
        length += (size_t)size;
    }
    fwrite(text, 1, length, stdout);
    putchar('\n');
    free(text);
    return 0;
}
