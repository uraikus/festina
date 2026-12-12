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
    fails("for each text in $names do print this\n", 1,
          "\"for each\" can't be transpiled yet.");
    fails("on route '/a' start\nend\n", 1, "\"on\" can't be transpiled yet.");
    fails("connect to sqlite app.db\n", 1, "\"connect\" can't be transpiled yet.");
    fails("assign $a as text\nset $a to get random uuid\n", 2,
          "\"get\" starts a kind of value that can't be transpiled yet. If it is meant as text, "
          "put the text in single quotes.");
    fails("print from input\n", 1, "this value can't be transpiled yet.");
    fails("assign $g as a group of text\n", 1, "\"a group of\" can't be transpiled yet.");
}

static void conditions_and_blocks(void)
{
    gives("assign $n as a number\n"
          "assign $d as a decimal\n"
          "assign $t as text\n"
          "assign $b as a boolean\n"
          "if $n greater than or equal to 3 and $d less than $n then print $t\n"
          "if $t does not equal 'Bob''s' then print $n\n"
          "else if $b equals TRUE then print $d\n"
          "else print none\n"
          "while 2.5 less than or equal to $d do start Loop\n"
          "    subtract 1 from $d\n"
          "end loop\n",
          "assign memory 1 as an integer\n"
          "assign memory 2 as a decimal\n"
          "assign memory 3 as text\n"
          "assign memory 4 as a boolean\n"
          "if get memory 1 as an integer greater than or equal to 3 and get memory 2 as a "
          "decimal less than get memory 1 as an integer then print get memory 3 as text\n"
          "if get memory 3 as text does not equal 'Bob''s' then print get memory 1 as an integer\n"
          "else if get memory 4 as a boolean equals true then print get memory 2 as a decimal\n"
          "else print none\n"
          "while 2.5 less than or equal to get memory 2 as a decimal do start\n"
          "    subtract 1 from memory 2\n"
          "end\n");
    /* A block quote after `then`, and the lines the map gives it. */
    gives("assign $n as a number\n"
          "if $n equals 0 then print block quote\n"
          "    n is $n\n"
          "    end quote\n"
          "else print other\n",
          "assign memory 1 as an integer\n"
          "if get memory 1 as an integer equals 0 then print block quote\n"
          "n is {get memory 1 as an integer}\n"
          "end quote\n"
          "else print other\n");
}

static void indentation(void)
{
    /* Blocks are indented by 4 spaces a level, whatever the source used,
     * and a block quote's lines move with the statement that opens it. */
    gives("assign $n as a number\n"
          "while $n less than 2 do start\n"
          "if $n equals 0 then start\n"
          "\t\tprint block quote\n"
          "\t\t  n is\n"
          "\t\t    $n\n"
          "\t\t  end quote\n"
          "end\n"
          "      add 1 to $n\n"
          "end\n",
          "assign memory 1 as an integer\n"
          "while get memory 1 as an integer less than 2 do start\n"
          "    if get memory 1 as an integer equals 0 then start\n"
          "        print block quote\n"
          "        n is\n"
          "          {get memory 1 as an integer}\n"
          "        end quote\n"
          "    end\n"
          "    add 1 to memory 1\n"
          "end\n");
}

static void slot_states(void)
{
    /* Assigned on every path, so it can be used after them. */
    gives("assign $c as a boolean\n"
          "if $c equals true then assign $x as text\n"
          "else assign $x as text\n"
          "print $x\n",
          "assign memory 1 as a boolean\n"
          "if get memory 1 as a boolean equals true then assign memory 2 as text\n"
          "else assign memory 2 as text\n"
          "print get memory 2 as text\n");
    /* Numbers assigned in two branches become integers or decimals together. */
    gives("assign $c as a boolean\n"
          "if $c equals true then start\n"
          "    assign $x as a number\n"
          "    set $x to 1\n"
          "end\n"
          "else start\n"
          "    assign $x as a number\n"
          "    set $x to 1.5\n"
          "end\n"
          "print $x\n",
          "assign memory 1 as a boolean\n"
          "if get memory 1 as a boolean equals true then start\n"
          "    assign memory 2 as a decimal\n"
          "    set memory 2 to 1\n"
          "end\n"
          "else start\n"
          "    assign memory 2 as a decimal\n"
          "    set memory 2 to 1.5\n"
          "end\n"
          "print get memory 2 as a decimal\n");
    /* Inside the else, the slot is as it was before the if. */
    gives("assign $c as a boolean\n"
          "assign $x as text\n"
          "if $c equals true then free $x\n"
          "else print $x\n",
          "assign memory 1 as a boolean\n"
          "assign memory 2 as text\n"
          "if get memory 1 as a boolean equals true then free memory 2\n"
          "else print get memory 2 as text\n");
    fails("assign $c as a boolean\nif $c equals true then assign $x as text\nprint $x\n", 3,
          "$x might not be assigned here.");
    fails("assign $c as a boolean\nassign $x as text\n"
          "while $c equals true do start\nfree $x\nassign $x as text\nend\n"
          "if $c equals true then free $x\nfree $x\n",
          8, "$x might not be assigned here.");
    fails("free $x\n", 1, "$x isn't assigned.");
    fails("assign $x as text\nassign $x as text\n", 2, "$x is already assigned.");
    fails("assign $c as a boolean\nif $c equals true then assign $x as text\n"
          "assign $x as text\n",
          3, "$x might already be assigned here.");
    fails("assign $c as a boolean\nif $c equals true then assign $x as text\n"
          "else assign $x as a boolean\nprint $c\n",
          3, "$x is text in one branch but a boolean in the other.");
    fails("assign $c as a boolean\nwhile $c equals true do assign $x as text\n", 2,
          "$x is assigned inside the loop but not freed before it repeats.");
}

static void condition_errors(void)
{
    fails("assign $n as a number\nif $n equals yes then print 1\n", 2,
          "text in a condition needs single quotes, as in 'Bob'.");
    fails("assign $n as a number\nif $n equals 'yes' then print 1\n", 2,
          "can't compare an integer with text.");
    fails("assign $b as a boolean\nwhile $b less than false do print 1\n", 2,
          "booleans can only be compared with \"equals\" or \"does not equal\".");
    fails("assign $n as a number\nif $n then print 1\n", 2,
          "this condition needs a comparison, such as \"equals\".");
    fails("assign $n as a number\nif $n equals 1 and then print 1\n", 2,
          "a condition is missing.");
    fails("assign $n as a number\nif greater than $n then print 1\n", 2,
          "\"greater than\" needs a value on each side.");
    fails("assign $t as a thing\nif $t has name then print 1\n", 2,
          "this condition can't be transpiled yet.");
    fails("if env has then print 1\n", 1, "\"env has\" needs one name.");
    fails("if env has 'a b' then print 1\n", 1, "\"env has\" needs one name.");
    fails("if input remains today then print 1\n", 1, "\"input remains\" takes nothing else.");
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
    conditions_and_blocks();
    indentation();
    slot_states();
    condition_errors();
    errors();
    not_built_yet();
    diagnostics_free(&diagnostics);
}
