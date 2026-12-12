/* `assign` and type inference (specification.md 3.2 to 3.5 and 5.7). */
#include <stdio.h>
#include <string.h>

#include "check.h"
#include "types.h"

static VariableRegistry registry;
static TypeTable table;
static Diagnostics diagnostics;

static void infer(const char *source)
{
    diagnostics_free(&diagnostics);
    diagnostics_init(&diagnostics);
    register_variables("app.fest", source, strlen(source), &registry, &diagnostics);
    infer_types("app.fest", source, strlen(source), &registry, &table, &diagnostics);
}

/* The type the slot's last assign gave it. */
static SlotType type_of(const char *name)
{
    const Variable *variable = variables_find(&registry, name, strlen(name));
    SlotType type = TYPE_NONE;
    for (size_t i = 0; variable != NULL && i < table.count; i++) {
        if (table.items[i].slot == variable->id) {
            type = table.items[i].type;
        }
    }
    return type;
}

static void no_errors(void)
{
    CHECK(diagnostics.count == 0);
    for (size_t i = 0; i < diagnostics.count; i++) {
        fprintf(stderr, "    unexpected: %s\n", diagnostics.items[i]);
    }
}

static void one_error(const char *source, size_t line, const char *message)
{
    char expected[256];
    infer(source);
    snprintf(expected, sizeof expected, "app.fest, line %zu: %s", line, message);
    CHECK(diagnostics.count == 1);
    CHECK_STR(diagnostics.count > 0 ? diagnostics.items[0] : NULL, expected);
}

static void declared_types(void)
{
    infer("assign $t as text\n"
          "assign $i as an integer\n"
          "assign $d as a decimal\n"
          "assign $b as a boolean\n"
          "assign $f as a file\n"
          "assign $th as a thing\n"
          "assign $g as a group\n"
          "assign $gt as a group of text\n"
          "ASSIGN memory 20 AS A Boolean\n");
    no_errors();
    CHECK(table.count == 9);
    CHECK(type_of("t") == TYPE_TEXT);
    CHECK(type_of("i") == TYPE_INTEGER);
    CHECK(type_of("d") == TYPE_DECIMAL);
    CHECK(type_of("b") == TYPE_BOOLEAN);
    CHECK(type_of("f") == TYPE_FILE);
    CHECK(type_of("th") == TYPE_THING);
    CHECK(type_of("g") == TYPE_GROUP);
    CHECK(type_of("gt") == TYPE_GROUP);
    const SlotDefinition *memory = types_find(&table, 20, 9);
    CHECK(memory != NULL && memory->type == TYPE_BOOLEAN && memory->declared == TYPE_BOOLEAN);
    CHECK(types_find(&table, 20, 1) == NULL);
    CHECK_STR(type_name(TYPE_INTEGER), "an integer");
    CHECK_STR(type_name(TYPE_TEXT), "text");
    CHECK_STR(type_name(TYPE_NUMBER), "a number");
}

static void first_value_shapes(void)
{
    infer("assign $a\nassign $b\nassign $c\nassign $d\nassign $e\nassign $f\nassign $g\n"
          "set $a to '32'\n"
          "set $b to 32\n"
          "set $c to 3.5\n"
          "set $d to TRUE\n"
          "set $e to Hello World\n"
          "set $f to block quote\n"
          "Hi\n"
          "end quote\n"
          "set $g from input\n");
    no_errors();
    CHECK(type_of("a") == TYPE_TEXT);
    CHECK(type_of("b") == TYPE_INTEGER);
    CHECK(type_of("c") == TYPE_DECIMAL);
    CHECK(type_of("d") == TYPE_BOOLEAN);
    CHECK(type_of("e") == TYPE_TEXT);
    CHECK(type_of("f") == TYPE_TEXT);
    CHECK(type_of("g") == TYPE_TEXT);

    /* The first value decides; a later one must fit. */
    one_error("assign $a\nset $a to 32\nset $a to Hello\n", 3,
              "$a is a number but received text.");

    /* A slot's first value can be another slot. */
    infer("assign $t as text\nassign $copy\nset $copy to $t\n");
    no_errors();
    CHECK(type_of("copy") == TYPE_TEXT);

    /* Statements after then, do, else and attempt count too. */
    infer("assign $a\nassign $b\nif $x equals 1 then set $a to 5\nelse set $b to hi\n");
    no_errors();
    CHECK(type_of("a") == TYPE_INTEGER);
    CHECK(type_of("b") == TYPE_TEXT);
}

