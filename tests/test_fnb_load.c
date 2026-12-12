/* Loading and verifying .fnb files (specification.md 5.5 and 5.7). */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "fnb.h"
#include "phase2.h"

static Diagnostics diagnostics;
static FnbWriter writer;
static uint8_t *bytes;
static size_t length;
static FnbProgram program;

static void begin(void)
{
    fnb_writer_free(&writer);
    fnb_writer_init(&writer);
}

static void emit(unsigned opcode, unsigned flags, size_t count, const uint64_t *operands)
{
    fnb_emit(&writer, (uint16_t)opcode, (uint16_t)flags, operands, count);
}

#define EMIT(opcode, flags, ...)                                                         \
    emit(opcode, flags, sizeof((uint64_t[]){__VA_ARGS__}) / sizeof(uint64_t),            \
         (uint64_t[]){__VA_ARGS__})

/* Builds the file; `highest` becomes the header's highest memory ID. */
static void finish(uint32_t highest)
{
    free(bytes);
    bytes = NULL;
    fnb_use_slot(&writer, highest);
    CHECK(fnb_finish(&writer, &bytes, &length));
}

static bool load(void)
{
    diagnostics_free(&diagnostics);
    diagnostics_init(&diagnostics);
    return bytes != NULL && fnb_load("app.fnb", bytes, length, &program, &diagnostics);
}

static void loads(void)
{
    CHECK(load());
    CHECK(diagnostics.count == 0);
    for (size_t i = 0; i < diagnostics.count; i++) {
        fprintf(stderr, "    unexpected: %s\n", diagnostics.items[i]);
    }
}

static void rejected(const char *message)
{
    CHECK(!load());
    CHECK(diagnostics.count == 1);
    CHECK_STR(diagnostics.count > 0 ? diagnostics.items[0] : NULL, message);
}

static void poke(size_t offset, uint64_t value, size_t size)
{
    for (size_t i = 0; i < size && bytes != NULL && offset + i < length; i++) {
        bytes[offset + i] = (uint8_t)(value >> (8 * i));
    }
}

static uint64_t bits(double value)
{
    uint64_t result;
    memcpy(&result, &value, sizeof result);
    return result;
}

/* assign memory 1 as an integer; set it to 5; print it. */
static void small_program(void)
{
    begin();
    EMIT(OP_MEMORY_ASSIGN + FNB_INTEGER, 0, 1);
    EMIT(OP_MEMORY_SET_INTEGER, FNB_VALUE_CONSTANT, 1, 5);
    EMIT(OP_PRINT_INTEGER, 0, 1);
    finish(1);
}

static void a_good_file(void)
{
    const char *festl = "assign memory 1 as an integer\n"
                        "assign memory 2 as text\n"
                        "assign memory 3 as a decimal\n"
                        "assign memory 4 as a boolean\n"
                        "set memory 1 to 32\n"
                        "set memory 2 to Héllo\n"
                        "set memory 3 to get memory 1 as an integer\n"
                        "add get memory 1 as an integer to memory 3\n"
                        "set memory 4 from get memory 2 as text\n"
                        "set memory 2 to block quote\n"
                        "{get memory 1 as an integer} and {get memory 4 as a boolean}\n"
                        "end quote\n"
                        "print get memory 2 as text\n"
                        "set memory 1 from input\n"
                        "free memory 2\n"
                        "assign memory 2 as a boolean\n"
                        "set memory 2 to true\n"
                        "clear memory 2\n";
    free(bytes);
    bytes = NULL;
    diagnostics_init(&diagnostics);
    CHECK(transpile_phase2("app.festl", festl, strlen(festl), NULL, 0, &bytes, &length,
                           &diagnostics));
    loads();
    CHECK(program.instruction_count == 16);
    CHECK(program.highest_id == 4);
    FnbInstruction set = fnb_instruction(&program, 5);
    CHECK(set.opcode == OP_MEMORY_SET_TEXT);
    CHECK(set.flags == FNB_VALUE_CONSTANT);
    CHECK(set.operand_count == 2);
    CHECK(fnb_operand(&set, 0) == 2);
    size_t text_length = 0;
    const char *text = fnb_constant_text(&program, fnb_operand(&set, 1), &text_length);
    CHECK(text != NULL && text_length == 6 && memcmp(text, "H\xC3\xA9llo", 6) == 0);
    CHECK_STR(fnb_opcode_name(OP_MEMORY_SET_INTEGER), "MEMORY_SET_INTEGER");
    CHECK_STR(fnb_opcode_name(0x0312), "CONVERT_TEXT_TO_INTEGER");
    CHECK_STR(fnb_opcode_name(OP_DIVIDE_DECIMAL), "DIVIDE_DECIMAL");
    CHECK_STR(fnb_opcode_name(0x7777), NULL);

    /* An empty program is a header and nothing else. */
    begin();
    finish(0);
    loads();
    CHECK(program.instruction_count == 0);
}

