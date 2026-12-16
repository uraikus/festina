/* Non-blocking blocks, `wait for`, `lock` and `unlock`: through phase 2,
 * the loader, the reverse transpiler and libfestrt (specification.md 3.15,
 * 5.6 and 6.6). */
#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "festrt.h"
#include "fnb.h"
#include "phase2.h"
#include "reverse.h"

static Diagnostics diagnostics;
static uint8_t *fnb;
static size_t fnb_length;

static void reset(void)
{
    diagnostics_free(&diagnostics);
    diagnostics_init(&diagnostics);
    free(fnb);
    fnb = NULL;
    fnb_length = 0;
}

/* Compiles .festl; what phase 2 writes, the loader must accept. */
static bool compiles(const char *festl)
{
    reset();
    FnbProgram program;
    bool ok = transpile_phase2("app.festl", festl, strlen(festl), NULL, 0, &fnb, &fnb_length,
                               &diagnostics) &&
              fnb_load("app.fnb", fnb, fnb_length, &program, &diagnostics);
    for (size_t i = 0; i < diagnostics.count; i++) {
        fprintf(stderr, "    unexpected: %s\n", diagnostics.items[i]);
    }
    return ok && diagnostics.count == 0;
}

/* The errors phase 2 gives for .festl, one per line. */
static const char *errors_of(const char *festl)
{
    static char text[2048];
    reset();
    text[0] = '\0';
    CHECK(!transpile_phase2("app.festl", festl, strlen(festl), NULL, 0, &fnb, &fnb_length,
                            &diagnostics));
    for (size_t i = 0; i < diagnostics.count; i++) {
        size_t used = strlen(text);
        snprintf(text + used, sizeof text - used, "%s\n", diagnostics.items[i]);
    }
    return text;
}

/* The opcodes of the program just compiled, as names. */
static const char *opcodes(void)
{
    static char text[2048];
    text[0] = '\0';
    FnbProgram program;
    Diagnostics unused;
    diagnostics_init(&unused);
    if (fnb != NULL && fnb_load("app.fnb", fnb, fnb_length, &program, &unused)) {
        for (size_t i = 0; i < program.instruction_count; i++) {
            FnbInstruction instruction = fnb_instruction(&program, i);
            size_t used = strlen(text);
            snprintf(text + used, sizeof text - used, "%s", fnb_opcode_name(instruction.opcode));
            for (size_t k = 0; k < instruction.operand_count &&
                               (instruction.opcode >> 8) == (OP_NONBLOCKING >> 8);
                 k++) {
                used = strlen(text);
                snprintf(text + used, sizeof text - used, ":%lu",
                         (unsigned long)fnb_operand(&instruction, k));
            }
            used = strlen(text);
            snprintf(text + used, sizeof text - used, " ");
        }
    }
    diagnostics_free(&unused);
    return text;
}