static void literals_into_typed_slots(void)
{
    /* A literal set into a typed slot is read as that type. */
    infer("assign $t as text\nset $t to 32\nset $t to true\nset $t to '32'\n"
          "assign $d as a decimal\nset $d to 3\n"
          "assign $f as a file\nset $f to /notes.txt\n"
          "assign $b as a boolean\nset $b to false\n"
          "assign $i as an integer\nset $i to -4\n");
    no_errors();

    one_error("assign $counter as a number\nset $counter to 32\nset $counter to Hello\n", 3,
              "$counter is a number but received text.");
    one_error("assign $n as a number\nset $n to '32'\n", 2, "$n is a number but received text.");
    one_error("assign $n as a number\nset $n to true\n", 2,
              "$n is a number but received a boolean.");
    one_error("assign $i as an integer\nset $i to 3.5\n", 2,
              "$i is an integer but received a decimal.");
    one_error("assign $b as a boolean\nset $b to 1\n", 2,
              "$b is a boolean but received a number.");
    one_error("assign $b as a boolean\nset $b to yes\n", 2,
              "$b is a boolean but received text.");
    one_error("assign $th as a thing\nset $th to 5\n", 2,
              "$th is a thing but received a number.");
    one_error("assign memory 4 as a boolean\nset memory 4 to 7\n", 2,
              "memory 4 is a boolean but received a number.");
}

static void slots_into_slots(void)
{
    infer("assign $a as text\nassign $b as text\nset $b to $a\n"
          "assign $i as an integer\nassign $d as a decimal\nset $d to $i\n");
    no_errors();
    one_error("assign $t as text\nassign $i as an integer\nset $i to $t\n", 3,
              "$i is an integer but received text.");
    one_error("assign $t as text\nassign $i as an integer\nset $t to $i\n", 3,
              "$t is text but received an integer.");
    one_error("assign $i as an integer\nassign $d as a decimal\nset $i to $d\n", 3,
              "$i is an integer but received a decimal.");
    one_error("assign $n as a number\nassign $b as a boolean\nset $b to $n\n", 3,
              "$b is a boolean but received a number.");
}

static void conversions(void)
{
    infer("assign $t as text\nassign $i as an integer\nassign $d as a decimal\n"
          "assign $b as a boolean\nassign $f as a file\nassign $th as a thing\n"
          "assign $g as a group\n"
          "set $i from $t\nset $d from $t\nset $b from $t\nset $f from $t\n"
          "set $th from $t\nset $g from $t\n"
          "set $t from $i\nset $t from $d\nset $t from $b\nset $t from $f\n"
          "set $t from $th\nset $t from $g\n"
          "set $d from $i\nset $i from $d\nset $i from $i\n"
          "set $i from input\nset $b from input\n"
          "set $i from '32'\nset $t from 32\nset $i from 3.7\n");
    no_errors();

    one_error("assign $b as a boolean\nassign $i as an integer\nset $i from $b\n", 3,
              "can't convert a boolean to an integer.");
    one_error("assign $b as a boolean\nassign $n as a number\nset $b from $n\n", 3,
              "can't convert a number to a boolean.");
    one_error("assign $f as a file\nassign $d as a decimal\nset $d from $f\n", 3,
              "can't convert a file to a decimal.");
    one_error("assign $f as a file\nassign $b as a boolean\nset $f from $b\n", 3,
              "can't convert a boolean to a file.");
    one_error("assign $i as an integer\nset $i from true\n", 2,
              "can't convert a boolean to an integer.");
    one_error("assign $g as a group\nassign $th as a thing\nset $g from $th\n", 3,
              "can't convert a thing to a group.");
}

