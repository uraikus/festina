/* Phase 2, .festl to FNB (specification.md 5.1, 5.3, 5.6 and 5.7). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "fnb.h"
#include "phase2.h"

static Diagnostics diagnostics;
static uint8_t *fnb;
static size_t fnb_length;

static uint64_t little(size_t offset, size_t bytes)
{
    uint64_t value = 0;
    for (size_t i = 0; i < bytes && offset + i < fnb_length; i++) {
        value |= (uint64_t)fnb[offset + i] << (8 * i);
    }
    return value;
}

static size_t instruction_count(void)
{
    return (size_t)little(20, 4) / FNB_INSTRUCTION_SIZE;
}

static uint64_t operand(size_t index)
{
    return little((size_t)little(24, 4) + index * FNB_OPERAND_SIZE, 8);
}

/* Checks instruction `index`: its opcode, flags and operands. */
static int is_instruction(size_t index, unsigned opcode, unsigned flags, size_t count,
                          const uint64_t *operands)
{
    if (fnb == NULL || index >= instruction_count()) {
        return 0;
    }
    size_t at = (size_t)little(16, 4) + index * FNB_INSTRUCTION_SIZE;
    if (little(at, 2) != opcode || little(at + 2, 2) != flags || little(at + 8, 2) != count ||
        little(at + 10, 2) != 0) {
        return 0;
    }
    size_t first = (size_t)little(at + 4, 4);
    for (size_t i = 0; i < count; i++) {
        if (operand(first + i) != operands[i]) {
            return 0;
        }
    }
    return 1;
}

#define IS(index, opcode, flags, ...)                                                    \
    is_instruction(index, opcode, flags,                                                 \
                   sizeof((uint64_t[]){__VA_ARGS__}) / sizeof(uint64_t),                 \
                   (uint64_t[]){__VA_ARGS__})

/* The operand `which` of instruction `index`, read as a text constant. */
static const char *text_operand(size_t index, size_t which)
{
    static char text[256];
    size_t at = (size_t)little(16, 4) + index * FNB_INSTRUCTION_SIZE;
    uint64_t packed = operand((size_t)little(at + 4, 4) + which);
    size_t offset = (size_t)(packed & 0xFFFFFFFFu);
    size_t length = (size_t)(packed >> 32);
    if (fnb == NULL || length >= sizeof text || offset + length > little(36, 4)) {
        return NULL;
    }
    memcpy(text, fnb + little(32, 4) + offset, length);
    text[length] = '\0';
    return text;
}

static uint64_t bits(double value)
{
    uint64_t result;
    memcpy(&result, &value, sizeof result);
    return result;
}

static void compile(const char *festl)
{
    free(fnb);
    fnb = NULL;
    fnb_length = 0;
    diagnostics_free(&diagnostics);
    diagnostics_init(&diagnostics);
    bool ok = transpile_phase2("app.festl", festl, strlen(festl), NULL, 0, &fnb, &fnb_length,
                               &diagnostics);
    CHECK(ok);
    /* Whatever phase 2 writes, the loader must accept. */
    FnbProgram program;
    CHECK(fnb != NULL && fnb_load("app.fnb", fnb, fnb_length, &program, &diagnostics));
    CHECK(diagnostics.count == 0);
    for (size_t i = 0; i < diagnostics.count; i++) {
        fprintf(stderr, "    unexpected: %s\n", diagnostics.items[i]);
    }
}

static void fails(const char *festl, size_t line, const char *message)
{
    char expected[256];
    free(fnb);
    fnb = NULL;
    diagnostics_free(&diagnostics);
    diagnostics_init(&diagnostics);
    bool ok = transpile_phase2("app.festl", festl, strlen(festl), NULL, 0, &fnb, &fnb_length,
                               &diagnostics);
    snprintf(expected, sizeof expected, "app.festl, line %zu: %s", line, message);
    CHECK(!ok);
    CHECK(fnb == NULL);
    CHECK(diagnostics.count == 1);
    CHECK_STR(diagnostics.count > 0 ? diagnostics.items[0] : NULL, expected);
}

