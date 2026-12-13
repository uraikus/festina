/* Groups of plain values, the loops over them and `stop loop`
 * (specification.md 3.19), through every pass. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "festkit_json.h"
#include "festrt.h"
#include "fnb.h"
#include "phase1.h"
#include "phase2.h"

static Diagnostics diagnostics;
static FnbWriter writer;
static uint8_t *bytes;
static size_t length;

/* ---- .fest to .festl ---- */

static void gives(const char *source, const char *expected)
{
    char *festl = NULL;
    size_t size = 0;
    diagnostics_free(&diagnostics);
    diagnostics_init(&diagnostics);
    CHECK(transpile_phase1("app.fest", source, strlen(source), &festl, &size, &diagnostics));
    for (size_t i = 0; i < diagnostics.count; i++) {
        fprintf(stderr, "    unexpected: %s\n", diagnostics.items[i]);
    }
    CHECK_STR(festl, expected);
    free(festl);
}

static void source_fails(const char *source, size_t line, const char *message)
{
    char expected[320];
    char *festl = NULL;
    size_t size = 0;
    diagnostics_free(&diagnostics);
    diagnostics_init(&diagnostics);
    bool ok = transpile_phase1("app.fest", source, strlen(source), &festl, &size, &diagnostics);
    snprintf(expected, sizeof expected, "app.fest, line %zu: %s", line, message);
    CHECK(!ok);
    CHECK(festl == NULL);
    CHECK(diagnostics.count == 1);
    CHECK_STR(diagnostics.count > 0 ? diagnostics.items[0] : NULL, expected);
    free(festl);
}

static void source_forms(void)
{
    gives("assign $names as a group of text\n"
          "Add Bob Smith to $names\n"
          "assign $n as an integer\n"
          "set $n to count of $names\n"
          "remove index $n of $names\n"
          "remove index 1 of $names\n"
          "print $names\n",
          "assign memory 1 as a group of text\n"
          "add Bob Smith to memory 1\n"
          "assign memory 2 as an integer\n"
          "set memory 2 to count of memory 1\n"
          "remove index get memory 2 as an integer of memory 1\n"
          "remove index 1 of memory 1\n"
          "print get memory 1 as a group\n");
    /* Every group says its item type, in the plural. */
    gives("assign $a as a group of integer\n"
          "assign $b as a group of Decimals\n"
          "assign $c as a group of boolean\n"
          "add 2 to $b\n"
          "add true to $c\n",
          "assign memory 1 as a group of integers\n"
          "assign memory 2 as a group of decimals\n"
          "assign memory 3 as a group of booleans\n"
          "add 2 to memory 2\n"
          "add true to memory 3\n");
    /* A loop has two slots of its own, numbered after every other slot:
     * `this` reads the first and `this index` the second. */
    gives("assign $names as a group of text\n"
          "for each text in $names do print this\n"
          "assign $last as an integer\n"
          "for each text in $names do start\n"
          "    set $last to this index\n"
          "    for each text in $names do start\n"
          "        if this equals 'x' then print this index\n"
          "    end\n"
          "    print this\n"
          "end\n",
          "assign memory 1 as a group of text\n"
          "for each text in memory 1 as memory 3 at memory 4 do print get memory 3 as text\n"
          "assign memory 2 as an integer\n"
          "for each text in memory 1 as memory 5 at memory 6 do start\n"
          "    set memory 2 to get memory 6 as an integer\n"
          "    for each text in memory 1 as memory 7 at memory 8 do start\n"
          "        if get memory 7 as text equals 'x' then print get memory 8 as an integer\n"
          "    end\n"
          "    print get memory 5 as text\n"
          "end\n");
    /* A label becomes how many loops out the loop is. */
    gives("assign $n as an integer\n"
          "while $n less than 3 do start Outer\n"
          "    while $n less than 2 do start inner\n"
          "        if $n equals 0 then stop loop\n"
          "        if $n equals 1 then stop loop INNER\n"
          "        stop loop outer\n"
          "    end inner\n"
          "    stop loop\n"
          "end outer\n",
          "assign memory 1 as an integer\n"
          "while get memory 1 as an integer less than 3 do start\n"
          "    while get memory 1 as an integer less than 2 do start\n"
          "        if get memory 1 as an integer equals 0 then stop loop\n"
          "        if get memory 1 as an integer equals 1 then stop loop\n"
          "        stop loop 2\n"
          "    end\n"
          "    stop loop\n"
          "end\n");
}