static void phase_two(void)
{
    /* A block is NONBLOCKING … END; WAIT names it by its instruction's
     * index, and LOCK and UNLOCK list their slots (5.6). */
    CHECK(compiles("assign memory 1 as an integer\n"
                   "assign memory 2 as an integer\n"
                   "without blocking start counter\n"
                   "    lock memory 1 and memory 2\n"
                   "    add 1 to memory 1\n"
                   "    unlock memory 2 and memory 1\n"
                   "end counter\n"
                   "without blocking print hello\n"
                   "wait for counter\n"));
    CHECK_STR(opcodes(), "MEMORY_ASSIGN_INTEGER MEMORY_ASSIGN_INTEGER NONBLOCKING LOCK:1:2 "
                         "ADD_INTEGER UNLOCK:2:1 END NONBLOCKING PRINT_TEXT_CONSTANT END "
                         "WAIT:2 ");

    /* Labels ignore case, and only non-blocking blocks have them to wait for. */
    CHECK(compiles("without blocking start Save\nend save\nwait for SAVE\n"));
    CHECK_STR(errors_of("if 1 equals 1 then start save\nend save\nwait for save\n"),
              "app.festl, line 3: no non-blocking block labeled \"save\" starts above this "
              "line.\n");
    CHECK_STR(errors_of("wait for later\nwithout blocking start later\nend later\n"),
              "app.festl, line 1: no non-blocking block labeled \"later\" starts above this "
              "line.\n");
    CHECK_STR(errors_of("without blocking start a\nend a\nwithout blocking start A\nend a\n"),
              "app.festl, line 3: the label \"a\" is already used by the non-blocking block on "
              "line 1.\n");
    /* A label stays taken after its block has ended, even inside another. */
    CHECK_STR(errors_of("without blocking start a\nend a\nwithout blocking start b\n"
                        "    without blocking start a\n    end a\nend b\n"),
              "app.festl, line 4: the label \"a\" is already used by the non-blocking block on "
              "line 1.\n");

    /* Hand-written .festl names slots as it writes them. */
    CHECK_STR(errors_of("assign memory 1 as text\n"
                        "without blocking start one\n"
                        "    set memory 1 to changed\n"
                        "end one\n"
                        "print get memory 1 as text\n"
                        "wait for one\n"),
              "app.festl, line 3: memory 1 can be used by another context at the same time, so "
              "lock it first.\n"
              "app.festl, line 5: memory 1 can be used by another context at the same time, so "
              "lock it first.\n");
    CHECK_STR(errors_of("assign memory 1 as text\n"
                        "without blocking start one\n"
                        "    free memory 1\n"
                        "    assign memory 2 as text\n"
                        "end one\n"),
              "app.festl, line 3: memory 1 was assigned outside this block, so it can't be "
              "freed or assigned again inside it.\n"
              "app.festl, line 5: memory 2 is assigned inside the block but not freed before "
              "it ends.\n");
    CHECK_STR(errors_of("assign memory 1 as text\nlock memory 1\nunlock memory 2\n"),
              "app.festl, line 3: memory 2 isn't assigned.\n");
    CHECK_STR(errors_of("assign memory 1 as text\nlock memory 1 memory 1\n"),
              "app.festl, line 2: \"lock\" needs a slot, or slots joined by \"and\".\n");
    CHECK_STR(errors_of("wait for\n"),
              "app.festl, line 1: \"wait for\" needs the label of one non-blocking block.\n");

    /* A lock taken in one part of an `if` is given back in that part. */
    CHECK_STR(errors_of("assign memory 1 as text\n"
                        "if 1 equals 1 then start\n"
                        "    lock memory 1\n"
                        "end\n"
                        "else start\n"
                        "    lock memory 1\n"
                        "    unlock memory 1\n"
                        "end\n"),
              "app.festl, line 5: memory 1 is still locked where this block ends.\n");
    CHECK(compiles("assign memory 1 as text\n"
                   "lock memory 1\n"
                   "if 1 equals 1 then print get memory 1 as text\n"
                   "while 1 equals 2 do set memory 1 to x\n"
                   "unlock memory 1\n"));
}

/* ---- Which uses need a lock ---- */

/* The lines of `festl` that phase 2 says need a lock, such as "3 7 ". */
static const char *lines_needing_locks(const char *festl)
{
    static char text[256];
    reset();
    text[0] = '\0';
    transpile_phase2("app.festl", festl, strlen(festl), NULL, 0, &fnb, &fnb_length,
                     &diagnostics);
    for (size_t i = 0; i < diagnostics.count; i++) {
        unsigned long line = 0;
        if (strstr(diagnostics.items[i], "so lock it first") == NULL ||
            sscanf(diagnostics.items[i], "app.festl, line %lu:", &line) != 1) {
            fprintf(stderr, "    unexpected: %s\n", diagnostics.items[i]);
            return "other errors";
        }
        size_t used = strlen(text);
        snprintf(text + used, sizeof text - used, "%lu ", line);
    }
    return text;
}