static void file_layout(void)
{
    compile("assign memory 1 as an integer\n"
            "assign memory 2 as text\n"
            "set memory 1 to 32\n"
            "set memory 2 to Hello World\n"
            "print get memory 2 as text\n"
            "print get memory 1 as an integer\n");
    if (fnb == NULL) {
        return;
    }
    CHECK(fnb_length >= FNB_HEADER_SIZE);
    CHECK(memcmp(fnb, "FNB\0", 4) == 0);
    CHECK(little(4, 2) == 0);  /* major */
    CHECK(little(6, 2) == 1);  /* minor */
    CHECK(little(8, 4) == 0);  /* flags */
    CHECK(little(12, 4) == 2); /* highest memory ID */
    CHECK(little(16, 4) == 56);
    CHECK(little(20, 4) == 6 * 12);
    CHECK(little(24, 4) == 128); /* 56 + 72 */
    CHECK(little(28, 4) == 8 * 8);
    CHECK(little(32, 4) == 192);
    CHECK(little(36, 4) == 11);
    CHECK(little(40, 8) == 0); /* no debug metadata */
    CHECK(little(48, 8) == 0);
    CHECK(fnb_length == 192 + 11);

    CHECK(IS(0, 0x0102, 0, 1));
    CHECK(IS(1, 0x0101, 0, 2));
    CHECK(IS(2, OP_MEMORY_SET_INTEGER, FNB_VALUE_CONSTANT, 1, 32));
    CHECK(IS(3, OP_MEMORY_SET_TEXT, FNB_VALUE_CONSTANT, 2, (uint64_t)11 << 32));
    CHECK_STR(text_operand(3, 1), "Hello World");
    CHECK(IS(4, OP_PRINT_TEXT, 0, 2));
    CHECK(IS(5, OP_PRINT_INTEGER, 0, 1));

    /* Sections start on 8-byte boundaries, with zeros in the gaps. */
    compile("print abc\n");
    if (fnb != NULL) {
        CHECK(little(20, 4) == 12);
        CHECK(little(24, 4) == 72);
        CHECK(fnb[68] == 0 && fnb[71] == 0);
        CHECK(little(32, 4) == 80);
        CHECK(little(12, 4) == 0);
    }

    compile("");
    CHECK(fnb != NULL && fnb_length == FNB_HEADER_SIZE);
}

static void assign_and_release(void)
{
    compile("assign memory 1 as text\nassign memory 2 as an integer\n"
            "assign memory 3 as a decimal\nassign memory 9 as a boolean\n"
            "free memory 1\nclear memory 9\nassign memory 1 as a boolean\n");
    CHECK(IS(0, 0x0101, 0, 1));
    CHECK(IS(1, 0x0102, 0, 2));
    CHECK(IS(2, 0x0103, 0, 3));
    CHECK(IS(3, 0x0104, 0, 9));
    CHECK(IS(4, OP_MEMORY_FREE, 0, 1));
    CHECK(IS(5, OP_MEMORY_CLEAR, 0, 9));
    CHECK(IS(6, 0x0104, 0, 1));
    CHECK(little(12, 4) == 9);
}

static void literals(void)
{
    compile("assign memory 1 as an integer\nassign memory 2 as a decimal\n"
            "assign memory 3 as a boolean\nassign memory 4 as text\n"
            "set memory 1 to -4\n"
            "set memory 2 to 3.5\n"
            "set memory 2 to 3\n"
            "set memory 3 to true\n"
            "SET memory 3 TO False\n"
            "set memory 4 to '32'\n"
            "set memory 4 to 'It''s fine'\n"
            "set memory 4 to It's   fine\n"
            "set memory 4 to 32\n"
            "set memory 4 to say 'hi' now\n"
            "set memory 4 to ''\n"
            "set memory 1 to 9223372036854775807\n"
            "set memory 1 to -9223372036854775808\n");
    CHECK(IS(4, OP_MEMORY_SET_INTEGER, 1, 1, (uint64_t)-4));
    CHECK(IS(5, OP_MEMORY_SET_DECIMAL, 1, 2, bits(3.5)));
    CHECK(IS(6, OP_MEMORY_SET_DECIMAL, 1, 2, bits(3.0)));
    CHECK(IS(7, OP_MEMORY_SET_BOOLEAN, 1, 3, 1));
    CHECK(IS(8, OP_MEMORY_SET_BOOLEAN, 1, 3, 0));
    CHECK_STR(text_operand(9, 1), "32");
    CHECK_STR(text_operand(10, 1), "It's fine");
    CHECK_STR(text_operand(11, 1), "It's   fine");
    CHECK_STR(text_operand(12, 1), "32");
    CHECK_STR(text_operand(13, 1), "say 'hi' now");
    CHECK_STR(text_operand(14, 1), "");
    CHECK(IS(15, OP_MEMORY_SET_INTEGER, 1, 1, UINT64_C(0x7FFFFFFFFFFFFFFF)));
    CHECK(IS(16, OP_MEMORY_SET_INTEGER, 1, 1, UINT64_C(0x8000000000000000)));
}