#define STOPPED                                                                          \
    "assign $n as an integer\nassign $seen as an integer\n"                               \
    "while $seen less than 3 do start\n"                                                  \
    "    without blocking start b\n        lock $n\n        add 1 to $n\n"                \
    "        unlock $n\n    end b\n"                                                      \
    "    lock $n\n    set $seen to $n\n    unlock $n\n"                                   \
    "    if $seen equals 1 then stop loop\n    wait for b\nend\n"

static void source_mistakes(void)
{
    source_fails("assign $g as a group\n", 1,
                 "say what the group holds, as in \"a group of text\": a group that takes its "
                 "type from its first item can't be transpiled yet.");
    source_fails("assign $g as a group of groups\n", 1,
                 "\"a group of groups\" can't be transpiled yet.");
    source_fails("assign $g as a group of integers\nadd Bob to $g\n", 2,
                 "$g is a group of integers, so it can't take text.");
    source_fails("assign $g as a group of integers\nadd 1.5 to $g\n", 2,
                 "$g is a group of integers, so it can't take a decimal.");
    source_fails("assign $g as a group of booleans\nadd 1 to $g\n", 2,
                 "$g is a group of booleans, so it can't take an integer.");
    source_fails("assign $g as a group of text\nassign $n as an integer\nadd $n to $g\n", 3,
                 "$g is a group of text, so it can't take an integer.");
    source_fails("assign $g as a group of text\nfor each integer in $g do print this\n", 2,
                 "$g is a group of text, not of integers.");
    source_fails("assign $g as a group of text\nfor each thing in $g do print this\n", 2,
                 "$g is a group of text, not of things.");
    source_fails("assign $g as a group of text\nfor each group in $g do print this\n", 2,
                 "\"for each group\" can't be transpiled yet.");
    source_fails("assign $g as a group of text\nfor each text $g do print this\n", 2,
                 "\"for each\" needs a type, \"in\" and a group, as in \"for each text in "
                 "$names do\".");
    source_fails("assign $n as an integer\nfor each integer in $n do print this\n", 2,
                 "\"for each\" needs a group, but $n is an integer.");
    source_fails("print this\n", 1,
                 "\"this\" is read inside a \"for each\" loop. If it is meant as text, put the "
                 "text in single quotes.");
    /* `this` ends with its loop. */
    source_fails("assign $g as a group of text\nfor each text in $g do print this\nprint this\n", 3,
                 "\"this\" is read inside a \"for each\" loop. If it is meant as text, put the "
                 "text in single quotes.");
    source_fails("assign $g as a group of text\nfor each text in $g do print this name\n", 2,
                 "\"this\" is text, and only a thing has properties.");
    source_fails("stop loop\n", 1, "\"stop loop\" has no loop around it.");
    source_fails("if 1 equals 1 then stop loop\n", 1, "\"stop loop\" has no loop around it.");
    source_fails("while 1 equals 1 do stop loop a b\n", 1,
                 "\"stop loop\" takes one label at most.");
    source_fails("while 1 equals 1 do start a\n    stop loop b\nend a\n", 2,
                 "no loop labeled \"b\" is around this line.");
    /* A block that runs on its own can't end a loop around it. */
    source_fails("while 1 equals 1 do start a\n    without blocking start b\n        stop loop a\n"
                 "    end b\nend a\n",
                 3, "no loop labeled \"a\" is around this line.");
    source_fails("while 1 equals 1 do start\n    without blocking stop loop\nend\n", 2,
                 "\"stop loop\" has no loop around it.");
    source_fails("assign $g as a group of text\nremove index x of $g\n", 2,
                 "\"remove index\" needs a whole number, such as 1 or an integer slot.");
    source_fails("assign $g as a group of text\nremove 1 of $g\n", 2,
                 "\"remove\" needs a place and a group, as in \"remove index 1 of $names\".");
    source_fails("assign $n as an integer\nremove index 1 of $n\n", 2,
                 "\"remove\" needs a group, but $n is an integer.");
    source_fails("assign $g as a group of text\nassign $t as text\nset $t to count of $g\n", 3,
                 "\"count of\" gives an integer, but $t is text.");
    source_fails("assign $n as an integer\nset $n to count of $n\n", 2,
                 "\"count of\" needs a group, but $n is an integer.");
    source_fails("assign $n as an integer\nset $n to count of\n", 2,
                 "\"count of\" needs one group, such as $names.");
    /* The rules a loop's group and a stop follow use the program's names. */
    source_fails("assign $g as a group of text\nfor each text in $g do add x to $g\n", 2,
                 "$g is being looped over, so it can't change here.");
    source_fails("assign $g as a group of text\nfor each text in $g do remove index 1 of $g\n", 2,
                 "$g is being looped over, so it can't change here.");
    /* A block started before a stop may still be running after the loop. */
    source_fails(STOPPED "add 1 to $n\n", 15,
                 "$n can be used by another context at the same time, so lock it first.");
    gives(STOPPED "lock $n\nadd 1 to $n\nunlock $n\n",
          "assign memory 1 as an integer\n"
          "assign memory 2 as an integer\n"
          "while get memory 2 as an integer less than 3 do start\n"
          "    without blocking start b\n"
          "        lock memory 1\n"
          "        add 1 to memory 1\n"
          "        unlock memory 1\n"
          "    end b\n"
          "    lock memory 1\n"
          "    set memory 2 to get memory 1 as an integer\n"
          "    unlock memory 1\n"
          "    if get memory 2 as an integer equals 1 then stop loop\n"
          "    wait for b\n"
          "end\n"
          "lock memory 1\n"
          "add 1 to memory 1\n"
          "unlock memory 1\n");
    source_fails("assign $t as text\nwhile 1 equals 1 do start\n    free $t\n"
                 "    if 1 equals 1 then stop loop\n    assign $t as text\nend\n",
                 4,
                 "$t isn't as it was when the loop began. Free it or assign it before \"stop "
                 "loop\".");
}