static void headers(void)
{
    small_program();
    loads();

    length = 40;
    rejected("app.fnb: this isn't an FNB file.");
    small_program();
    poke(0, 'X', 1);
    rejected("app.fnb: this isn't an FNB file.");

    small_program();
    poke(4, 1, 2);
    rejected("app.fnb: this is FNB version 1.1, and this festina reads version 0.1 and older.");
    small_program();
    poke(6, 2, 2);
    rejected("app.fnb: this is FNB version 0.2, and this festina reads version 0.1 and older.");
    small_program();
    poke(6, 0, 2); /* an older minor version is fine */
    loads();

    static const struct {
        size_t offset;
        uint64_t value;
        size_t size;
    } damage[] = {
        {8, 1, 4},     /* flags */
        {48, 1, 8},    /* reserved */
        {16, 64, 4},   /* instructions not at the header's end */
        {20, 35, 4},   /* not a whole number of instructions */
        {20, 4800, 4}, /* instructions past the end of the file */
        {24, 60, 4},   /* operands overlap the instructions */
        {24, 100, 4},  /* operands off the 8-byte boundary */
        {28, 12, 4},   /* not a whole number of operands */
        {32, 4000, 4}, /* constant data outside the file */
        {36, 9, 4},    /* constant data runs past the end */
        {40, 8, 4},    /* debug metadata inside the header */
    };
    for (size_t i = 0; i < sizeof damage / sizeof damage[0]; i++) {
        small_program();
        poke(damage[i].offset, damage[i].value, damage[i].size);
        rejected("app.fnb: the header is damaged.");
    }
}

static void instructions(void)
{
    begin();
    EMIT(0x7777, 0, 1);
    finish(1);
    rejected("app.fnb, instruction 0: unknown opcode 0x7777.");

    /* Types the build has no handler for yet. */
    begin();
    EMIT(OP_MEMORY_ASSIGN + FNB_THING, 0, 1);
    finish(1);
    rejected("app.fnb, instruction 0: unknown opcode 0x0106.");
    begin();
    EMIT(OP_CONVERT_PAIR(FNB_BOOLEAN, FNB_INTEGER), 0, 1, 2);
    finish(2);
    rejected("app.fnb, instruction 0: unknown opcode 0x0342.");

    small_program();
    poke(56 + 12 + 10, 1, 2); /* instruction 1's reserved field */
    rejected("app.fnb, instruction 1: the instruction is damaged.");
    small_program();
    poke(56 + 24 + 2, FNB_VALUE_CONSTANT, 2); /* print takes no constant */
    rejected("app.fnb, instruction 2: the instruction is damaged.");
    small_program();
    poke(56 + 12 + 2, 0x8001, 2);
    rejected("app.fnb, instruction 1: the instruction is damaged.");

    begin();
    EMIT(OP_MEMORY_ASSIGN + FNB_INTEGER, 0, 1);
    EMIT(OP_ADD_INTEGER, FNB_VALUE_WIDEN, 1, 1); /* widening is for decimals */
    finish(1);
    rejected("app.fnb, instruction 1: the instruction is damaged.");
    begin();
    EMIT(OP_MEMORY_ASSIGN + FNB_DECIMAL, 0, 1);
    EMIT(OP_ADD_DECIMAL, FNB_VALUE_WIDEN | FNB_VALUE_CONSTANT, 1, bits(1.0));
    finish(1);
    rejected("app.fnb, instruction 1: the instruction is damaged.");

    small_program();
    poke(56 + 12 + 4, 50, 4); /* instruction 1's first operand */
    rejected("app.fnb, instruction 1: its operands lie outside the file.");
    small_program();
    poke(56 + 24 + 8, 2, 2); /* instruction 2 claims a second operand */
    rejected("app.fnb, instruction 2: its operands lie outside the file.");

    begin();
    EMIT(OP_MEMORY_ASSIGN + FNB_INTEGER, 0, 1, 1);
    finish(1);
    rejected("app.fnb, instruction 0: MEMORY_ASSIGN_INTEGER has the wrong number of operands.");
    begin();
    EMIT(OP_MEMORY_ASSIGN + FNB_INTEGER, 0, 1);
    EMIT(OP_MEMORY_SET_INTEGER, FNB_VALUE_CONSTANT, 1);
    finish(1);
    rejected("app.fnb, instruction 1: MEMORY_SET_INTEGER has the wrong number of operands.");
    begin();
    EMIT(OP_MEMORY_ASSIGN + FNB_TEXT, 0, 1);
    EMIT(OP_MEMORY_SET_TEXT_PARTS, 0, 1, FNB_TEXT);
    finish(1);
    rejected("app.fnb, instruction 1: MEMORY_SET_TEXT_PARTS has the wrong number of operands.");
    begin();
    fnb_emit(&writer, OP_PRINT_TEXT_PARTS, 0, NULL, 0);
    finish(0);
    rejected("app.fnb, instruction 0: PRINT_TEXT_PARTS has the wrong number of operands.");
}

