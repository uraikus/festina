/* Reverse transpilation: FNB back to .festl (specification.md 8). */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "diag.h"
#include "fnb.h"
#include "phase2.h"
#include "reverse.h"

static Diagnostics diagnostics;
static uint8_t *fnb;
static size_t fnb_length;
static char *festl;
static size_t festl_length;

static void reset(void)
{
    diagnostics_free(&diagnostics);
    diagnostics_init(&diagnostics);
    free(fnb);
    free(festl);
    fnb = NULL;
    festl = NULL;
    fnb_length = festl_length = 0;
}

/* Compiles .festl, then writes it back from the bytes. */
static const char *reversed(const char *source)
{
    static char text[8192];
    reset();
    text[0] = '\0';
    FnbProgram program;
    if (!transpile_phase2("app.festl", source, strlen(source), NULL, 0, &fnb, &fnb_length,
                          &diagnostics) ||
        !fnb_load("app.fnb", fnb, fnb_length, &program, &diagnostics) ||
        !reverse_transpile("app.fnb", &program, &festl, &festl_length, &diagnostics)) {
        snprintf(text, sizeof text, "failed: %s",
                 diagnostics.count > 0 ? diagnostics.items[0] : "?");
        return text;
    }
    snprintf(text, sizeof text, "%.*s", (int)festl_length, festl);
    return text;
}

/* True when the .festl written back from `source`'s bytes compiles to the
 * same bytes, and is itself what its own bytes write back. */
static int round_trips(const char *source)
{
    char first[8192];
    snprintf(first, sizeof first, "%s", reversed(source));
    if (strncmp(first, "failed", 6) == 0 || fnb == NULL) {
        printf("    %s\n", first);
        return 0;
    }
    uint8_t *original = malloc(fnb_length);
    size_t original_length = fnb_length;
    if (original == NULL) {
        return 0;
    }
    memcpy(original, fnb, fnb_length);
    const char *second = reversed(first);
    int same = fnb_length == original_length && memcmp(fnb, original, fnb_length) == 0 &&
               strcmp(first, second) == 0;
    if (!same) {
        printf("    first:\n%s    second:\n%s", first, second);
    }
    free(original);
    return same;
}

static const char *decimal(double value)
{
    static char text[REVERSE_DECIMAL_SIZE];
    reverse_format_decimal(value, text);
    return text;
}

static void decimals(void)
{
    CHECK_STR(decimal(0.0), "0.0");
    CHECK_STR(decimal(-0.0), "-0.0");
    CHECK_STR(decimal(2.0), "2.0");
    CHECK_STR(decimal(-7.0), "-7.0");
    CHECK_STR(decimal(100.0), "100.0");
    CHECK_STR(decimal(0.1), "0.1");
    CHECK_STR(decimal(2.5), "2.5");
    CHECK_STR(decimal(-123.456), "-123.456");
    CHECK_STR(decimal(0.00000025), "0.00000025");
    CHECK_STR(decimal(1.5e25), "15000000000000000000000000.0");
    CHECK_STR(decimal(0.1 + 0.2), "0.30000000000000004");
    CHECK_STR(decimal(1e21), "1000000000000000000000.0");
    CHECK_STR(decimal(123456789.125), "123456789.125");
    /* Every one reads back as the same number, to the last bit. */
    const double values[] = {1.0 / 3.0, 5e-324, 2.2250738585072014e-308,
                             1.7976931348623157e308, -1.7976931348623157e308,
                             9007199254740993.0, 0.1, 1e-7, 123456789012345680.0,
                             4.9406564584124654e-324, 6.02214076e23, -2.5e-300};
    int same = 1;
    for (size_t i = 0; i < sizeof values / sizeof values[0]; i++) {
        const char *text = decimal(values[i]);
        same = same && strtod(text, NULL) == values[i] && strchr(text, 'e') == NULL &&
               strchr(text, '.') != NULL;
    }
    CHECK(same);
    CHECK(strlen(decimal(-1.7976931348623157e308)) < REVERSE_DECIMAL_SIZE);
    CHECK(strlen(decimal(-4.9406564584124654e-324)) < REVERSE_DECIMAL_SIZE);
}