/* ---- .festl to FNB, and loading it ---- */

static void compiles(const char *festl)
{
    uint8_t *fnb = NULL;
    size_t fnb_length = 0;
    diagnostics_free(&diagnostics);
    diagnostics_init(&diagnostics);
    CHECK(transpile_phase2("app.festl", festl, strlen(festl), NULL, 0, &fnb, &fnb_length,
                           &diagnostics));
    /* Whatever phase 2 writes, the loader accepts. */
    FnbProgram program;
    CHECK(fnb != NULL && fnb_load("app.fnb", fnb, fnb_length, &program, &diagnostics));
    CHECK(diagnostics.count == 0);
    for (size_t i = 0; i < diagnostics.count; i++) {
        fprintf(stderr, "    unexpected: %s\n", diagnostics.items[i]);
    }
    free(fnb);
}

static void literal_fails(const char *festl, size_t line, const char *message)
{
    char expected[320];
    uint8_t *fnb = NULL;
    size_t fnb_length = 0;
    diagnostics_free(&diagnostics);
    diagnostics_init(&diagnostics);
    bool ok = transpile_phase2("app.festl", festl, strlen(festl), NULL, 0, &fnb, &fnb_length,
                               &diagnostics);
    snprintf(expected, sizeof expected, "app.festl, line %zu: %s", line, message);
    CHECK(!ok);
    CHECK(fnb == NULL);
    CHECK(diagnostics.count >= 1);
    CHECK_STR(diagnostics.count > 0 ? diagnostics.items[0] : NULL, expected);
    free(fnb);
}

#define GROUP "assign memory 1 as a group of text\n"
#define EACH "for each text in memory 1 as memory 2 at memory 3 do "