static void sharing(void)
{
    /* Before the block starts and after it is waited for, nothing meets. */
    CHECK_STR(lines_needing_locks("assign memory 1 as an integer\n"
                                  "set memory 1 to 1\n"
                                  "without blocking start a\n"
                                  "    add 1 to memory 1\n"
                                  "end a\n"
                                  "wait for a\n"
                                  "add 1 to memory 1\n"),
              "");
    /* Reading is no trouble until someone changes the slot. */
    CHECK_STR(lines_needing_locks("assign memory 1 as an integer\n"
                                  "without blocking start a\n"
                                  "    print get memory 1 as an integer\n"
                                  "end a\n"
                                  "print get memory 1 as an integer\n"),
              "");
    CHECK_STR(lines_needing_locks("assign memory 1 as an integer\n"
                                  "without blocking start a\n"
                                  "    print get memory 1 as an integer\n"
                                  "end a\n"
                                  "add 1 to memory 1\n"),
              "3 5 ");
    /* A wait inside an `if` may not have happened. */
    CHECK_STR(lines_needing_locks("assign memory 1 as an integer\n"
                                  "without blocking start a\n"
                                  "    add 1 to memory 1\n"
                                  "end a\n"
                                  "if 1 equals 1 then start\n"
                                  "    wait for a\n"
                                  "    add 1 to memory 1\n"
                                  "end\n"
                                  "add 1 to memory 1\n"),
              "3 9 ");
    /* Waited for in both parts, it has ended either way. */
    CHECK_STR(lines_needing_locks("assign memory 1 as an integer\n"
                                  "without blocking start a\n"
                                  "    add 1 to memory 1\n"
                                  "end a\n"
                                  "if 1 equals 1 then wait for a\n"
                                  "else wait for a\n"
                                  "add 1 to memory 1\n"),
              "");
    /* Started and waited for in each turn of a loop: one run at a time. */
    CHECK_STR(lines_needing_locks("assign memory 1 as an integer\n"
                                  "while get memory 1 as an integer less than 3 do start\n"
                                  "    without blocking start a\n"
                                  "        add 1 to memory 1\n"
                                  "    end a\n"
                                  "    wait for a\n"
                                  "end\n"),
              "");
    /* Left running where the loop turns: it meets the loop's own lines,
     * the test included, and another run of itself. */
    CHECK_STR(lines_needing_locks("assign memory 1 as an integer\n"
                                  "assign memory 2 as an integer\n"
                                  "while get memory 1 as an integer less than 3 do start\n"
                                  "    add 1 to memory 2\n"
                                  "    without blocking start a\n"
                                  "        add 1 to memory 1\n"
                                  "        print get memory 2 as an integer\n"
                                  "    end a\n"
                                  "end\n"
                                  "wait for a\n"
                                  "print get memory 1 as an integer\n"),
              "3 4 6 7 ");
    /* Started before a loop that waits for it: gone after the wait, and
     * perhaps still there after the loop, which may not have run. */
    CHECK_STR(lines_needing_locks("assign memory 1 as an integer\n"
                                  "without blocking start a\n"
                                  "    add 1 to memory 1\n"
                                  "end a\n"
                                  "while 1 equals 2 do start\n"
                                  "    wait for a\n"
                                  "    add 1 to memory 1\n"
                                  "end\n"
                                  "add 1 to memory 1\n"),
              "3 9 ");
    /* Two blocks one context starts: apart when the first is waited for
     * before the second starts, together otherwise. */
    CHECK_STR(lines_needing_locks("assign memory 1 as an integer\n"
                                  "without blocking start a\n"
                                  "    add 1 to memory 1\n"
                                  "end a\n"
                                  "wait for a\n"
                                  "without blocking start b\n"
                                  "    add 1 to memory 1\n"
                                  "end b\n"),
              "");
    CHECK_STR(lines_needing_locks("assign memory 1 as an integer\n"
                                  "without blocking start a\n"
                                  "    add 1 to memory 1\n"
                                  "end a\n"
                                  "without blocking start b\n"
                                  "    print get memory 1 as an integer\n"
                                  "end b\n"),
              "3 6 ");
    /* A block inside a block that runs many times runs many times too,
     * but each run of the outer block has its own slots. */
    CHECK_STR(lines_needing_locks("assign memory 1 as an integer\n"
                                  "while 1 equals 2 do start\n"
                                  "    without blocking start a\n"
                                  "        assign memory 2 as an integer\n"
                                  "        without blocking start b\n"
                                  "            add 1 to memory 1\n"
                                  "            add 1 to memory 2\n"
                                  "        end b\n"
                                  "        wait for b\n"
                                  "        add 1 to memory 2\n"
                                  "        free memory 2\n"
                                  "    end a\n"
                                  "end\n"),
              "6 ");
    /* Inside a lock, a use is never in the way; and a block's end counts
     * as a wait for the blocks it started. */
    CHECK_STR(lines_needing_locks("assign memory 1 as an integer\n"
                                  "without blocking start a\n"
                                  "    without blocking start b\n"
                                  "        lock memory 1\n"
                                  "        add 1 to memory 1\n"
                                  "        unlock memory 1\n"
                                  "    end b\n"
                                  "end a\n"
                                  "lock memory 1\n"
                                  "add 1 to memory 1\n"
                                  "unlock memory 1\n"
                                  "wait for a\n"
                                  "add 1 to memory 1\n"),
              "");
    /* A block has ended once the block that started it has: waiting for
     * the outer one in each turn of a loop leaves one run of each. */
    CHECK_STR(lines_needing_locks("assign memory 1 as an integer\n"
                                  "while 1 equals 2 do start\n"
                                  "    without blocking start a\n"
                                  "        without blocking start b\n"
                                  "            add 1 to memory 1\n"
                                  "        end b\n"
                                  "    end a\n"
                                  "    wait for a\n"
                                  "end\n"),
              "");
    /* The same slot number, assigned anew by each of two blocks, is two
     * slots. */
    CHECK_STR(lines_needing_locks("without blocking start a\n"
                                  "    assign memory 1 as an integer\n"
                                  "    add 1 to memory 1\n"
                                  "    free memory 1\n"
                                  "end a\n"
                                  "without blocking start b\n"
                                  "    assign memory 1 as an integer\n"
                                  "    add 1 to memory 1\n"
                                  "    free memory 1\n"
                                  "end b\n"),
              "");
}