static void reads_and_conversions(void)
{
    compile("assign memory 1 as an integer\nassign memory 2 as an integer\n"
            "assign memory 3 as a decimal\nassign memory 4 as text\n"
            "assign memory 5 as a boolean\n"
            "set memory 2 to get memory 1 as an integer\n"
            "set memory 3 to get memory 1 as an integer\n"
            "set memory 2 from get memory 1 as an integer\n"
            "set memory 4 from get memory 1 as an integer\n"
            "set memory 1 from get memory 4 as text\n"
            "set memory 1 from get memory 3 as a decimal\n"
            "set memory 5 from get memory 4 as text\n"
            "set memory 4 from get memory 5 as a boolean\n"
            "set memory 1 from '32'\n"
            "set memory 4 from 007\n"
            "set memory 1 from 3.7\n"
            "set memory 3 from 2\n"
            "set memory 1 from 5\n"
            "set memory 4 from input\n"
            "set memory 1 from input\n"
            "set memory 3 from input\n"
            "set memory 5 from input\n");
    CHECK(IS(5, OP_MEMORY_SET_INTEGER, 0, 2, 1));
    CHECK(IS(6, OP_CONVERT_PAIR(FNB_INTEGER, FNB_DECIMAL), 0, 3, 1));
    CHECK(IS(7, OP_MEMORY_SET_INTEGER, 0, 2, 1));
    CHECK(IS(8, 0x0321, 0, 4, 1));
    CHECK(IS(9, 0x0312, 0, 1, 4));
    CHECK(IS(10, 0x0332, 0, 1, 3));
    CHECK(IS(11, 0x0314, 0, 5, 4));
    CHECK(IS(12, 0x0341, 0, 4, 5));
    CHECK(IS(13, 0x0312, 1, 1, (uint64_t)2 << 32));
    CHECK_STR(text_operand(13, 1), "32");
    CHECK(IS(14, 0x0321, 1, 4, 7));
    CHECK(IS(15, 0x0332, 1, 1, bits(3.7)));
    CHECK(IS(16, 0x0323, 1, 3, 2));
    CHECK(IS(17, OP_MEMORY_SET_INTEGER, 1, 1, 5));
    CHECK(IS(18, OP_READ_INPUT + FNB_TEXT, 0, 4));
    CHECK(IS(19, OP_READ_INPUT + FNB_INTEGER, 0, 1));
    CHECK(IS(20, OP_READ_INPUT + FNB_DECIMAL, 0, 3));
    CHECK(IS(21, OP_READ_INPUT + FNB_BOOLEAN, 0, 5));
}

static void printing(void)
{
    compile("assign memory 1 as text\nassign memory 2 as an integer\n"
            "assign memory 3 as a decimal\nassign memory 4 as a boolean\n"
            "print get memory 1 as text\nprint get memory 2 as an integer\n"
            "print get memory 3 as a decimal\nprint get memory 4 as a boolean\n"
            "print Hello World\nprint 42\nprint 'memory 1'\nprint true\n");
    CHECK(IS(4, OP_PRINT_TEXT, 0, 1));
    CHECK(IS(5, OP_PRINT_INTEGER, 0, 2));
    CHECK(IS(6, OP_PRINT_DECIMAL, 0, 3));
    CHECK(IS(7, OP_PRINT_BOOLEAN, 0, 4));
    CHECK_STR(text_operand(8, 0), "Hello World");
    CHECK_STR(text_operand(9, 0), "42");
    CHECK_STR(text_operand(10, 0), "memory 1");
    CHECK_STR(text_operand(11, 0), "true");
    CHECK(little((size_t)little(16, 4) + 9 * 12, 2) == OP_PRINT_TEXT_CONSTANT);
}

static void arithmetic(void)
{
    compile("assign memory 1 as an integer\nassign memory 2 as a decimal\n"
            "add 1 to memory 1\n"
            "subtract get memory 1 as an integer from memory 1\n"
            "multiply memory 1 by -3\n"
            "divide memory 1 by 2\n"
            "add 0.5 to memory 2\n"
            "subtract 1 from memory 2\n"
            "multiply memory 2 by get memory 2 as a decimal\n"
            "divide memory 2 by get memory 1 as an integer\n");
    CHECK(IS(2, OP_ADD_INTEGER, 1, 1, 1));
    CHECK(IS(3, OP_SUBTRACT_INTEGER, 0, 1, 1));
    CHECK(IS(4, OP_MULTIPLY_INTEGER, 1, 1, (uint64_t)-3));
    CHECK(IS(5, OP_DIVIDE_INTEGER, 1, 1, 2));
    CHECK(IS(6, OP_ADD_DECIMAL, 1, 2, bits(0.5)));
    CHECK(IS(7, OP_SUBTRACT_DECIMAL, 1, 2, bits(1.0)));
    CHECK(IS(8, OP_MULTIPLY_DECIMAL, 0, 2, 2));
    CHECK(IS(9, OP_DIVIDE_DECIMAL, FNB_VALUE_WIDEN, 2, 1));
}