static void literal_forms(void)
{
    compiles(GROUP "add Bob to memory 1\nadd get HOME from env to memory 1\n"
                   "assign memory 4 as text\nadd get memory 4 as text to memory 1\n"
                   "assign memory 5 as an integer\nset memory 5 to count of memory 1\n"
                   "remove index 1 of memory 1\n"
                   "remove index get memory 5 as an integer of memory 1\n"
                   "print get memory 1 as a group\nclear memory 1\n");
    compiles("assign memory 1 as a group of decimals\nadd 2 to memory 1\nadd 2.5 to memory 1\n"
             "assign memory 2 as a group of booleans\nadd false to memory 2\n"
             "assign memory 3 as a group of integers\nadd -4 to memory 3\n"
             "for each decimal in memory 1 as memory 4 at memory 5 do print get memory 4 as a "
             "decimal\n"
             "for each boolean in memory 2 as memory 4 at memory 5 do print get memory 4 as a "
             "boolean\n"
             "for each integer in memory 3 as memory 4 at memory 5 do print get memory 5 as an "
             "integer\n");
    /* The loop's slots are free again after it, and a stop may leave an
     * outer loop from inside loops over groups. */
    compiles(GROUP EACH "start\n"
                        "    for each text in memory 1 as memory 4 at memory 5 do start\n"
                        "        if get memory 4 as text equals 'x' then stop loop 2\n"
                        "        stop loop\n"
                        "    end\n"
                        "end\n"
                        "assign memory 2 as an integer\nassign memory 3 as text\n");
    compiles("assign memory 1 as text\n"
             "while 1 equals 1 do start\n"
             "    free memory 1\n"
             "    assign memory 1 as text\n"
             "    if 1 equals 1 then stop loop\n"
             "end\n");
}