static void slots(void)
{
    small_program();
    poke(12, 0, 4); /* the header says no slots */
    rejected("app.fnb, instruction 0: memory 1 is no slot of this file.");

    begin();
    EMIT(OP_MEMORY_ASSIGN + FNB_INTEGER, 0, 0);
    finish(1);
    rejected("app.fnb, instruction 0: memory 0 is no slot of this file.");
    begin();
    EMIT(OP_MEMORY_ASSIGN + FNB_INTEGER, 0, UINT64_C(0x100000001));
    finish(1);
    rejected("app.fnb, instruction 0: memory 4294967297 is no slot of this file.");

    begin();
    EMIT(OP_PRINT_INTEGER, 0, 1);
    finish(1);
    rejected("app.fnb, instruction 0: memory 1 isn't assigned.");
    begin();
    EMIT(OP_MEMORY_ASSIGN + FNB_INTEGER, 0, 1);
    EMIT(OP_MEMORY_FREE, 0, 1);
    EMIT(OP_PRINT_INTEGER, 0, 1);
    finish(1);
    rejected("app.fnb, instruction 2: memory 1 isn't assigned.");
    begin();
    EMIT(OP_MEMORY_ASSIGN + FNB_INTEGER, 0, 1);
    EMIT(OP_MEMORY_SET_INTEGER, 0, 1, 2);
    finish(2);
    rejected("app.fnb, instruction 1: memory 2 isn't assigned.");
    begin();
    EMIT(OP_MEMORY_CLEAR, 0, 1);
    finish(1);
    rejected("app.fnb, instruction 0: memory 1 isn't assigned.");

    begin();
    EMIT(OP_MEMORY_ASSIGN + FNB_TEXT, 0, 2);
    EMIT(OP_MEMORY_SET_INTEGER, FNB_VALUE_CONSTANT, 2, 5);
    finish(2);
    rejected("app.fnb, instruction 1: memory 2 is text, but MEMORY_SET_INTEGER needs an "
             "integer.");
    begin();
    EMIT(OP_MEMORY_ASSIGN + FNB_INTEGER, 0, 1);
    EMIT(OP_MEMORY_ASSIGN + FNB_DECIMAL, 0, 2);
    EMIT(OP_MEMORY_SET_INTEGER, 0, 1, 2);
    finish(2);
    rejected("app.fnb, instruction 2: memory 2 is a decimal, but MEMORY_SET_INTEGER needs an "
             "integer.");
    begin();
    EMIT(OP_MEMORY_ASSIGN + FNB_BOOLEAN, 0, 1);
    EMIT(OP_PRINT_TEXT, 0, 1);
    finish(1);
    rejected("app.fnb, instruction 1: memory 1 is a boolean, but PRINT_TEXT needs text.");
    begin();
    EMIT(OP_MEMORY_ASSIGN + FNB_INTEGER, 0, 1);
    EMIT(OP_MEMORY_ASSIGN + FNB_BOOLEAN, 0, 2);
    EMIT(OP_CONVERT_PAIR(FNB_TEXT, FNB_INTEGER), 0, 1, 2);
    finish(2);
    rejected("app.fnb, instruction 2: memory 2 is a boolean, but CONVERT_TEXT_TO_INTEGER needs "
             "text.");
    begin();
    EMIT(OP_MEMORY_ASSIGN + FNB_DECIMAL, 0, 1);
    EMIT(OP_ADD_DECIMAL, FNB_VALUE_WIDEN, 1, 1); /* a widened value is an integer slot */
    finish(1);
    rejected("app.fnb, instruction 1: memory 1 is a decimal, but ADD_DECIMAL needs an "
             "integer.");
    begin();
    EMIT(OP_MEMORY_ASSIGN + FNB_TEXT, 0, 1);
    EMIT(OP_MEMORY_ASSIGN + FNB_INTEGER, 0, 2);
    EMIT(OP_MEMORY_SET_TEXT_PARTS, 0, 1, FNB_BOOLEAN, 2);
    finish(2);
    rejected("app.fnb, instruction 2: memory 2 is an integer, but MEMORY_SET_TEXT_PARTS needs "
             "a boolean.");

    /* A slot can be assigned again as another type after it is freed. */
    begin();
    EMIT(OP_MEMORY_ASSIGN + FNB_INTEGER, 0, 1);
    EMIT(OP_MEMORY_FREE, 0, 1);
    EMIT(OP_MEMORY_ASSIGN + FNB_TEXT, 0, 1);
    EMIT(OP_PRINT_TEXT, 0, 1);
    finish(1);
    loads();
}

