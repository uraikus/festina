/* The festina command line (specification.md 7). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "phase1.h"

static char *read_file(const char *path, size_t *length)
{
    FILE *file = fopen(path, "rb");
    if (file == NULL) {
        return NULL;
    }
    size_t capacity = 4096;
    size_t used = 0;
    char *data = malloc(capacity);
    while (data != NULL) {
        used += fread(data + used, 1, capacity - used, file);
        if (used < capacity) {
            break;
        }
        capacity *= 2;
        char *bigger = realloc(data, capacity);
        if (bigger == NULL) {
            free(data);
            data = NULL;
        } else {
            data = bigger;
        }
    }
    if (data != NULL && ferror(file)) {
        free(data);
        data = NULL;
    }
    fclose(file);
    *length = used;
    return data;
}

static int ends_with(const char *text, const char *ending)
{
    size_t length = strlen(text);
    size_t ending_length = strlen(ending);
    return length >= ending_length && strcmp(text + length - ending_length, ending) == 0;
}

/* festina program.fest --to-festl: runs phase 1 and writes program.festl. */
static int to_festl(const char *path)
{
    size_t length = 0;
    char *source = read_file(path, &length);
    if (source == NULL) {
        fprintf(stderr, "festina: can't read %s.\n", path);
        return 1;
    }

    Diagnostics diagnostics;
    diagnostics_init(&diagnostics);
    char *festl = NULL;
    size_t festl_length = 0;
    int status = 1;
    if (transpile_phase1(path, source, length, &festl, &festl_length, &diagnostics)) {
        size_t path_length = strlen(path);
        char *output = malloc(path_length + 2);
        if (output != NULL) {
            memcpy(output, path, path_length);
            memcpy(output + path_length, "l", 2);
            FILE *file = fopen(output, "wb");
            int written = 0;
            if (file != NULL) {
                written = fwrite(festl, 1, festl_length, file) == festl_length;
                written = fclose(file) == 0 && written;
            }
            if (written) {
                status = 0;
            } else {
                fprintf(stderr, "festina: can't write %s.\n", output);
            }
            free(output);
        }
    }
    for (size_t i = 0; i < diagnostics.count; i++) {
        fprintf(stderr, "%s\n", diagnostics.items[i]);
    }
    if (diagnostics.out_of_memory) {
        fprintf(stderr, "festina: out of memory.\n");
    }
    diagnostics_free(&diagnostics);
    free(festl);
    free(source);
    return status;
}

int main(int argc, char **argv)
{
    if (argc == 3 && strcmp(argv[2], "--to-festl") == 0 && ends_with(argv[1], ".fest")) {
        return to_festl(argv[1]);
    }
    fprintf(stderr, "usage: festina <program>.fest --to-festl\n");
    return 2;
}