static void literal_mistakes(void)
{
    literal_fails("assign memory 1 as a group\n", 1,
                  ".festl says what a group holds, as in \"a group of text\".");
    literal_fails("assign memory 1 as a group of groups\n", 1,
                  "\"a group of groups\" can't be compiled yet.");
    literal_fails(GROUP "for each text in memory 1 do print x\n", 2,
                  ".festl writes \"for each <type> in memory 1 as memory 2 at memory 3 do\", "
                  "with text, integer, decimal, boolean or thing as the type.");
    literal_fails(GROUP "assign memory 2 as text\n" EACH "print x\n", 3,
                  "\"for each\" needs two slots of its own, not assigned, for the item and its "
                  "index.");
    literal_fails(GROUP "for each text in memory 1 as memory 2 at memory 2 do print x\n", 2,
                  "\"for each\" needs two slots of its own, not assigned, for the item and its "
                  "index.");
    literal_fails(GROUP "for each text in memory 1 as memory 1 at memory 2 do print x\n", 2,
                  "\"for each\" needs two slots of its own, not assigned, for the item and its "
                  "index.");
    literal_fails(GROUP "for each integer in memory 1 as memory 2 at memory 3 do print x\n", 2,
                  "memory 1 is a group of text, not of integers.");
    literal_fails("assign memory 1 as an integer\n" EACH "print x\n", 2,
                  "\"for each\" needs a group, but memory 1 is an integer.");
    /* The item and the index end with the loop. */
    literal_fails(GROUP EACH "print x\nprint get memory 2 as text\n", 3,
                  "memory 2 isn't assigned.");
    literal_fails(GROUP EACH "print x\nprint get memory 3 as an integer\n", 3,
                  "memory 3 isn't assigned.");
    literal_fails(GROUP EACH "free memory 2\n", 2,
                  "memory 2 is freed inside the loop, so it is missing when the loop repeats.");
    literal_fails("stop loop\n", 1, "\"stop loop\" has no loop around it.");
    literal_fails("while 1 equals 1 do stop loop 0\n", 1, "\"stop loop\" has no loop around it.");
    literal_fails("while 1 equals 1 do stop loop 2\n", 1, "\"stop loop\" has no loop around it.");
    literal_fails("while 1 equals 1 do stop loop x\n", 1,
                  ".festl writes \"stop loop\", or \"stop loop\" and how many loops out.");
    literal_fails("while 1 equals 1 do start\n    without blocking stop loop\nend\n", 2,
                  "\"stop loop\" has no loop around it.");
    literal_fails("while 1 equals 1 do start\n    assign memory 1 as text\n    stop loop\nend\n", 3,
                  "memory 1 isn't as it was when the loop began. Free it or assign it before "
                  "\"stop loop\".");
    literal_fails("assign memory 1 as text\nwhile 1 equals 1 do start\n    free memory 1\n"
                  "    if 1 equals 1 then stop loop\n    assign memory 1 as text\nend\n",
                  4,
                  "memory 1 isn't as it was when the loop began. Free it or assign it before "
                  "\"stop loop\".");
    /* A lock taken inside the loop would stay held. */
    literal_fails("assign memory 1 as an integer\nwhile 1 equals 1 do start\n    lock memory 1\n"
                  "    stop loop\nend\n",
                  4, "memory 1 is still locked where this block ends.");
    literal_fails("assign memory 1 as a group of integers\nadd x to memory 1\n", 2,
                  "memory 1 is a group of integers, so it can't take text.");
    literal_fails("assign memory 1 as a group of integers\nadd 1.5 to memory 1\n", 2,
                  "memory 1 is a group of integers, so it can't take a decimal.");
    literal_fails("assign memory 1 as a group of booleans\nadd 1 to memory 1\n", 2,
                  "memory 1 is a group of booleans, so it can't take an integer.");
    literal_fails(GROUP "assign memory 2 as an integer\nadd get memory 2 as an integer to memory "
                        "1\n",
                  3, "memory 1 is a group of text, so it can't take an integer.");
    literal_fails(GROUP "remove index x of memory 1\n", 2,
                  "\"remove index\" needs a whole number, such as 1 or an integer slot.");
    literal_fails(GROUP "remove index 1 of\n", 2,
                  "\"remove\" needs a place and a group, as in \"remove index 1 of memory 2\".");
    literal_fails(GROUP "assign memory 2 as text\nset memory 2 to count of memory 1\n", 3,
                  "\"count of\" gives an integer, but memory 2 is text.");
    literal_fails("assign memory 2 as an integer\nset memory 2 to count of memory 2\n", 2,
                  "\"count of\" needs a group, but memory 2 is an integer.");
    literal_fails(GROUP "set memory 1 to x\n", 2,
                  "a group takes its items one at a time, with \"add\".");
    literal_fails(GROUP EACH "add x to memory 1\n", 2,
                  "memory 1 is being looped over, so it can't change here.");
    literal_fails(GROUP EACH "free memory 1\n", 2,
                  "memory 1 is being looped over, so it can't change here.");
    literal_fails(GROUP EACH "clear memory 1\n", 2,
                  "memory 1 is being looped over, so it can't change here.");
    literal_fails(GROUP EACH "remove index 1 of memory 1\n", 2,
                  "memory 1 is being looped over, so it can't change here.");
    literal_fails(GROUP EACH "start\n    without blocking add x to memory 1\nend\n", 3,
                  "memory 1 is being looped over, so it can't change here.");
    literal_fails(GROUP "on request start\n    respond with get memory 1 as a group\nend\n", 3,
                  "\"respond with a group\" can't be compiled yet.");
}

/* ---- Files made by hand, as a hostile one might be ---- */

static void emit(unsigned opcode, unsigned flags, size_t count, const uint64_t *operands)
{
    fnb_emit(&writer, (uint16_t)opcode, (uint16_t)flags, operands, count);
}

#define EMIT(opcode, flags, ...)                                                         \
    emit(opcode, flags, sizeof((uint64_t[]){__VA_ARGS__}) / sizeof(uint64_t),            \
         (uint64_t[]){__VA_ARGS__})

#define ITEM(type) ((unsigned)(type) << FNB_GROUP_ITEM_SHIFT)

static void begin(void)
{
    fnb_writer_free(&writer);
    fnb_writer_init(&writer);
}