/* ---- The loader ---- */

static FnbWriter writer;

static void emit(unsigned opcode, size_t count, const uint64_t *operands)
{
    fnb_emit(&writer, (uint16_t)opcode, 0, operands, count);
}

#define EMIT(opcode, ...)                                                                \
    emit(opcode, sizeof((uint64_t[]){__VA_ARGS__}) / sizeof(uint64_t), (uint64_t[]){__VA_ARGS__})
#define EMIT0(opcode) emit(opcode, 0, NULL)

static void begin(void)
{
    fnb_writer_free(&writer);
    fnb_writer_init(&writer);
    EMIT(OP_MEMORY_ASSIGN + FNB_INTEGER, 1);
}

/* The loader's one message for the file just built; "" when it loads. */
static const char *loaded(void)
{
    static char text[256];
    reset();
    fnb_use_slot(&writer, 3);
    CHECK(fnb_finish(&writer, &fnb, &fnb_length));
    FnbProgram program;
    bool ok = fnb != NULL && fnb_load("app.fnb", fnb, fnb_length, &program, &diagnostics);
    CHECK(ok == (diagnostics.count == 0));
    snprintf(text, sizeof text, "%s", diagnostics.count > 0 ? diagnostics.items[0] : "");
    return text;
}

static void loader(void)
{
    begin();
    EMIT0(OP_NONBLOCKING);
    EMIT(OP_LOCK, 1);
    EMIT(OP_ADD_INTEGER, 1, 1);
    EMIT(OP_UNLOCK, 1);
    EMIT0(OP_END);
    EMIT(OP_WAIT, 1);
    CHECK_STR(loaded(), "");

    /* A WAIT names a NONBLOCKING instruction above it … */
    begin();
    EMIT(OP_WAIT, 0);
    CHECK_STR(loaded(), "app.fnb, instruction 1: WAIT names no block this context started.");
    begin();
    EMIT(OP_WAIT, 2);
    EMIT0(OP_NONBLOCKING);
    EMIT0(OP_END);
    CHECK_STR(loaded(), "app.fnb, instruction 1: WAIT names no block this context started.");
    begin();
    EMIT(OP_WAIT, UINT64_MAX);
    CHECK_STR(loaded(), "app.fnb, instruction 1: WAIT names no block this context started.");
    /* … that the same context started, and that has ended. */
    begin();
    EMIT0(OP_NONBLOCKING);
    EMIT(OP_WAIT, 1);
    EMIT0(OP_END);
    CHECK_STR(loaded(), "app.fnb, instruction 2: WAIT names no block this context started.");
    begin();
    EMIT0(OP_NONBLOCKING);
    EMIT0(OP_NONBLOCKING);
    EMIT0(OP_END);
    EMIT0(OP_END);
    EMIT(OP_WAIT, 2);
    CHECK_STR(loaded(), "app.fnb, instruction 5: WAIT names no block this context started.");

    /* Operand counts, and slots that must exist and be assigned. */
    begin();
    emit(OP_NONBLOCKING, 1, (uint64_t[]){1});
    CHECK_STR(loaded(), "app.fnb, instruction 1: NONBLOCKING has the wrong number of operands.");
    begin();
    EMIT0(OP_WAIT);
    CHECK_STR(loaded(), "app.fnb, instruction 1: WAIT has the wrong number of operands.");
    begin();
    EMIT0(OP_LOCK);
    CHECK_STR(loaded(), "app.fnb, instruction 1: LOCK has the wrong number of operands.");
    begin();
    EMIT(OP_LOCK, 1, 2);
    CHECK_STR(loaded(), "app.fnb, instruction 1: memory 2 isn't assigned.");
    begin();
    EMIT(OP_UNLOCK, 9);
    CHECK_STR(loaded(), "app.fnb, instruction 1: memory 9 is no slot of this file.");
    begin();
    fnb_emit(&writer, OP_LOCK, 1, (uint64_t[]){1}, 1);
    CHECK_STR(loaded(), "app.fnb, instruction 1: the instruction is damaged.");

    /* A block that is never closed, and one that leaves a slot behind. */
    begin();
    EMIT0(OP_NONBLOCKING);
    CHECK_STR(loaded(), "app.fnb: a block is never closed.");
    begin();
    EMIT0(OP_NONBLOCKING);
    EMIT(OP_MEMORY_ASSIGN + FNB_TEXT, 2);
    EMIT0(OP_END);
    CHECK_STR(loaded(), "app.fnb, instruction 3: memory 2 has a different state on each path.");
    begin();
    EMIT0(OP_NONBLOCKING);
    EMIT(OP_MEMORY_FREE, 1);
    EMIT0(OP_END);
    CHECK_STR(loaded(), "app.fnb, instruction 2: memory 1 was assigned outside this block.");
    /* Freed and assigned again inside, to the same type: still not its own. */
    begin();
    EMIT0(OP_NONBLOCKING);
    EMIT0(OP_NONBLOCKING);
    EMIT(OP_MEMORY_CLEAR, 1);
    CHECK_STR(loaded(), "app.fnb, instruction 3: memory 1 was assigned outside this block.");

    /* The rules about locks. */
    begin();
    EMIT(OP_LOCK, 1);
    CHECK_STR(loaded(), "app.fnb, instruction 1: memory 1 is locked and never unlocked.");
    begin();
    EMIT(OP_UNLOCK, 1);
    CHECK_STR(loaded(), "app.fnb, instruction 1: memory 1 isn't locked here.");
    begin();
    EMIT(OP_LOCK, 1, 1);
    CHECK_STR(loaded(), "app.fnb, instruction 1: LOCK names memory 1 twice.");
    begin();
    EMIT(OP_MEMORY_ASSIGN + FNB_INTEGER, 2);
    EMIT(OP_LOCK, 1);
    EMIT(OP_LOCK, 2);
    CHECK_STR(loaded(), "app.fnb, instruction 3: LOCK while memory 1 is locked.");
    begin();
    EMIT0(OP_NONBLOCKING);
    EMIT(OP_LOCK, 1);
    EMIT0(OP_END);
    CHECK_STR(loaded(), "app.fnb, instruction 3: memory 1 is still locked where this block ends.");
    begin();
    EMIT0(OP_NONBLOCKING);
    EMIT0(OP_END);
    EMIT(OP_LOCK, 1);
    EMIT(OP_WAIT, 1);
    CHECK_STR(loaded(), "app.fnb, instruction 4: WAIT while memory 1 is locked.");
    begin();
    EMIT(OP_LOCK, 1);
    EMIT(OP_IF, OP_COMPARE_AS(FNB_EQUALS, FNB_INTEGER), 1, 1);
    EMIT(OP_UNLOCK, 1);
    EMIT0(OP_END);
    CHECK_STR(loaded(), "app.fnb, instruction 3: memory 1 was locked outside this block.");

    /* A slot two contexts can use at once, and a free under a running block. */
    begin();
    EMIT0(OP_NONBLOCKING);
    EMIT(OP_ADD_INTEGER, 1, 1);
    EMIT0(OP_END);
    EMIT(OP_PRINT_INTEGER, 1);
    CHECK_STR(loaded(), "app.fnb, instruction 2: memory 1 can be used by another context at "
                        "the same time, and isn't locked.");
    begin();
    EMIT0(OP_NONBLOCKING);
    EMIT(OP_PRINT_INTEGER, 1);
    EMIT0(OP_END);
    EMIT(OP_MEMORY_FREE, 1);
    CHECK_STR(loaded(), "app.fnb, instruction 4: a block that uses memory 1 may still be "
                        "running.");
}