static void constants(void)
{
    begin();
    EMIT(OP_PRINT_TEXT_CONSTANT, 0, ((uint64_t)5 << 32) | 0);
    finish(0);
    rejected("app.fnb, instruction 0: its text lies outside the file.");
    begin();
    uint64_t hello = fnb_text(&writer, "hello", 5);
    EMIT(OP_PRINT_TEXT_CONSTANT, 0, hello + 3);
    finish(0);
    rejected("app.fnb, instruction 0: its text lies outside the file.");

    static const char *const bad[] = {"\xFF", "a\x80", "\xC3", "\xC0\xAF", "\xED\xA0\x80",
                                      "\xF4\x90\x80\x80", "\xE2\x82"};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        begin();
        EMIT(OP_PRINT_TEXT_CONSTANT, 0, fnb_text(&writer, bad[i], strlen(bad[i])));
        finish(0);
        rejected("app.fnb, instruction 0: its text isn't valid UTF-8.");
    }
    begin();
    const char *good = "caf\xC3\xA9 \xE2\x82\xAC \xF0\x9F\x99\x82";
    EMIT(OP_PRINT_TEXT_CONSTANT, 0, fnb_text(&writer, good, strlen(good)));
    EMIT(OP_PRINT_TEXT_CONSTANT, 0, fnb_text(&writer, "", 0));
    finish(0);
    loads();

    begin();
    EMIT(OP_MEMORY_ASSIGN + FNB_BOOLEAN, 0, 1);
    EMIT(OP_MEMORY_SET_BOOLEAN, FNB_VALUE_CONSTANT, 1, 2);
    finish(1);
    rejected("app.fnb, instruction 1: its constant is damaged.");
    begin();
    EMIT(OP_MEMORY_ASSIGN + FNB_DECIMAL, 0, 1);
    EMIT(OP_MEMORY_SET_DECIMAL, FNB_VALUE_CONSTANT, 1, bits(NAN));
    finish(1);
    rejected("app.fnb, instruction 1: its constant is damaged.");
    begin();
    EMIT(OP_MEMORY_ASSIGN + FNB_DECIMAL, 0, 1);
    EMIT(OP_MULTIPLY_DECIMAL, FNB_VALUE_CONSTANT, 1, bits(INFINITY));
    finish(1);
    rejected("app.fnb, instruction 1: its constant is damaged.");
    begin();
    EMIT(OP_PRINT_TEXT_PARTS, 0, 9, 1);
    finish(1);
    rejected("app.fnb, instruction 0: its constant is damaged.");
    begin();
    EMIT(OP_MEMORY_ASSIGN + FNB_INTEGER, 0, 1);
    EMIT(OP_CONVERT_PAIR(FNB_TEXT, FNB_INTEGER), FNB_VALUE_CONSTANT, 1, (uint64_t)9 << 32);
    finish(1);
    rejected("app.fnb, instruction 1: its text lies outside the file.");
}

/* No damage may crash the loader or make it read outside the file: every
 * byte is changed two ways, and the file is cut at every length. The
 * sanitizers do the checking. */
#define GREATER_INTEGER OP_COMPARE_AS(FNB_GREATER_THAN, FNB_INTEGER)

/* Two integer slots and a text slot, assigned. */
static void three_slots(void)
{
    begin();
    EMIT(OP_MEMORY_ASSIGN + FNB_INTEGER, 0, 1);
    EMIT(OP_MEMORY_ASSIGN + FNB_INTEGER, 0, 2);
    EMIT(OP_MEMORY_ASSIGN + FNB_TEXT, 0, 3);
}

static void none(unsigned opcode)
{
    emit(opcode, 0, 0, NULL);
}

static void blocks(void)
{
    three_slots();
    EMIT(OP_IF, 0, GREATER_INTEGER, 1, 2, GREATER_INTEGER | FNB_RIGHT_CONSTANT, 2, 7);
    EMIT(OP_PRINT_INTEGER, 0, 1);
    none(OP_ELSE);
    EMIT(OP_WHILE, 0, OP_COMPARE_AS(FNB_LESS_THAN, FNB_DECIMAL) | FNB_LEFT_WIDEN |
                          FNB_RIGHT_CONSTANT,
         1, bits(2.5));
    EMIT(OP_ADD_INTEGER, FNB_VALUE_CONSTANT, 1, 1);
    none(OP_END);
    none(OP_END);
    finish(3);
    loads();

    three_slots();
    none(OP_ELSE);
    finish(3);
    rejected("app.fnb, instruction 3: ELSE has no IF to belong to.");

    three_slots();
    EMIT(OP_IF, 0, GREATER_INTEGER, 1, 2);
    none(OP_ELSE);
    none(OP_ELSE);
    finish(3);
    rejected("app.fnb, instruction 5: ELSE has no IF to belong to.");

    three_slots();
    EMIT(OP_WHILE, 0, GREATER_INTEGER, 1, 2);
    none(OP_ELSE);
    finish(3);
    rejected("app.fnb, instruction 4: ELSE has no IF to belong to.");

    three_slots();
    none(OP_END);
    finish(3);
    rejected("app.fnb, instruction 3: END has nothing to close.");

    three_slots();
    EMIT(OP_IF, 0, GREATER_INTEGER, 1, 2);
    finish(3);
    rejected("app.fnb: a block is never closed.");

    three_slots();
    EMIT(OP_IF, 0, GREATER_INTEGER, 1);
    finish(3);
    rejected("app.fnb, instruction 3: IF has the wrong number of operands.");

    three_slots();
    EMIT(OP_END, 0, 1);
    finish(3);
    rejected("app.fnb, instruction 3: END has the wrong number of operands.");
}

