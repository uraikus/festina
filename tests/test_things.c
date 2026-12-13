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
    source_fails(USER "assign $v as a thing\nset inner of $u from $v\n", 3,
                 "\"a thing or a group as a property\" can't be transpiled yet.");
    source_fails(USER "set a of $u to b of $u\n", 2,
                 "\"a property set from a property\" can't be transpiled yet.");
    source_fails(USER "print city of address of $u\n", 2, "this value can't be transpiled yet.");
    source_fails(USER "assign $f as a file\nset $f from name of $u\n", 3,
                 "a property is read into text, a number or a boolean, but $f is a file.");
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
    source_fails(USER "on request start\n    respond with $u\nend\n", 3,
                 "\"respond with a thing\" can't be transpiled yet.");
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
    "text, an integer, a decimal or a boolean as the type."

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
    literal_fails(THING "set a of memory 1 as a thing to x\n", 2, SET_FORM);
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
                  "an integer, a decimal or a boolean as the type.");
    literal_fails(THING "print get a of memory 1 as a thing\n", 2,
                  ".festl reads a property with \"get <name> of memory 1 as <type>\", with text, "
                  "an integer, a decimal or a boolean as the type.");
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
    literal_fails(THING "on request start\n    respond with get memory 1 as a thing\nend\n", 3,
                  "\"respond with a thing\" can't be compiled yet.");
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
    fnb_use_slot(&writer, 3);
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
    CHECK(!festrt_thing_has(NULL, "a", 1));
    festrt_thing_set_text(NULL, "a", 1, "x", 1); /* nothing to set it on */
    festrt_thing_set_bits(NULL, "a", 1, 2, 1);
    festrt_thing_get_text(NULL, "a", 1, &text);
    CHECK(text.length == 0);

    festrt_thing_assign(&thing);
    CHECK(thing != NULL && festrt_thing_empty(thing));
    json_is(thing, "{}");
    festrt_thing_set_text(thing, "Name", 4, "Bob", 3);
    festrt_thing_set_bits(thing, "age", 3, 2, 42);
    festrt_thing_set_bits(thing, "ratio", 5, 3, bits_of(2.5));
    festrt_thing_set_bits(thing, "ok", 2, 4, 7);
    festrt_thing_set_bits(thing, "bad", 3, 9, 7); /* no such type: ignored */
    for (int i = 0; i < 20; i++) {
        char name[8];
        int size = snprintf(name, sizeof name, "p%d", i);
        festrt_thing_set_bits(thing, name, (uint64_t)size, 2, (uint64_t)i);
    }
    CHECK(thing->count == 24);
    CHECK(!festrt_thing_empty(thing));
    /* Names ignore case, and the first spelling stays. */
    CHECK(festrt_thing_has(thing, "NAME", 4) && festrt_thing_has(thing, "name", 4));
    CHECK(!festrt_thing_has(thing, "nam", 3) && !festrt_thing_has(thing, "names", 5));
    festrt_thing_set_text(thing, "NAME", 4, "Robert", 6);
    CHECK(thing->count == 24);
    festrt_thing_get_text(thing, "name", 4, &text);
    CHECK(text.length == 6 && memcmp(text.data, "Robert", 6) == 0);
    /* A property's own text can be set back into it. */
    festrt_thing_set_text(thing, "name", 4, thing->properties[0].value.text.data + 2, 4);
    festrt_thing_get_text(thing, "name", 4, &text);
    CHECK(text.length == 4 && memcmp(text.data, "bert", 4) == 0);

    /* Each type as each type. */
    festrt_thing_get_text(thing, "age", 3, &text);
    CHECK(text.length == 2 && memcmp(text.data, "42", 2) == 0);
    festrt_thing_get_text(thing, "ratio", 5, &text);
    CHECK(text.length == 3 && memcmp(text.data, "2.5", 3) == 0);
    festrt_thing_get_text(thing, "ok", 2, &text);
    CHECK(text.length == 4 && memcmp(text.data, "true", 4) == 0);
    festrt_thing_get_text(thing, "missing", 7, &text);
    CHECK(text.length == 0);
    CHECK(festrt_thing_get_integer(thing, "age", 3, 0) == 42);
    CHECK(festrt_thing_get_decimal(thing, "age", 3, 0) == 42.0);
    CHECK(festrt_thing_get_decimal(thing, "ratio", 5, 0) == 2.5);
    CHECK(festrt_thing_get_boolean(thing, "ok", 2, 0));
    festrt_thing_set_text(thing, "t", 1, "17", 2);
    CHECK(festrt_thing_get_integer(thing, "t", 1, 0) == 17);
    CHECK(festrt_thing_get_decimal(thing, "T", 1, 0) == 17.0);

    /* Against a number: exactly for two integers, as decimals otherwise. */
    festrt_thing_set_bits(thing, "big", 3, 2, UINT64_C(9007199254740993));
    CHECK(festrt_thing_compare_number(thing, "big", 3, UINT64_C(9007199254740993), false, 0) == 0);
    CHECK(festrt_thing_compare_number(thing, "big", 3, UINT64_C(9007199254740992), false, 0) == 1);
    CHECK(festrt_thing_compare_number(thing, "age", 3, 43, false, 0) == -1);
    CHECK(festrt_thing_compare_number(thing, "age", 3, bits_of(41.5), true, 0) == 1);
    CHECK(festrt_thing_compare_number(thing, "ratio", 5, 2, false, 0) == 1);
    CHECK(festrt_thing_compare_number(thing, "ratio", 5, 3, false, 0) == -1);
    CHECK(festrt_thing_compare_number(thing, "ratio", 5, bits_of(2.5), true, 0) == 0);
    CHECK(festrt_thing_compare_number(thing, "t", 1, 17, false, 0) == 0);
    CHECK(festrt_thing_compare_number(thing, "t", 1, bits_of(17.5), true, 0) == -1);
    festrt_thing_set_text(thing, "t", 1, "1.5", 3);
    CHECK(festrt_thing_compare_number(thing, "t", 1, 1, false, 0) == 1);
    festrt_thing_set_bits(thing, "nan", 3, 3, bits_of(0.0 / 0.0));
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
    festrt_thing_set_text(thing, "a", 1, "x\"y", 3);
    festrt_thing_set_bits(thing, "b", 1, 2, (uint64_t)-5);
    festrt_thing_set_bits(thing, "c", 1, 3, bits_of(1.0 / 0.0));
    festrt_thing_set_bits(thing, "d", 1, 4, 0);
    festrt_thing_set_bits(thing, "a", 1, 3, bits_of(0.5));
    json_is(thing, "{\"a\":0.5,\"b\":-5,\"c\":null,\"d\":false}");
    festrt_thing_assign(&thing);
    json_is(thing, "{}");
    festrt_thing_free(&thing);
    festrt_text_free(&text);

    CHECK(fnb_property_word("name", 4) && fnb_property_word("_a-9", 4) &&
          fnb_property_word("\xc3\xa9t\xc3\xa9", 5));
    CHECK(!fnb_property_word("", 0) && !fnb_property_word("9a", 2) &&
          !fnb_property_word("-a", 2) && !fnb_property_word("a b", 3) &&
          !fnb_property_word("a.b", 3) && !fnb_property_word("Memory", 6) &&
          !fnb_property_word("has", 3) && !fnb_property_word("a'b", 3));
    CHECK(fnb_property_word("andy", 4) && fnb_property_word("an", 2));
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
    fnb_writer_free(&writer);
    diagnostics_free(&diagnostics);
    free(bytes);
    bytes = NULL;
}