/* ---- Writing .festl back ---- */

static const char *reversed(const char *source)
{
    static char text[4096];
    char *festl = NULL;
    size_t festl_length = 0;
    FnbProgram program;
    text[0] = '\0';
    if (!compiles(source) || !fnb_load("app.fnb", fnb, fnb_length, &program, &diagnostics) ||
        !reverse_transpile("app.fnb", &program, &festl, &festl_length, &diagnostics)) {
        return "failed";
    }
    snprintf(text, sizeof text, "%.*s", (int)festl_length, festl);
    free(festl);
    /* What was written back compiles to the same bytes. */
    uint8_t *first = malloc(fnb_length);
    size_t first_length = fnb_length;
    if (first != NULL) {
        memcpy(first, fnb, fnb_length);
        static char again[4096];
        snprintf(again, sizeof again, "%s", text);
        CHECK(compiles(again));
        CHECK(fnb_length == first_length && fnb != NULL &&
              memcmp(fnb, first, first_length) == 0);
        free(first);
    }
    return text;
}

static void writing_back(void)
{
    /* FNB keeps no labels: a block some WAIT names gets one made from its
     * place among the blocks, and the others get none. One statement
     * follows on the line. */
    CHECK_STR(reversed("assign memory 1 as text\n"
                       "without blocking start\n"
                       "    print one\n"
                       "end\n"
                       "without blocking start saved\n"
                       "    lock memory 1\n"
                       "    set memory 1 to x\n"
                       "    unlock memory 1\n"
                       "end saved\n"
                       "without blocking start\n"
                       "end\n"
                       "without blocking start alone\n"
                       "    print two\n"
                       "end alone\n"
                       "wait for saved\n"
                       "wait for alone\n"),
              "assign memory 1 as text\n"
              "without blocking print one\n"
              "without blocking start block_2\n"
              "    lock memory 1\n"
              "    set memory 1 to x\n"
              "    unlock memory 1\n"
              "end block_2\n"
              "without blocking start\n"
              "end\n"
              "without blocking start block_4\n"
              "    print two\n"
              "end block_4\n"
              "wait for block_2\n"
              "wait for block_4\n");
    CHECK_STR(reversed("assign memory 1 as text\n"
                       "assign memory 2 as text\n"
                       "if 1 equals 1 then start\n"
                       "    without blocking start\n"
                       "        without blocking print deep\n"
                       "    end\n"
                       "end\n"
                       "else start\n"
                       "    without blocking print other\n"
                       "end\n"
                       "lock memory 1 and memory 2\n"
                       "unlock memory 2\n"
                       "unlock memory 1\n"),
              "assign memory 1 as text\n"
              "assign memory 2 as text\n"
              "if 1 equals 1 then start\n"
              "    without blocking start\n"
              "        without blocking print deep\n"
              "    end\n"
              "end\n"
              "else start\n"
              "    without blocking print other\n"
              "end\n"
              "lock memory 1 and memory 2\n"
              "unlock memory 2\n"
              "unlock memory 1\n");
}