static void the_specification_example(void)
{
    CHECK_STR(reversed("assign memory 1 as an integer\n"
                       "set memory 1 to 32\n"
                       "print get memory 1 as an integer\n"),
              "assign memory 1 as an integer\n"
              "set memory 1 to 32\n"
              "print get memory 1 as an integer\n");
    CHECK_STR(reversed(""), "");
}

static void text_values(void)
{
    /* Unquoted when that reads back the same; quoted otherwise. */
    CHECK_STR(reversed("assign memory 1 as text\n"
                       "set memory 1 to 'Hello World'\n"
                       "set memory 1 to It's   3 o'clock, isn't it?\n"
                       "set memory 1 to ' lead'\n"
                       "set memory 1 to 'trail '\n"
                       "set memory 1 to ''\n"
                       "set memory 1 to 'a\tb'\n"
                       "set memory 1 to '$name and $5'\n"
                       "set memory 1 to 'say ''hi'''\n"
                       "set memory 1 to 'Get memory 1 as text'\n"
                       "set memory 1 to 'memory 1'\n"
                       "set memory 1 to 'block quote'\n"
                       "set memory 1 to 'input'\n"
                       "set memory 1 to 'FILE x'\n"
                       "set memory 1 to 'getting inputs'\n"
                       "set memory 1 to 32\n"
                       "set memory 1 to true\n"
                       "set memory 1 to '{x}'\n"
                       "set memory 1 to 'caf\xC3\xA9 \xE2\x82\xAC'\n"
                       "print 'to from then do and else end'\n"
                       "print 'end quote'\n"),
              "assign memory 1 as text\n"
              "set memory 1 to Hello World\n"
              "set memory 1 to It's   3 o'clock, isn't it?\n"
              "set memory 1 to ' lead'\n"
              "set memory 1 to 'trail '\n"
              "set memory 1 to ''\n"
              "set memory 1 to 'a\tb'\n"
              "set memory 1 to '$name and $5'\n"
              "set memory 1 to 'say ''hi'''\n"
              "set memory 1 to 'Get memory 1 as text'\n"
              "set memory 1 to 'memory 1'\n"
              "set memory 1 to 'block quote'\n"
              "set memory 1 to 'input'\n"
              "set memory 1 to 'FILE x'\n"
              "set memory 1 to getting inputs\n"
              "set memory 1 to 32\n"
              "set memory 1 to true\n"
              "set memory 1 to {x}\n"
              "set memory 1 to caf\xC3\xA9 \xE2\x82\xAC\n"
              "print to from then do and else end\n"
              "print end quote\n");
    CHECK(round_trips("assign memory 1 as text\n"
                      "set memory 1 to It's   3 o'clock, isn't it?\n"
                      "set memory 1 to ' lead'\nset memory 1 to 'trail '\nset memory 1 to ''\n"
                      "set memory 1 to 'a\tb'\nset memory 1 to '$name and $5'\n"
                      "set memory 1 to 'say ''hi'''\nset memory 1 to 'Get memory 1 as text'\n"
                      "set memory 1 to 'memory 1'\nset memory 1 to 'block quote'\n"
                      "set memory 1 to 'input'\nset memory 1 to 'FILE x'\nset memory 1 to 32\n"
                      "set memory 1 to true\nset memory 1 to '{x}'\n"
                      "set memory 1 to 'a\rb'\nset memory 1 to '\x01\x7F'\n"
                      "print 'to from then do and else end'\nprint 'end quote'\n"
                      "print 'file'\nprint ''\nprint '  '\n"));
}

