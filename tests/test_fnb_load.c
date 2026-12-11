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
    EMIT(OP_MEMORY_ASSIGN + FNB_FILE, 0, 1);
    finish(1);
    rejected("app.fnb, instruction 0: unknown opcode 0x0105.");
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
static void damage_everywhere(void)
{
    const char *festl = "assign memory 1 as an integer\nassign memory 2 as text\n"
                        "set memory 1 to 32\nset memory 2 to block quote\n"
                        "n = {get memory 1 as an integer}\nend quote\n"
                        "add get memory 1 as an integer to memory 1\n"
                        "print get memory 2 as text\nfree memory 2\n";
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
    damage_everywhere();
    fnb_writer_free(&writer);
    diagnostics_free(&diagnostics);
    free(bytes);
    bytes = NULL;
}