static void block_quotes(void)
{
    compile("assign memory 1 as text\nassign memory 2 as an integer\n"
            "assign memory 3 as text\n"
            "set memory 3 to block quote\n"
            "Hi {get memory 1 as text}, you have {get memory 2 as an integer} {{new}} items.\n"
            "\n"
            "  bye\n"
            "end quote\n"
            "print block quote\n"
            "{get memory 1 as text}{get memory 2 as an integer}\n"
            "end quote\n"
            "print block quote\n"
            "    plain {{text}}\n"
            "      here\n"
            "    END QUOTE\n"
            "set memory 3 to block quote\n"
            "one line\n"
            "\n"
            "end quote\n"
            "set memory 3 to block quote\n"
            "end quote\n");
    CHECK(IS(3, OP_MEMORY_SET_TEXT_PARTS, 0, 3, FNB_PART_CONSTANT, (uint64_t)3 << 32, FNB_TEXT,
             1, FNB_PART_CONSTANT, ((uint64_t)11 << 32) | 3, FNB_INTEGER, 2, FNB_PART_CONSTANT,
             ((uint64_t)20 << 32) | 14));
    CHECK_STR(text_operand(3, 2), "Hi ");
    CHECK_STR(text_operand(3, 6), ", you have ");
    CHECK_STR(text_operand(3, 10), " {new} items.\n\n  bye");
    CHECK(IS(4, OP_PRINT_TEXT_PARTS, 0, FNB_TEXT, 1, FNB_INTEGER, 2));
    CHECK_STR(text_operand(5, 0), "plain {text}\n  here");
    CHECK(little((size_t)little(16, 4) + 5 * 12, 2) == OP_PRINT_TEXT_CONSTANT);
    CHECK_STR(text_operand(6, 1), "one line\n");
    CHECK(little((size_t)little(16, 4) + 6 * 12, 2) == OP_MEMORY_SET_TEXT);
    CHECK_STR(text_operand(7, 1), "");
}

static void type_errors(void)
{
    fails("assign memory 1\n", 1, ".festl needs a type in every assign.");
    fails("assign memory 1 as an integer\nassign memory 2 as an integer\n"
          "set memory 2 to memory 1\n",
          3, ".festl reads a slot with \"get memory 1 as <type>\".");
    fails("assign memory 1 as an integer\nprint memory 1\n", 2,
          ".festl reads a slot with \"get memory 1 as <type>\".");
    fails("assign memory 1 as an integer\nprint get memory 1 as text\n", 2,
          "memory 1 is an integer, but this line reads it as text.");
    fails("print get memory 1 as text\n", 1, "memory 1 isn't assigned.");
    fails("set memory 1 to 5\n", 1, "memory 1 isn't assigned.");
    fails("assign memory 1 as text\nfree memory 1\nprint get memory 1 as text\n", 3,
          "memory 1 isn't assigned.");
    fails("assign memory 1 as an integer\nset memory 1 to Hello\n", 2,
          "memory 1 is an integer but received text.");
    fails("assign memory 1 as an integer\nset memory 1 to 3.5\n", 2,
          "memory 1 is an integer but received a decimal.");
    fails("assign memory 1 as a boolean\nset memory 1 to 1\n", 2,
          "memory 1 is a boolean but received a number.");
    fails("assign memory 1 as an integer\nassign memory 2 as a decimal\n"
          "set memory 1 to get memory 2 as a decimal\n",
          3, "memory 1 is an integer but received a decimal.");
    fails("assign memory 1 as an integer\nassign memory 2 as a boolean\n"
          "set memory 1 from get memory 2 as a boolean\n",
          3, "can't convert a boolean to an integer.");
    fails("assign memory 1 as an integer\nset memory 1 to 9223372036854775808\n", 2,
          "\"9223372036854775808\" is too large for an integer.");
    fails("assign memory 1 as text\nadd 1 to memory 1\n", 2,
          "\"add\" needs a number slot, but memory 1 is text.");
    fails("assign memory 1 as an integer\nadd Bob to memory 1\n", 2,
          "\"add\" needs a number, but received text.");
    fails("assign memory 1 as an integer\nadd 0.5 to memory 1\n", 2,
          "memory 1 is an integer but received a decimal.");
    fails("assign memory 1 as text\nset memory 1 to block quote\na { b\nend quote\n", 2,
          "a brace in a block quote must be doubled, or hold \"get memory N as <type>\".");
    fails("assign memory 1 as text\nset memory 1 to block quote\n{get memory 2 as text}\n"
          "end quote\n",
          2, "memory 2 isn't assigned.");
    fails("assign memory 1 as an integer\nset memory 1 to block quote\nhi\nend quote\n", 2,
          "memory 1 is an integer but received text.");
}