static void block_quotes(void)
{
    const char *source = "assign memory 1 as text\n"
                         "assign memory 2 as an integer\n"
                         "if get memory 2 as an integer equals 0 then start\n"
                         "    set memory 1 to block quote\n"
                         "    {{x}} is {get memory 2 as an integer}{get memory 1 as text}\n"
                         "\n"
                         "      kept  \n"
                         "    \tend quote later\n"
                         "    end quote\n"
                         "    print block quote\n"
                         "    one\n"
                         "    two\n"
                         "    end quote\n"
                         "    print block quote\n"
                         "    {get memory 2 as an integer}\n"
                         "    end quote\n"
                         "    print block quote\n"
                         "    \n"
                         "    end quote\n"
                         "    print block quote\n"
                         "    end quote\n"
                         "end\n";
    CHECK(round_trips(source));
    CHECK_STR(reversed(source),
              "assign memory 1 as text\n"
              "assign memory 2 as an integer\n"
              "if get memory 2 as an integer equals 0 then start\n"
              "    set memory 1 to block quote\n"
              "    {{x}} is {get memory 2 as an integer}{get memory 1 as text}\n"
              "    \n"
              "      kept  \n"
              "    \tend quote later\n"
              "    end quote\n"
              "    print block quote\n"
              "    one\n"
              "    two\n"
              "    end quote\n"
              "    print block quote\n"
              "    {get memory 2 as an integer}\n"
              "    end quote\n"
              "    print ''\n"
              "    print ''\n"
              "end\n");
}

static void numbers_and_conditions(void)
{
    const char *source =
        "assign memory 1 as an integer\n"
        "assign memory 2 as a decimal\n"
        "assign memory 3 as a boolean\n"
        "assign memory 4 as text\n"
        "set memory 1 to -9223372036854775808\n"
        "set memory 1 to 9223372036854775807\n"
        "set memory 2 to 15000000000000000000000000\n"
        "set memory 2 to 0.00000025\n"
        "set memory 2 to -0.0\n"
        "set memory 2 to 3\n"
        "set memory 2 from 3\n"
        "set memory 1 from 2.5\n"
        "set memory 1 from '12'\n"
        "set memory 4 from 12\n"
        "set memory 4 from 2.5\n"
        "set memory 4 from true\n"
        "set memory 3 from 'yes'\n"
        "set memory 2 to get memory 1 as an integer\n"
        "set memory 1 from get memory 2 as a decimal\n"
        "add get memory 1 as an integer to memory 2\n"
        "multiply memory 2 by 4\n"
        "divide memory 2 by get memory 2 as a decimal\n"
        "subtract -5 from memory 1\n"
        "if 2 greater than or equal to 1.5 and 1 equals 1 and 'a' less than 'b' then print x\n"
        "if get memory 1 as an integer less than 2.5 and 3 greater than get memory 2 as a "
        "decimal then print x\n"
        "while get memory 3 as a boolean does not equal true and get memory 4 as text equals "
        "'it''s' do set memory 3 to true\n";
    CHECK(round_trips(source));
    CHECK(strstr(reversed(source), "set memory 2 to 3.0\n") != NULL);
    CHECK(strstr(reversed(source), "if 2.0 greater than or equal to 1.5 and 1 equals 1 and 'a' "
                                   "less than 'b' then print x\n") != NULL);
    CHECK(strstr(reversed(source), "if get memory 1 as an integer less than 2.5 and 3.0 greater "
                                   "than get memory 2 as a decimal then print x\n") != NULL);
    CHECK(strstr(reversed(source), "set memory 1 from '12'\n") != NULL);
}

