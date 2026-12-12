#include "run.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <llvm-c/Analysis.h>
#include <llvm-c/Core.h>
#include <llvm-c/Error.h>
#include <llvm-c/LLJIT.h>
#include <llvm-c/Orc.h>
#include <llvm-c/Target.h>
#include <llvm-c/TargetMachine.h>
#include <llvm-c/Transforms/PassBuilder.h>

#include "codegen.h"
#include "festrt.h"

/* The libfestrt functions compiled code may call. In JIT mode libfestrt is
 * part of festina itself, so each is handed to the JIT by address. */
#define RUNTIME_FUNCTIONS(F)                                                             \
    F(festrt_fail_overflow) F(festrt_fail_divide)                                        \
    F(festrt_text_set) F(festrt_text_copy) F(festrt_text_free) F(festrt_text_clear)      \
    F(festrt_text_move) F(festrt_append_text) F(festrt_append_integer)                   \
    F(festrt_append_decimal) F(festrt_append_boolean) F(festrt_print_text)             \
    F(festrt_text_compare) F(festrt_file_assign) F(festrt_file_set_path)                 \
    F(festrt_file_copy) F(festrt_file_free) F(festrt_file_clear) F(festrt_file_read)     \
    F(festrt_file_write) F(festrt_path_read) F(festrt_path_write)               \
    F(festrt_print_integer) F(festrt_print_decimal) F(festrt_print_boolean)              \
    F(festrt_text_to_integer) F(festrt_text_to_decimal) F(festrt_text_to_boolean)        \
    F(festrt_decimal_to_integer) F(festrt_read_input_text) F(festrt_read_input_integer)  \
    F(festrt_read_input_decimal) F(festrt_read_input_boolean)

static char *copy_text(const char *text)
{
    char *copy = malloc(strlen(text) + 1);
    if (copy != NULL) {
        strcpy(copy, text);
    }
    return copy;
}

/* Turns an LLVM error into a message the caller frees; NULL for success. */
static char *take_error(LLVMErrorRef error)
{
    if (error == NULL) {
        return NULL;
    }
    char *message = LLVMGetErrorMessage(error);
    char *copy = copy_text(message);
    LLVMDisposeErrorMessage(message);
    return copy != NULL ? copy : copy_text("out of memory");
}

static bool native_ready = false;

static bool init_native(void)
{
    if (!native_ready) {
        native_ready = LLVMInitializeNativeTarget() == 0 && LLVMInitializeNativeAsmPrinter() == 0;
    }
    return native_ready;
}

/* Runs the O2 pipeline over the module, for the machine it will run on. */
static char *optimize(LLVMModuleRef module, const char *triple)
{
    LLVMTargetRef target;
    char *message = NULL;
    if (LLVMGetTargetFromTriple(triple, &target, &message) != 0) {
        char *copy = copy_text(message);
        LLVMDisposeMessage(message);
        return copy;
    }
    char *cpu = LLVMGetHostCPUName();
    char *features = LLVMGetHostCPUFeatures();
    LLVMTargetMachineRef machine =
        LLVMCreateTargetMachine(target, triple, cpu, features, LLVMCodeGenLevelDefault,
                                LLVMRelocDefault, LLVMCodeModelJITDefault);
    LLVMDisposeMessage(cpu);
    LLVMDisposeMessage(features);
    LLVMPassBuilderOptionsRef options = LLVMCreatePassBuilderOptions();
    char *error = take_error(LLVMRunPasses(module, "default<O2>", machine, options));
    LLVMDisposePassBuilderOptions(options);
    LLVMDisposeTargetMachine(machine);
    return error;
}

/* Gives the JIT the address of every libfestrt function, and lets it find
 * the C library's own, such as memset, in this process. */