static void damaged_condition(uint64_t comparison, uint64_t left, uint64_t right,
                              const char *reason)
{
    char message[160];
    three_slots();
    EMIT(OP_IF, 0, comparison, left, right);
    none(OP_END);
    finish(3);
    snprintf(message, sizeof message, "app.fnb, instruction 3: %s", reason);
    rejected(message);
}

static void conditions(void)
{
    const char *damaged = "its condition is damaged.";
    damaged_condition(OP_ADD_INTEGER, 1, 2, damaged);          /* no comparison opcode */
    damaged_condition(OP_COMPARE_AS(0, FNB_INTEGER), 1, 2, damaged);
    damaged_condition(OP_COMPARE_AS(7, FNB_INTEGER), 1, 2, damaged);
    damaged_condition(OP_COMPARE_AS(FNB_EQUALS, 0), 1, 2, damaged);
    damaged_condition(OP_COMPARE_AS(FNB_EQUALS, FNB_FILE), 1, 2, damaged);
    damaged_condition(OP_COMPARE_AS(FNB_LESS_THAN, FNB_BOOLEAN), 1, 2, damaged);
    damaged_condition(GREATER_INTEGER | (UINT64_C(1) << 20), 1, 2, damaged);
    damaged_condition(GREATER_INTEGER | (UINT64_C(1) << 40), 1, 2, damaged);
    damaged_condition(GREATER_INTEGER | FNB_LEFT_WIDEN, 1, 2, damaged); /* nothing to widen to */
    damaged_condition(OP_COMPARE_AS(FNB_EQUALS, FNB_DECIMAL) | FNB_RIGHT_WIDEN |
                          FNB_RIGHT_CONSTANT | FNB_LEFT_WIDEN,
                      1, 2, damaged);
    damaged_condition(GREATER_INTEGER, 1, 3,
                      "memory 3 is text, but IF needs an integer.");
    damaged_condition(GREATER_INTEGER, 1, 9, "memory 9 is no slot of this file.");
    damaged_condition(OP_COMPARE_AS(FNB_EQUALS, FNB_DECIMAL) | FNB_LEFT_WIDEN, 3, 1,
                      "memory 3 is text, but IF needs an integer.");
    damaged_condition(OP_COMPARE_AS(FNB_EQUALS, FNB_TEXT) | FNB_RIGHT_CONSTANT, 3,
                      (uint64_t)9999 << 32, "its text lies outside the file.");
    damaged_condition(OP_COMPARE_AS(FNB_EQUALS, FNB_BOOLEAN) | FNB_LEFT_CONSTANT |
                          FNB_RIGHT_CONSTANT,
                      1, 2, "its constant is damaged.");
    damaged_condition(OP_COMPARE_AS(FNB_EQUALS, FNB_DECIMAL) | FNB_LEFT_CONSTANT |
                          FNB_RIGHT_CONSTANT,
                      bits(1.0), bits(NAN), "its constant is damaged.");
}

static void states_across_blocks(void)
{
    /* Assigned in one branch only, then used. */
    three_slots();
    EMIT(OP_IF, 0, GREATER_INTEGER, 1, 2);
    EMIT(OP_MEMORY_ASSIGN + FNB_TEXT, 0, 4);
    none(OP_END);
    EMIT(OP_PRINT_TEXT, 0, 4);
    finish(4);
    rejected("app.fnb, instruction 6: memory 4 might not be assigned here.");

    three_slots();
    EMIT(OP_IF, 0, GREATER_INTEGER, 1, 2);
    EMIT(OP_MEMORY_ASSIGN + FNB_TEXT, 0, 4);
    none(OP_END);
    EMIT(OP_MEMORY_ASSIGN + FNB_TEXT, 0, 4);
    finish(4);
    rejected("app.fnb, instruction 6: memory 4 might already be assigned here.");

    three_slots();
    EMIT(OP_MEMORY_ASSIGN + FNB_TEXT, 0, 3);
    finish(3);
    rejected("app.fnb, instruction 3: memory 3 is already assigned.");

    /* Assigned in both branches, with one type: fine. With two: not. */
    three_slots();
    EMIT(OP_IF, 0, GREATER_INTEGER, 1, 2);
    EMIT(OP_MEMORY_ASSIGN + FNB_TEXT, 0, 4);
    none(OP_ELSE);
    EMIT(OP_MEMORY_ASSIGN + FNB_TEXT, 0, 4);
    none(OP_END);
    EMIT(OP_PRINT_TEXT, 0, 4);
    finish(4);
    loads();

    three_slots();
    EMIT(OP_IF, 0, GREATER_INTEGER, 1, 2);
    EMIT(OP_MEMORY_ASSIGN + FNB_TEXT, 0, 4);
    none(OP_ELSE);
    EMIT(OP_MEMORY_ASSIGN + FNB_BOOLEAN, 0, 4);
    none(OP_END);
    finish(4);
    rejected("app.fnb, instruction 7: memory 4 has a different state on each path.");

    /* A loop body must leave each slot as it found it. */
    three_slots();
    EMIT(OP_WHILE, 0, GREATER_INTEGER, 1, 2);
    EMIT(OP_MEMORY_ASSIGN + FNB_TEXT, 0, 4);
    none(OP_END);
    finish(4);
    rejected("app.fnb, instruction 5: memory 4 has a different state on each path.");

    three_slots();
    EMIT(OP_WHILE, 0, GREATER_INTEGER, 1, 2);
    EMIT(OP_MEMORY_FREE, 0, 3);
    none(OP_END);
    finish(3);
    rejected("app.fnb, instruction 5: memory 3 has a different state on each path.");

    three_slots();
    EMIT(OP_WHILE, 0, GREATER_INTEGER, 1, 2);
    EMIT(OP_MEMORY_ASSIGN + FNB_TEXT, 0, 4);
    EMIT(OP_MEMORY_FREE, 0, 4);
    none(OP_END);
    finish(4);
    loads();

    /* Deep nesting costs memory in proportion, and nothing more. */
    three_slots();
    for (int i = 0; i < 5000; i++) {
        EMIT(OP_IF, 0, GREATER_INTEGER, 1, 2);
    }
    EMIT(OP_MEMORY_FREE, 0, 3);
    for (int i = 0; i < 5000; i++) {
        none(OP_END);
    }
    finish(3);
    loads();
}