static void blocks(void)
{
    /* One statement stays on the line; anything else gets start and end. */
    CHECK_STR(reversed("assign memory 1 as an integer\n"
                       "if get memory 1 as an integer equals 1 then start\n"
                       "print one\n"
                       "end\n"
                       "else start\n"
                       "if get memory 1 as an integer equals 2 then start\n"
                       "print two\n"
                       "end\n"
                       "else start\n"
                       "print a\n"
                       "print b\n"
                       "end\n"
                       "end\n"
                       "while get memory 1 as an integer less than 9 do start\n"
                       "while get memory 1 as an integer less than 5 do start\n"
                       "add 1 to memory 1\n"
                       "end\n"
                       "end\n"
                       "if get memory 1 as an integer equals 3 then start\n"
                       "end\n"
                       "else start\n"
                       "end\n"
                       "if get memory 1 as an integer equals 3 then start\n"
                       "if get memory 1 as an integer equals 4 then print x\n"
                       "end\n"
                       "else start\n"
                       "if get memory 1 as an integer equals 5 then print y\n"
                       "print z\n"
                       "end\n"),
              "assign memory 1 as an integer\n"
              "if get memory 1 as an integer equals 1 then print one\n"
              "else if get memory 1 as an integer equals 2 then print two\n"
              "else start\n"
              "    print a\n"
              "    print b\n"
              "end\n"
              "while get memory 1 as an integer less than 9 do start\n"
              "    while get memory 1 as an integer less than 5 do add 1 to memory 1\n"
              "end\n"
              "if get memory 1 as an integer equals 3 then start\n"
              "end\n"
              "else start\n"
              "end\n"
              "if get memory 1 as an integer equals 3 then start\n"
              "    if get memory 1 as an integer equals 4 then print x\n"
              "end\n"
              "else start\n"
              "    if get memory 1 as an integer equals 5 then print y\n"
              "    print z\n"
              "end\n");
    CHECK(round_trips("assign memory 1 as an integer\n"
                      "if get memory 1 as an integer equals 3 then start\n"
                      "if get memory 1 as an integer equals 4 then print x\n"
                      "else print block quote\n"
                      "a {get memory 1 as an integer}\n"
                      "end quote\n"
                      "end\n"
                      "else if get memory 1 as an integer equals 5 then start\n"
                      "end\n"
                      "else if get memory 1 as an integer equals 6 then print six\n"
                      "while get memory 1 as an integer less than 0 do start\n"
                      "end\n"));
}

/* A pool of 10 is the size a line gives when it names none, so that is
 * how it is written back; text that ends like a pool's size is quoted. */
static void databases(void)
{
    CHECK(round_trips("assign memory 1 as text\n"
                      "connect to sqlite app.db\n"
                      "connect to postgres postgres://localhost/app\n"
                      "connect to postgres get memory 1 as text with 1 connections\n"
                      "connect to postgres get DATABASE_URL from env with 1000 connections\n"
                      "connect to postgres 'host=localhost dbname=app' with 20 connections\n"
                      "connect to postgres 'app with 5 connections'\n"
                      "connect to postgres 'app with 5 connections' with 7 connections\n"
                      "disconnect\n"));
    CHECK_STR(reversed("connect to postgres dbname=app with 10 connections\n"),
              "connect to postgres dbname=app\n");
    CHECK_STR(reversed("connect to postgres 'app WITH 5 Connections'\n"),
              "connect to postgres app WITH 5 Connections with 10 connections\n");
    CHECK_STR(reversed("connect to postgres 'connections=5'\n"),
              "connect to postgres connections=5 with 10 connections\n");
}

/* Random values come back as they were written, with a decimal bound
 * written as one, and `number` between decimals as `decimal`. */
