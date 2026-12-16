/* Finding the executable's folder and starting the linker need POSIX,
 * with its X/Open part for realpath. */
#define _XOPEN_SOURCE 700

#include "run.h"

#include <limits.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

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
#include "festkit_http.h"
#include "festkit_json.h"
#include "festkit_postgres.h"
#include "festkit_sqlite.h"
#include "festkit_tls.h"
#include "festrt.h"
#include "fnb.h"
#include "phase2.h"

/* The libfestrt functions compiled code may call. In JIT mode libfestrt is
 * part of festina itself, so each is handed to the JIT by address. */
#define RUNTIME_FUNCTIONS(F)                                                             \
    F(festrt_fail_overflow) F(festrt_fail_divide)                                        \
    F(festrt_text_set) F(festrt_text_copy) F(festrt_text_free) F(festrt_text_clear)      \
    F(festrt_text_move) F(festrt_append_text) F(festrt_append_integer)                   \
    F(festrt_append_decimal) F(festrt_append_boolean) F(festrt_print_text)             \
    F(festrt_text_compare) F(festrt_file_assign) F(festrt_file_set_path)                 \
    F(festrt_file_copy) F(festrt_file_free) F(festrt_file_clear) F(festrt_file_read)     \
    F(festrt_file_write) F(festrt_path_read) F(festrt_path_write)                        \
    F(festrt_input_remains) F(festrt_env_get) F(festrt_env_has)                          \
    F(festrt_random_text) F(festrt_random_uuid) F(festrt_random_integer)                 \
    F(festrt_random_decimal)                                                             \
    F(festrt_print_integer) F(festrt_print_decimal) F(festrt_print_boolean)              \
    F(festrt_text_to_integer) F(festrt_text_to_decimal) F(festrt_text_to_boolean)        \
    F(festrt_decimal_to_integer) F(festrt_read_input_text) F(festrt_read_input_integer)  \
    F(festrt_read_input_decimal) F(festrt_read_input_boolean)                           \
    F(festrt_frame_alloc) F(festrt_frame_free) F(festrt_context_start)                   \
    F(festrt_context_end) F(festrt_start_wait) F(festrt_wait) F(festrt_wait_all) F(festrt_lock)               \
    F(festrt_unlock) F(festrt_path_read_start) F(festrt_path_read_finish)                \
    F(festrt_path_write_start) F(festrt_path_write_finish)                               \
    F(festkit_http_open_port) F(festkit_http_open_port_secure) F(festkit_http_on_request) F(festkit_http_request_text)    \
    F(festkit_http_set_status) F(festkit_http_set_header) F(festkit_http_respond)        \
    F(festkit_http_respond_status) F(festkit_http_file_start)                            \
    F(festkit_http_file_finish) F(festkit_http_piece_count) F(festkit_http_piece)        \
    F(festrt_group_assign) F(festrt_group_add_text) F(festrt_group_add_bits)             \
    F(festrt_group_count) F(festrt_group_remove) F(festrt_group_next)                    \
    F(festrt_group_free) F(festrt_group_clear) F(festkit_json_print_group)               \
    F(festrt_thing_assign) F(festrt_thing_free) F(festrt_thing_clear)                    \
    F(festrt_thing_set_text) F(festrt_thing_set_bits) F(festrt_thing_get_text)           \
    F(festrt_thing_get_integer) F(festrt_thing_get_decimal) F(festrt_thing_get_boolean)  \
    F(festrt_thing_has) F(festrt_thing_empty) F(festkit_json_print_thing)               \
    F(festrt_thing_compare_number) F(festrt_group_add_thing) F(festrt_group_index)       \
    F(festrt_group_extract) F(festrt_group_position) F(festrt_thing_set_thing)           \
    F(festrt_thing_set_group) F(festkit_json_get_thing) F(festkit_json_get_group)        \
    F(festkit_json_to_thing) F(festkit_json_to_group) F(festkit_json_from_thing)         \
    F(festkit_json_from_group) F(festkit_http_respond_json)                              \
    F(festrt_changed_rows) F(festkit_sqlite_connect) F(festrt_disconnect)                \
    F(festrt_query_begin) F(festrt_query_sql) F(festrt_query_text)                       \
    F(festrt_query_integer) F(festrt_query_decimal) F(festrt_query_boolean)              \
    F(festkit_request_begin) F(festkit_request_address) F(festkit_request_body)          \
    F(festkit_request_headers) F(festkit_request_timeout) F(festkit_request_send)        \
    F(festkit_request_start) F(festkit_request_finish)                                   \
    F(festrt_query_run) F(festkit_postgres_connect) F(festkit_tls_use) F(festrt_catch) F(festrt_failing) F(festrt_take_failure)       \
    F(festrt_unlock_own) F(festrt_on_error) F(festrt_uncaught) F(festrt_error_text)      \
    F(festrt_wait_failed)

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