static void files(void)
{
    uint64_t path;
#define FILE_PROGRAM(uses)                                                               \
    begin();                                                                             \
    path = fnb_text(&writer, "notes.txt", 9);                                            \
    EMIT(OP_MEMORY_ASSIGN + FNB_TEXT, 0, 1);                                             \
    EMIT(OP_MEMORY_ASSIGN + FNB_FILE, uses, 2);                                          \
    EMIT(OP_MEMORY_SET_FILE, FNB_VALUE_CONSTANT, 2, path)

    FILE_PROGRAM(FNB_FILE_READ | FNB_FILE_WRITE | FNB_FILE_APPEND);
    EMIT(OP_CONVERT_PAIR(FNB_FILE, FNB_TEXT), 0, 1, 2);
    EMIT(OP_CONVERT_PAIR(FNB_TEXT, FNB_FILE), 0, 2, 1);
    EMIT(OP_FILE_AS(FNB_WRITE, FNB_TEXT), 0, 2, 1);
    EMIT(OP_FILE_AS(FNB_APPEND, FNB_TEXT), FNB_VALUE_CONSTANT, path, 1);
    EMIT(OP_READ_FILE_TEXT, 0, 1, path);
    EMIT(OP_MEMORY_ASSIGN + FNB_FILE, 0, 3);
    EMIT(OP_MEMORY_SET_FILE, 0, 3, 2);
    EMIT(OP_MEMORY_CLEAR, 0, 2);
    finish(3);
    loads();

    /* A handle can only be used the way its assign opened it. */
    FILE_PROGRAM(FNB_FILE_WRITE);
    EMIT(OP_CONVERT_PAIR(FNB_FILE, FNB_TEXT), 0, 1, 2);
    finish(2);
    rejected("app.fnb, instruction 3: memory 2 isn't opened for reading.");
    FILE_PROGRAM(FNB_FILE_READ);
    EMIT(OP_FILE_AS(FNB_WRITE, FNB_TEXT), 0, 2, 1);
    finish(2);
    rejected("app.fnb, instruction 3: memory 2 isn't opened for writing.");
    FILE_PROGRAM(FNB_FILE_WRITE);
    EMIT(OP_FILE_AS(FNB_APPEND, FNB_TEXT), 0, 2, 1);
    finish(2);
    rejected("app.fnb, instruction 3: memory 2 isn't opened for appending.");

    /* Only a file assign has those flags, and only those. */
    begin();
    EMIT(OP_MEMORY_ASSIGN + FNB_TEXT, FNB_FILE_READ, 1);
    finish(1);
    rejected("app.fnb, instruction 0: the instruction is damaged.");
    begin();
    EMIT(OP_MEMORY_ASSIGN + FNB_FILE, 0x0800, 1);
    finish(1);
    rejected("app.fnb, instruction 0: the instruction is damaged.");

    FILE_PROGRAM(FNB_FILE_WRITE);
    EMIT(OP_FILE_AS(FNB_WRITE, FNB_TEXT), 0, 1, 1);
    finish(2);
    rejected("app.fnb, instruction 3: memory 1 is text, but WRITE_TEXT needs a file.");
    FILE_PROGRAM(FNB_FILE_WRITE);
    EMIT(OP_FILE_AS(FNB_WRITE, FNB_INTEGER), 0, 2, 1);
    finish(2);
    rejected("app.fnb, instruction 3: memory 1 is text, but WRITE_INTEGER needs an integer.");
    FILE_PROGRAM(FNB_FILE_WRITE);
    EMIT(OP_FILE_AS(FNB_WRITE, FNB_FILE), 0, 2, 2);
    finish(2);
    rejected("app.fnb, instruction 3: unknown opcode 0x0515.");
    FILE_PROGRAM(FNB_FILE_WRITE);
    EMIT(OP_FILE_AS(FNB_WRITE, FNB_TEXT), FNB_VALUE_CONSTANT, (uint64_t)500 << 32, 1);
    finish(2);
    rejected("app.fnb, instruction 3: its text lies outside the file.");
    FILE_PROGRAM(FNB_FILE_WRITE);
    EMIT(OP_READ_FILE_TEXT, 0, 2, path);
    finish(2);
    rejected("app.fnb, instruction 3: memory 2 is a file, but READ_FILE_TEXT needs text.");
    FILE_PROGRAM(FNB_FILE_WRITE);
    EMIT(OP_READ_FILE_TEXT, 0, 1);
    finish(2);
    rejected("app.fnb, instruction 3: READ_FILE_TEXT has the wrong number of operands.");
    FILE_PROGRAM(FNB_FILE_WRITE);
    EMIT(OP_PRINT_TEXT_PARTS, 0, FNB_FILE, 2);
    finish(2);
    rejected("app.fnb, instruction 3: its constant is damaged.");

    /* Handles that meet where branches join must open the same way. */
    begin();
    EMIT(OP_MEMORY_ASSIGN + FNB_INTEGER, 0, 1);
    EMIT(OP_IF, 0, OP_COMPARE_AS(FNB_EQUALS, FNB_INTEGER), 1, 1);
    EMIT(OP_MEMORY_ASSIGN + FNB_FILE, FNB_FILE_READ, 2);
    none(OP_ELSE);
    EMIT(OP_MEMORY_ASSIGN + FNB_FILE, FNB_FILE_WRITE, 2);
    none(OP_END);
    finish(2);
    rejected("app.fnb, instruction 5: memory 2 has a different state on each path.");
#undef FILE_PROGRAM
}