static char *add_runtime(LLVMOrcLLJITRef jit)
{
    LLVMOrcJITDylibRef library = LLVMOrcLLJITGetMainJITDylib(jit);
#define PAIR(name)                                                                       \
    {LLVMOrcLLJITMangleAndIntern(jit, #name),                                            \
     {(LLVMOrcExecutorAddress)(uintptr_t)&name,                                          \
      {LLVMJITSymbolGenericFlagsExported | LLVMJITSymbolGenericFlagsCallable, 0}}},
    LLVMOrcCSymbolMapPair pairs[] = {RUNTIME_FUNCTIONS(PAIR)};
#undef PAIR
    char *error = take_error(LLVMOrcJITDylibDefine(
        library, LLVMOrcAbsoluteSymbols(pairs, sizeof pairs / sizeof pairs[0])));
    if (error != NULL) {
        return error;
    }
    LLVMOrcDefinitionGeneratorRef process;
    error = take_error(LLVMOrcCreateDynamicLibrarySearchGeneratorForProcess(
        &process, LLVMOrcLLJITGetGlobalPrefix(jit), NULL, NULL));
    if (error == NULL) {
        LLVMOrcJITDylibAddGenerator(library, process);
    }
    return error;
}

/* Hands a module to a new JIT and finds `name` in it. The JIT must stay
 * alive while the function is used. */
static char *jit_module(LLVMOrcLLJITRef jit, LLVMOrcThreadSafeContextRef context,
                        LLVMModuleRef module, const char *name, LLVMOrcExecutorAddress *address)
{
    LLVMSetTarget(module, LLVMOrcLLJITGetTripleString(jit));
    LLVMSetDataLayout(module, LLVMOrcLLJITGetDataLayoutStr(jit));

    char *message = NULL;
    if (LLVMVerifyModule(module, LLVMReturnStatusAction, &message) != 0) {
        char *copy = copy_text(message);
        LLVMDisposeMessage(message);
        LLVMDisposeModule(module);
        return copy;
    }
    LLVMDisposeMessage(message);

    char *error = optimize(module, LLVMOrcLLJITGetTripleString(jit));
    if (error == NULL) {
        error = add_runtime(jit);
    }
    if (error != NULL) {
        LLVMDisposeModule(module);
        return error;
    }
    LLVMOrcThreadSafeModuleRef shared = LLVMOrcCreateNewThreadSafeModule(module, context);
    LLVMErrorRef failed =
        LLVMOrcLLJITAddLLVMIRModule(jit, LLVMOrcLLJITGetMainJITDylib(jit), shared);
    if (failed != NULL) {
        LLVMOrcDisposeThreadSafeModule(shared);
        return take_error(failed);
    }
    return take_error(LLVMOrcLLJITLookup(jit, address, name));
}

bool run_program(const FnbProgram *program, const size_t *lines, const char *file,
                 char **error)
{
    *error = NULL;
    if (!init_native()) {
        *error = copy_text("LLVM can't make code for this machine; run `festina doctor`");
        return false;
    }
    LLVMOrcLLJITRef jit;
    *error = take_error(LLVMOrcCreateLLJIT(&jit, NULL));
    if (*error != NULL) {
        return false;
    }
    LLVMOrcThreadSafeContextRef context = LLVMOrcCreateNewThreadSafeContext();
    LLVMModuleRef module =
        compile_program(LLVMOrcThreadSafeContextGetContext(context), program, lines);
    LLVMOrcExecutorAddress address = 0;
    if (module == NULL) {
        *error = copy_text("out of memory");
    } else {
        *error = jit_module(jit, context, module, FESTINA_MAIN, &address);
    }
    if (*error == NULL) {
        festrt_set_source(file, lines != NULL);
        ((void (*)(void))(uintptr_t)address)();
        fflush(stdout);
    }
    LLVMOrcDisposeThreadSafeContext(context);
    LLVMOrcDisposeLLJIT(jit);
    return *error == NULL;
}

/* ---- festina doctor ---- */

static bool report(bool ok, const char *what, const char *fix)
{
    printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok && fix != NULL) {
        printf("      %s\n", fix);
    }
    return ok;
}