/* ---- libfestrt: the queue of contexts ---- */

/* A stand-in for a coroutine: libfestrt resumes one through the function
 * its first word points to. */
typedef struct {
    void (*resume)(void *);
    FestContext *context;
    int step;
} Stand;

static char trace[256];
static Stand program_stand, worker_stand, reader_stand;
static int shared; /* what the lock is for */
static void *lock_list[1] = {&shared};
static FestText read_back;
static const char *pool_path = "build/test_contexts_pool.txt";

static void note(const char *what)
{
    size_t used = strlen(trace);
    snprintf(trace + used, sizeof trace - used, "%s ", what);
}

static void worker_resume(void *handle)
{
    Stand *stand = handle;
    note("worker-has-lock");
    festrt_unlock(stand->context, lock_list, 1);
    festrt_context_end(stand->context);
}

static void reader_resume(void *handle)
{
    Stand *stand = handle;
    if (stand->step++ == 0) {
        festrt_path_write_finish(stand->context, pool_path, strlen(pool_path), 0);
        note("written");
        festrt_path_read_start(stand->context, pool_path, strlen(pool_path), 0);
        return;
    }
    festrt_path_read_finish(stand->context, &read_back, pool_path, strlen(pool_path), 0);
    note("read");
    festrt_context_end(stand->context);
}