static void environment(void)
{
    uint64_t name;
#define ENV_PROGRAM()                                                                    \
    begin();                                                                             \
    name = fnb_text(&writer, "HOME", 4);                                                 \
    EMIT(OP_MEMORY_ASSIGN + FNB_TEXT, 0, 1);                                             \
    EMIT(OP_MEMORY_ASSIGN + FNB_INTEGER, 0, 2)
    uint64_t left_env = (uint64_t)FNB_SOURCE_ENV << FNB_LEFT_SOURCE_SHIFT;
    uint64_t right_env = (uint64_t)FNB_SOURCE_ENV << FNB_RIGHT_SOURCE_SHIFT;
    uint64_t equals_text = OP_COMPARE_AS(FNB_EQUALS, FNB_TEXT);

    ENV_PROGRAM();
    EMIT(OP_MEMORY_SET_TEXT, FNB_VALUE_FROM_ENV, 1, name);
    EMIT(OP_CONVERT_PAIR(FNB_TEXT, FNB_INTEGER), FNB_VALUE_FROM_ENV, 2, name);
    EMIT(OP_PRINT_TEXT, FNB_VALUE_FROM_ENV, name);
    EMIT(OP_IF, 0, OP_ENV_HAS, name, 0, OP_INPUT_REMAINS, 0, 0, equals_text | left_env, name, 1,
         equals_text | left_env | right_env, name, name);
    none(OP_END);
    finish(2);
    loads();

    const char *damaged = "app.fnb, instruction 2: the instruction is damaged.";
    ENV_PROGRAM();
    EMIT(OP_MEMORY_SET_TEXT, FNB_VALUE_FROM_ENV | FNB_VALUE_CONSTANT, 1, name);
    finish(2);
    rejected(damaged); /* from the environment and a constant at once */
    ENV_PROGRAM();
    EMIT(OP_MEMORY_SET_INTEGER, FNB_VALUE_FROM_ENV, 2, name);
    finish(2);
    rejected(damaged); /* a variable is text */
    ENV_PROGRAM();
    EMIT(OP_PRINT_INTEGER, FNB_VALUE_FROM_ENV, name);
    finish(2);
    rejected(damaged);
    ENV_PROGRAM();
    EMIT(OP_MEMORY_SET_TEXT, 0x20, 1, name);
    finish(2);
    rejected(damaged); /* a source that doesn't exist */
    ENV_PROGRAM();
    EMIT(OP_MEMORY_SET_TEXT, FNB_VALUE_FROM_ENV, 1, (uint64_t)900 << 32);
    finish(2);
    rejected("app.fnb, instruction 2: its text lies outside the file.");
    ENV_PROGRAM();
    EMIT(OP_PRINT_TEXT, FNB_VALUE_FROM_ENV, (uint64_t)900 << 32);
    finish(2);
    rejected("app.fnb, instruction 2: its text lies outside the file.");
    ENV_PROGRAM();
    EMIT(OP_MEMORY_SET_TEXT, FNB_VALUE_FROM_ENV, 2, name);
    finish(2);
    rejected("app.fnb, instruction 2: memory 2 is an integer, but MEMORY_SET_TEXT needs text.");

    const char *condition = "app.fnb, instruction 2: its condition is damaged.";
#define ENV_CONDITION(expected, ...)                                                     \
    ENV_PROGRAM();                                                                       \
    EMIT(OP_IF, 0, __VA_ARGS__);                                                         \
    none(OP_END);                                                                        \
    finish(2);                                                                           \
    rejected(expected)
    ENV_CONDITION(condition, OP_INPUT_REMAINS, 1, 0);
    ENV_CONDITION(condition, OP_INPUT_REMAINS, 0, 1);
    ENV_CONDITION(condition, OP_ENV_HAS, name, 1);
    ENV_CONDITION(condition, OP_ENV_HAS | FNB_LEFT_CONSTANT, name, 0);
    ENV_CONDITION("app.fnb, instruction 2: its text lies outside the file.", OP_ENV_HAS,
                  (uint64_t)900 << 32, 0);
    ENV_CONDITION(condition, OP_COMPARE_AS(FNB_EQUALS, FNB_INTEGER) | left_env, name, 2);
    ENV_CONDITION(condition, equals_text | left_env | FNB_LEFT_CONSTANT, name, 1);
    ENV_CONDITION(condition, equals_text | (UINT64_C(11) << FNB_LEFT_SOURCE_SHIFT), name, 1);
    ENV_CONDITION(condition, equals_text | (UINT64_C(11) << FNB_RIGHT_SOURCE_SHIFT), 1, name);
    ENV_CONDITION(condition, equals_text | (UINT64_C(1) << 28), 1, 1);
    ENV_CONDITION("app.fnb, instruction 2: its text lies outside the file.",
                  equals_text | right_env, 1, (uint64_t)900 << 32);
#undef ENV_CONDITION
#undef ENV_PROGRAM
    /* ENV_HAS and INPUT_REMAINS are conditions, never instructions. */
    begin();
    none(OP_ENV_HAS);
    finish(0);
    rejected("app.fnb, instruction 0: unknown opcode 0x0b01.");
    begin();
    none(OP_INPUT_REMAINS);
    finish(0);
    rejected("app.fnb, instruction 0: unknown opcode 0x0a06.");
}