/* A target machine for `triple`: this very processor for code that runs
 * here and now, or the platform's baseline for an executable that may run
 * on another machine. NULL with a message in `*error` when LLVM has none. */
static LLVMTargetMachineRef make_machine(const char *triple, bool for_this_processor,
                                         char **error)
{
    LLVMTargetRef target;
    char *message = NULL;
    if (LLVMGetTargetFromTriple(triple, &target, &message) != 0) {
        *error = copy_text(message);
        LLVMDisposeMessage(message);
        return NULL;
    }
    if (!for_this_processor) {
        return LLVMCreateTargetMachine(target, triple, "generic", "", LLVMCodeGenLevelDefault,
                                       LLVMRelocPIC, LLVMCodeModelDefault);
    }
    char *cpu = LLVMGetHostCPUName();
    char *features = LLVMGetHostCPUFeatures();
    LLVMTargetMachineRef machine =
        LLVMCreateTargetMachine(target, triple, cpu, features, LLVMCodeGenLevelDefault,
                                LLVMRelocDefault, LLVMCodeModelJITDefault);
    LLVMDisposeMessage(cpu);
    LLVMDisposeMessage(features);
    return machine;
}

/* Runs the O2 pipeline over the module, for the machine it is built for. */
static char *optimize(LLVMModuleRef module, LLVMTargetMachineRef machine)
{
    LLVMPassBuilderOptionsRef options = LLVMCreatePassBuilderOptions();
    char *error = take_error(LLVMRunPasses(module, "default<O2>", machine, options));
    LLVMDisposePassBuilderOptions(options);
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

    char *error = NULL;
    LLVMTargetMachineRef machine = make_machine(LLVMOrcLLJITGetTripleString(jit), true, &error);
    if (machine != NULL) {
        error = optimize(module, machine);
        LLVMDisposeTargetMachine(machine);
    }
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
    if (*error == NULL && address == 0) {
        *error = copy_text("the JIT gave no code");
    }
    if (*error == NULL) {
        festrt_run((void (*)(void))(uintptr_t)address, file, lines != NULL);
    }
    LLVMOrcDisposeThreadSafeContext(context);
    LLVMOrcDisposeLLJIT(jit);
    return *error == NULL;
}

/* ---- Native executables (specification.md 6.5 and 7) ---- */

/* Looks for a program on PATH, as the shell would. */
static bool on_path(const char *program)
{
    const char *path = getenv("PATH");
    char candidate[PATH_MAX];
    while (path != NULL && *path != '\0') {
        const char *end = strchr(path, ':');
        size_t length = end != NULL ? (size_t)(end - path) : strlen(path);
        if (length > 0 && length + strlen(program) + 2 < sizeof candidate) {
            snprintf(candidate, sizeof candidate, "%.*s/%s", (int)length, path, program);
            if (access(candidate, X_OK) == 0) {
                return true;
            }
        }
        path = end != NULL ? end + 1 : NULL;
    }
    return false;
}

static const char *started_as = NULL;

void run_set_program(const char *program)
{
    started_as = program;
}

