/* Phase 1, .fest to .festl (specification.md 3, 5.1 and 5.7). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "phase1.h"

static Diagnostics diagnostics;

/* Transpiles `source` and checks the .festl text. */
static void gives(const char *source, const char *expected)
{
    char *festl = NULL;
    size_t length = 0;
    diagnostics_free(&diagnostics);
    diagnostics_init(&diagnostics);
    bool ok = transpile_phase1("app.fest", source, strlen(source), &festl, &length, &diagnostics);
    CHECK(ok);
    CHECK(diagnostics.count == 0);
    for (size_t i = 0; i < diagnostics.count; i++) {
        fprintf(stderr, "    unexpected: %s\n", diagnostics.items[i]);
    }
    CHECK_STR(festl, expected);
    CHECK(festl == NULL || length == strlen(festl));
    free(festl);
}

static void fails(const char *source, size_t line, const char *message)
{
    char expected[256];
    char *festl = NULL;
    size_t length = 0;
    diagnostics_free(&diagnostics);
    diagnostics_init(&diagnostics);
    bool ok = transpile_phase1("app.fest", source, strlen(source), &festl, &length, &diagnostics);
    snprintf(expected, sizeof expected, "app.fest, line %zu: %s", line, message);
    CHECK(!ok);
    CHECK(festl == NULL);
    CHECK(diagnostics.count == 1);
    CHECK_STR(diagnostics.count > 0 ? diagnostics.items[0] : NULL, expected);
    free(festl);
}

static void the_basics(void)
{
    gives("comment Initialize variables\n"
          "assign $counter as a number\n"
          "assign $greeting as text\n"
          "\n"
          "set $counter to 32\n"
          "set $greeting to Hello World\n"
          "\n"
          "print $greeting\n"
          "print $counter\n",
          "assign memory 1 as an integer\n"
          "assign memory 2 as text\n"
          "set memory 1 to 32\n"
          "set memory 2 to Hello World\n"
          "print get memory 2 as text\n"
          "print get memory 1 as an integer\n");

    /* The last line needs no line break, and \r\n works. */
    gives("assign $a as text\r\nprint $a", "assign memory 1 as text\nprint get memory 1 as text\n");
    gives("", "");
}

static void names_and_numbers(void)
{
    gives("ASSIGN Memory 1 AS Text\n"
          "assign $Name as a boolean\n"
          "  SET   memory 1   TO    spaced   out   \n"
          "set $NAME to TRUE\n"
          "Print memory 1\n",
          "assign memory 1 as text\n"
          "assign memory 2 as a boolean\n"
          "set memory 1 to spaced   out\n"
          "set memory 2 to true\n"
          "print get memory 1 as text\n");
}

static void inferred_types_are_written(void)
{
    gives("assign $a\nassign $b\nassign $c\nassign $d\n"
          "set $a to 3\nset $b to 3\ndivide $b by 2\nset $c to 'hi'\nset $d to false\n",
          "assign memory 1 as an integer\n"
          "assign memory 2 as a decimal\n"
          "assign memory 3 as text\n"
          "assign memory 4 as a boolean\n"
          "set memory 1 to 3\n"
          "set memory 2 to 3\n"
          "divide memory 2 by 2\n"
          "set memory 3 to 'hi'\n"
          "set memory 4 to false\n");
}

static void literals(void)
{
    gives("assign $t as text\n"
          "set $t to '32'\n"
          "set $t to It's fine\n"
          "set $t to 'It''s fine'\n"
          "set $t to to be or not to be\n"
          "set $t to It costs $$5 or $5\n"
          "set $t to '$$name stays'\n"
          "set $t to TRUE\n"
          "print Hello World\n"
          "print 'memory 1'\n"
          "print 42\n",
          "assign memory 1 as text\n"
          "set memory 1 to '32'\n"
          "set memory 1 to It's fine\n"
          "set memory 1 to 'It''s fine'\n"
          "set memory 1 to to be or not to be\n"
          "set memory 1 to It costs $5 or $5\n"
          "set memory 1 to '$$name stays'\n"
          "set memory 1 to TRUE\n"
          "print Hello World\n"
          "print 'memory 1'\n"
          "print 42\n");
}

static void reads_are_spelled_out(void)
{
    gives("assign $n as a number\nassign $copy as a number\nassign $t as text\n"
          "assign $d as a decimal\n"
          "set $n to 5\n"
          "set $copy to $n\n"
          "set $t from $n\n"
          "set $d from $N\n"
          "set $t from input\n"
          "set $n from '32'\n",
          "assign memory 1 as a decimal\n"
          "assign memory 2 as a decimal\n"
          "assign memory 3 as text\n"
          "assign memory 4 as a decimal\n"
          "set memory 1 to 5\n"
          "set memory 2 to get memory 1 as a decimal\n"
          "set memory 3 from get memory 1 as a decimal\n"
          "set memory 4 from get memory 1 as a decimal\n"
          "set memory 3 from input\n"
          "set memory 1 from '32'\n");
}

