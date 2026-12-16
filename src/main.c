/* The festina command line (specification.md 7). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <stdint.h>

#include "fnb.h"
#include "phase1.h"
#include "phase2.h"
#include "reverse.h"
#include "festrt.h"
#include "run.h"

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

enum { MODE_TO_FESTL, MODE_SAVE_FNB, MODE_RUN, MODE_SAVE_AND_RUN, MODE_COMPILE };

/* Builds a native executable beside `path`, under its name without the
 * ending. Failures in it name `path`'s file, without its folders. */
static int compile_native(const FnbProgram *program, const size_t *lines, const char *path)
{
    const char *name = strrchr(path, '/');
    name = name != NULL ? name + 1 : path;
    char *output = with_ending(path, "");
    char *error = NULL;
    int ok = output != NULL && compile_executable(program, lines, name, output, &error);
    if (!ok) {
        fprintf(stderr, "festina: %s\n", error ? error : "out of memory.");
    }
    free(error);
    free(output);
    return ok;
}

/* Loads an .fnb file, then runs it, where failures name the instruction,
 * writes the .festl it stands for beside it, or compiles it. */
static int use_fnb(const char *path, int mode)
{
    bool to_festl = mode == MODE_TO_FESTL;
    size_t length = 0;
    char *bytes = read_file(path, &length);
    if (bytes == NULL) {
        fprintf(stderr, "festina: can't read %s.\n", path);
        return 1;
    }
    Diagnostics diagnostics;
    diagnostics_init(&diagnostics);
    FnbProgram program;
    int ok = fnb_load(path, (const uint8_t *)bytes, length, &program, &diagnostics);
    if (ok && to_festl) {
        char *festl = NULL;
        size_t festl_length = 0;
        ok = reverse_transpile(path, &program, &festl, &festl_length, &diagnostics);
        if (ok) {
            char *output = with_ending(path, ".festl");
            ok = write_file(output, festl, festl_length);
            free(output);
        }
        free(festl);
    }
    for (size_t i = 0; i < diagnostics.count; i++) {
        fprintf(stderr, "%s\n", diagnostics.items[i]);
    }
    if (diagnostics.out_of_memory) {
        fprintf(stderr, "festina: out of memory.\n");
    }
    diagnostics_free(&diagnostics);
    if (ok && mode == MODE_COMPILE) {
        ok = compile_native(&program, NULL, path);
    } else if (ok && !to_festl) {
        char *error = NULL;
        ok = run_program(&program, NULL, path, &error);
        if (!ok) {
            fprintf(stderr, "festina: can't run %s: %s.\n", path, error ? error : "unknown");
        }
        free(error);
    }
    free(bytes);
    return ok ? 0 : 1;
}

/* Transpiles `path`, then writes the .festl or .fnb file beside it, runs
 * the program, or both, as `mode` asks. */
static int transpile(const char *path, int mode)
{
    int to_fnb = mode != MODE_TO_FESTL;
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
    size_t *instruction_lines = NULL;
    FnbProgram program;
    int ok = 1;

    if (ends_with(path, ".fest")) {
        ok = transpile_phase1_mapped(path, source, length, &festl, &festl_length, &line_map,
                                     &line_count, &diagnostics);
    }
    if (ok && to_fnb) {
        const char *text = festl != NULL ? festl : source;
        size_t text_length = festl != NULL ? festl_length : length;
        ok = transpile_phase2_located(path, text, text_length, line_map, line_count, &fnb,
                                      &fnb_length, &instruction_lines, &diagnostics);
    }
    if (ok && to_fnb) {
        /* What phase 2 writes must pass the loader's own checks. */
        ok = fnb_load(path, fnb, fnb_length, &program, &diagnostics);
    }
    if (ok && mode != MODE_RUN && mode != MODE_COMPILE) {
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

    if (ok && (mode == MODE_RUN || mode == MODE_SAVE_AND_RUN)) {
        char *error = NULL;
        ok = run_program(&program, instruction_lines, path, &error);
        if (!ok) {
            fprintf(stderr, "festina: can't run %s: %s.\n", path, error ? error : "unknown");
        }
        free(error);
    }
    if (ok && mode == MODE_COMPILE) {
        ok = compile_native(&program, instruction_lines, path);
    }
    free(instruction_lines);
    free(festl);
    free(line_map);
    free(fnb);
    free(source);
    return ok ? 0 : 1;
}

int main(int argc, char **argv)
{
    run_set_program(argc > 0 ? argv[0] : NULL);
    /* A flag for the program that runs, wherever it stands: libfestrt
     * keeps the arguments, and the rest are read as if it were not there. */
    festrt_set_arguments(argc, argv);
    static char *kept[8];
    if (argc <= 8) {
        int count = 0;
        for (int i = 0; i < argc; i++) {
            if (i == 0 || strcmp(argv[i], "--allow-unencrypted-postgres") != 0) {
                kept[count++] = argv[i];
            }
        }
        argv = kept; /* libfestrt still has the list as it was given */
        argc = count;
    }
    int source = argc >= 2 && (ends_with(argv[1], ".fest") || ends_with(argv[1], ".festl"));
    if (argc == 2 && strcmp(argv[1], "doctor") == 0) {
        return run_doctor() ? 0 : 1;
    }
    if (argc == 2 && source) {
        return transpile(argv[1], MODE_RUN);
    }
    if (argc == 2 && ends_with(argv[1], ".fnb")) {
        return use_fnb(argv[1], MODE_RUN);
    }
    if (argc == 3 && strcmp(argv[2], "--to-festl") == 0 && ends_with(argv[1], ".fnb")) {
        return use_fnb(argv[1], MODE_TO_FESTL);
    }
    if (argc == 3 && strcmp(argv[2], "--to-festl") == 0 && ends_with(argv[1], ".fest")) {
        return transpile(argv[1], MODE_TO_FESTL);
    }
    if (argc == 3 && strcmp(argv[2], "--compile") == 0 && source) {
        return transpile(argv[1], MODE_COMPILE);
    }
    if (argc == 3 && strcmp(argv[2], "--compile") == 0 && ends_with(argv[1], ".fnb")) {
        return use_fnb(argv[1], MODE_COMPILE);
    }
    if (argc == 3 && strcmp(argv[2], "--save-fnb") == 0 && source) {
        return transpile(argv[1], MODE_SAVE_AND_RUN);
    }
    if (argc == 4 && strcmp(argv[2], "--save-fnb") == 0 && strcmp(argv[3], "--no-run") == 0 &&
        source) {
        return transpile(argv[1], MODE_SAVE_FNB);
    }
    fprintf(stderr, "usage: festina <program>.fest | .festl | .fnb    run a program\n"
                    "       festina <program>.fest | .fnb --to-festl\n"
                    "       festina <program>.fest | .festl --save-fnb [--no-run]\n"
                    "       festina <program>.fest | .festl | .fnb --compile\n"
                    "       festina doctor                           check this machine\n"
                    "With --allow-unencrypted-postgres, a program may reach a PostgreSQL\n"
                    "server on another machine without encryption.\n");
    return 2;
}