static void program_resume(void *handle)
{
    Stand *stand = handle;
    if (stand->step++ == 0) {
        note("worker-done");
        /* Both have ended, so nothing is waited for … */
        CHECK(!festrt_wait(stand->context, 7));
        /* … but the reader, a run of block 9, is still going. */
        CHECK(festrt_wait_all(stand->context));
        return;
    }
    note("all-done");
    festrt_context_end(stand->context);
}

static void stand_program(void)
{
    program_stand = (Stand){program_resume, NULL, 0};
    worker_stand = (Stand){worker_resume, NULL, 0};
    reader_stand = (Stand){reader_resume, NULL, 0};
    FestContext *program = festrt_context_start(NULL, &program_stand, 0);
    program_stand.context = program;
    CHECK(!festrt_wait(program, 7)); /* nothing started yet */
    CHECK(!festrt_wait_all(program));

    CHECK(!festrt_lock(program, lock_list, 1)); /* free, so taken at once */
    FestContext *worker = festrt_context_start(program, &worker_stand, 7);
    worker_stand.context = worker;
    CHECK(festrt_lock(worker, lock_list, 1)); /* held: the worker must pause */

    FestContext *reader = festrt_context_start(program, &reader_stand, 9);
    reader_stand.context = reader;
    char text[] = "from the pool";
    festrt_path_write_start(reader, pool_path, strlen(pool_path), text, strlen(text), false, 0);
    text[0] = 'X'; /* the pool writes its own copy */

    note("program-unlocks");
    festrt_unlock(program, lock_list, 1);
    CHECK(festrt_wait(program, 7)); /* the worker hasn't ended: the program pauses */
}

static int slot_a, slot_b;
static void *both_slots[2] = {&slot_a, &slot_b};
static void *only_a[1] = {&slot_a};
static void *only_b[1] = {&slot_b};
static Stand one_stand, two_stand;

static void two_resume(void *handle)
{
    Stand *stand = handle;
    note("two");
    festrt_unlock(stand->context, both_slots, 2);
    festrt_context_end(stand->context);
}

static void one_resume(void *handle)
{
    Stand *stand = handle;
    note("one");
    festrt_unlock(stand->context, only_a, 1);
    festrt_context_end(stand->context);
}

static void lock_program(void)
{
    one_stand = (Stand){one_resume, NULL, 0};
    two_stand = (Stand){two_resume, NULL, 0};
    FestContext *one = festrt_context_start(NULL, &one_stand, 0);
    FestContext *two = festrt_context_start(NULL, &two_stand, 0);
    FestContext *three = festrt_context_start(NULL, &two_stand, 0);
    one_stand.context = one;
    two_stand.context = two;
    CHECK(!festrt_lock(one, only_b, 1));
    CHECK(festrt_lock(two, both_slots, 2)); /* b is held, so a isn't taken either */
    CHECK(!festrt_lock(three, only_a, 1));  /* and a is still free */
    festrt_unlock(three, only_a, 1);
    festrt_context_end(three);
    festrt_unlock(one, only_b, 1);       /* now `two` holds both, and is ready */
    CHECK(festrt_lock(one, only_a, 1)); /* so `one` has to wait for it */
}

static void runtime(void)
{
    trace[0] = '\0';
    memset(&read_back, 0, sizeof read_back);
    festrt_run(stand_program, "app.fest", true);
    /* The worker got the lock when the program gave it up, and ran first;
     * the file work finished while the others went on. */
    CHECK_STR(trace, "program-unlocks worker-has-lock worker-done written read all-done ");
    CHECK(read_back.length == 13 && memcmp(read_back.data, "from the pool", 13) == 0);
    festrt_text_free(&read_back);

    /* The pool starts again for the next program. */
    trace[0] = '\0';
    festrt_run(stand_program, "app.fest", true);
    CHECK(read_back.length == 13);
    festrt_text_free(&read_back);

    /* Several slots are taken together or not at all, and those waiting
     * get theirs in the order they asked. */
    trace[0] = '\0';
    festrt_run(lock_program, "app.fest", true);
    CHECK_STR(trace, "two one ");
}

void test_contexts(void)
{
    phase_two();
    sharing();
    loader();
    writing_back();
    runtime();
    reset();
    fnb_writer_free(&writer);
}