static bool load(uint32_t highest)
{
    free(bytes);
    bytes = NULL;
    fnb_use_slot(&writer, highest);
    CHECK(fnb_finish(&writer, &bytes, &length));
    diagnostics_free(&diagnostics);
    diagnostics_init(&diagnostics);
    FnbProgram program;
    return bytes != NULL && fnb_load("app.fnb", bytes, length, &program, &diagnostics);
}

static void loads(uint32_t highest)
{
    CHECK(load(highest));
    for (size_t i = 0; i < diagnostics.count; i++) {
        fprintf(stderr, "    unexpected: %s\n", diagnostics.items[i]);
    }
}

static void rejected(uint32_t highest, const char *message)
{
    CHECK(!load(highest));
    CHECK(diagnostics.count == 1);
    CHECK_STR(diagnostics.count > 0 ? diagnostics.items[0] : NULL, message);
}

/* assign memory 1 as a group of integers; open a loop over it. */
static void a_loop(void)
{
    begin();
    EMIT(OP_MEMORY_ASSIGN + FNB_GROUP, ITEM(FNB_INTEGER), 1);
    EMIT(OP_FOR_EACH, ITEM(FNB_INTEGER), 1, 2, 3);
}

static void loaded_files(void)
{
    a_loop();
    EMIT(OP_PRINT_INTEGER, 0, 2);
    EMIT(OP_PRINT_INTEGER, 0, 3);
    EMIT(OP_STOP_LOOP, 0, 1);
    emit(OP_END, 0, 0, NULL);
    EMIT(OP_GROUP_ADD + FNB_INTEGER, FNB_VALUE_CONSTANT, 1, 5);
    EMIT(OP_GROUP_REMOVE, FNB_VALUE_CONSTANT, 1, 1);
    EMIT(OP_PRINT_GROUP, 0, 1);
    loads(3);

    /* A group holds one of the four plain types. */
    begin();
    EMIT(OP_MEMORY_ASSIGN + FNB_GROUP, 0, 1);
    rejected(1, "app.fnb, instruction 0: the instruction is damaged.");
    begin();
    EMIT(OP_MEMORY_ASSIGN + FNB_GROUP, ITEM(FNB_FILE), 1);
    rejected(1, "app.fnb, instruction 0: the instruction is damaged.");

    /* The loop goes over what the group holds, with slots of its own. */
    begin();
    EMIT(OP_MEMORY_ASSIGN + FNB_GROUP, ITEM(FNB_INTEGER), 1);
    EMIT(OP_FOR_EACH, ITEM(FNB_TEXT), 1, 2, 3);
    emit(OP_END, 0, 0, NULL);
    rejected(3, "app.fnb, instruction 1: memory 1 is a group of an integer, but FOR_EACH goes "
                "over another type.");
    begin();
    EMIT(OP_MEMORY_ASSIGN + FNB_GROUP, ITEM(FNB_INTEGER), 1);
    EMIT(OP_FOR_EACH, ITEM(FNB_INTEGER), 1, 2, 2);
    emit(OP_END, 0, 0, NULL);
    rejected(2, "app.fnb, instruction 1: FOR_EACH needs two slots of its own for the item and "
                "the index.");
    begin();
    EMIT(OP_MEMORY_ASSIGN + FNB_GROUP, ITEM(FNB_INTEGER), 1);
    EMIT(OP_MEMORY_ASSIGN + FNB_INTEGER, 0, 2);
    EMIT(OP_FOR_EACH, ITEM(FNB_INTEGER), 1, 2, 3);
    emit(OP_END, 0, 0, NULL);
    rejected(3, "app.fnb, instruction 2: FOR_EACH needs two slots of its own for the item and "
                "the index.");
    begin();
    EMIT(OP_MEMORY_ASSIGN + FNB_INTEGER, 0, 1);
    EMIT(OP_FOR_EACH, ITEM(FNB_INTEGER), 1, 2, 3);
    emit(OP_END, 0, 0, NULL);
    CHECK(!load(3));

    /* The item is of the group's type, and gone after the loop. */
    a_loop();
    EMIT(OP_PRINT_TEXT, 0, 2);
    emit(OP_END, 0, 0, NULL);
    CHECK(!load(3));
    a_loop();
    emit(OP_END, 0, 0, NULL);
    EMIT(OP_PRINT_INTEGER, 0, 2);
    CHECK(!load(3));

    /* The group doesn't change while the loop goes over it. */
    a_loop();
    EMIT(OP_GROUP_ADD + FNB_INTEGER, FNB_VALUE_CONSTANT, 1, 5);
    emit(OP_END, 0, 0, NULL);
    rejected(3, "app.fnb, instruction 2: memory 1 is being looped over, and can't change here.");
    a_loop();
    EMIT(OP_GROUP_REMOVE, FNB_VALUE_CONSTANT, 1, 1);
    emit(OP_END, 0, 0, NULL);
    rejected(3, "app.fnb, instruction 2: memory 1 is being looped over, and can't change here.");
    a_loop();
    EMIT(OP_MEMORY_FREE, 0, 1);
    emit(OP_END, 0, 0, NULL);
    rejected(3, "app.fnb, instruction 2: memory 1 is being looped over, and can't change here.");

    /* What is added is what the group holds. */
    begin();
    EMIT(OP_MEMORY_ASSIGN + FNB_GROUP, ITEM(FNB_INTEGER), 1);
    EMIT(OP_GROUP_ADD + FNB_DECIMAL, FNB_VALUE_CONSTANT, 1, 5);
    rejected(1, "app.fnb, instruction 1: memory 1 is a group of an integer, but "
                "GROUP_ADD_DECIMAL adds a decimal.");

    /* STOP_LOOP names a loop that is open around it, in its own context. */
    begin();
    EMIT(OP_STOP_LOOP, 0, 0);
    rejected(0, "app.fnb, instruction 0: STOP_LOOP names no loop around it.");
    a_loop();
    EMIT(OP_STOP_LOOP, 0, 0);
    emit(OP_END, 0, 0, NULL);
    rejected(3, "app.fnb, instruction 2: STOP_LOOP names no loop around it.");
    a_loop();
    EMIT(OP_STOP_LOOP, 0, 2);
    emit(OP_END, 0, 0, NULL);
    rejected(3, "app.fnb, instruction 2: STOP_LOOP names no loop around it.");
    a_loop();
    emit(OP_NONBLOCKING, 0, 0, NULL);
    EMIT(OP_STOP_LOOP, 0, 1);
    emit(OP_END, 0, 0, NULL);
    emit(OP_END, 0, 0, NULL);
    rejected(3, "app.fnb, instruction 3: STOP_LOOP names no loop around it.");
    a_loop();
    emit(OP_END, 0, 0, NULL);
    EMIT(OP_STOP_LOOP, 0, 1);
    rejected(3, "app.fnb, instruction 3: STOP_LOOP names no loop around it.");

    /* A stop leaves the slots as the loop found them. */
    a_loop();
    EMIT(OP_MEMORY_ASSIGN + FNB_TEXT, 0, 4);
    EMIT(OP_STOP_LOOP, 0, 1);
    EMIT(OP_MEMORY_FREE, 0, 4);
    emit(OP_END, 0, 0, NULL);
    rejected(4, "app.fnb, instruction 3: memory 4 has a different state on each path.");
}