static void number_resolution(void)
{
    /* Whole values keep it an integer. */
    infer("assign $n as a number\nset $n to 32\nadd 1 to $n\nsubtract 2 from $n\n"
          "multiply $n by 3\n");
    no_errors();
    CHECK(type_of("n") == TYPE_INTEGER);
    const Variable *n = variables_find(&registry, "n", 1);
    const SlotDefinition *definition = n ? types_find(&table, n->id, 1) : NULL;
    CHECK(definition != NULL && definition->declared == TYPE_NUMBER);

    /* Never set: an integer. */
    infer("assign $n as a number\n");
    CHECK(type_of("n") == TYPE_INTEGER);

    /* A decimal literal, anywhere in the program, makes it a decimal. */
    infer("assign $n as a number\nset $n to 1\nset $n to 2.5\n");
    no_errors();
    CHECK(type_of("n") == TYPE_DECIMAL);
    infer("assign $n as a number\nadd 0.5 to $n\n");
    CHECK(type_of("n") == TYPE_DECIMAL);

    /* Division makes a number a decimal, and leaves an integer alone. */
    infer("assign $n as a number\nassign $i as an integer\ndivide $n by 2\ndivide $i by 2\n");
    no_errors();
    CHECK(type_of("n") == TYPE_DECIMAL);
    CHECK(type_of("i") == TYPE_INTEGER);

    /* Values known only while running make it a decimal. */
    infer("assign $a as a number\nassign $b as a number\nassign $t as text\n"
          "set $a from input\nset $b from $t\n");
    no_errors();
    CHECK(type_of("a") == TYPE_DECIMAL);
    CHECK(type_of("b") == TYPE_DECIMAL);

    /* Decimals spread through copies, whatever the order of the lines. */
    infer("assign $a as a number\nassign $b as a number\nassign $c as a number\n"
          "assign $other as a number\n"
          "set $c to $b\nset $b from $a\nadd $c to $other\nset $a to 1.5\n");
    no_errors();
    CHECK(type_of("a") == TYPE_DECIMAL);
    CHECK(type_of("b") == TYPE_DECIMAL);
    CHECK(type_of("c") == TYPE_DECIMAL);
    CHECK(type_of("other") == TYPE_DECIMAL);

    /* Copies from integers and declared decimals. */
    infer("assign $i as an integer\nassign $d as a decimal\n"
          "assign $a as a number\nassign $b as a number\nset $a to $i\nset $b to $d\n");
    no_errors();
    CHECK(type_of("a") == TYPE_INTEGER);
    CHECK(type_of("b") == TYPE_DECIMAL);

    /* An untyped slot whose first value is a number resolves the same way. */
    infer("assign $a\nset $a to 3\ndivide $a by 2\nassign $b\nassign $n as a number\n"
          "set $b to $n\n");
    no_errors();
    CHECK(type_of("a") == TYPE_DECIMAL);
    CHECK(type_of("b") == TYPE_INTEGER);

    /* An integer can't receive what resolves to a decimal. */
    one_error("assign $price as a number\nassign $count as an integer\n"
              "set $count to $price\nset $price to 9.99\n",
              3, "$count is an integer but received a decimal.");
    one_error("assign $price as a number\nassign $count as an integer\n"
              "add $price to $count\ndivide $price by 3\n",
              3, "$count is an integer but received a decimal.");
    infer("assign $price as a number\nassign $count as an integer\n"
          "set $count from $price\nset $price to 9.99\n");
    no_errors();
}

static void arithmetic(void)
{
    infer("assign $i as an integer\nassign $d as a decimal\nassign $n as a number\n"
          "add 1 to $i\nadd $i to $d\nsubtract 1.5 from $d\nmultiply $d by $n\n"
          "divide memory 9 by 2\nadd Bob to $nobody\n"
          "assign $names as a group\nadd Bob to $names\n");
    no_errors();
    one_error("assign $greeting as text\nadd 1 to $greeting\n", 2,
              "\"add\" needs a number slot, but $greeting is text.");
    one_error("assign $b as a boolean\ndivide $b by 2\n", 2,
              "\"divide\" needs a number slot, but $b is a boolean.");
    one_error("assign $n as a number\nadd Bob to $n\n", 2,
              "\"add\" needs a number, but received text.");
    one_error("assign $n as a number\nassign $t as text\nmultiply $n by $t\n", 3,
              "\"multiply\" needs a number, but received text.");
    one_error("assign $i as an integer\nsubtract 0.5 from $i\n", 2,
              "$i is an integer but received a decimal.");
    one_error("assign $i as an integer\nassign $d as a decimal\nadd $d to $i\n", 3,
              "$i is an integer but received a decimal.");
}