static void damage_everywhere(void)
{
    const char *festl = "assign memory 1 as an integer\nassign memory 2 as text\n"
                        "set memory 1 to 32\nset memory 2 to block quote\n"
                        "n = {get memory 1 as an integer}\nend quote\n"
                        "add get memory 1 as an integer to memory 1\n"
                        "print get memory 2 as text\n"
                        "if get memory 1 as an integer greater than 3 and get memory 2 as text "
                        "equals 'n = 32' then start\n"
                        "while get memory 1 as an integer less than 99.5 do add 7 to memory 1\n"
                        "end\n"
                        "else print no\n"
                        "free memory 2\n";
    uint8_t *good = NULL;
    size_t good_length = 0;
    diagnostics_free(&diagnostics);
    diagnostics_init(&diagnostics);
    CHECK(transpile_phase2("app.festl", festl, strlen(festl), NULL, 0, &good, &good_length,
                           &diagnostics));
    uint8_t *copy = malloc(good_length ? good_length : 1);
    CHECK(good != NULL && copy != NULL);
    size_t accepted = 0;
    for (size_t i = 0; good != NULL && copy != NULL && i < good_length; i++) {
        static const uint8_t flips[] = {0xFF, 0x01};
        for (size_t f = 0; f < 2; f++) {
            memcpy(copy, good, good_length);
            copy[i] ^= flips[f];
            diagnostics_free(&diagnostics);
            diagnostics_init(&diagnostics);
            bool ok = fnb_load("app.fnb", copy, good_length, &program, &diagnostics);
            accepted += ok ? 1 : 0;
            CHECK(ok == (diagnostics.count == 0));
        }
        /* An exactly sized copy, so reading past a cut file is caught. */
        uint8_t *cut = malloc(i ? i : 1);
        if (cut != NULL) {
            memcpy(cut, good, i);
            diagnostics_free(&diagnostics);
            diagnostics_init(&diagnostics);
            CHECK(!fnb_load("app.fnb", cut, i, &program, &diagnostics));
            free(cut);
        }
    }
    /* Some changes are harmless, such as another digit in a constant. */
    CHECK(accepted > 0 && accepted < 2 * good_length);
    free(copy);
    free(good);
}

void test_fnb_load(void)
{
    diagnostics_init(&diagnostics);
    fnb_writer_init(&writer);
    a_good_file();
    headers();
    instructions();
    slots();
    constants();
    blocks();
    conditions();
    states_across_blocks();
    files();
    environment();
    damage_everywhere();
    fnb_writer_free(&writer);
    diagnostics_free(&diagnostics);
    free(bytes);
    bytes = NULL;
}
