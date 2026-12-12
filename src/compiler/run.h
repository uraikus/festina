/* Running a program in memory with LLVM's ORC LLJIT (specification.md 6.5
 * and 7), and the checks behind `festina doctor`. */
#ifndef FESTINA_RUN_H
#define FESTINA_RUN_H

#include <stdbool.h>
#include <stddef.h>

#include "fnb.h"

/* Compiles a verified program, optimizes it at O2 and runs it. `file`
 * names the program in failure messages, by line when `lines` gives each
 * instruction's source line and by instruction otherwise. Returns false,
 * with a message the caller frees in `*error`, when it could not run. */
bool run_program(const FnbProgram *program, const size_t *lines, const char *file,
                 char **error);

/* Runs every check of `festina doctor`, printing one line each. Returns
 * true when this machine can run Festina programs. */
bool run_doctor(void);

#endif