static void free_and_assign_again(void)
{
    infer("assign $a as text\nset $a to hi\nfree $a\nassign $a as a number\nset $a to 5\n"
          "clear $a\nassign $a\nset $a to true\n");
    no_errors();
    CHECK(table.count == 3);
    const Variable *a = variables_find(&registry, "a", 1);
    CHECK(a != NULL);
    if (a != NULL) {
        CHECK(types_find(&table, a->id, 1) != NULL && types_find(&table, a->id, 1)->type == TYPE_TEXT);
        CHECK(types_find(&table, a->id, 4) != NULL && types_find(&table, a->id, 4)->type == TYPE_INTEGER);
        CHECK(types_find(&table, a->id, 7) != NULL && types_find(&table, a->id, 7)->type == TYPE_BOOLEAN);
    }
}

static void untyped_and_unknown(void)
{
    one_error("assign $x\nprint hi\n", 1,
              "$x has no type. Give it one with \"as\", or set a value.");

    /* Values from features later build steps add are left alone for now. */
    infer("assign $a\nassign $b\nassign $c\nassign $n as a number\n"
          "set $a to get home from env\nset $b from query select 1\n"
          "set $c to name of $user\nset $n to count of $g\n"
          "set name of $user to Bob\nset the http code to 400\n"
          "set $unassigned to 5\n");
    no_errors();
    CHECK(type_of("a") == TYPE_NONE);
    CHECK(type_of("n") == TYPE_INTEGER);
}

static void statement_errors(void)
{
    one_error("assign\n", 1, "\"assign\" needs a slot, such as $name or memory 1.");
    one_error("assign text\n", 1, "\"assign\" needs a slot, such as $name or memory 1.");
    one_error("assign $x text\n", 1, "\"assign\" needs \"as\" before the type.");
    one_error("assign $x as\n", 1,
              "\"as\" needs a type: text, a number, an integer, a decimal, a boolean, a file, "
              "a thing or a group.");
    one_error("assign $x as number\n", 1,
              "\"as\" needs a type: text, a number, an integer, a decimal, a boolean, a file, "
              "a thing or a group.");
    one_error("assign $x as a text\n", 1,
              "\"as\" needs a type: text, a number, an integer, a decimal, a boolean, a file, "
              "a thing or a group.");
    one_error("assign $x as text\nset $x 5\n", 2, "\"set\" needs \"to\" or \"from\" after the slot.");
    one_error("assign $x as text\nset $x to\n", 2, "\"set\" needs a value after \"to\".");
    one_error("assign $x as text\nset $x from\n", 2, "\"set\" needs a value after \"from\".");
}

static void text_keeps_its_words(void)
{
    /* The value starts after the first "to". */
    infer("assign $a\nset $a to to be or not to be\nassign $b\nset $b to 'memory 1'\n"
          "assign $c\nset $c to 32 apples\n");
    no_errors();
    CHECK(type_of("a") == TYPE_TEXT);
    CHECK(type_of("b") == TYPE_TEXT);
    CHECK(type_of("c") == TYPE_TEXT);
}

