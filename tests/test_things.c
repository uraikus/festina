/* Things and their properties (specification.md 3.19), through every
 * pass. */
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
    CHECK(diagnostics.count >= 1);
    CHECK_STR(diagnostics.count > 0 ? diagnostics.items[0] : NULL, expected);
    free(festl);
}

#define USER "assign $u as a thing\n"
#define NAME_RULE                                                                        \
    "a property's name is one word of letters, digits, \"_\" and \"-\", and not a word " \
    "that conditions use, such as \"and\"."

static void source_forms(void)
{
    /* A property takes the type of what it is given, and .festl names it. */
    gives(USER "set name of $u to Bob Smith\nset age of $u to 42\nset r of $u to 2.5\n"
               "set ok of $u to true\nset code of $u to '007'\n"
               "assign $n as an integer\nset n of $u from $n\n",
          "assign memory 1 as a thing\n"
          "set name of memory 1 as text to Bob Smith\n"
          "set age of memory 1 as an integer to 42\n"
          "set r of memory 1 as a decimal to 2.5\n"
          "set ok of memory 1 as a boolean to true\n"
          "set code of memory 1 as text to '007'\n"
          "assign memory 2 as an integer\n"
          "set n of memory 1 as an integer to get memory 2 as an integer\n");
    /* A read names the type it is wanted as: the slot's, or text. */
    gives(USER "assign $n as an integer\nassign $d as a decimal\nassign $b as a boolean\n"
               "assign $t as text\n"
               "set $n from age of $u\nset $d to age of $u\nset $b from age of $u\n"
               "set $t from age of $u\nprint age of $u\nprint $u\n",
          "assign memory 1 as a thing\n"
          "assign memory 2 as an integer\nassign memory 3 as a decimal\n"
          "assign memory 4 as a boolean\nassign memory 5 as text\n"
          "set memory 2 from get age of memory 1 as an integer\n"
          "set memory 3 to get age of memory 1 as a decimal\n"
          "set memory 4 from get age of memory 1 as a boolean\n"
          "set memory 5 from get age of memory 1 as text\n"
          "print get age of memory 1 as text\n"
          "print get memory 1 as a thing\n");
    /* In a condition, the type of the other side; two properties as text. */
    gives(USER "assign $d as a decimal\n"
               "if age of $u equals 4 then print a\n"
               "if 2.5 less than age of $u then print b\n"
               "if age of $u equals $d then print c\n"
               "if age of $u equals true then print d\n"
               "if age of $u equals 'x' then print e\n"
               "if age of $u equals id of $u then print f\n"
               "if $u has age and $u is empty then print g\n",
          "assign memory 1 as a thing\nassign memory 2 as a decimal\n"
          "if get age of memory 1 as an integer equals 4 then print a\n"
          "if 2.5 less than get age of memory 1 as a decimal then print b\n"
          "if get age of memory 1 as a decimal equals get memory 2 as a decimal then print c\n"
          "if get age of memory 1 as a boolean equals true then print d\n"
          "if get age of memory 1 as text equals 'x' then print e\n"
          "if get age of memory 1 as text equals get id of memory 1 as text then print f\n"
          "if memory 1 has age and memory 1 is empty then print g\n");
    /* `count` is a property of a thing and a count of a group. */
    gives(USER "assign $g as a group of text\nassign $n as an integer\n"
               "set $n to count of $u\nset $n to count of $g\nadd count of $u to $g\n",
          "assign memory 1 as a thing\nassign memory 2 as a group of text\n"
          "assign memory 3 as an integer\n"
          "set memory 3 to get count of memory 1 as an integer\n"
          "set memory 3 to count of memory 2\n"
          "add get count of memory 1 as text to memory 2\n");
}

static void source_mistakes(void)
{
    source_fails(USER "assign $t as text\nset name of $t to x\n", 3,
                 "$t is text, and only a thing has properties.");
    source_fails(USER "assign $t as text\nprint name of $t\n", 3,
                 "$t is text, and only a thing has properties.");
    source_fails(USER "set name $u to x\n", 2,
                 "\"set\" needs a slot or a property, as in \"set $name to Bob\" or \"set name "
                 "of $user to Bob\".");
    source_fails(USER "set name of $u\n", 2,
                 "\"set\" needs \"to\" or \"from\" after the property.");
    source_fails(USER "set name of $u to\n", 2, "\"set\" needs a value after \"to\".");
    source_fails(USER "set and of $u to x\n", 2, NAME_RULE);
    source_fails(USER "set 9a of $u to x\n", 2, NAME_RULE);
    source_fails(USER "set a.b of $u to x\n", 2, NAME_RULE);
    source_fails(USER "print equals of $u\n", 2, NAME_RULE);
    source_fails(USER "set a of $u to b of $u\n", 2,
                 "\"a property set from a property\" can't be transpiled yet.");
    source_fails(USER "assign $f as a file\nset $f from name of $u\n", 3,
                 "a property is read into text, a number, a boolean, a thing or a group, but $f "
                 "is a file.");
    source_fails(USER "assign $t as text\nif $t has name then print x\n", 3,
                 "$t is text, and only a thing has properties.");
    source_fails(USER "assign $t as text\nif $t is empty then print x\n", 3,
                 "$t is text, and only a thing or a group can be empty.");
    source_fails(USER "if $u has and then print x\n", 2,
                 "this condition can't be transpiled yet.");
    source_fails(USER "if name of $u equals $u then print x\n", 2,
                 "can't compare a property with a thing.");
    source_fails(USER "assign $g as a group of integers\nadd age of $u to $g\n", 3,
                 "\"a property added to a group of numbers or booleans\" can't be transpiled "
                 "yet.");
    source_fails(USER "free $u\nprint name of $u\n", 3, "$u isn't assigned.");
    /* A thing a block also uses is locked like any slot. */
    source_fails(USER "without blocking start b\n    set a of $u to 1\nend b\nprint a of $u\n"
                      "wait for b\n",
                 3, "$u can be used by another context at the same time, so lock it first.");
    source_fails(USER "without blocking start b\n    lock $u\n    set a of $u to 1\n"
                      "    unlock $u\nend b\nif $u has a then print x\nwait for b\n",
                 7, "$u can be used by another context at the same time, so lock it first.");
}

/* ---- .festl ---- */