/* The folder the festina executable is in, in `folder`. */
static bool executable_folder(char *folder, size_t size)
{
    char path[PATH_MAX];
    ssize_t length = readlink("/proc/self/exe", path, sizeof path - 1);
    if (length > 0) {
        path[length] = '\0';
    } else if (started_as != NULL && strchr(started_as, '/') != NULL &&
               realpath(started_as, path) != NULL) {
        /* Started by a path, on a system without /proc. */
    } else {
        /* Started by name: find that name on PATH. */
        const char *search = getenv("PATH");
        bool found = false;
        while (!found && started_as != NULL && search != NULL && *search != '\0') {
            const char *end = strchr(search, ':');
            size_t part = end != NULL ? (size_t)(end - search) : strlen(search);
            char candidate[PATH_MAX];
            if (part > 0 && part + strlen(started_as) + 2 < sizeof candidate) {
                snprintf(candidate, sizeof candidate, "%.*s/%s", (int)part, search, started_as);
                found = access(candidate, X_OK) == 0 && realpath(candidate, path) != NULL;
            }
            search = end != NULL ? end + 1 : NULL;
        }
        if (!found) {
            return false;
        }
    }
    char *slash = strrchr(path, '/');
    if (slash == NULL || (size_t)(slash - path) + 2 > size) {
        return false;
    }
    size_t used = slash == path ? 1 : (size_t)(slash - path); /* "/" itself keeps its slash */
    memcpy(folder, path, used);
    folder[used] = '\0';
    return true;
}

/* The path of libfestrt.a, which sits beside festina, in `library`; false
 * when it isn't there, with the folder still in `folder` when known. */
static bool find_runtime(char *library, size_t size, char *folder, size_t folder_size)
{
    folder[0] = '\0';
    if (!executable_folder(folder, folder_size)) {
        return false;
    }
    int length = snprintf(library, size, "%s%slibfestrt.a", folder,
                          strcmp(folder, "/") == 0 ? "" : "/");
    return length > 0 && (size_t)length < size && access(library, R_OK) == 0;
}

/* A message built like printf, in a new string. */
static char *message_of(const char *format, const char *first, const char *second)
{
    size_t size = strlen(format) + strlen(first) + strlen(second) + 1;
    char *message = malloc(size);
    if (message != NULL) {
        snprintf(message, size, format, first, second);
    }
    return message;
}

/* Adds `main`, which hands the program to libfestrt to run. */
static void add_main(LLVMModuleRef module, const char *file, bool lines)
{
    LLVMContextRef context = LLVMGetModuleContext(module);
    LLVMTypeRef i32 = LLVMInt32TypeInContext(context);
    LLVMTypeRef i1 = LLVMInt1TypeInContext(context);
    LLVMTypeRef ptr = LLVMPointerTypeInContext(context, 0);

    LLVMValueRef name = LLVMConstStringInContext(context, file, (unsigned)strlen(file), 0);
    LLVMValueRef name_global = LLVMAddGlobal(module, LLVMTypeOf(name), "program_name");
    LLVMSetInitializer(name_global, name);
    LLVMSetGlobalConstant(name_global, 1);
    LLVMSetLinkage(name_global, LLVMPrivateLinkage);

    LLVMTypeRef parameters[3] = {ptr, ptr, i1};
    LLVMTypeRef run_type = LLVMFunctionType(i32, parameters, 3, 0);
    LLVMValueRef run = LLVMAddFunction(module, "festrt_run", run_type);
    unsigned zeroext = LLVMGetEnumAttributeKindForName("zeroext", 7);
    LLVMAddAttributeAtIndex(run, 3, LLVMCreateEnumAttribute(context, zeroext, 0));

    /* main hands libfestrt what the program was started with, for flags
     * such as --allow-unencrypted-postgres (7). */
    LLVMTypeRef main_parameters[2] = {i32, ptr};
    LLVMTypeRef main_type = LLVMFunctionType(i32, main_parameters, 2, 0);
    LLVMValueRef main_function = LLVMAddFunction(module, "main", main_type);
    LLVMBuilderRef builder = LLVMCreateBuilderInContext(context);
    LLVMPositionBuilderAtEnd(builder,
                             LLVMAppendBasicBlockInContext(context, main_function, "entry"));
    LLVMTypeRef set_type =
        LLVMFunctionType(LLVMVoidTypeInContext(context), main_parameters, 2, 0);
    LLVMValueRef set = LLVMAddFunction(module, "festrt_set_arguments", set_type);
    LLVMValueRef given[2] = {LLVMGetParam(main_function, 0), LLVMGetParam(main_function, 1)};
    LLVMBuildCall2(builder, set_type, set, given, 2, "");
    LLVMValueRef arguments[3] = {LLVMGetNamedFunction(module, FESTINA_MAIN), name_global,
                                 LLVMConstInt(i1, lines, 0)};
    LLVMValueRef code = LLVMBuildCall2(builder, run_type, run, arguments, 3, "");
    LLVMAddCallSiteAttribute(code, 3, LLVMCreateEnumAttribute(context, zeroext, 0));
    LLVMBuildRet(builder, code);
    LLVMDisposeBuilder(builder);
}