/* Builds a function that returns 42, runs it through the same JIT path a
 * program takes, and checks the answer. */
static bool jit_self_test(char **error)
{
    LLVMOrcLLJITRef jit;
    *error = take_error(LLVMOrcCreateLLJIT(&jit, NULL));
    if (*error != NULL) {
        return false;
    }
    LLVMOrcThreadSafeContextRef shared = LLVMOrcCreateNewThreadSafeContext();
    LLVMContextRef context = LLVMOrcThreadSafeContextGetContext(shared);
    LLVMModuleRef module = LLVMModuleCreateWithNameInContext("doctor", context);
    LLVMTypeRef i32 = LLVMInt32TypeInContext(context);
    LLVMValueRef function =
        LLVMAddFunction(module, "festina_doctor", LLVMFunctionType(i32, NULL, 0, 0));
    LLVMBuilderRef builder = LLVMCreateBuilderInContext(context);
    LLVMPositionBuilderAtEnd(builder, LLVMAppendBasicBlockInContext(context, function, "entry"));
    LLVMBuildRet(builder, LLVMConstInt(i32, 42, 0));
    LLVMDisposeBuilder(builder);

    LLVMOrcExecutorAddress address = 0;
    *error = jit_module(jit, shared, module, "festina_doctor", &address);
    bool ok = *error == NULL && ((int (*)(void))(uintptr_t)address)() == 42;
    if (*error == NULL && !ok) {
        *error = copy_text("the test program gave the wrong answer");
    }
    LLVMOrcDisposeThreadSafeContext(shared);
    LLVMOrcDisposeLLJIT(jit);
    return ok;
}

/* Looks for a program on PATH, as the shell would. */
static bool on_path(const char *program)
{
    const char *path = getenv("PATH");
    char candidate[1024];
    while (path != NULL && *path != '\0') {
        const char *end = strchr(path, ':');
        size_t length = end != NULL ? (size_t)(end - path) : strlen(path);
        if (length > 0 && length + strlen(program) + 2 < sizeof candidate) {
            snprintf(candidate, sizeof candidate, "%.*s/%s", (int)length, path, program);
            FILE *file = fopen(candidate, "rb");
            if (file != NULL) {
                fclose(file);
                return true;
            }
        }
        path = end != NULL ? end + 1 : NULL;
    }
    return false;
}

bool run_doctor(void)
{
    char line[256];
    unsigned major, minor, patch;
    LLVMGetVersion(&major, &minor, &patch);
    snprintf(line, sizeof line, "LLVM %u.%u.%u", major, minor, patch);
    bool healthy = report(major >= 18, line,
                          "Festina needs LLVM 18 or newer. Install it (on Debian or Ubuntu: "
                          "apt install llvm-18-dev) and build festina again.");

    bool native = init_native();
    char *triple = LLVMGetDefaultTargetTriple();
    snprintf(line, sizeof line, "native code for %s", triple);
    LLVMDisposeMessage(triple);
    healthy = report(native, line,
                     "This LLVM was built without support for this machine's processor. "
                     "Install your system's full LLVM package.") &&
              healthy;

    char *error = NULL;
    bool ran = native && jit_self_test(&error);
    snprintf(line, sizeof line, "a test program compiled and ran%s%s", error ? ": " : "",
             error ? error : "");
    free(error);
    healthy = report(ran, line,
                     "The JIT could not run code here. Some locked-down systems forbid "
                     "memory that is both written and run; `festina --compile` will be the "
                     "way around that once it is built.") &&
              healthy;

    /* Only --compile needs a linker, so a missing one doesn't fail the check. */
    bool linker = on_path("cc");
    report(linker, linker ? "linker found: cc (needed by --compile)"
                          : "no linker found (needed only by --compile)",
           "Install a C compiler, which brings the linker: gcc or clang.");
    return healthy;
}