static void compiles(const char *festl)
{
    uint8_t *fnb = NULL;
    size_t fnb_length = 0;
    diagnostics_free(&diagnostics);
    diagnostics_init(&diagnostics);
    CHECK(transpile_phase2("app.festl", festl, strlen(festl), NULL, 0, &fnb, &fnb_length,
                           &diagnostics));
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

#define THING "assign memory 1 as a thing\n"
#define SET_FORM                                                                         \
    ".festl sets a property with \"set <name> of memory 1 as <type> to <value>\", with " \
    "text, an integer, a decimal, a boolean, a thing or a group as the type."

static void literal_forms(void)
{
    compiles(THING "set a of memory 1 as text to x y\nset a of memory 1 as text to 'x'\n"
                   "set a of memory 1 as text to get HOME from env\n"
                   "set b of memory 1 as a decimal to 2\nset b of memory 1 as a decimal to 2.5\n"
                   "set c of memory 1 as a boolean to false\n"
                   "assign memory 2 as an integer\n"
                   "set d of memory 1 as an integer to get memory 2 as an integer\n"
                   "set memory 2 from get d of memory 1 as an integer\n"
                   "assign memory 3 as text\nset memory 3 to get d of memory 1 as text\n"
                   "print get d of memory 1 as text\nprint get memory 1 as a thing\n"
                   "assign memory 4 as a group of text\n"
                   "add get d of memory 1 as text to memory 4\n"
                   "if memory 1 has d and memory 1 is empty and get d of memory 1 as an "
                   "integer equals 4 and 2.5 greater than get d of memory 1 as a decimal and "
                   "get a of memory 1 as text equals get b of memory 1 as text then print x\n"
                   "clear memory 1\n");
}

static void literal_mistakes(void)
{
    literal_fails(THING "set a of memory 1 to x\n", 2, SET_FORM);
    literal_fails(THING "set a of memory 1 as a file to x\n", 2, SET_FORM);
    literal_fails(THING "set a of memory 1 as a thing to x\n", 2,
                  "this line sets the property as a thing, but received text.");
    literal_fails(THING "set a of memory 1 as text to\n", 2, "\"set\" needs a value after \"to\".");
    literal_fails(THING "set a b to x\n", 2,
                  "\"set\" needs a slot, a property of a thing, or \"the\" and a part of the "
                  "response.");
    literal_fails("assign memory 1 as text\nset a of memory 1 as text to x\n", 2,
                  "memory 1 is text, and only a thing has properties.");
    literal_fails(THING "set and of memory 1 as text to x\n", 2, NAME_RULE);
    literal_fails(THING "set a of memory 1 as an integer to x\n", 2,
                  "this line sets the property as an integer, but received text.");
    literal_fails(THING "set a of memory 1 as an integer to 2.5\n", 2,
                  "this line sets the property as an integer, but received a decimal.");
    literal_fails(THING "set a of memory 1 as a boolean to 1\n", 2,
                  "this line sets the property as a boolean, but received an integer.");
    literal_fails(THING "assign memory 2 as text\n"
                        "set a of memory 1 as an integer to get memory 2 as text\n",
                  3, "this line sets the property as an integer, but received text.");
    literal_fails(THING "set a of memory 1 as an integer to get HOME from env\n", 2,
                  "this line sets the property as an integer, but received text.");
    literal_fails(THING "set a of memory 1 as text to get b of memory 1 as text\n", 2,
                  "\"a property set from a property\" can't be compiled yet.");
    literal_fails(THING "print get a of memory 1\n", 2,
                  ".festl reads a property with \"get <name> of memory 1 as <type>\", with text, "
                  "an integer, a decimal, a boolean, a thing or a group as the type.");
    literal_fails(THING "print get a of memory 1 as a file\n", 2,
                  ".festl reads a property with \"get <name> of memory 1 as <type>\", with text, "
                  "an integer, a decimal, a boolean, a thing or a group as the type.");
    literal_fails(THING "print get a of memory 1 as a thing\n", 2,
                  "a property is read as text here: write \"as text\".");
    literal_fails(THING "print get a of memory 1 as an integer\n", 2,
                  "a property is read as text here: write \"as text\".");
    literal_fails("assign memory 1 as text\nprint get a of memory 1 as text\n", 2,
                  "memory 1 is text, and only a thing has properties.");
    literal_fails(THING "free memory 1\nprint get a of memory 1 as text\n", 3,
                  "memory 1 isn't assigned.");
    literal_fails(THING "assign memory 2 as an integer\n"
                        "set memory 2 from get a of memory 1 as text\n",
                  3, "memory 2 is an integer, but this line reads the property as text.");
    literal_fails(THING "assign memory 2 as a group of integers\n"
                        "add get a of memory 1 as an integer to memory 2\n",
                  3, "memory 2 is a group of integers, so it can't take text.");
    literal_fails(THING "if get a of memory 1 as an integer equals 'x' then print x\n", 2,
                  "can't compare an integer with text.");
    literal_fails("assign memory 1 as text\nif memory 1 has a then print x\n", 2,
                  "memory 1 is text, and only a thing has properties.");
    literal_fails("assign memory 1 as text\nif memory 1 is empty then print x\n", 2,
                  "memory 1 is text, and only a thing or a group can be empty.");
    literal_fails(THING "if 1 has a then print x\n", 2,
                  "\"has\" needs a thing before it, such as memory 1.");
    compiles(THING "on request start\n    respond with get memory 1 as a thing\nend\n");
}

/* ---- Files made by hand ---- */

#define EMIT(opcode, flags, ...)                                                         \
    fnb_emit(&writer, (uint16_t)(opcode), (uint16_t)(flags), (uint64_t[]){__VA_ARGS__},  \
             sizeof((uint64_t[]){__VA_ARGS__}) / sizeof(uint64_t))

#define PROPERTY ((unsigned)FNB_SOURCE_PROPERTY << FNB_VALUE_SOURCE_SHIFT)

/* assign memory 1 as a thing, memory 2 as an integer, memory 3 as text. */
static void begin(void)
{
    fnb_writer_free(&writer);
    fnb_writer_init(&writer);
    EMIT(OP_MEMORY_ASSIGN + FNB_THING, 0, 1);
    EMIT(OP_MEMORY_ASSIGN + FNB_INTEGER, 0, 2);
    EMIT(OP_MEMORY_ASSIGN + FNB_TEXT, 0, 3);
}

static bool load(void)
{
    free(bytes);
    bytes = NULL;
    fnb_use_slot(&writer, 7);
    CHECK(fnb_finish(&writer, &bytes, &length));
    diagnostics_free(&diagnostics);
    diagnostics_init(&diagnostics);
    FnbProgram program;
    return bytes != NULL && fnb_load("app.fnb", bytes, length, &program, &diagnostics);
}

static void rejected(const char *message)
{
    CHECK(!load());
    CHECK(diagnostics.count == 1);
    CHECK_STR(diagnostics.count > 0 ? diagnostics.items[0] : NULL, message);
}

#define DAMAGED "app.fnb, instruction 3: the instruction is damaged."

static void loaded_files(void)
{
    uint64_t age, text;
    begin();
    age = fnb_property(&writer, 1, "age", 3);
    text = fnb_text(&writer, "x", 1);
    EMIT(OP_SET_PROPERTY + FNB_INTEGER, FNB_VALUE_CONSTANT, age, 5);
    EMIT(OP_SET_PROPERTY + FNB_INTEGER, 0, age, 2);
    EMIT(OP_SET_PROPERTY + FNB_TEXT, FNB_VALUE_CONSTANT, age, text);
    EMIT(OP_SET_PROPERTY + FNB_TEXT, PROPERTY, age, age);
    EMIT(OP_MEMORY_SET_TEXT, PROPERTY, 3, age);
    EMIT(OP_CONVERT_PAIR(FNB_TEXT, FNB_INTEGER), PROPERTY, 2, age);
    EMIT(OP_PRINT_TEXT, PROPERTY, age);
    EMIT(OP_PRINT_THING, 0, 1);
    EMIT(OP_IF, 0, OP_HAS_PROPERTY, age, 0, OP_IS_EMPTY, 1, 0,
         OP_COMPARE_AS(FNB_EQUALS, FNB_INTEGER) |
             ((uint64_t)FNB_SOURCE_PROPERTY << FNB_LEFT_SOURCE_SHIFT),
         age, 2,
         OP_COMPARE_AS(FNB_LESS_THAN, FNB_DECIMAL) |
             ((uint64_t)FNB_SOURCE_PROPERTY << FNB_RIGHT_SOURCE_SHIFT) | FNB_LEFT_WIDEN,
         2, age);
    fnb_emit(&writer, OP_END, 0, NULL, 0);
    CHECK(load());
    for (size_t i = 0; i < diagnostics.count; i++) {
        fprintf(stderr, "    unexpected: %s\n", diagnostics.items[i]);
    }

    /* The property's slot is a thing that is assigned. */
    begin();
    EMIT(OP_PRINT_TEXT, PROPERTY, fnb_property(&writer, 2, "age", 3));
    rejected("app.fnb, instruction 3: memory 2 is an integer, but PRINT_TEXT needs a thing.");
    begin();
    EMIT(OP_SET_PROPERTY + FNB_INTEGER, FNB_VALUE_CONSTANT, fnb_property(&writer, 3, "a", 1), 5);
    rejected("app.fnb, instruction 3: memory 3 is text, but SET_PROPERTY_INTEGER needs a "
             "thing.");
    begin();
    EMIT(OP_PRINT_TEXT, PROPERTY, fnb_property(&writer, 9, "age", 3));
    rejected("app.fnb, instruction 3: memory 9 is no slot of this file.");
    begin();
    age = fnb_property(&writer, 1, "age", 3);
    EMIT(OP_MEMORY_FREE, 0, 1);
    EMIT(OP_PRINT_TEXT, PROPERTY, age);
    rejected("app.fnb, instruction 4: memory 1 isn't assigned.");
    begin();
    EMIT(OP_PRINT_THING, 0, 2);
    rejected("app.fnb, instruction 3: memory 2 is an integer, but PRINT_THING needs a thing.");
    begin();
    EMIT(OP_IF, 0, OP_IS_EMPTY, 3, 0);
    fnb_emit(&writer, OP_END, 0, NULL, 0);
    rejected("app.fnb, instruction 3: memory 3 is text, but IS_EMPTY needs a thing or a "
             "group.");

    /* Its name lies inside the constants and is one plain word. */
    begin();
    EMIT(OP_PRINT_TEXT, PROPERTY, ((uint64_t)1 << 32) | 5000);
    rejected("app.fnb, instruction 3: its text lies outside the file.");
    begin();
    age = fnb_property(&writer, 1, "age", 3);
    writer.constants[age & 0xFFFFFFFFu] = 200; /* a length that runs past the end */
    EMIT(OP_PRINT_TEXT, PROPERTY, age);
    rejected("app.fnb, instruction 3: its text lies outside the file.");
    begin();
    age = fnb_property(&writer, 1, "age", 3);
    writer.constants[age & 0xFFFFFFFFu] = 0;
    EMIT(OP_PRINT_TEXT, PROPERTY, age);
    rejected("app.fnb, instruction 3: its text lies outside the file.");
    begin();
    EMIT(OP_PRINT_TEXT, PROPERTY, fnb_property(&writer, 1, "a b", 3));
    rejected(DAMAGED);
    begin();
    EMIT(OP_PRINT_TEXT, PROPERTY, fnb_property(&writer, 1, "a\nprint x", 9));
    rejected(DAMAGED);
    begin();
    EMIT(OP_PRINT_TEXT, PROPERTY, fnb_property(&writer, 1, "AND", 3));
    rejected(DAMAGED);
    begin();
    EMIT(OP_PRINT_TEXT, PROPERTY, fnb_property(&writer, 1, "\xff", 1));
    rejected("app.fnb, instruction 3: its text isn't valid UTF-8.");

    /* What a property takes is of the opcode's type. */
    begin();
    age = fnb_property(&writer, 1, "age", 3);
    EMIT(OP_SET_PROPERTY + FNB_INTEGER, 0, age, 3);
    rejected("app.fnb, instruction 3: memory 3 is text, but SET_PROPERTY_INTEGER needs an "
             "integer.");
    begin();
    age = fnb_property(&writer, 1, "age", 3);
    EMIT(OP_SET_PROPERTY + FNB_BOOLEAN, FNB_VALUE_CONSTANT, age, 2);
    rejected("app.fnb, instruction 3: its constant is damaged.");
    begin();
    age = fnb_property(&writer, 1, "age", 3);
    EMIT(OP_SET_PROPERTY + FNB_INTEGER, PROPERTY, age, age);
    rejected(DAMAGED);
    begin();
    age = fnb_property(&writer, 1, "age", 3);
    EMIT(OP_SET_PROPERTY + FNB_TEXT, PROPERTY | FNB_VALUE_CONSTANT, age, age);
    rejected(DAMAGED);
    begin();
    age = fnb_property(&writer, 1, "age", 3);
    EMIT(OP_SET_PROPERTY + FNB_TEXT, 0, age);
    CHECK(!load());

    /* The conditions about a thing take nothing on the right. */
    begin();
    age = fnb_property(&writer, 1, "age", 3);
    EMIT(OP_IF, 0, OP_HAS_PROPERTY, age, 1);
    fnb_emit(&writer, OP_END, 0, NULL, 0);
    rejected("app.fnb, instruction 3: its condition is damaged.");
    begin();
    age = fnb_property(&writer, 1, "age", 3);
    EMIT(OP_IF, 0,
         OP_COMPARE_AS(FNB_EQUALS, FNB_INTEGER) |
             ((uint64_t)FNB_SOURCE_PROPERTY << FNB_LEFT_SOURCE_SHIFT) | FNB_LEFT_CONSTANT,
         age, 2);
    fnb_emit(&writer, OP_END, 0, NULL, 0);
    rejected("app.fnb, instruction 3: its condition is damaged.");
}

/* ---- The runtime ---- */

static void json_is(const FestThing *thing, const char *expected)
{
    FestText text = {NULL, 0, 0};
    festkit_json_thing(thing, &text);
    CHECK(text.length == strlen(expected) && memcmp(text.data, expected, text.length) == 0);
    if (text.length != strlen(expected) || memcmp(text.data, expected, text.length) != 0) {
        fprintf(stderr, "    got %.*s\n", (int)text.length, text.data);
    }
    festrt_text_free(&text);
}

static uint64_t bits_of(double value)
{
    uint64_t bits;
    memcpy(&bits, &value, sizeof bits);
    return bits;
}

static void things_at_run_time(void)
{
    FestThing *thing = NULL;
    FestText text = {NULL, 0, 0};
    json_is(NULL, "{}");
    CHECK(festrt_thing_empty(NULL));
    CHECK(!festrt_thing_has(NULL, "a", 1, 0));
    festrt_thing_set_text(NULL, "a", 1, "x", 1, 0); /* nothing to set it on */
    festrt_thing_set_bits(NULL, "a", 1, 2, 1, 0);
    festrt_thing_get_text(NULL, "a", 1, &text, 0);
    CHECK(text.length == 0);

    festrt_thing_assign(&thing);
    CHECK(thing != NULL && festrt_thing_empty(thing));
    json_is(thing, "{}");
    festrt_thing_set_text(thing, "Name", 4, "Bob", 3, 0);
    festrt_thing_set_bits(thing, "age", 3, 2, 42, 0);
    festrt_thing_set_bits(thing, "ratio", 5, 3, bits_of(2.5), 0);
    festrt_thing_set_bits(thing, "ok", 2, 4, 7, 0);
    festrt_thing_set_bits(thing, "bad", 3, 9, 7, 0); /* no such type: ignored */
    for (int i = 0; i < 20; i++) {
        char name[8];
        int size = snprintf(name, sizeof name, "p%d", i);
        festrt_thing_set_bits(thing, name, (uint64_t)size, 2, (uint64_t)i, 0);
    }
    CHECK(thing->count == 24);
    CHECK(!festrt_thing_empty(thing));
    /* Names ignore case, and the first spelling stays. */
    CHECK(festrt_thing_has(thing, "NAME", 4, 0) && festrt_thing_has(thing, "name", 4, 0));
    CHECK(!festrt_thing_has(thing, "nam", 3, 0) && !festrt_thing_has(thing, "names", 5, 0));
    festrt_thing_set_text(thing, "NAME", 4, "Robert", 6, 0);
    CHECK(thing->count == 24);
    festrt_thing_get_text(thing, "name", 4, &text, 0);
    CHECK(text.length == 6 && memcmp(text.data, "Robert", 6) == 0);
    /* A property's own text can be set back into it. */
    festrt_thing_set_text(thing, "name", 4, thing->properties[0].value.text.data + 2, 4, 0);
    festrt_thing_get_text(thing, "name", 4, &text, 0);
    CHECK(text.length == 4 && memcmp(text.data, "bert", 4) == 0);

    /* Each type as each type. */
    festrt_thing_get_text(thing, "age", 3, &text, 0);
    CHECK(text.length == 2 && memcmp(text.data, "42", 2) == 0);
    festrt_thing_get_text(thing, "ratio", 5, &text, 0);
    CHECK(text.length == 3 && memcmp(text.data, "2.5", 3) == 0);
    festrt_thing_get_text(thing, "ok", 2, &text, 0);
    CHECK(text.length == 4 && memcmp(text.data, "true", 4) == 0);
    festrt_thing_get_text(thing, "missing", 7, &text, 0);
    CHECK(text.length == 0);
    CHECK(festrt_thing_get_integer(thing, "age", 3, 0) == 42);
    CHECK(festrt_thing_get_decimal(thing, "age", 3, 0) == 42.0);
    CHECK(festrt_thing_get_decimal(thing, "ratio", 5, 0) == 2.5);
    CHECK(festrt_thing_get_boolean(thing, "ok", 2, 0));
    festrt_thing_set_text(thing, "t", 1, "17", 2, 0);
    CHECK(festrt_thing_get_integer(thing, "t", 1, 0) == 17);
    CHECK(festrt_thing_get_decimal(thing, "T", 1, 0) == 17.0);

    /* Against a number: exactly for two integers, as decimals otherwise. */
    festrt_thing_set_bits(thing, "big", 3, 2, UINT64_C(9007199254740993), 0);
    CHECK(festrt_thing_compare_number(thing, "big", 3, UINT64_C(9007199254740993), false, 0) == 0);
    CHECK(festrt_thing_compare_number(thing, "big", 3, UINT64_C(9007199254740992), false, 0) == 1);
    CHECK(festrt_thing_compare_number(thing, "age", 3, 43, false, 0) == -1);
    CHECK(festrt_thing_compare_number(thing, "age", 3, bits_of(41.5), true, 0) == 1);
    CHECK(festrt_thing_compare_number(thing, "ratio", 5, 2, false, 0) == 1);
    CHECK(festrt_thing_compare_number(thing, "ratio", 5, 3, false, 0) == -1);
    CHECK(festrt_thing_compare_number(thing, "ratio", 5, bits_of(2.5), true, 0) == 0);
    CHECK(festrt_thing_compare_number(thing, "t", 1, 17, false, 0) == 0);
    CHECK(festrt_thing_compare_number(thing, "t", 1, bits_of(17.5), true, 0) == -1);
    festrt_thing_set_text(thing, "t", 1, "1.5", 3, 0);
    CHECK(festrt_thing_compare_number(thing, "t", 1, 1, false, 0) == 1);
    festrt_thing_set_bits(thing, "nan", 3, 3, bits_of(0.0 / 0.0), 0);
    CHECK(festrt_thing_compare_number(thing, "nan", 3, 1, false, 0) == 2);
    CHECK(festrt_thing_compare_number(thing, "age", 3, bits_of(0.0 / 0.0), true, 0) == 2);

    /* A thing two holders share lives until both let go. */
    FestThing *second = thing;
    thing->references++;
    festrt_thing_free(&thing);
    CHECK(thing == NULL && second->references == 1 && second->count > 0);
    festrt_thing_clear(&second);
    CHECK(second == NULL);
    festrt_thing_free(&second); /* nothing to free */

    /* Assigning again starts empty; JSON keeps the order and escapes. */
    festrt_thing_assign(&thing);
    festrt_thing_set_text(thing, "a", 1, "x\"y", 3, 0);
    festrt_thing_set_bits(thing, "b", 1, 2, (uint64_t)-5, 0);
    festrt_thing_set_bits(thing, "c", 1, 3, bits_of(1.0 / 0.0), 0);
    festrt_thing_set_bits(thing, "d", 1, 4, 0, 0);
    festrt_thing_set_bits(thing, "a", 1, 3, bits_of(0.5), 0);
    json_is(thing, "{\"a\":0.5,\"b\":-5,\"c\":null,\"d\":false}");
    festrt_thing_assign(&thing);
    json_is(thing, "{}");
    festrt_thing_free(&thing);
    festrt_text_free(&text);

    CHECK(fnb_property_word("name", 4) && fnb_property_word("_a-9", 4) &&
          fnb_property_word("\xc3\xa9t\xc3\xa9", 5));
    CHECK(!fnb_property_word("", 0) && !fnb_property_word("9a", 2) &&
          !fnb_property_word("-a", 2) && !fnb_property_word("a b", 3) &&
          !fnb_property_word("a..b", 4) && !fnb_property_word("a.", 2) &&
          !fnb_property_word(".a", 2) && !fnb_property_word("a.and", 5) &&
          !fnb_property_word("Memory", 6) &&
          !fnb_property_word("has", 3) && !fnb_property_word("a'b", 3));
    CHECK(fnb_property_word("andy", 4) && fnb_property_word("an", 2) &&
          fnb_property_word("a.b", 3) && fnb_property_word("address.geo.lat", 15));
}


/* ---- Groups of things ---- */

#define USERS "assign $g as a group of things\nassign $u as a thing\n"
#define LITERAL_USERS "assign memory 1 as a group of things\nassign memory 2 as a thing\n"

static void groups_of_things(void)
{
    gives(USERS "add $u to $g\nassign $n as an integer\nset $n to position of $u in $g\n"
                "assign $f as a thing\nset $f from index $n of $g\nset $f to index 2 of $g\n"
                "extract index 1 of $g to $f\n",
          "assign memory 1 as a group of things\nassign memory 2 as a thing\n"
          "add get memory 2 as a thing to memory 1\nassign memory 3 as an integer\n"
          "set memory 3 to position of memory 2 in memory 1\n"
          "assign memory 4 as a thing\n"
          "set memory 4 from index get memory 3 as an integer of memory 1\n"
          "set memory 4 from index 2 of memory 1\n"
          "extract index 1 of memory 1 to memory 4\n");
    /* `this <name>` is a property of the loop's item. */
    gives(USERS "for each thing in $g do start\n"
                "    if this id equals 2 and this has name then print this name\n"
                "    set seen of this to this index\n"
                "end\n",
          "assign memory 1 as a group of things\nassign memory 2 as a thing\n"
          "for each thing in memory 1 as memory 3 at memory 4 do start\n"
          "    if get id of memory 3 as an integer equals 2 and memory 3 has name then print "
          "get name of memory 3 as text\n"
          "    set seen of memory 3 as an integer to get memory 4 as an integer\n"
          "end\n");
    /* The slots that show a group's things are freed with it, each on a
     * line of its own and lowest first; one taken out with `extract`, or
     * freed or assigned again since, is not. */
    gives(USERS "assign $a as a thing\nassign $b as a thing\nassign $c as a thing\n"
                "set $b from index 1 of $g\nadd $u to $g\nset $a from index 1 of $g\n"
                "extract index 1 of $g to $a\nset $c from index 1 of $g\nfree $c\n"
                "if 1 equals 1 then start\n    free $g\nend\n",
          "assign memory 1 as a group of things\nassign memory 2 as a thing\n"
          "assign memory 3 as a thing\nassign memory 4 as a thing\nassign memory 5 as a thing\n"
          "set memory 4 from index 1 of memory 1\nadd get memory 2 as a thing to memory 1\n"
          "set memory 3 from index 1 of memory 1\n"
          "extract index 1 of memory 1 to memory 3\nset memory 5 from index 1 of memory 1\n"
          "free memory 5\n"
          "if 1 equals 1 then start\n    free memory 2\n    free memory 4\n    free memory 1\n"
          "end\n");
    source_fails(USERS "add $u to $g\nfree $g\nprint name of $u\n", 5, "$u isn't assigned.");
    source_fails(USERS "add $u to $g\nif 1 equals 1 then free $g\n", 4,
                 "$u shows a thing of $g and is freed with it, which takes a line of its own: "
                 "free the group inside \"start\" and \"end\".");
    source_fails(USERS "add Bob to $g\n", 3, "$g is a group of things, so it can't take text.");
    source_fails(USERS "assign $t as a group of text\nadd $u to $t\n", 4,
                 "$t is a group of text, so it can't take a thing.");
    source_fails(USERS "assign $t as a group of text\nset $u from index 1 of $t\n", 4,
                 "\"index … of\" needs a group of things, but $t is a group of text.");
    source_fails(USERS "assign $n as an integer\nset $n from index 1 of $g\n", 4,
                 "\"index … of\" gives a thing, but $n is an integer.");
    source_fails(USERS "set $u from index x of $g\n", 3,
                 "\"index\" needs a whole number, such as 1 or an integer slot.");
    source_fails(USERS "set $u from index of $g\n", 3,
                 "\"index … of\" needs a place and a group, as in \"index 1 of $users\".");
    source_fails(USERS "extract 1 of $g to $u\n", 3,
                 "\"extract\" needs a place, a group and a slot, as in \"extract index 1 of "
                 "$users to $first\".");
    source_fails(USERS "assign $n as an integer\nextract index 1 of $g to $n\n", 4,
                 "\"extract\" gives a thing, but $n is an integer.");
    source_fails(USERS "for each thing in $g do extract index 1 of $g to $u\n", 3,
                 "$g is being looped over, so it can't change here.");
    source_fails(USERS "for each thing in $g do add $u to $g\n", 3,
                 "$g is being looped over, so it can't change here.");
    /* Taking a thing out changes the group, for a block that reads it. */
    source_fails(USERS "without blocking start b\n    lock $g\n"
                       "    for each thing in $g do print this id\n    unlock $g\nend b\n"
                       "extract index 1 of $g to $u\nwait for b\n",
                 8, "$g can be used by another context at the same time, so lock it first.");
    source_fails(USERS "assign $n as an integer\nset $n to position of $u $g\n", 4,
                 "\"position of\" needs a thing and a group, as in \"position of $user in "
                 "$users\".");
    source_fails(USERS "assign $n as an integer\nset $n to position of $n in $g\n", 4,
                 "\"position of\" needs a thing, but $n is an integer.");
    source_fails(USERS "assign $t as text\nset $t to position of $u in $g\n", 4,
                 "\"position of\" gives an integer, but $t is text.");
    source_fails(USERS "set $u from $u\n", 3,
                 "a thing takes its properties one at a time, as in \"set name of $user to "
                 "Bob\", comes from \"index … of\" a group, or is read from JSON text with "
                 "\"from\".");

    compiles(LITERAL_USERS "add get memory 2 as a thing to memory 1\n"
                           "assign memory 3 as an integer\n"
                           "set memory 3 to position of memory 2 in memory 1\n"
                           "set memory 2 from index get memory 3 as an integer of memory 1\n"
                           "for each thing in memory 1 as memory 4 at memory 5 do print get a "
                           "of memory 4 as text\n"
                           "extract index 1 of memory 1 to memory 2\n"
                           "print get memory 1 as a group\nclear memory 1\n");
    /* .festl frees the slots that show a group's things itself. */
    literal_fails(LITERAL_USERS "add get memory 2 as a thing to memory 1\nfree memory 1\n", 4,
                  "memory 2 shows a thing of memory 1, so free it before the group.");
    literal_fails(LITERAL_USERS "set memory 2 from index 1 of memory 1\nclear memory 1\n", 4,
                  "memory 2 shows a thing of memory 1, so free it before the group.");
    compiles(LITERAL_USERS "set memory 2 from index 1 of memory 1\n"
                           "extract index 1 of memory 1 to memory 2\nfree memory 1\n");
    compiles(LITERAL_USERS "set memory 2 from index 1 of memory 1\nfree memory 2\n"
                           "free memory 1\n");
    literal_fails(LITERAL_USERS "add x to memory 1\n", 3,
                  "memory 1 is a group of things, so it can't take text.");
    literal_fails(LITERAL_USERS "assign memory 3 as a group of text\n"
                                "set memory 2 from index 1 of memory 3\n",
                  4, "memory 3 is a group of text, and this needs a group of things.");
    literal_fails(LITERAL_USERS "set memory 2 from index 1 of memory 2\n", 3,
                  "memory 2 is a thing, and this needs a group of things.");
    literal_fails(LITERAL_USERS "set memory 2 from index x of memory 1\n", 3,
                  "\"index\" needs a whole number, such as 1 or an integer slot.");
    literal_fails(LITERAL_USERS "set memory 2 from index 1\n", 3,
                  "\"index\" needs a place and a group, as in \"index 1 of memory 2\".");
    literal_fails(LITERAL_USERS "assign memory 3 as text\nset memory 3 from index 1 of memory "
                                "1\n",
                  4, "\"index … of\" gives a thing, but memory 3 is text.");
    literal_fails(LITERAL_USERS "extract index 1 of memory 1\n", 3,
                  "\"extract\" needs a place, a group and a slot, as in \"extract index 1 of "
                  "memory 2 to memory 3\".");
    literal_fails(LITERAL_USERS "for each thing in memory 1 as memory 3 at memory 4 do extract "
                                "index 1 of memory 1 to memory 2\n",
                  3, "memory 1 is being looped over, so it can't change here.");
    literal_fails(LITERAL_USERS "for each thing in memory 1 as memory 3 at memory 4 do set "
                                "memory 1 from get all of memory 2 as a group\n",
                  3, "memory 1 is being looped over, so it can't change here.");
    literal_fails(LITERAL_USERS "assign memory 5 as text\n"
                                "for each thing in memory 1 as memory 3 at memory 4 do set "
                                "memory 1 from get memory 5 as text\n",
                  4, "memory 1 is being looped over, so it can't change here.");
    literal_fails(LITERAL_USERS "assign memory 3 as text\n"
                                "set memory 3 to position of memory 2 in memory 1\n",
                  4, "\"position of\" gives an integer, but memory 3 is text.");
    literal_fails(LITERAL_USERS "set memory 2 to x\n", 3,
                  "a thing takes its properties one at a time, as in \"set name of memory 1 as "
                  "text to Bob\", comes from \"index … of\" a group, or is read from JSON text "
                  "with \"from\".");

    /* Files made by hand: memory 1 a thing, 2 an integer, 3 text, and
     * memory 4 a group of things, memory 5 a group of integers. */
#define GROUPS()                                                                         \
    begin();                                                                             \
    EMIT(OP_MEMORY_ASSIGN + FNB_GROUP, (unsigned)FNB_THING << FNB_GROUP_ITEM_SHIFT, 4);  \
    EMIT(OP_MEMORY_ASSIGN + FNB_GROUP, (unsigned)FNB_INTEGER << FNB_GROUP_ITEM_SHIFT, 5)
    GROUPS();
    EMIT(OP_GROUP_ADD + FNB_THING, 0, 4, 1);
    EMIT(OP_GROUP_INDEX, FNB_VALUE_CONSTANT, 1, 4, 7);
    EMIT(OP_GROUP_INDEX, 0, 1, 4, 2);
    EMIT(OP_GROUP_EXTRACT, FNB_VALUE_CONSTANT, 1, 4, 1);
    EMIT(OP_GROUP_POSITION, 0, 2, 4, 1);
    EMIT(OP_FOR_EACH, (unsigned)FNB_THING << FNB_GROUP_ITEM_SHIFT, 4, 6, 7);
    EMIT(OP_PRINT_THING, 0, 6);
    fnb_emit(&writer, OP_END, 0, NULL, 0);
    fnb_use_slot(&writer, 7);
    CHECK(load());
    for (size_t i = 0; i < diagnostics.count; i++) {
        fprintf(stderr, "    unexpected: %s\n", diagnostics.items[i]);
    }
    /* A slot that shows a group's thing is freed before the group. */
    GROUPS();
    EMIT(OP_GROUP_ADD + FNB_THING, 0, 4, 1);
    EMIT(OP_MEMORY_FREE, 0, 4);
    rejected("app.fnb, instruction 6: memory 1 shows a thing of memory 4, and is freed before "
             "it.");
    GROUPS();
    EMIT(OP_GROUP_INDEX, FNB_VALUE_CONSTANT, 1, 4, 1);
    EMIT(OP_MEMORY_CLEAR, 0, 4);
    rejected("app.fnb, instruction 6: memory 1 shows a thing of memory 4, and is freed before "
             "it.");
    GROUPS();
    EMIT(OP_GROUP_INDEX, FNB_VALUE_CONSTANT, 1, 4, 1);
    EMIT(OP_GROUP_EXTRACT, FNB_VALUE_CONSTANT, 1, 4, 1);
    EMIT(OP_MEMORY_FREE, 0, 4);
    CHECK(load());
    GROUPS();
    EMIT(OP_GROUP_ADD + FNB_THING, 0, 4, 1);
    EMIT(OP_MEMORY_FREE, 0, 1);
    EMIT(OP_MEMORY_ASSIGN + FNB_THING, 0, 1);
    EMIT(OP_MEMORY_FREE, 0, 4);
    CHECK(load());
    GROUPS();
    EMIT(OP_GROUP_ADD + FNB_THING, 0, 5, 1);
    rejected("app.fnb, instruction 5: memory 5 is a group of an integer, but GROUP_ADD_THING "
             "adds a thing.");
    GROUPS();
    EMIT(OP_GROUP_ADD + FNB_THING, 0, 4, 2);
    rejected("app.fnb, instruction 5: memory 2 is an integer, but GROUP_ADD_THING needs a "
             "thing.");
    GROUPS();
    EMIT(OP_GROUP_ADD + FNB_THING, FNB_VALUE_CONSTANT, 4, 1);
    rejected("app.fnb, instruction 5: the instruction is damaged.");
    GROUPS();
    EMIT(OP_GROUP_INDEX, FNB_VALUE_CONSTANT, 1, 5, 1);
    rejected("app.fnb, instruction 5: memory 5 is no group of things, which GROUP_INDEX "
             "needs.");
    GROUPS();
    EMIT(OP_GROUP_INDEX, FNB_VALUE_CONSTANT, 2, 4, 1);
    rejected("app.fnb, instruction 5: memory 2 is an integer, but GROUP_INDEX needs a thing.");
    GROUPS();
    EMIT(OP_GROUP_INDEX, 0, 1, 4, 3);
    rejected("app.fnb, instruction 5: memory 3 is text, but GROUP_INDEX needs an integer.");
    GROUPS();
    EMIT(OP_GROUP_EXTRACT, FNB_VALUE_CONSTANT, 1, 1, 1);
    rejected("app.fnb, instruction 5: memory 1 is a thing, but GROUP_EXTRACT needs a group.");
    GROUPS();
    EMIT(OP_GROUP_EXTRACT, FNB_VALUE_CONSTANT, 1, 4);
    CHECK(!load());
    GROUPS();
    EMIT(OP_GROUP_POSITION, 0, 3, 4, 1);
    rejected("app.fnb, instruction 5: memory 3 is text, but GROUP_POSITION needs an integer.");
    GROUPS();
    EMIT(OP_GROUP_POSITION, 0, 2, 4, 2);
    rejected("app.fnb, instruction 5: memory 2 is an integer, but GROUP_POSITION needs a "
             "thing.");
    GROUPS();
    EMIT(OP_FOR_EACH, (unsigned)FNB_THING << FNB_GROUP_ITEM_SHIFT, 4, 6, 7);
    EMIT(OP_GROUP_EXTRACT, FNB_VALUE_CONSTANT, 1, 4, 1);
    fnb_emit(&writer, OP_END, 0, NULL, 0);
    fnb_use_slot(&writer, 7);
    rejected("app.fnb, instruction 6: memory 4 is being looped over, and can't change here.");

    /* Reading into a group changes it too, from a property or from JSON
     * text, wherever the text comes from. */
    for (int way = 0; way < 4; way++) {
        for (int looped = 0; looped < 2; looped++) {
            GROUPS();
            if (looped) {
                EMIT(OP_FOR_EACH, (unsigned)FNB_THING << FNB_GROUP_ITEM_SHIFT, 4, 6, 7);
            }
            if (way == 0) {
                EMIT(OP_GET_PROPERTY + FNB_GROUP, 0, 4, fnb_property(&writer, 1, "all", 3));
            } else if (way == 1) {
                EMIT(OP_CONVERT_PAIR(FNB_TEXT, FNB_GROUP), 0, 4, 3);
            } else if (way == 2) {
                EMIT(OP_CONVERT_PAIR(FNB_TEXT, FNB_GROUP), FNB_VALUE_CONSTANT, 4,
                     fnb_text(&writer, "[]", 2));
            } else {
                EMIT(OP_CONVERT_PAIR(FNB_TEXT, FNB_GROUP), PROPERTY, 4,
                     fnb_property(&writer, 1, "all", 3));
            }
            if (looped) {
                fnb_emit(&writer, OP_END, 0, NULL, 0);
                fnb_use_slot(&writer, 7);
                rejected("app.fnb, instruction 6: memory 4 is being looped over, and can't "
                         "change here.");
            } else {
                CHECK(load());
            }
        }
    }

    /* The runtime: a group and a slot hold the same thing. */
    FestGroup group = {NULL, 0, 0, 0, 0};
    FestThing *one = NULL, *two = NULL, *seen = NULL;
    FestText text = {NULL, 0, 0};
    int64_t index = 0;
    festrt_group_assign(&group, 6);
    festrt_thing_assign(&one);
    festrt_thing_assign(&two);
    festrt_thing_set_bits(one, "id", 2, 2, 1, 0);
    festrt_thing_set_bits(two, "id", 2, 2, 2, 0);
    festrt_group_add_thing(&group, one);
    festrt_group_add_thing(&group, two);
    festrt_group_add_thing(&group, NULL); /* nothing to add */
    festrt_group_add_text(&group, "x", 1);
    festrt_group_add_bits(&group, 5);
    CHECK(festrt_group_count(&group) == 2 && one->references == 2);
    festrt_thing_set_bits(one, "seen", 4, 4, 1, 0); /* seen through the group too */
    festkit_json_group(&group, &text);
    const char *expected = "[{\"id\":1,\"seen\":true},{\"id\":2}]";
    CHECK(text.length == strlen(expected) && memcmp(text.data, expected, text.length) == 0);
    CHECK(festrt_group_position(&group, one) == 1 && festrt_group_position(&group, two) == 2);
    CHECK(festrt_group_position(&group, NULL) == 0);
    while (festrt_group_next(&group, &index, &seen, 6)) {
        CHECK(seen == (index == 1 ? one : two));
    }
    CHECK(index == 2 && two->references == 3 && one->references == 2);
    festrt_group_index(&group, 1, &seen);
    CHECK(seen == one && one->references == 3 && two->references == 2);
    festrt_group_index(&group, 3, &seen); /* past the end: a new, empty thing */
    CHECK(seen != one && seen != two && festrt_thing_empty(seen) && one->references == 2);
    festrt_group_index(&group, 0, &seen);
    CHECK(festrt_thing_empty(seen) && festrt_group_position(&group, seen) == 0);
    festrt_group_extract(&group, 1, &seen, 0);
    CHECK(seen == one && one->references == 2 && festrt_group_count(&group) == 1);
    CHECK(festrt_group_position(&group, two) == 1 && festrt_group_position(&group, one) == 0);
    festrt_group_remove(&group, 1, 0);
    CHECK(two->references == 1 && festrt_group_count(&group) == 0);
    festrt_group_add_thing(&group, one);
    festrt_group_add_thing(&group, one); /* twice is two places for one thing */
    CHECK(one->references == 4);
    festrt_group_clear(&group);
    CHECK(one->references == 2 && one->count == 2); /* still held, so not zeroed */
    festrt_group_add_thing(&group, two);
    festrt_group_free(&group);
    CHECK(two->references == 1);
    festrt_thing_free(&one);
    CHECK(seen->references == 1);
    festrt_thing_free(&seen);
    festrt_thing_free(&two);
    festrt_text_free(&text);
}

/* Databases (specification.md 3.18): the statements through each pass. */
static void databases(void)
{
#define ROWS "assign $rows as a group of things\nassign $name as text\n"
#define LITERAL_ROWS "assign memory 1 as a group of things\nassign memory 2 as text\n"
    /* A slot with no type yet takes a query's: a group of things, and
     * `changed rows` an integer. */
    gives("assign $rows\nassign $n\nset $rows from query select 1\nset $n to changed rows\n",
          "assign memory 1 as a group of things\nassign memory 2 as an integer\n"
          "set memory 1 from query select 1\nset memory 2 to changed rows\n");
    /* The SQL is the line's own text: its spaces at the ends go, and
     * nothing else changes. */
    gives(ROWS "query   select  'a  b' ,\t$name   \n",
          LITERAL_ROWS "query select  'a  b' ,\t{get memory 2 as text}\n");
    gives(ROWS "unsafe query drop table $name\n",
          LITERAL_ROWS "unsafe query drop table {get memory 2 as text}\n");
    gives(ROWS "query select '$$name', '{}'\n", LITERAL_ROWS "query select '$name', '{{}}'\n");
    gives("connect to sqlite app.db\ndisconnect\n", "connect to sqlite app.db\ndisconnect\n");
    source_fails(ROWS "for each thing in $rows do set $rows from query select 1\n", 3,
                 "$rows is being looped over, so it can't change here.");
    source_fails(ROWS "for each thing in $rows do set $rows from unsafe query select 1\n", 3,
                 "$rows is being looped over, so it can't change here.");
    source_fails("assign $n as an integer\nset $n from unsafe query select 1\n", 2,
                 "\"a query\" needs a group of things, but $n is an integer.");
    source_fails(ROWS "connect to sqlite $rows\n", 3,
                 "a database's path is text, but $rows is a group.");

    compiles(LITERAL_ROWS "connect to sqlite get memory 2 as text\n"
                          "connect to sqlite get DB from env\nconnect to sqlite 'a b.db'\n"
                          "query select 1\nunsafe query select {get memory 2 as text}\n"
                          "set memory 1 from query select {get memory 2 as text}{{}}\n"
                          "set memory 1 from unsafe query select 1\n"
                          "assign memory 3 as an integer\nset memory 3 to changed rows\n"
                          "disconnect\n");
    literal_fails("connect\n", 1, "\"connect\" needs a database, as in \"connect to sqlite "
                                  "app.db\".");
    literal_fails("connect to mysql x\n", 1,
                  "\"connect to\" needs \"sqlite\" or \"postgres\" and then where the database "
                  "is.");
    literal_fails("connect to sqlite\n", 1,
                  "\"connect to sqlite\" needs the path of a database file.");
    literal_fails(LITERAL_ROWS "connect to sqlite get memory 1 as a group\n", 3,
                  "a database's path is text, but memory 1 is a group.");
    /* PostgreSQL: a connection string, and a pool's size after it. */
    gives("assign $url as text\nconnect to postgres $url\n"
          "connect to postgres $url WITH 20 Connections\n"
          "connect to postgres postgres://localhost/app with 1 connections\n"
          "connect to postgres get DATABASE_URL from env with 1000 connections\n",
          "assign memory 1 as text\nconnect to postgres get memory 1 as text\n"
          "connect to postgres get memory 1 as text with 20 connections\n"
          "connect to postgres postgres://localhost/app with 1 connections\n"
          "connect to postgres get DATABASE_URL from env with 1000 connections\n");
    source_fails("connect to postgres\n", 1,
                 "\"connect to postgres\" needs a connection string, as in \"connect to "
                 "postgres postgres://localhost/app\".");
    source_fails("connect to postgres with 5 connections\n", 1,
                 "\"connect to postgres\" needs a connection string, as in \"connect to "
                 "postgres postgres://localhost/app\".");
    source_fails(ROWS "connect to postgres $rows\n", 3,
                 "a connection string is text, but $rows is a group.");
    {
        static const char *const sizes[] = {"0", "1001", "00001", "many", "$name", "-5", "2.5"};
        char line[160];
        for (size_t i = 0; i < sizeof sizes / sizeof sizes[0]; i++) {
            snprintf(line, sizeof line, ROWS "connect to postgres $name with %s connections\n",
                     sizes[i]);
            source_fails(line, 3, "a pool holds from 1 to 1000 connections, as in \"with 20 "
                                  "connections\".");
            snprintf(line, sizeof line,
                     LITERAL_ROWS "connect to postgres get memory 2 as text with %s "
                                  "connections\n",
                     strcmp(sizes[i], "$name") == 0 ? "x" : sizes[i]);
            literal_fails(line, 3, "a pool holds from 1 to 1000 connections, as in \"with 20 "
                                   "connections\".");
        }
    }
    compiles(LITERAL_ROWS "connect to postgres get memory 2 as text\n"
                          "connect to postgres get DB from env with 1 connections\n"
                          "connect to postgres 'host=localhost dbname=app' with 1000 "
                          "connections\n"
                          "connect to postgres postgres://localhost/app\n");
    literal_fails("connect to postgres\n", 1,
                  "\"connect to postgres\" needs a connection string, as in \"connect to "
                  "postgres postgres://localhost/app\".");
    literal_fails("connect to postgres with 5 connections\n", 1,
                  "\"connect to postgres\" needs a connection string, as in \"connect to "
                  "postgres postgres://localhost/app\".");
    literal_fails(LITERAL_ROWS "connect to postgres get memory 1 as a group\n", 3,
                  "a connection string is text, but memory 1 is a group.");
    literal_fails("disconnect now\n", 1, "\"disconnect\" stands alone.");
    literal_fails("query\n", 1, "\"query\" needs its SQL after it, on the same line.");
    literal_fails("unsafe query   \n", 1, "\"query\" needs its SQL after it, on the same line.");
    literal_fails("query select {1}\n", 1,
                  "a brace in a query must be doubled, or hold \"get memory N as <type>\".");
    literal_fails("query select }\n", 1,
                  "a brace in a query must be doubled, or hold \"get memory N as <type>\".");
    literal_fails(LITERAL_ROWS "query select {get memory 1 as a group}\n", 3,
                  "a query's values are text, numbers and booleans, and memory 1 is none of "
                  "them.");
    literal_fails(LITERAL_ROWS "query select {get memory 2 as an integer}\n", 3,
                  "memory 2 is text, but this line reads it as an integer.");
    literal_fails(LITERAL_ROWS "set memory 2 from query select 1\n", 3,
                  "memory 2 is text, and this needs a group of things.");
    literal_fails("assign memory 1 as a group of text\nset memory 1 from query select 1\n", 2,
                  "memory 1 is a group of text, and this needs a group of things.");
    literal_fails(LITERAL_ROWS "for each thing in memory 1 as memory 3 at memory 4 do set "
                               "memory 1 from query select 1\n",
                  3, "memory 1 is being looped over, so it can't change here.");
    literal_fails(LITERAL_ROWS "set memory 2 to changed rows\n", 3,
                  "\"changed rows\" gives an integer, but memory 2 is text.");

    /* Files built by hand. Slots: 1 a thing, 2 an integer, 3 text, 4 a
     * group of things, 5 a group of integers. */
    uint64_t sql;
    GROUPS();
    sql = fnb_text(&writer, "select 1", 8);
    EMIT(OP_CONNECT_SQLITE, FNB_VALUE_CONSTANT, fnb_text(&writer, "a.db", 4));
    EMIT(OP_CONNECT_SQLITE, 0, 3);
    EMIT(OP_CONNECT_SQLITE, FNB_VALUE_FROM_ENV, fnb_text(&writer, "DB", 2));
    EMIT(OP_QUERY, 0, FNB_PART_CONSTANT, sql, FNB_INTEGER, 2, FNB_TEXT, 3);
    EMIT(OP_UNSAFE_QUERY, 0, FNB_TEXT, 3);
    EMIT(OP_QUERY_ROWS, 0, 4, FNB_PART_CONSTANT, sql);
    EMIT(OP_UNSAFE_QUERY_ROWS, 0, 4, FNB_PART_CONSTANT, sql, FNB_INTEGER, 2);
    EMIT(OP_CHANGED_ROWS, 0, 2);
    fnb_emit(&writer, OP_DISCONNECT, 0, NULL, 0);
    CHECK(load());

    GROUPS();
    EMIT(OP_CONNECT_SQLITE, 0, 2);
    rejected("app.fnb, instruction 5: memory 2 is an integer, but CONNECT_SQLITE needs text.");
    GROUPS();
    EMIT(OP_CONNECT_SQLITE, FNB_VALUE_CONSTANT, (uint64_t)9 << 32);
    rejected("app.fnb, instruction 5: its text lies outside the file.");
    GROUPS();
    EMIT(OP_CONNECT_SQLITE, FNB_VALUE_CONSTANT | FNB_VALUE_FROM_ENV, fnb_text(&writer, "DB", 2));
    rejected("app.fnb, instruction 5: the instruction is damaged.");
    GROUPS();
    EMIT(OP_CONNECT_SQLITE, FNB_VALUE_WIDEN, 3);
    rejected("app.fnb, instruction 5: the instruction is damaged.");
    GROUPS();
    EMIT(OP_CONNECT_SQLITE, 0, 3, 3);
    rejected("app.fnb, instruction 5: CONNECT_SQLITE has the wrong number of operands.");
    GROUPS();
    EMIT(OP_CONNECT_POSTGRES, FNB_VALUE_CONSTANT, fnb_text(&writer, "dbname=a", 8), 1);
    EMIT(OP_CONNECT_POSTGRES, 0, 3, 1000);
    EMIT(OP_CONNECT_POSTGRES, FNB_VALUE_FROM_ENV, fnb_text(&writer, "DB", 2), 10);
    CHECK(load());
    {
        static const uint64_t sizes[] = {0, 1001, UINT64_MAX};
        for (size_t i = 0; i < 3; i++) {
            GROUPS();
            EMIT(OP_CONNECT_POSTGRES, 0, 3, sizes[i]);
            rejected("app.fnb, instruction 5: a pool holds from 1 to 1000 connections.");
            GROUPS();
            EMIT(OP_CONNECT_POSTGRES, FNB_VALUE_FROM_ENV, fnb_text(&writer, "DB", 2), sizes[i]);
            rejected("app.fnb, instruction 5: a pool holds from 1 to 1000 connections.");
        }
    }
    GROUPS();
    EMIT(OP_CONNECT_POSTGRES, 0, 2, 10);
    rejected("app.fnb, instruction 5: memory 2 is an integer, but CONNECT_POSTGRES needs text.");
    GROUPS();
    EMIT(OP_CONNECT_POSTGRES, FNB_VALUE_CONSTANT, (uint64_t)9 << 32, 10);
    rejected("app.fnb, instruction 5: its text lies outside the file.");
    GROUPS();
    EMIT(OP_CONNECT_POSTGRES, FNB_VALUE_CONSTANT | FNB_VALUE_FROM_ENV, fnb_text(&writer, "DB", 2),
         10);
    rejected("app.fnb, instruction 5: the instruction is damaged.");
    GROUPS();
    EMIT(OP_CONNECT_POSTGRES, FNB_VALUE_WIDEN, 3, 10);
    rejected("app.fnb, instruction 5: the instruction is damaged.");
    GROUPS();
    EMIT(OP_CONNECT_POSTGRES, 0, 3);
    rejected("app.fnb, instruction 5: CONNECT_POSTGRES has the wrong number of operands.");
    GROUPS();
    EMIT(OP_CONNECT_POSTGRES, 0, 3, 10, 10);
    rejected("app.fnb, instruction 5: CONNECT_POSTGRES has the wrong number of operands.");
    GROUPS();
    EMIT(OP_DISCONNECT, 0, 3);
    rejected("app.fnb, instruction 5: DISCONNECT has the wrong number of operands.");
    GROUPS();
    EMIT(OP_QUERY, 0, FNB_PART_CONSTANT);
    rejected("app.fnb, instruction 5: QUERY has the wrong number of operands.");
    GROUPS();
    EMIT(OP_QUERY, 0, FNB_THING, 1);
    rejected("app.fnb, instruction 5: its constant is damaged.");
    GROUPS();
    EMIT(OP_QUERY, 0, FNB_TEXT, 2);
    rejected("app.fnb, instruction 5: memory 2 is an integer, but QUERY needs text.");
    GROUPS();
    EMIT(OP_QUERY, 0, FNB_PART_CONSTANT, (uint64_t)9 << 32);
    rejected("app.fnb, instruction 5: its text lies outside the file.");
    GROUPS();
    sql = fnb_text(&writer, "select 1", 8);
    EMIT(OP_QUERY_ROWS, 0, 5, FNB_PART_CONSTANT, sql);
    rejected("app.fnb, instruction 5: memory 5 is a group of an integer, but QUERY_ROWS gives "
             "things.");
    GROUPS();
    sql = fnb_text(&writer, "select 1", 8);
    EMIT(OP_UNSAFE_QUERY_ROWS, 0, 3, FNB_PART_CONSTANT, sql);
    rejected("app.fnb, instruction 5: memory 3 is text, but UNSAFE_QUERY_ROWS needs a group.");
    GROUPS();
    sql = fnb_text(&writer, "select 1", 8);
    EMIT(OP_QUERY_ROWS, 0, 4);
    rejected("app.fnb, instruction 5: QUERY_ROWS has the wrong number of operands.");
    GROUPS();
    EMIT(OP_CHANGED_ROWS, 0, 3);
    rejected("app.fnb, instruction 5: memory 3 is text, but CHANGED_ROWS needs an integer.");
    for (int unsafe = 0; unsafe < 2; unsafe++) {
        GROUPS();
        sql = fnb_text(&writer, "select 1", 8);
        EMIT(OP_FOR_EACH, (unsigned)FNB_THING << FNB_GROUP_ITEM_SHIFT, 4, 6, 7);
        EMIT(unsafe ? OP_UNSAFE_QUERY_ROWS : OP_QUERY_ROWS, 0, 4, FNB_PART_CONSTANT, sql);
        fnb_emit(&writer, OP_END, 0, NULL, 0);
        fnb_use_slot(&writer, 7);
        rejected("app.fnb, instruction 6: memory 4 is being looped over, and can't change "
                 "here.");
    }
#undef ROWS
#undef LITERAL_ROWS
}

/* Attempts (specification.md 3.22): the statements through each pass. */
static void attempts(void)
{
#define SLOTS "assign $n as an integer\nassign $text as text\n"
#define LITERAL_SLOTS "assign memory 1 as an integer\nassign memory 2 as text\n"
    /* A label is written in lowercase, as .festl keeps them. */
    gives(SLOTS "attempt start Load\n    set $n from $text\nend LOAD\n"
                "if attempt LOAD failed then print MESSAGE OF ATTEMPT Load\n"
                "set $n to Line of attempt\n",
          LITERAL_SLOTS "attempt start load\n    set memory 1 from get memory 2 as text\n"
                        "end load\nif attempt load failed then print message of attempt load\n"
                        "set memory 1 to line of attempt\n");
    /* A slot with no type yet takes what it is set to. */
    gives("assign $m\nassign $l\nattempt print hi\nset $m to message of attempt\n"
          "set $l to line of attempt\n",
          "assign memory 1 as text\nassign memory 2 as an integer\nattempt print hi\n"
          "set memory 1 to message of attempt\nset memory 2 to line of attempt\n");
    source_fails(SLOTS "attempt print hi\nset $n to message of attempt\n", 4,
                 "$n is an integer but received text.");
    source_fails(SLOTS "attempt print hi\nset $text to line of attempt\n", 4,
                 "an attempt's line is an integer, but $text is text.");
    source_fails(SLOTS "print message of attempt\n", 3,
                 "no attempt ends above this line in the same context.");
    source_fails(SLOTS "attempt start\n    if attempt failed then print early\nend\n", 4,
                 "no attempt ends above this line in the same context.");
    /* A slot an attempt changes is known of no longer, unless it was
     * unassigned before the attempt and is again where it ends. */
    source_fails("attempt start\n    assign $a as text\nend\nprint $a\n", 4,
                 "$a might not be assigned here.");
    source_fails("assign $a as text\nattempt free $a\nprint $a\n", 3,
                 "$a might not be assigned here.");
    source_fails("assign $a as text\nattempt start\n    free $a\n    assign $a as text\nend\n"
                 "print $a\n",
                 6, "$a might not be assigned here.");
    source_fails("attempt assign $a as text\nassign $a as text\n", 2,
                 "$a might already be assigned here.");
    gives("attempt start\n    assign $a as text\n    free $a\nend\nassign $a as an integer\n",
          "attempt start\n    assign memory 1 as text\n    free memory 1\nend\n"
          "assign memory 1 as an integer\n");

    compiles(LITERAL_SLOTS "attempt set memory 1 from get memory 2 as text\n"
                           "if attempt failed then print message of attempt\n"
                           "attempt start a\n    attempt start b\n        print x\n    end b\n"
                           "end a\nprint line of attempt\nprint line of attempt a\n"
                           "print message of attempt b\nset memory 2 to message of attempt b\n"
                           "set memory 1 to line of attempt a\n"
                           "while attempt a failed do print again\n");
    literal_fails("if attempt failed then print x\n", 1,
                  "no attempt ends above this line in the same context.");
    literal_fails("print line of attempt\n", 1,
                  "no attempt ends above this line in the same context.");
    literal_fails("attempt print x\nif attempt a failed then print x\n", 2,
                  "no attempt labeled \"a\" starts above this line.");
    literal_fails("attempt start a\n    print line of attempt a\nend a\n", 2,
                  "the attempt \"a\" has not ended here, so there is nothing to read yet.");
    literal_fails("attempt start a\n    print x\nend a\nattempt start a\n    print x\nend a\n", 4,
                  "the label \"a\" is already used by the attempt on line 1.");
    literal_fails("attempt start a\n    print x\nend a\nwithout blocking print message of "
                  "attempt a\n",
                  4, "the attempt \"a\" is in another context, and only its own can read it.");
    literal_fails("without blocking start\n    attempt print x\nend\n"
                  "if attempt failed then print x\n",
                  4,
                  "no attempt ends above this line in the same context.");
    literal_fails(LITERAL_SLOTS "attempt print x\nset memory 1 to message of attempt\n", 4,
                  "an attempt's message is text, but memory 1 is an integer.");
    literal_fails(LITERAL_SLOTS "attempt print x\nset memory 2 to line of attempt\n", 4,
                  "an attempt's line is an integer, but memory 2 is text.");
    literal_fails(LITERAL_SLOTS "while get memory 1 as an integer less than 3 do start\n"
                                "    attempt stop loop\nend\n",
                  4, "\"stop loop\" can't leave an attempt: an attempt is left through its "
                     "end.");
    literal_fails("on request start\n    attempt respond with hi\nend\n", 2,
                  "\"respond\" can't be inside an attempt. Respond after it, so that no "
                  "failure can come after the response.");
    literal_fails("on request start\n    attempt use route\nend\n", 2,
                  "\"use route\" can't be inside an attempt, since the route responds.");
    literal_fails("attempt start\n    assign memory 1 as text\nend\nprint get memory 1 as text\n",
                  4, "memory 1 might not be assigned here.");
    literal_fails("assign memory 1 as text\nattempt free memory 1\nfree memory 1\n", 3,
                  "memory 1 might not be assigned here.");

    /* Files built by hand. Slots: 1 a thing, 2 an integer, 3 text. */
#define ATTEMPT()                                                                        \
    do {                                                                                 \
        begin();                                                                         \
        fnb_emit(&writer, OP_ATTEMPT, 0, NULL, 0);                                       \
        fnb_emit(&writer, OP_END, 0, NULL, 0);                                           \
    } while (0)
    ATTEMPT(); /* the attempt is instruction 3 */
    EMIT(OP_IF, 0, OP_ATTEMPT_FAILED, 3, 0);
    fnb_emit(&writer, OP_END, 0, NULL, 0);
    EMIT(OP_ATTEMPT_MESSAGE, 0, 3, 3);
    EMIT(OP_ATTEMPT_LINE, 0, 2, 3);
    EMIT(OP_PRINT_ATTEMPT_MESSAGE, 0, 3);
    EMIT(OP_PRINT_ATTEMPT_LINE, 0, 3);
    CHECK(load());

#define NAMES_NONE "app.fnb, instruction 5: it names no attempt that ended above it in this " \
                   "context."
    ATTEMPT();
    EMIT(OP_PRINT_ATTEMPT_LINE, 0, 4); /* an END, not an attempt */
    rejected(NAMES_NONE);
    ATTEMPT();
    EMIT(OP_PRINT_ATTEMPT_MESSAGE, 0, 9); /* below this line */
    rejected(NAMES_NONE);
    ATTEMPT();
    EMIT(OP_ATTEMPT_MESSAGE, 0, 3, 0);
    rejected(NAMES_NONE);
    ATTEMPT();
    EMIT(OP_ATTEMPT_LINE, 0, 2, 5);
    rejected(NAMES_NONE);
    ATTEMPT();
    EMIT(OP_IF, 0, OP_ATTEMPT_FAILED, 2, 0);
    rejected(NAMES_NONE);
    ATTEMPT();
    EMIT(OP_IF, 0, OP_ATTEMPT_FAILED, 3, 1);
    rejected("app.fnb, instruction 5: its condition is damaged.");
    ATTEMPT();
    EMIT(OP_ATTEMPT_MESSAGE, 0, 2, 3);
    rejected("app.fnb, instruction 5: memory 2 is an integer, but ATTEMPT_MESSAGE needs "
             "text.");
    ATTEMPT();
    EMIT(OP_ATTEMPT_LINE, 0, 3, 3);
    rejected("app.fnb, instruction 5: memory 3 is text, but ATTEMPT_LINE needs an integer.");
    ATTEMPT();
    EMIT(OP_ATTEMPT_LINE, 0, 2);
    rejected("app.fnb, instruction 5: ATTEMPT_LINE has the wrong number of operands.");
    ATTEMPT();
    EMIT(OP_PRINT_ATTEMPT_LINE, 0, 3, 3);
    rejected("app.fnb, instruction 5: PRINT_ATTEMPT_LINE has the wrong number of operands.");
    begin();
    EMIT(OP_ATTEMPT, 0, 1);
    rejected("app.fnb, instruction 3: ATTEMPT has the wrong number of operands.");
    /* An attempt that is still open, and one in another context. */
    begin();
    fnb_emit(&writer, OP_ATTEMPT, 0, NULL, 0);
    EMIT(OP_PRINT_ATTEMPT_LINE, 0, 3);
    rejected("app.fnb, instruction 4: it names no attempt that ended above it in this "
             "context.");
    ATTEMPT();
    fnb_emit(&writer, OP_NONBLOCKING, 0, NULL, 0);
    EMIT(OP_PRINT_ATTEMPT_LINE, 0, 3);
    rejected("app.fnb, instruction 6: it names no attempt that ended above it in this "
             "context.");
    begin();
    fnb_emit(&writer, OP_NONBLOCKING, 0, NULL, 0);
    fnb_emit(&writer, OP_ATTEMPT, 0, NULL, 0);
    fnb_emit(&writer, OP_END, 0, NULL, 0);
    fnb_emit(&writer, OP_END, 0, NULL, 0);
    EMIT(OP_PRINT_ATTEMPT_LINE, 0, 4);
    rejected("app.fnb, instruction 7: it names no attempt that ended above it in this "
             "context.");
    /* Nothing leaves an attempt but through its end, and nothing responds
     * inside one. */
    begin();
    EMIT(OP_WHILE, 0, OP_INPUT_REMAINS, 0, 0);
    fnb_emit(&writer, OP_ATTEMPT, 0, NULL, 0);
    EMIT(OP_STOP_LOOP, 0, 3);
    rejected("app.fnb, instruction 5: STOP_LOOP can't leave an attempt.");
    begin();
    fnb_emit(&writer, OP_ATTEMPT, 0, NULL, 0);
    EMIT(OP_STOP_LOOP, 0, 3);
    rejected("app.fnb, instruction 4: STOP_LOOP can't leave an attempt.");
    begin();
    fnb_emit(&writer, OP_ON_REQUEST, 0, NULL, 0);
    fnb_emit(&writer, OP_ATTEMPT, 0, NULL, 0);
    EMIT(OP_RESPOND_TEXT, 0, 3);
    rejected("app.fnb, instruction 5: RESPOND_TEXT can't be inside an attempt.");
    begin();
    fnb_emit(&writer, OP_ON_REQUEST, 0, NULL, 0);
    fnb_emit(&writer, OP_ATTEMPT, 0, NULL, 0);
    EMIT(OP_RESPOND_STATUS, FNB_VALUE_CONSTANT, 500);
    rejected("app.fnb, instruction 5: RESPOND_STATUS can't be inside an attempt.");
    begin();
    fnb_emit(&writer, OP_ON_REQUEST, 0, NULL, 0);
    fnb_emit(&writer, OP_ATTEMPT, 0, NULL, 0);
    fnb_emit(&writer, OP_USE_ROUTE, 0, NULL, 0);
    rejected("app.fnb, instruction 5: USE_ROUTE can't be inside an attempt.");
    /* A slot an attempt frees is not known to be assigned after it. */
    begin();
    fnb_emit(&writer, OP_ATTEMPT, 0, NULL, 0);
    EMIT(OP_MEMORY_FREE, 0, 3);
    fnb_emit(&writer, OP_END, 0, NULL, 0);
    EMIT(OP_PRINT_TEXT, 0, 3);
    rejected("app.fnb, instruction 6: memory 3 might not be assigned here.");
    begin();
    fnb_emit(&writer, OP_ATTEMPT, 0, NULL, 0);
    EMIT(OP_MEMORY_FREE, 0, 3);
    EMIT(OP_MEMORY_ASSIGN + FNB_TEXT, 0, 3);
    fnb_emit(&writer, OP_END, 0, NULL, 0);
    EMIT(OP_PRINT_TEXT, 0, 3);
    rejected("app.fnb, instruction 7: memory 3 might not be assigned here.");
    begin();
    fnb_emit(&writer, OP_ATTEMPT, 0, NULL, 0);
    EMIT(OP_MEMORY_ASSIGN + FNB_TEXT, 0, 9);
    EMIT(OP_MEMORY_FREE, 0, 9);
    fnb_emit(&writer, OP_END, 0, NULL, 0);
    EMIT(OP_MEMORY_ASSIGN + FNB_INTEGER, 0, 9);
    fnb_use_slot(&writer, 9);
    CHECK(load());
#undef ATTEMPT
#undef NAMES_NONE
#undef SLOTS
#undef LITERAL_SLOTS
}

/* `on error` (specification.md 3.22) through each pass. */
static void on_error(void)
{
    gives("on error start\n    print the message\n    print the line\nend\n",
          "on error start\n    print the message\n    print the line\nend\n");
    compiles("assign memory 1 as text\non error start\n    assign memory 2 as text\n"
             "    set memory 2 to the line\n    if the message equals 'x' then print the line\n"
             "    free memory 2\nend\n");
#define OUTSIDE "\"the message\" and \"the line\" are a failure's, and can only be read "     \
                "inside \"on error\", outside any block inside it."
    literal_fails("print the message\n", 1, OUTSIDE);
    literal_fails("on error start\n    print x\nend\nprint the line\n", 4, OUTSIDE);
    literal_fails("on error start\n    without blocking print the line\nend\n", 2, OUTSIDE);
    literal_fails("on error start\n    print x\nend\nwithout blocking print the line\n", 4,
                  OUTSIDE);
    /* Two runs of the block can meet, so what they share is locked. */
    source_fails("assign $n as an integer\non error start\n    add 1 to $n\nend\n", 3,
                 "$n can be used by another context at the same time, so lock it first.");
    literal_fails("on request start\n    respond with the message\nend\n", 2, OUTSIDE);
    literal_fails("on error start\n    print x\nend\non error start\n    print y\nend\n", 4,
                  "a program has one \"on error\" block, and it is on line 1.");
    literal_fails("without blocking start\n    on error start\n        print x\n    end\nend\n",
                  2, "\"on error\" can't be inside another block.");
    literal_fails("on error start\n    respond with x\nend\n", 2,
                  "\"respond\" only works inside \"on request\".");
    source_fails("assign $n as an integer\non error start\n    add 1 to $n\nend\nadd 1 to $n\n",
                 3, "$n can be used by another context at the same time, so lock it first.");

    /* Files built by hand. Slots: 1 a thing, 2 an integer, 3 text. */
    unsigned message = FNB_SOURCE_ERROR_MESSAGE << FNB_VALUE_SOURCE_SHIFT;
    unsigned line = FNB_SOURCE_ERROR_LINE << FNB_VALUE_SOURCE_SHIFT;
    begin();
    fnb_emit(&writer, OP_ON_ERROR, 0, NULL, 0);
    EMIT(OP_PRINT_TEXT, message, 0);
    EMIT(OP_PRINT_TEXT, line, 0);
    EMIT(OP_IF, 0,
         OP_COMPARE_AS(FNB_EQUALS, FNB_TEXT) | ((uint64_t)FNB_SOURCE_ERROR_LINE << FNB_LEFT_SOURCE_SHIFT) |
             ((uint64_t)FNB_SOURCE_ERROR_MESSAGE << FNB_RIGHT_SOURCE_SHIFT),
         0, 0);
    fnb_emit(&writer, OP_END, 0, NULL, 0);
    fnb_emit(&writer, OP_END, 0, NULL, 0);
    CHECK(load());

#define BELONGS(name)                                                                    \
    "app.fnb, instruction %d: " name " reads a failure, and belongs inside ON_ERROR, and " \
    "not in a block inside it."
    begin();
    EMIT(OP_PRINT_TEXT, message, 0);
    rejected("app.fnb, instruction 3: PRINT_TEXT reads a failure, and belongs inside ON_ERROR, "
             "and not in a block inside it.");
    begin();
    fnb_emit(&writer, OP_ON_ERROR, 0, NULL, 0);
    fnb_emit(&writer, OP_NONBLOCKING, 0, NULL, 0);
    EMIT(OP_PRINT_TEXT, line, 0);
    rejected("app.fnb, instruction 5: PRINT_TEXT reads a failure, and belongs inside ON_ERROR, "
             "and not in a block inside it.");
    begin();
    fnb_emit(&writer, OP_ON_ERROR, 0, NULL, 0);
    fnb_emit(&writer, OP_END, 0, NULL, 0);
    EMIT(OP_IF, 0,
         OP_COMPARE_AS(FNB_EQUALS, FNB_TEXT) | ((uint64_t)FNB_SOURCE_ERROR_LINE << FNB_LEFT_SOURCE_SHIFT) |
             FNB_RIGHT_CONSTANT,
         0, fnb_text(&writer, "3", 1));
    rejected("app.fnb, instruction 5: IF reads a failure, and belongs inside ON_ERROR, and not "
             "in a block inside it.");
    begin();
    fnb_emit(&writer, OP_ON_ERROR, 0, NULL, 0);
    EMIT(OP_PRINT_TEXT, message, 1); /* the message has no name */
    rejected("app.fnb, instruction 4: the instruction is damaged.");
    begin();
    fnb_emit(&writer, OP_ON_ERROR, 0, NULL, 0);
    fnb_emit(&writer, OP_END, 0, NULL, 0);
    fnb_emit(&writer, OP_ON_ERROR, 0, NULL, 0);
    fnb_emit(&writer, OP_END, 0, NULL, 0);
    rejected("app.fnb, instruction 5: a program has one ON_ERROR, outside every block.");
    begin();
    fnb_emit(&writer, OP_NONBLOCKING, 0, NULL, 0);
    fnb_emit(&writer, OP_ON_ERROR, 0, NULL, 0);
    fnb_emit(&writer, OP_END, 0, NULL, 0);
    fnb_emit(&writer, OP_END, 0, NULL, 0);
    rejected("app.fnb, instruction 4: a program has one ON_ERROR, outside every block.");
    begin();
    EMIT(OP_ON_ERROR, 0, 1);
    rejected("app.fnb, instruction 3: ON_ERROR has the wrong number of operands.");
#undef BELONGS
#undef OUTSIDE
}

void test_things(void)
{
    diagnostics_init(&diagnostics);
    fnb_writer_init(&writer);
    source_forms();
    source_mistakes();
    literal_forms();
    literal_mistakes();
    loaded_files();
    things_at_run_time();
    groups_of_things();
    databases();
    attempts();
    on_error();
    fnb_writer_free(&writer);
    diagnostics_free(&diagnostics);
    free(bytes);
    bytes = NULL;
}