/* Compiles the program into an object file at `object`. */
static char *write_object(const FnbProgram *program, const size_t *lines, const char *file,
                          const char *object)
{
    LLVMContextRef context = LLVMContextCreate();
    LLVMModuleRef module = compile_program(context, program, lines);
    char *error = NULL;
    char *triple = LLVMGetDefaultTargetTriple();
    LLVMTargetMachineRef machine = module != NULL ? make_machine(triple, false, &error) : NULL;
    if (module == NULL) {
        error = copy_text("out of memory.");
    } else if (machine != NULL) {
        add_main(module, file, lines != NULL);
        LLVMSetTarget(module, triple);
        LLVMTargetDataRef layout = LLVMCreateTargetDataLayout(machine);
        LLVMSetModuleDataLayout(module, layout);
        LLVMDisposeTargetData(layout);
        char *message = NULL;
        if (LLVMVerifyModule(module, LLVMReturnStatusAction, &message) != 0) {
            error = copy_text(message);
        }
        LLVMDisposeMessage(message);
        if (error == NULL) {
            error = optimize(module, machine);
        }
        message = NULL;
        if (error == NULL &&
            LLVMTargetMachineEmitToFile(machine, module, (char *)(uintptr_t)object,
                                        LLVMObjectFile, &message) != 0) {
            error = message_of("can't write %s: %s.", object, message ? message : "unknown");
            LLVMDisposeMessage(message);
        }
    }
    if (machine != NULL) {
        LLVMDisposeTargetMachine(machine);
    }
    LLVMDisposeMessage(triple);
    if (module != NULL) {
        LLVMDisposeModule(module);
    }
    LLVMContextDispose(context);
    return error;
}

#define KIT_COUNT 5 /* the kits that are built: http, json, sqlite, postgres and tls */

/* Runs `cc` to link the object and the runtime into `output`. Returns
 * false when the linker could not be started or did not succeed. */