static void line_errors(void)
{
    /* The first-word and quote rules apply to .festl, which has no blank
     * lines or comments. */
    fails("sett memory 1 to 1\n", 1, "\"sett\" isn't a statement. Did you mean \"set\"?");
    fails("assign memory 1 as text\n\nprint get memory 1 as text\n", 2,
          ".festl can't have blank lines.");
    fails("print\n", 1, "\"print\" needs a value.");
    fails("assign memory 1 as text\nset memory 1 5\n", 2,
          "\"set\" needs \"to\" or \"from\" after the slot.");
    fails("free\n", 1, "\"free\" needs one slot, such as $name or memory 1.");
    fails("assign memory 0 as text\n", 1,
          "\"assign\" needs a slot, such as $name or memory 1.");
}

static void not_built_yet(void)
{
    fails("assign memory 1 as a thing\n", 1, "\"a thing\" can't be compiled yet.");
    fails("assign memory 1 as a group\n", 1, "\"a group\" can't be compiled yet.");
    fails("for each text in get memory 1 as a group do print this\n", 1,
          "\"for each\" can't be compiled yet.");
    fails("connect to sqlite app.db\n", 1, "\"connect\" can't be compiled yet.");
}

static void mapped_lines(void)
{
    /* With a line map, errors name the source's file and line. */
    static const size_t map[] = {4, 9};
    const char *festl = "assign memory 1 as an integer\nset memory 1 to Hello\n";
    free(fnb);
    fnb = NULL;
    diagnostics_free(&diagnostics);
    diagnostics_init(&diagnostics);
    bool ok = transpile_phase2("app.fest", festl, strlen(festl), map, 2, &fnb, &fnb_length,
                               &diagnostics);
    CHECK(!ok);
    CHECK_STR(diagnostics.count ? diagnostics.items[0] : NULL,
              "app.fest, line 9: memory 1 is an integer but received text.");
}

static void conditions(void)
{
    compile("assign memory 1 as an integer\n"
            "assign memory 2 as a decimal\n"
            "assign memory 3 as text\n"
            "assign memory 4 as a boolean\n"
            "if get memory 1 as an integer greater than 10 and get memory 2 as a decimal less "
            "than get memory 1 as an integer then print x\n"
            "else print y\n"
            "while 1 less than or equal to get memory 2 as a decimal do add 1 to memory 1\n"
            "if get memory 3 as text equals 'It''s' then print x\n"
            "if get memory 4 as a boolean does not equal true then print x\n"
            "if 2 greater than or equal to 1.5 then print x\n");
    CHECK(instruction_count() == 21);
    CHECK(IS(4, OP_IF, 0, OP_COMPARE_AS(FNB_GREATER_THAN, FNB_INTEGER) | FNB_RIGHT_CONSTANT, 1,
             10, OP_COMPARE_AS(FNB_LESS_THAN, FNB_DECIMAL) | FNB_RIGHT_WIDEN, 2, 1));
    CHECK(OP_COMPARE_AS(FNB_GREATER_THAN, FNB_INTEGER) == 0x0832);
    CHECK_STR(text_operand(5, 0), "x");
    CHECK(little((size_t)little(16, 4) + 6 * FNB_INSTRUCTION_SIZE, 2) == OP_ELSE);
    CHECK(little((size_t)little(16, 4) + 6 * FNB_INSTRUCTION_SIZE + 8, 2) == 0);
    CHECK(little((size_t)little(16, 4) + 8 * FNB_INSTRUCTION_SIZE, 2) == OP_END);
    CHECK(IS(9, OP_WHILE, 0, OP_COMPARE_AS(FNB_LESS_EQUAL, FNB_DECIMAL) | FNB_LEFT_CONSTANT,
             bits(1.0), 2));
    CHECK(IS(10, OP_ADD_INTEGER, FNB_VALUE_CONSTANT, 1, 1));
    CHECK(little((size_t)little(16, 4) + 11 * FNB_INSTRUCTION_SIZE, 2) == OP_END);
    CHECK(little((size_t)little(16, 4) + 12 * FNB_INSTRUCTION_SIZE, 2) == OP_IF);
    CHECK_STR(text_operand(12, 2), "It's");
    CHECK(IS(15, OP_IF, 0,
             OP_COMPARE_AS(FNB_DOES_NOT_EQUAL, FNB_BOOLEAN) | FNB_RIGHT_CONSTANT, 4, 1));
    CHECK(IS(18, OP_IF, 0,
             OP_COMPARE_AS(FNB_GREATER_EQUAL, FNB_DECIMAL) | FNB_LEFT_CONSTANT |
                 FNB_RIGHT_CONSTANT,
             bits(2.0), bits(1.5)));
}

