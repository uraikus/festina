/* The festina command line (specification.md 7). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <stdint.h>

#include "fnb.h"
#include "phase1.h"
#include "phase2.h"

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

/* The path with its ending replaced, in a new string. */
static char *with_ending(const char *path, const char *ending)
{
    const char *dot = strrchr(path, '.');
    size_t stem = dot != NULL ? (size_t)(dot - path) : strlen(path);
    char *result = malloc(stem + strlen(ending) + 1);
    if (result != NULL) {
        memcpy(result, path, stem);
        strcpy(result + stem, ending);
    }
    return result;
}

static int write_file(const char *path, const void *data, size_t length)
{
    FILE *file = path != NULL ? fopen(path, "wb") : NULL;
    int written = 0;
    if (file != NULL) {
        written = length == 0 || (data != NULL && fwrite(data, 1, length, file) == length);
        written = fclose(file) == 0 && written;
    }
    if (!written) {
        fprintf(stderr, "festina: can't write %s.\n", path != NULL ? path : "the output");
    }
    return written;
}

/* Transpiles `path` and writes the .festl or .fnb file beside it. */
static int transpile(const char *path, int to_fnb)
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
    size_t *line_map = NULL;
    size_t line_count = 0;
    uint8_t *fnb = NULL;
    size_t fnb_length = 0;
    int ok = 1;

    if (ends_with(path, ".fest")) {
        ok = transpile_phase1_mapped(path, source, length, &festl, &festl_length, &line_map,
                                     &line_count, &diagnostics);
    }
    if (ok && to_fnb) {
        const char *text = festl != NULL ? festl : source;
        size_t text_length = festl != NULL ? festl_length : length;
        ok = transpile_phase2(path, text, text_length, line_map, line_count, &fnb, &fnb_length,
                              &diagnostics);
    }
    if (ok && to_fnb) {
        /* What phase 2 writes must pass the loader's own checks. */
        FnbProgram program;
        ok = fnb_load(path, fnb, fnb_length, &program, &diagnostics);
    }
    if (ok) {
        char *output = with_ending(path, to_fnb ? ".fnb" : ".festl");
        ok = to_fnb ? write_file(output, fnb, fnb_length)
                    : write_file(output, festl, festl_length);
        free(output);
    }

    for (size_t i = 0; i < diagnostics.count; i++) {
        fprintf(stderr, "%s\n", diagnostics.items[i]);
    }
    if (diagnostics.out_of_memory) {
        fprintf(stderr, "festina: out of memory.\n");
    }
    diagnostics_free(&diagnostics);
    free(festl);
    free(line_map);
    free(fnb);
    free(source);
    return ok ? 0 : 1;
}

int main(int argc, char **argv)
{
    if (argc == 3 && strcmp(argv[2], "--to-festl") == 0 && ends_with(argv[1], ".fest")) {
        return transpile(argv[1], 0);
    }
    if (argc == 4 && strcmp(argv[2], "--save-fnb") == 0 && strcmp(argv[3], "--no-run") == 0 &&
        (ends_with(argv[1], ".fest") || ends_with(argv[1], ".festl"))) {
        return transpile(argv[1], 1);
    }
    fprintf(stderr, "usage: festina <program>.fest --to-festl\n"
                    "       festina <program>.fest --save-fnb --no-run\n"
                    "       festina <program>.festl --save-fnb --no-run\n");
    return 2;
}