static bool link_executable(const char *object, const char *library, char *const *kits,
                            size_t kit_count, const char *output)
{
    fflush(NULL);
    pid_t child = fork();
    if (child < 0) {
        return false;
    }
    if (child == 0) {
        /* -pthread: libfestrt's file pool uses the system's threads. */
        /* A kit comes before libfestrt, which it builds on. */
        char *arguments[9 + KIT_COUNT];
        size_t count = 0;
        arguments[count++] = "cc";
        arguments[count++] = (char *)(uintptr_t)object;
        for (size_t i = 0; i < kit_count; i++) {
            arguments[count++] = kits[i];
        }
        arguments[count++] = (char *)(uintptr_t)library;
        arguments[count++] = "-lm";
        arguments[count++] = "-ldl"; /* SQLite, in the sqlite kit, can load extensions */
        arguments[count++] = "-pthread";
        arguments[count++] = "-o";
        arguments[count++] = (char *)(uintptr_t)output;
        arguments[count] = NULL;
        execvp("cc", arguments);
        _exit(127);
    }
    int status = 0;
    while (waitpid(child, &status, 0) < 0) {
        /* interrupted: wait again */
    }
    return WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

bool compile_executable(const FnbProgram *program, const size_t *lines, const char *file,
                        const char *output, char **error)
{
    *error = NULL;
    char library[PATH_MAX], folder[PATH_MAX];
    if (!find_runtime(library, sizeof library, folder, sizeof folder)) {
        *error = folder[0] != '\0'
                     ? message_of("can't find libfestrt.a beside festina, in %s.%s", folder, "")
                     : copy_text("can't find libfestrt.a: the folder festina is in isn't known.");
        return false;
    }
    /* The kits a program uses are worked out from its instructions
     * (specification.md 3.27): the http kit when it has any of its
     * family, and the json kit when it writes a group as text. */
    static const char *const names[KIT_COUNT] = {"http", "json", "sqlite", "postgres", "tls"};
    static char paths[KIT_COUNT][PATH_MAX + 32];
    bool needed[KIT_COUNT] = {false, false, false, false, false};
    for (size_t i = 0; i < program->instruction_count; i++) {
        unsigned opcode = fnb_instruction(program, i).opcode;
        /* Requests to other servers are the http kit's too, and any of
         * them may end up at an encrypted address (3.21). */
        bool request = opcode == OP_REQUEST || opcode == OP_REQUEST_INTO;
        needed[0] = needed[0] || (opcode >> 8) == (OP_OPEN_PORT >> 8) || request;
        needed[4] = needed[4] || request;
        if (request) {
            /* A thing or a group goes out as JSON. */
            FnbInstruction instruction = fnb_instruction(program, i);
            uint64_t body = fnb_operand(&instruction, (opcode == OP_REQUEST_INTO ? 1u : 0u) +
                                                          FNB_REQUEST_BODY);
            needed[1] = needed[1] || body == FNB_THING || body == FNB_GROUP;
        }
        needed[2] = needed[2] || opcode == OP_CONNECT_SQLITE;
        needed[3] = needed[3] || opcode == OP_CONNECT_POSTGRES;
        /* Whether a PostgreSQL connection is encrypted is known only while
         * running, so the tls kit comes with every one (3.27). */
        needed[4] = needed[4] || opcode == OP_CONNECT_POSTGRES || opcode == OP_OPEN_PORT_SECURE;
        needed[1] = needed[1] || opcode == OP_PRINT_GROUP || opcode == OP_PRINT_THING ||
                    opcode == OP_RESPOND_THING || opcode == OP_RESPOND_GROUP ||
                    (opcode & 0xFFF0) == OP_GET_PROPERTY ||
                    opcode == OP_CONVERT_PAIR(FNB_TEXT, FNB_THING) ||
                    opcode == OP_CONVERT_PAIR(FNB_TEXT, FNB_GROUP) ||
                    opcode == OP_CONVERT_PAIR(FNB_THING, FNB_TEXT) ||
                    opcode == OP_CONVERT_PAIR(FNB_GROUP, FNB_TEXT);
    }
    char *kits[KIT_COUNT];
    size_t kit_count = 0;
    for (size_t i = 0; i < KIT_COUNT; i++) {
        if (!needed[i]) {
            continue;
        }
        snprintf(paths[i], sizeof paths[i], "%s%slibfestkit_%s.a", folder,
                 strcmp(folder, "/") == 0 ? "" : "/", names[i]);
        if (access(paths[i], R_OK) != 0) {
            char file_name[64];
            snprintf(file_name, sizeof file_name, "libfestkit_%s.a", names[i]);
            *error = message_of("can't find %s beside festina, in %s.", file_name, folder);
            return false;
        }
        kits[kit_count++] = paths[i];
    }
    if (!on_path("cc")) {
        *error = copy_text("--compile needs the C compiler \"cc\" to link with, and it wasn't "
                           "found. Install gcc or clang.");
        return false;
    }
    if (!init_native()) {
        *error = copy_text("LLVM can't make code for this machine; run `festina doctor`.");
        return false;
    }
    /* The object file is a step on the way, and never stays. */
    char *object = message_of("%s.festina.o%s", output, "");
    if (object == NULL) {
        *error = copy_text("out of memory.");
        return false;
    }
    *error = write_object(program, lines, file, object);
    if (*error == NULL && !link_executable(object, library, kits, kit_count, output)) {
        *error = message_of("linking %s failed.%s", output, "");
    }
    remove(object);
    free(object);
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
    bool ok = *error == NULL && address != 0 && ((int (*)(void))(uintptr_t)address)() == 42;
    if (*error == NULL && !ok) {
        *error = copy_text("the test program gave the wrong answer");
    }
    LLVMOrcDisposeThreadSafeContext(shared);
    LLVMOrcDisposeLLJIT(jit);
    return ok;
}

/* Runs a program in which a block has to wait for a lock, so that it is
 * paused and resumed: the path every non-blocking block takes. */
static bool block_self_test(char **error)
{
    static const char source[] = "assign memory 1 as an integer\n"
                                 "lock memory 1\n"
                                 "without blocking start waiter\n"
                                 "    lock memory 1\n"
                                 "    add 1 to memory 1\n"
                                 "    unlock memory 1\n"
                                 "end waiter\n"
                                 "add 1 to memory 1\n"
                                 "unlock memory 1\n"
                                 "wait for waiter\n";
    Diagnostics diagnostics;
    diagnostics_init(&diagnostics);
    uint8_t *fnb = NULL;
    size_t fnb_length = 0;
    FnbProgram program;
    bool ok = transpile_phase2("doctor", source, sizeof source - 1, NULL, 0, &fnb, &fnb_length,
                               &diagnostics) &&
              fnb_load("doctor", fnb, fnb_length, &program, &diagnostics);
    if (!ok) {
        *error = copy_text(diagnostics.count > 0 ? diagnostics.items[0]
                                                 : "the test program didn't compile");
    } else {
        ok = run_program(&program, NULL, "doctor", error);
    }
    diagnostics_free(&diagnostics);
    free(fnb);
    return ok;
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
                     "memory that is both written and run; there, build programs with "
                     "`festina program.fest --compile` on a machine that can.") &&
              healthy;

    error = NULL;
    bool paused = ran && block_self_test(&error);
    snprintf(line, sizeof line, "a non-blocking block paused and went on%s%s",
             error ? ": " : "", error ? error : "");
    free(error);
    healthy = report(paused, line,
                     "This LLVM can't build the coroutines non-blocking blocks are made of. "
                     "Install your system's full LLVM package, version 18 or newer.") &&
              healthy;

    /* Only --compile needs a linker and the runtime library, so a missing
     * one doesn't fail the check. */
    bool linker = on_path("cc");
    report(linker, linker ? "linker found: cc (needed by --compile)"
                          : "no linker found (needed only by --compile)",
           "Install a C compiler, which brings the linker: gcc or clang.");
    char library[PATH_MAX], folder[PATH_MAX];
    bool runtime = find_runtime(library, sizeof library, folder, sizeof folder);
    char found[PATH_MAX + 64];
    snprintf(found, sizeof found,
             runtime ? "runtime library found: %s (needed by --compile)"
                     : "no runtime library beside festina, in %s (needed only by --compile)",
             runtime ? library : folder[0] != '\0' ? folder : "an unknown folder");
    report(runtime, found,
           "Put libfestrt.a, which the build makes, in the same folder as festina.");
    /* Only a connection whose certificate is checked needs the list. */
    const char *roots = festkit_tls_system_roots();
    bool listed = roots != NULL && access(roots, R_OK) == 0;
    char trusted[PATH_MAX + 96];
    snprintf(trusted, sizeof trusted,
             listed ? "trusted certificate authorities found: %s (needed by encrypted "
                      "connections)"
                    : "no list of trusted certificate authorities (needed only by encrypted "
                      "connections)%s",
             listed ? roots : "");
    report(listed, trusted,
           "Install your system's CA certificates (ca-certificates on Debian, Ubuntu and "
           "Fedora), or set SSL_CERT_FILE to a PEM file of the authorities to trust.");
    return healthy;
}