/* The opcodes of the compiled program, in order. */
static const char *opcode_names(void)
{
    static char names[512];
    names[0] = '\0';
    for (size_t i = 0; i < instruction_count(); i++) {
        const char *name = fnb_opcode_name(
            (uint16_t)little((size_t)little(16, 4) + i * FNB_INSTRUCTION_SIZE, 2));
        size_t used = strlen(names);
        snprintf(names + used, sizeof names - used, "%s ", name != NULL ? name : "?");
    }
    return names;
}

static void blocks(void)
{
    /* else if is an ELSE holding an IF: one END for each IF. */
    compile("assign memory 1 as an integer\n"
            "if get memory 1 as an integer equals 1 then start\n"
            "print one\n"
            "end\n"
            "else if get memory 1 as an integer equals 2 then print two\n"
            "else start\n"
            "print other\n"
            "end\n"
            "print done\n");
    CHECK_STR(opcode_names(),
              "MEMORY_ASSIGN_INTEGER IF PRINT_TEXT_CONSTANT ELSE IF PRINT_TEXT_CONSTANT ELSE "
              "PRINT_TEXT_CONSTANT END END PRINT_TEXT_CONSTANT ");
    /* A block quote's instruction comes before the END that follows it. */
    compile("assign memory 1 as an integer\n"
            "if get memory 1 as an integer equals 1 then print x\n"
            "else print block quote\n"
            "n is {get memory 1 as an integer}\n"
            "end quote\n");
    CHECK_STR(opcode_names(),
              "MEMORY_ASSIGN_INTEGER IF PRINT_TEXT_CONSTANT ELSE PRINT_TEXT_PARTS END ");
    compile("assign memory 1 as an integer\n"
            "while get memory 1 as an integer less than 3 do start\n"
            "if get memory 1 as an integer equals 1 then add 5 to memory 1\n"
            "add 1 to memory 1\n"
            "end\n");
    CHECK_STR(opcode_names(), "MEMORY_ASSIGN_INTEGER WHILE IF ADD_INTEGER END ADD_INTEGER END ");
    /* A file may end inside a one-line if. */
    compile("assign memory 1 as an integer\nif get memory 1 as an integer equals 1 then print x\n");
    CHECK_STR(opcode_names(), "MEMORY_ASSIGN_INTEGER IF PRINT_TEXT_CONSTANT END ");
}

static void block_errors(void)
{
    const char *start = "assign memory 1 as a boolean\n";
    char festl[512];
#define WITH(rest) (snprintf(festl, sizeof festl, "%s%s", start, rest), festl)
    fails(WITH("if get memory 1 as a boolean equals true then assign memory 2 as text\n"
               "print get memory 2 as text\n"),
          3, "memory 2 might not be assigned here.");
    fails(WITH("if get memory 1 as a boolean equals true then assign memory 2 as text\n"
               "assign memory 2 as text\n"),
          3, "memory 2 might already be assigned here.");
    fails(WITH("assign memory 1 as a boolean\n"), 2, "memory 1 is already assigned.");
    fails(WITH("if get memory 1 as a boolean equals true then assign memory 2 as text\n"
               "else assign memory 2 as an integer\n"),
          3, "memory 2 is text in one branch but an integer in the other.");
    fails(WITH("while get memory 1 as a boolean equals true do assign memory 2 as text\n"), 2,
          "memory 2 is assigned inside the loop but not freed before it repeats.");
    fails(WITH("while get memory 1 as a boolean equals true do free memory 1\n"), 2,
          "memory 1 is freed inside the loop, so it is missing when the loop repeats.");
    fails(WITH("while get memory 1 as a boolean equals true do start\n"
               "if get memory 1 as a boolean equals true then assign memory 2 as text\n"
               "end\n"),
          4, "memory 2 might not be assigned when the loop repeats.");
    fails(WITH("if get memory 1 as a boolean equals yes then print x\n"), 2,
          "text in a condition needs single quotes, as in 'Bob'.");
    fails(WITH("if get memory 1 as a boolean equals 1 then print x\n"), 2,
          "can't compare a boolean with an integer.");
    fails(WITH("if get memory 1 as a boolean greater than true then print x\n"), 2,
          "booleans can only be compared with \"equals\" or \"does not equal\".");
    fails(WITH("if get memory 1 as a boolean then print x\n"), 2,
          "this condition needs a comparison, such as \"equals\".");
    fails(WITH("if get memory 1 as text equals 'a' then print x\n"), 2,
          "memory 1 is a boolean, but this line reads it as text.");
    fails(WITH("if memory 1 equals true then print x\n"), 2,
          ".festl reads a slot with \"get memory 1 as <type>\".");
    fails(WITH("if 99999999999999999999 equals 1 then print x\n"), 2,
          "\"99999999999999999999\" is too large for an integer.");
    fails(WITH("else print x\n"), 2, "\"else\" has no \"if\" before it.");
    fails(WITH("end\n"), 2, "\"end\" has no \"start\" to close.");
#undef WITH
}