static void arithmetic(void)
{
    gives("assign $n as a number\nassign $m as an integer\n"
          "add 1 to $n\nsubtract $m from $n\nmultiply $n by 3\ndivide $m by $n\n"
          "ADD  2  TO  $M\n",
          "assign memory 1 as an integer\n"
          "assign memory 2 as an integer\n"
          "add 1 to memory 1\n"
          "subtract get memory 2 as an integer from memory 1\n"
          "multiply memory 1 by 3\n"
          "divide memory 2 by get memory 1 as an integer\n"
          "add 2 to memory 2\n");
}

static void block_quotes(void)
{
    gives("assign $name as text\n"
          "assign $n as a number\n"
          "set $name to Ann\n"
          "set $n to 2\n"
          "assign $note\n"
          "    set $note to block quote\n"
          "        Hi $name, you have $n {new} items for $$5.\n"
          "\n"
          "          indented more\n"
          "        END Quote\n"
          "print block quote\n"
          "$name's turn\n"
          "end quote\n",
          "assign memory 1 as text\n"
          "assign memory 2 as an integer\n"
          "set memory 1 to Ann\n"
          "set memory 2 to 2\n"
          "assign memory 3 as text\n"
          "set memory 3 to block quote\n"
          "Hi {get memory 1 as text}, you have {get memory 2 as an integer} {{new}} items for $5.\n"
          "\n"
          "  indented more\n"
          "end quote\n"
          "print block quote\n"
          "{get memory 1 as text}'s turn\n"
          "end quote\n");
}

static void free_and_clear(void)
{
    gives("assign $a as text\nset $a to hi\nfree $a\n"
          "assign $a as a number\nset $a to 5\nprint $a\nCLEAR $a\n",
          "assign memory 1 as text\n"
          "set memory 1 to hi\n"
          "free memory 1\n"
          "assign memory 1 as an integer\n"
          "set memory 1 to 5\n"
          "print get memory 1 as an integer\n"
          "clear memory 1\n");
}

static void errors(void)
{
    /* Errors from the earlier checks stop phase 1. */
    fails("sett $x to 1\n", 1, "\"sett\" isn't a statement. Did you mean \"set\"?");
    fails("assign $n as a number\nset $n to Hello\n", 2, "$n is a number but received text.");

    fails("assign $t as text\nset $t to Hello $name\n", 2, "use a block quote to insert values.");
    fails("assign $t as text\nprint see /users/$t\n", 2, "use a block quote to insert values.");
    fails("print\n", 1, "\"print\" needs a value.");
    fails("print $nobody\n", 1, "$nobody isn't assigned.");
    fails("set $nobody to 5\n", 1, "$nobody isn't assigned.");
    fails("assign $a as text\nfree $a\nprint $a\n", 3, "$a isn't assigned.");
    fails("assign $a as text\nassign $t as text\nset $t to $b\n", 3, "$b isn't assigned.");
    fails("print memory 7\n", 1, "memory 7 isn't assigned.");
    fails("assign $t as text\nprint block quote\nHi $ghost\nend quote\n", 2,
          "$ghost isn't assigned.");
    fails("assign $log as a file\nprint $log\n", 2,
          "$log is a file and can't be printed. Copy its contents into a text slot first.");
    fails("assign $log as a file\nprint block quote\n$log\nend quote\n", 2,
          "$log is a file and can't be put into text. Copy its contents into a text slot "
          "first.");
    fails("free\n", 1, "\"free\" needs one slot, such as $name or memory 1.");
    fails("assign $a as text\nclear $a now\n", 2,
          "\"clear\" needs one slot, such as $name or memory 1.");
}

static void not_built_yet(void)
{
    fails("assign $a as a number\nif $a equals 1 then print $a\n", 2,
          "\"if\" can't be transpiled yet.");
    fails("open port 8080\n", 1, "\"open\" can't be transpiled yet.");
    fails("assign $a as text\nset $a to get home from env\n", 2,
          "this value can't be transpiled yet.");
    fails("print from input\n", 1, "this value can't be transpiled yet.");
    fails("assign $g as a group of text\n", 1, "\"a group of\" can't be transpiled yet.");
}

void test_phase1(void)
{
    diagnostics_init(&diagnostics);
    the_basics();
    names_and_numbers();
    inferred_types_are_written();
    literals();
    reads_are_spelled_out();
    arithmetic();
    block_quotes();
    free_and_clear();
    errors();
    not_built_yet();
    diagnostics_free(&diagnostics);
}
