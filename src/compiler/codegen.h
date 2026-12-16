/* The Festina compiler: turns verified FNB instructions into LLVM IR
 * (specification.md 6). */
#ifndef FESTINA_CODEGEN_H
#define FESTINA_CODEGEN_H

#include <stddef.h>

#include <llvm-c/Core.h>

#include "fnb.h"

/* The function every compiled program defines: void festina_main(void). */
#define FESTINA_MAIN "festina_main"

/* Builds a module holding the program. `lines`, when not NULL, gives each
 * instruction's source line for failure messages; otherwise failures name
 * the instruction. Returns NULL when out of memory. */
LLVMModuleRef compile_program(LLVMContextRef context, const FnbProgram *program,
                              const size_t *lines);

#endif