/* ---- The runtime ---- */

static void groups_at_run_time(void)
{
    FestGroup group = {NULL, 0, 0, 0, 0};
    FestText text = {NULL, 0, 0}, item = {NULL, 0, 0};
    int64_t index = 0;

    festrt_group_assign(&group, 1);
    festkit_json_group(&group, &text);
    CHECK(text.length == 2 && memcmp(text.data, "[]", 2) == 0);
    for (int i = 0; i < 100; i++) {
        char word[16];
        int size = snprintf(word, sizeof word, "w%d", i);
        festrt_group_add_text(&group, word, (uint64_t)size);
    }
    /* An item of the group itself can be added again, though growing
     * moves the items. */
    festrt_group_add_text(&group, ((FestText *)group.items)[0].data, 2);
    CHECK(festrt_group_count(&group) == 101);
    int seen = 0;
    while (festrt_group_next(&group, &index, &item, 1)) {
        seen++;
        CHECK(index == seen);
        CHECK(item.length >= 2 && item.data[0] == 'w');
    }
    CHECK(seen == 101);
    CHECK(item.length == 2 && memcmp(item.data, "w0", 2) == 0);
    /* A loop that expects another type gets nothing, rather than bytes of
     * the wrong shape. */
    index = 0;
    int64_t whole = 77;
    CHECK(!festrt_group_next(&group, &index, &whole, 2));
    CHECK(whole == 77 && index == 0);
    index = -1;
    CHECK(!festrt_group_next(&group, &index, &item, 1));
    /* Adding the wrong kind does nothing. */
    festrt_group_add_bits(&group, 5);
    CHECK(festrt_group_count(&group) == 101);

    festrt_group_remove(&group, 101, 0);
    festrt_group_remove(&group, 1, 0);
    CHECK(festrt_group_count(&group) == 99);
    index = 0;
    CHECK(festrt_group_next(&group, &index, &item, 1));
    CHECK(item.length == 2 && memcmp(item.data, "w1", 2) == 0);
    festrt_group_clear(&group);
    CHECK(group.items == NULL && group.count == 0 && group.capacity == 0);

    /* Assigning again starts empty, with the new type. */
    festrt_group_assign(&group, 2);
    festrt_group_add_bits(&group, (uint64_t)-3);
    festrt_group_add_bits(&group, 9);
    festrt_group_add_text(&group, "x", 1);
    CHECK(festrt_group_count(&group) == 2);
    index = 1;
    CHECK(festrt_group_next(&group, &index, &whole, 2) && whole == 9 && index == 2);
    text.length = 0;
    festkit_json_group(&group, &text);
    CHECK(text.length == 6 && memcmp(text.data, "[-3,9]", 6) == 0);

    festrt_group_assign(&group, 3);
    double values[3] = {1.5, -2.0, 1.0 / 0.0};
    for (int i = 0; i < 3; i++) {
        uint64_t bits;
        memcpy(&bits, &values[i], sizeof bits);
        festrt_group_add_bits(&group, bits);
    }
    text.length = 0;
    festkit_json_group(&group, &text);
    CHECK(text.length == 13 && memcmp(text.data, "[1.5,-2,null]", 13) == 0);

    festrt_group_assign(&group, 4);
    festrt_group_add_bits(&group, 1);
    festrt_group_add_bits(&group, 0);
    festrt_group_add_bits(&group, 256); /* anything but 0 is true */
    bool flag = false;
    index = 2;
    CHECK(festrt_group_next(&group, &index, &flag, 4) && flag);
    text.length = 0;
    festkit_json_group(&group, &text);
    CHECK(text.length == 17 && memcmp(text.data, "[true,false,true]", 17) == 0);

    /* Text goes out as a JSON string. */
    festrt_group_assign(&group, 1);
    festrt_group_add_text(&group, "a\"b\\c\n\r\t\x01z", 10);
    festrt_group_add_text(&group, "", 0);
    festrt_group_add_text(&group, "\xc3\xa9", 2);
    text.length = 0;
    festkit_json_group(&group, &text);
    const char *expected = "[\"a\\\"b\\\\c\\n\\r\\t\\u0001z\",\"\",\"\xc3\xa9\"]";
    CHECK(text.length == strlen(expected) && memcmp(text.data, expected, text.length) == 0);

    festrt_group_free(&group);
    festrt_group_free(&group); /* freeing what is empty does nothing */
    festrt_text_free(&text);
    festrt_text_free(&item);
}

void test_groups(void)
{
    diagnostics_init(&diagnostics);
    fnb_writer_init(&writer);
    source_forms();
    source_mistakes();
    literal_forms();
    literal_mistakes();
    loaded_files();
    groups_at_run_time();
    fnb_writer_free(&writer);
    diagnostics_free(&diagnostics);
    free(bytes);
    bytes = NULL;
}