static void randoms(void)
{
    CHECK(round_trips("assign memory 1 as text\nassign memory 2 as an integer\n"
                      "assign memory 3 as a decimal\nassign memory 4 as a group of text\n"
                      "assign memory 5 as a thing\n"
                      "set memory 2 to 3\nset memory 3 to 2.5\n"
                      "set memory 1 to get random text of 8 characters\n"
                      "set memory 1 to get random text of get memory 2 as an integer "
                      "characters\n"
                      "set memory 1 to get random uuid\nset memory 1 to get random uuid7\n"
                      "set memory 1 from get random number between 1 and 6\n"
                      "set memory 1 from get random decimal between 0.5 and 9.0\n"
                      "set memory 2 from get random number between -5 and get memory 2 as an "
                      "integer\n"
                      "set memory 2 from get random text of 3 characters\n"
                      "set memory 3 from get random number between 1 and 6\n"
                      "set memory 3 from get random decimal between get memory 2 as an "
                      "integer and get memory 3 as a decimal\n"
                      "set memory 3 from get random decimal between 0.0 and 1.0\n"
                      "print get random number between -9223372036854775808 and "
                      "9223372036854775807\n"
                      "print get random uuid\n"
                      "add get random number between 1 and 6 to memory 4\n"
                      "set id of memory 5 as text to get random uuid7\n"
                      "connect to sqlite get random text of 8 characters\n"
                      "connect to postgres get random uuid with 3 connections\n"
                      "if get random number between 1 and 6 equals 6 and get memory 3 as a "
                      "decimal less than get random number between 1 and 6 and get random "
                      "uuid does not equal get memory 1 as text then print lucky\n"
                      "while get random decimal between 0.0 and 1.0 less than 0.5 do print "
                      "again\n"));
    CHECK_STR(reversed("print get random number between 0.5 and 2\n"),
              "print get random decimal between 0.5 and 2.0\n");
    CHECK_STR(reversed("print get random decimal between 0 and 1\n"),
              "print get random decimal between 0.0 and 1.0\n");
    CHECK_STR(reversed("print get random text of 1 character\n"),
              "print get random text of 1 characters\n");
    CHECK_STR(reversed("assign memory 1 as an integer\nset memory 1 to GET RANDOM NUMBER "
                       "BETWEEN 1 AND 6\n"),
              "assign memory 1 as an integer\nset memory 1 from get random number between 1 "
              "and 6\n");
}

static void environment(void)
{
    const char *source = "assign memory 1 as text\n"
                         "assign memory 2 as an integer\n"
                         "set memory 1 to get Home from env\n"
                         "set memory 2 from get PORT from env\n"
                         "print get home from env\n"
                         "if env has port and get mode from env equals 'dev' and 'x' less than "
                         "get mode from env then print x\n"
                         "while input remains and env has port do set memory 1 from input\n";
    CHECK(round_trips(source));
    CHECK_STR(reversed(source), source);
}

/* Programs built by hand, as no source could spell them. */
static FnbWriter writer;

static void load_and_reverse(uint32_t highest)
{
    FnbProgram program;
    reset();
    writer.highest_id = highest;
    CHECK(fnb_finish(&writer, &fnb, &fnb_length));
    fnb_writer_free(&writer);
    CHECK(fnb_load("app.fnb", fnb, fnb_length, &program, &diagnostics));
    reverse_transpile("app.fnb", &program, &festl, &festl_length, &diagnostics);
}

static void unwritable(const char *text, size_t length, int as_path)
{
    uint64_t operands[2];
    fnb_writer_init(&writer);
    operands[0] = 1;
    fnb_emit(&writer, OP_MEMORY_ASSIGN + FNB_TEXT, 0, operands, 1);
    operands[1] = fnb_text(&writer, text, length);
    if (as_path) {
        fnb_emit(&writer, OP_READ_FILE_TEXT, 0, operands, 2);
    } else {
        fnb_emit(&writer, OP_MEMORY_SET_TEXT, FNB_VALUE_CONSTANT, operands, 2);
    }
    load_and_reverse(1);
    CHECK(festl == NULL && diagnostics.count == 1);
    CHECK_STR(diagnostics.count == 1 ? diagnostics.items[0] : "",
              "app.fnb, instruction 1: its text can't be written in .festl.");
}

/* A property takes its text on one line, so text with a line break in
 * it is not something .festl can set one to. */
static void unwritable_property(void)
{
    uint64_t operands[2];
    fnb_writer_init(&writer);
    operands[0] = 1;
    fnb_emit(&writer, OP_MEMORY_ASSIGN + FNB_THING, 0, operands, 1);
    operands[0] = fnb_property(&writer, 1, "note", 4);
    operands[1] = fnb_text(&writer, "one\ntwo", 7);
    fnb_emit(&writer, OP_SET_PROPERTY + FNB_TEXT, FNB_VALUE_CONSTANT, operands, 2);
    load_and_reverse(1);
    CHECK(festl == NULL && diagnostics.count == 1);
    CHECK_STR(diagnostics.count == 1 ? diagnostics.items[0] : "",
              "app.fnb, instruction 1: its text can't be written in .festl.");
}