static unsigned flags_of(size_t index)
{
    return (unsigned)little((size_t)little(16, 4) + index * FNB_INSTRUCTION_SIZE + 2, 2);
}

static void files(void)
{
    compile("assign memory 1 as text\n"
            "assign memory 2 as a file\n"
            "assign memory 3 as a decimal\n"
            "write get memory 1 as text to file /tmp/a b.txt\n"
            "append get memory 3 as a decimal to file 'It''s.txt'\n"
            "set memory 2 to notes.txt\n"
            "set memory 2 from get memory 1 as text\n"
            "set memory 1 from get memory 2 as a file\n"
            "append get memory 3 as a decimal to memory 2\n"
            "set memory 1 from file ~/x.txt\n"
            "free memory 2\n"
            "assign memory 2 as a file\n"
            "assign memory 4 as a file\n"
            "set memory 4 to get memory 2 as a file\n"
            "write get memory 1 as text to memory 4\n");
    CHECK(OP_FILE_AS(FNB_WRITE, FNB_TEXT) == 0x0511 && OP_READ_FILE_TEXT == 0x0531);
    /* What each handle is used for travels in its assign. */
    CHECK(IS(1, OP_MEMORY_ASSIGN + FNB_FILE, FNB_FILE_READ | FNB_FILE_APPEND, 2));
    CHECK(IS(11, OP_MEMORY_ASSIGN + FNB_FILE, 0, 2)); /* a copied path is no use */
    CHECK(IS(12, OP_MEMORY_ASSIGN + FNB_FILE, FNB_FILE_WRITE, 4));
    CHECK(flags_of(3) == FNB_VALUE_CONSTANT && flags_of(8) == 0);
    CHECK_STR(text_operand(3, 0), "/tmp/a b.txt");
    CHECK_STR(text_operand(4, 0), "It's.txt");
    CHECK_STR(text_operand(5, 1), "notes.txt");
    CHECK_STR(text_operand(9, 1), "~/x.txt");
    CHECK_STR(opcode_names(),
              "MEMORY_ASSIGN_TEXT MEMORY_ASSIGN_FILE MEMORY_ASSIGN_DECIMAL WRITE_TEXT "
              "APPEND_DECIMAL MEMORY_SET_FILE CONVERT_TEXT_TO_FILE CONVERT_FILE_TO_TEXT "
              "APPEND_DECIMAL READ_FILE_TEXT MEMORY_FREE MEMORY_ASSIGN_FILE MEMORY_ASSIGN_FILE "
              "MEMORY_SET_FILE WRITE_TEXT ");
    CHECK(IS(8, OP_FILE_AS(FNB_APPEND, FNB_DECIMAL), 0, 2, 3));
    CHECK(IS(13, OP_MEMORY_SET_FILE, 0, 4, 2));

    /* Assigns that meet where branches join are one handle: both carry
     * every use, whichever branch made it. */
    compile("assign memory 1 as text\n"
            "if get memory 1 as text equals 'a' then start\n"
            "    assign memory 2 as a file\n"
            "    append get memory 1 as text to memory 2\n"
            "end\n"
            "else assign memory 2 as a file\n"
            "set memory 1 from get memory 2 as a file\n");
    CHECK(flags_of(2) == (FNB_FILE_READ | FNB_FILE_APPEND));
    CHECK(flags_of(5) == (FNB_FILE_READ | FNB_FILE_APPEND));

    fails("assign memory 1 as a file\nwrite get memory 1 as a file to file x\n", 2,
          "memory 1 is a file and can't be written. Copy its contents into a text slot first.");
    fails("assign memory 1 as text\nwrite get memory 1 as text to memory 1\n", 2,
          "\"write\" needs a file slot after \"to\", but memory 1 is text.");
    fails("assign memory 1 as text\nwrite get memory 1 as text to x.txt\n", 2,
          "\"write\" needs \"file\" and a path, or a file slot, after \"to\".");
    fails("assign memory 1 as text\nappend get memory 1 as text to file\n", 2,
          "\"append\" needs a path after \"file\".");
    fails("assign memory 1 as text\nwrite memory 1 to file x\n", 2,
          ".festl reads a slot with \"get memory 1 as <type>\".");
    fails("assign memory 1 as text\nwrite hello to file x\n", 2,
          "\"write\" needs a slot to write, then \"to\".");
    fails("assign memory 1 as an integer\nset memory 1 from file x\n", 2,
          "can't convert a file to an integer.");
    fails("assign memory 1 as text\nset memory 1 from file\n", 2,
          "\"set\" needs a path after \"file\".");
    fails("assign memory 1 as a file\nset memory 1 from input\n", 2,
          "input can't go into a file slot. Read it into text first.");
    fails("assign memory 1 as a file\nassign memory 2 as an integer\n"
          "set memory 2 from get memory 1 as a file\n",
          3, "can't convert a file to an integer.");
    fails("assign memory 1 as a file\nassign memory 2 as text\n"
          "set memory 1 to get memory 2 as text\n",
          3, "memory 1 is a file but received text.");
}