static void branches_and_loops(void)
{
    /* Numbers assigned in two branches resolve together. */
    infer("assign $c as a boolean\n"
          "if $c equals true then start\n"
          "    assign $x as a number\n"
          "    set $x to 1\n"
          "end\n"
          "else start\n"
          "    assign $x as a number\n"
          "    set $x to 0.5\n"
          "end\n"
          "assign $y as a number\n"
          "set $y to $x\n");
    no_errors();
    CHECK(table.count == 4);
    CHECK(table.items[1].type == TYPE_DECIMAL && table.items[2].type == TYPE_DECIMAL);
    CHECK(type_of("y") == TYPE_DECIMAL);

    /* An untyped assign takes its type from the other branch's. */
    infer("assign $c as a boolean\n"
          "if $c equals true then assign $x\n"
          "else assign $x as text\n"
          "print $x\n");
    no_errors();
    CHECK(table.items[1].type == TYPE_TEXT);

    /* The state of a slot on each line. */
    infer("assign $c as a boolean\n" /* 1 */
          "assign $x as text\n"      /* 2 */
          "if $c equals true then free $x\n" /* 3 */
          "else print $x\n"          /* 4 */
          "print $c\n"               /* 5 */
          "free $c\n"                /* 6 */
          "print $c\n");             /* 7 */
    no_errors();
    uint32_t x = variables_find(&registry, "x", 1)->id;
    uint32_t c = variables_find(&registry, "c", 1)->id;
    const SlotDefinition *definition = NULL;
    CHECK(types_state(&table, x, 2, &definition) == SLOT_NONE);
    CHECK(types_state(&table, x, 3, &definition) == SLOT_LIVE && definition->line == 2);
    CHECK(types_state(&table, x, 4, &definition) == SLOT_LIVE);
    CHECK(types_state(&table, x, 5, &definition) == SLOT_MAYBE);
    CHECK(types_live(&table, x, 5) == NULL);
    CHECK(types_state(&table, c, 6, &definition) == SLOT_LIVE);
    CHECK(types_state(&table, c, 7, &definition) == SLOT_NONE);

    one_error("assign $c as a boolean\nif $c equals true then assign $x as text\n"
              "else assign $x as a number\nprint $c\n",
              3, "$x is text in one branch but an integer in the other.");
    one_error("assign $x as text\nassign $x as a number\n", 2, "$x is already assigned.");
    one_error("assign $c as a boolean\nif $c equals true then assign $x as text\n"
              "assign $x as text\n",
              3, "$x might already be assigned here.");
    one_error("assign $c as a boolean\nwhile $c equals true do start\nassign $x as text\nend\n",
              4, "$x is assigned inside the loop but not freed before it repeats.");
    one_error("assign $c as a boolean\nassign $x as text\n"
              "while $c equals true do free $x\n",
              3, "$x is freed inside the loop, so it is missing when the loop repeats.");
    one_error("assign $c as a boolean\nwhile $c equals true do start\n"
              "if $c equals true then assign $x as text\nend\n",
              4, "$x might not be assigned when the loop repeats.");
    /* Freed and assigned again in a loop: it keeps its type. */
    one_error("assign $c as a boolean\nassign $x as text\n"
              "while $c equals true do start\nfree $x\nassign $x as a boolean\nend\n",
              6, "$x is text in one branch but a boolean in the other.");
}

static void files(void)
{
    infer("assign $f as a file\n"
          "assign $t as text\n"
          "assign $u\n"
          "set $f to /notes/today.txt\n"
          "set $f from $t\n"
          "set $t from $f\n"
          "set $u from file notes.txt\n"
          "assign $g as a file\n"
          "set $g to $f\n");
    no_errors();
    CHECK(type_of("f") == TYPE_FILE && type_of("u") == TYPE_TEXT && type_of("g") == TYPE_FILE);
    one_error("assign $f as a file\nassign $n as a number\nset $n from $f\n", 3,
              "can't convert a file to a number.");
    one_error("assign $b as a boolean\nset $b from file x.txt\n", 2,
              "can't convert a file to a boolean.");
    one_error("assign $f as a file\nassign $t as text\nset $f to $t\n", 3,
              "$f is a file but received text.");
    one_error("assign $f as a file\nassign $n as a number\nset $f from $n\n", 3,
              "can't convert a number to a file.");
    one_error("assign $f as a file\nassign $x\nset $x to $f\n", 3,
              "$x needs a type first: \"as text\" takes the file's contents, and \"as a "
              "file\" its path.");
}

void test_types(void)
{
    variables_init(&registry);
    types_init(&table);
    diagnostics_init(&diagnostics);
    declared_types();
    first_value_shapes();
    literals_into_typed_slots();
    slots_into_slots();
    conversions();
    number_resolution();
    arithmetic();
    free_and_assign_again();
    untyped_and_unknown();
    statement_errors();
    text_keeps_its_words();
    branches_and_loops();
    files();
    diagnostics_free(&diagnostics);
    types_free(&table);
    variables_free(&registry);
}