/* A query keeps its SQL on one line, which trims its ends, so SQL with a
 * line break, with a space at either end, or with nothing in it is not
 * something .festl can spell. */
static void unwritable_query(const char *sql, size_t length, int rows)
{
    uint64_t operands[3];
    fnb_writer_init(&writer);
    operands[0] = 1;
    fnb_emit(&writer, OP_MEMORY_ASSIGN + FNB_GROUP, (unsigned)FNB_THING << FNB_GROUP_ITEM_SHIFT,
             operands, 1);
    operands[1] = FNB_PART_CONSTANT;
    operands[2] = fnb_text(&writer, sql, length);
    if (rows) {
        fnb_emit(&writer, OP_QUERY_ROWS, 0, operands, 3);
    } else {
        fnb_emit(&writer, OP_UNSAFE_QUERY, 0, operands + 1, 2);
    }
    load_and_reverse(1);
    CHECK(festl == NULL && diagnostics.count == 1);
    CHECK_STR(diagnostics.count == 1 ? diagnostics.items[0] : "",
              "app.fnb, instruction 1: its text can't be written in .festl.");
}

static void text_festl_cannot_write(void)
{
    unwritable_property();
    for (int rows = 0; rows < 2; rows++) {
        unwritable_query("select 1\nfrom t", 15, rows);
        unwritable_query(" select 1", 9, rows);
        unwritable_query("\tselect 1", 9, rows);
        unwritable_query("select 1 ", 9, rows);
        unwritable_query("select 1\t", 9, rows);
        unwritable_query("select 1\r", 9, rows);
        unwritable_query("", 0, rows);
        unwritable_query("select 'it", 10, rows);
    }
    unwritable("first\nend quote", 15, 0);     /* a line that would close the quote */
    unwritable("first\n  End   Quote  ", 21, 0);
    unwritable("first\r\nsecond", 13, 0);      /* a carriage return a line would lose */
    unwritable("first\nsecond\r", 13, 0);
    unwritable("a\nb.txt", 7, 1);              /* a line break outside a block quote */

    /* A carriage return inside a line, and `end quote` with more beside
     * it, are fine. */
    uint64_t operands[2] = {1, 0};
    fnb_writer_init(&writer);
    fnb_emit(&writer, OP_MEMORY_ASSIGN + FNB_TEXT, 0, operands, 1);
    operands[1] = fnb_text(&writer, "a\rb\nend quote now", 17);
    fnb_emit(&writer, OP_MEMORY_SET_TEXT, FNB_VALUE_CONSTANT, operands, 2);
    load_and_reverse(1);
    CHECK(festl != NULL && diagnostics.count == 0);
}

static void deep_nesting(void)
{
    /* Thousands of blocks inside one another need no deep recursion. */
    enum { DEPTH = 4000 };
    uint64_t operands[3] = {1, 0, 0};
    fnb_writer_init(&writer);
    fnb_emit(&writer, OP_MEMORY_ASSIGN + FNB_INTEGER, 0, operands, 1);
    operands[0] = OP_COMPARE_AS(FNB_EQUALS, FNB_INTEGER);
    operands[1] = operands[2] = 1;
    for (int i = 0; i < DEPTH; i++) {
        fnb_emit(&writer, i % 2 ? OP_WHILE : OP_IF, 0, operands, 3);
    }
    for (int i = 0; i < DEPTH; i++) {
        fnb_emit(&writer, OP_END, 0, NULL, 0);
    }
    load_and_reverse(1);
    CHECK(festl != NULL && diagnostics.count == 0);
    size_t lines = 0;
    for (size_t i = 0; i < festl_length; i++) {
        lines += festl[i] == '\n';
    }
    CHECK(lines == 1 + 2 * DEPTH);
}

void test_reverse(void)
{
    diagnostics_init(&diagnostics);
    decimals();
    the_specification_example();
    text_values();
    block_quotes();
    numbers_and_conditions();
    blocks();
    environment();
    databases();
    randoms();
    text_festl_cannot_write();
    deep_nesting();
    reset();
    diagnostics_free(&diagnostics);
}