static void environment(void)
{
    compile("assign memory 1 as text\n"
            "assign memory 2 as an integer\n"
            "set memory 1 to get home from env\n"
            "set memory 1 from get home from env\n"
            "set memory 2 from get PORT from env\n"
            "print get home from env\n"
            "if env has port and get mode from env equals 'dev' and 'x' less than get mode from "
            "env then print x\n"
            "while input remains and env has Port do set memory 1 from input\n");
    CHECK(OP_ENV_HAS == 0x0B01 && OP_INPUT_REMAINS == 0x0A06 && FNB_VALUE_FROM_ENV == 0x10);
    CHECK(flags_of(2) == FNB_VALUE_FROM_ENV && flags_of(3) == FNB_VALUE_FROM_ENV);
    CHECK_STR(text_operand(2, 1), "home");
    CHECK_STR(text_operand(4, 1), "PORT"); /* kept as written; found without case */
    CHECK_STR(text_operand(5, 0), "home");
    CHECK_STR(opcode_names(),
              "MEMORY_ASSIGN_TEXT MEMORY_ASSIGN_INTEGER MEMORY_SET_TEXT MEMORY_SET_TEXT "
              "CONVERT_TEXT_TO_INTEGER PRINT_TEXT IF PRINT_TEXT_CONSTANT END WHILE "
              "READ_INPUT_TEXT END ");
    /* IF: ENV_HAS name 0; EQUALS_TEXT with the left side from the
     * environment; LESS_THAN_TEXT with the right side from it. */
    size_t if_operands = (size_t)little((size_t)little(16, 4) + 6 * FNB_INSTRUCTION_SIZE + 4, 4);
    CHECK(operand(if_operands) == OP_ENV_HAS && operand(if_operands + 2) == 0);
    CHECK(operand(if_operands + 3) ==
          (OP_COMPARE_AS(FNB_EQUALS, FNB_TEXT) | FNB_RIGHT_CONSTANT |
           ((uint64_t)FNB_SOURCE_ENV << FNB_LEFT_SOURCE_SHIFT)));
    CHECK(operand(if_operands + 6) ==
          (OP_COMPARE_AS(FNB_LESS_THAN, FNB_TEXT) | FNB_LEFT_CONSTANT |
           ((uint64_t)FNB_SOURCE_ENV << FNB_RIGHT_SOURCE_SHIFT)));
    size_t while_operands =
        (size_t)little((size_t)little(16, 4) + 9 * FNB_INSTRUCTION_SIZE + 4, 4);
    CHECK(operand(while_operands) == OP_INPUT_REMAINS && operand(while_operands + 1) == 0 &&
          operand(while_operands + 2) == 0 && operand(while_operands + 3) == OP_ENV_HAS);

    fails("assign memory 1 as an integer\nset memory 1 to get port from env\n", 2,
          "memory 1 is an integer but received text.");
    fails("assign memory 1 as a file\nset memory 1 to get path from env\n", 2,
          "memory 1 is a file but received text.");
    fails("assign memory 1 as an integer\nadd get port from env to memory 1\n", 2,
          "\"add\" needs a number, but received text.");
    fails("assign memory 1 as an integer\n"
          "if get memory 1 as an integer equals get port from env then print x\n",
          2, "can't compare an integer with text.");
    fails("if env has then print x\n", 1, "\"env has\" needs one name.");
    fails("if env has a b then print x\n", 1, "\"env has\" needs one name.");
    fails("if input remains now then print x\n", 1, "\"input remains\" takes nothing else.");
}

void test_phase2(void)
{
    diagnostics_init(&diagnostics);
    file_layout();
    assign_and_release();
    literals();
    reads_and_conversions();
    printing();
    arithmetic();
    block_quotes();
    type_errors();
    line_errors();
    conditions();
    blocks();
    block_errors();
    files();
    environment();
    not_built_yet();
    mapped_lines();
    diagnostics_free(&diagnostics);
    free(fnb);
    fnb = NULL;
}
