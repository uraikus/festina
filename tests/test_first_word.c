/* The first-word rule and the quote rules over whole files
 * (specification.md 3.4, 4 and 5.7). */
#include <stdio.h>
#include <string.h>

#include "check.h"
#include "first_word.h"

static Diagnostics diagnostics;
static size_t returned;

static void run(SourceForm form, const char *source)
{
    diagnostics_free(&diagnostics);
    diagnostics_init(&diagnostics);
    returned = check_lines("report.fest", source, strlen(source), form, &diagnostics);
}

static void fest(const char *source)
{
    run(SOURCE_FEST, source);
}

/* Checks a one-error file; `line` is the error's line number. */
static void one_error(const char *source, size_t line, const char *message)
{
    char expected[256];
    fest(source);
    snprintf(expected, sizeof expected, "report.fest, line %zu: %s", line, message);
    CHECK(diagnostics.count == 1);
    CHECK(returned == diagnostics.count);
    CHECK_STR(diagnostics.count > 0 ? diagnostics.items[0] : NULL, expected);
}

static void a_valid_program(void)
{
    fest("comment Everything here follows the rules\n"
         "assign $counter as a number\n"
         "set $counter to 32\n"
         "\n"
         "set $note to It's fine\n"
         "if $counter greater than 10 and $counter does not equal 0 then print $counter\n"
         "if $name equals 'then do' then print yes\n"
         "if $stale equals true then query delete from cache\n"
         "if $test equals 1 then start report\n"
         "    print $test\n"
         "end report\n"
         "else if $test equals 2 then start\n"
         "    print $greeting\n"
         "end\n"
         "else start\n"
         "    print $counter\n"
         "end\n"
         "while $count less than 5 do start counting\n"
         "    add 1 to $count\n"
         "end counting\n"
         "while input remains do print from input\n"
         "for each thing in $users do print this name\n"
         "without blocking start backup\n"
         "    write $page to file /backup/report.txt\n"
         "end backup\n"
         "without blocking query update stats set hits = hits + 1\n"
         "attempt set $port from get port from env\n"
         "attempt request post https://api.example.com/ping\n"
         "attempt wait for backup\n"
         "if attempt failed then set $port to 8080\n"
         "on request start\n"
         "    respond with status 404\n"
         "end\n"
         "on error start\n"
         "    print the message\n"
         "end\n"
         "unsafe query delete from $table\n"
         "stop loop\n");
    CHECK(diagnostics.count == 0);
    CHECK(returned == 0);
    for (size_t i = 0; i < diagnostics.count; i++) {
        fprintf(stderr, "    unexpected: %s\n", diagnostics.items[i]);
    }
}

static void case_and_line_endings(void)
{
    fest("SET $x TO 1\r\nIf $x Equals 1 THEN Print $x\r\nELSE START\r\nEnd\r\n");
    CHECK(diagnostics.count == 0);
}

static void unknown_first_words(void)
{
    one_error("print 1\nprint 2\nprint 3\nprint 4\nprint 5\nprint 6\nsett $x to 1\n", 7,
              "\"sett\" isn't a statement. Did you mean \"set\"?");
    one_error("banana split\n", 1, "\"banana\" isn't a statement.");
    one_error("whle $a less than 3 do print $a\n", 1,
              "\"whle\" isn't a statement. Did you mean \"while\"?");
}

static void words_that_cannot_start_a_line(void)
{
    one_error("memory 1\n", 1, "\"memory\" can't start a line.");
    one_error("get memory 1 as text\n", 1, "\"get\" can't start a line.");
    one_error("start\n", 1, "\"start\" can't start a line.");
    one_error("$counter to 3\n", 1, "\"$counter\" can't start a line.");
    one_error("32\n", 1, "\"32\" can't start a line.");
    one_error("'hello'\n", 1, "\"'hello'\" can't start a line.");
}

static void after_then_and_do(void)
{
    one_error("if $a equals 1 then if $b equals 2 then print $b\n", 1,
              "\"if\" can't follow \"then\". Put it inside a start block.");
    one_error("if $a equals 1 then while $b less than 2 do print $b\n", 1,
              "\"while\" can't follow \"then\".");
    one_error("if $a equals 1 then else print $a\n", 1, "\"else\" can't follow \"then\".");
    one_error("if $a equals 1 then memory 1\n", 1, "\"memory\" can't follow \"then\".");
    one_error("if $a equals 1 then sett $a to 2\n", 1, "\"sett\" can't follow \"then\".");
    one_error("while $a less than 3 do if $a equals 1 then print $a\n", 1,
              "\"if\" can't follow \"do\". Put it inside a start block.");
    one_error("for each text in $names do for each text in $more do print this\n", 1,
              "\"for each\" can't follow \"do\".");
    one_error("if $a equals 1 then\n", 1, "nothing follows \"then\".");
    one_error("while $a less than 3 do\n", 1, "nothing follows \"do\".");
}

static void after_else(void)
{
    fest("if $a equals 1 then print $a\nelse if $a equals 2 then print $a\nelse start\nend\n");
    CHECK(diagnostics.count == 0);
    one_error("if $a equals 1 then print $a\nelse while $a less than 3 do print $a\n", 2,
              "\"while\" can't follow \"else\".");
    one_error("if $a equals 1 then print $a\n"
              "else if $a equals 2 then if $b equals 1 then print $b\n",
              2, "\"if\" can't follow \"then\". Put it inside a start block.");
    one_error("if $a equals 1 then print $a\nelse\n", 2, "nothing follows \"else\".");
    one_error("else print $a\n", 1, "\"else\" has no \"if\" before it.");
    one_error("if $a equals 1 then print $a\nprint $a\nelse print $a\n", 3,
              "\"else\" has no \"if\" before it.");
    one_error("if $a equals 1 then print $a\nelse print $a\nelse print $a\n", 3,
              "\"else\" has no \"if\" before it.");
    one_error("while $a less than 3 do print $a\nelse print $a\n", 2,
              "\"else\" has no \"if\" before it.");
}

static void blocks_and_labels(void)
{
    fest("if $a equals 1 then start One\n"
         "    while $a less than 3 do start\n"
         "        add 1 to $a\n"
         "    end\n"
         "end one\n"
         "\n"
         "comment between the block and its else\n"
         "else start one\n"
         "end ONE\n"
         "on request start\n"
         "end\n");
    CHECK(diagnostics.count == 0);
    /* An `else start` is a new block: it doesn't inherit the label. */
    fest("if $a equals 1 then start one\nend one\nelse start\nend\n");
    CHECK(diagnostics.count == 0);
    one_error("end\n", 1, "\"end\" has no \"start\" to close.");
    one_error("if $a equals 1 then print $a\nend\n", 2, "\"end\" has no \"start\" to close.");
    one_error("if $a equals 1 then start\nprint $a\n", 1, "\"start\" has no \"end\".");
    one_error("if $a equals 1 then start a\nend b\n", 2,
              "\"end b\" doesn't match \"start a\" on line 1.");
    one_error("if $a equals 1 then start 9\nend\n", 1, "\"9\" can't be a block label.");
    one_error("if $a equals 1 then start print\nend\n", 1,
              "\"print\" can't be a block label.");
    one_error("while $a less than 3 do start x\nif $a equals 1 then start X\nend x\nend x\n", 2,
              "the label \"X\" is already used by the block on line 1.");
}

static void after_attempt_and_without_blocking(void)
{
    one_error("attempt if $a equals 1 then print $a\n", 1,
              "\"if\" can't follow \"attempt\". Put it inside a start block.");
    one_error("without blocking while $a less than 3 do print $a\n", 1,
              "\"while\" can't follow \"without blocking\".");
    one_error("attempt without blocking print $a\n", 1,
              "\"without blocking\" can't follow \"attempt\".");
    one_error("attempt\n", 1, "nothing follows \"attempt\".");
    one_error("without blocking\n", 1, "nothing follows \"without blocking\".");
}

static void missing_then_and_do(void)
{
    one_error("if $a equals 1 print $a\n", 1, "\"if\" needs \"then\".");
    one_error("if $name equals 'then' print $a\n", 1, "\"if\" needs \"then\".");
    one_error("while $a less than 3\n", 1, "\"while\" needs \"do\".");
    one_error("for each thing in $users\n", 1, "\"for each\" needs \"do\".");
}

static void quotes(void)
{
    one_error("if $name equals 'Bob then print $name\n", 1, "a quote isn't closed.");
    one_error("print 'It''s\n", 1, "a quote isn't closed.");
    fest("set $note to It's fine\nprint 'It''s fine'\n");
    CHECK(diagnostics.count == 0);
}

static void block_quotes(void)
{
    /* Lines inside are text, and end quote closes in any case and with any spaces. */
    fest("set $note to block quote\n"
         "sett this is text\n"
         "if if if\n"
         "   END QUOTE   \n"
         "print block quote\n"
         "  $name\n"
         "  end quote\n"
         "on request start\n"
         "    respond with block quote\n"
         "        Hello\n"
         "        end quote\n"
         "end\n");
    CHECK(diagnostics.count == 0);

    /* "block quote" that isn't the whole value opens nothing. */
    one_error("set $x to my block quote\nsett\n", 2,
              "\"sett\" isn't a statement. Did you mean \"set\"?");
    one_error("set $x to 'block quote'\nsett\n", 2,
              "\"sett\" isn't a statement. Did you mean \"set\"?");

    one_error("print 1\nset $x to block quote\nHello\n", 2,
              "\"block quote\" has no \"end quote\".");
    one_error("print 1\nend quote\n", 2, "\"end quote\" has no block quote to close.");
    one_error("set $x to block quote\nend quote here\n", 1,
              "\"block quote\" has no \"end quote\".");
}

static void festl_form(void)
{
    run(SOURCE_FESTL, "assign memory 1 as text\n\nprint get memory 1 as text\n");
    CHECK(diagnostics.count == 1);
    CHECK_STR(diagnostics.count ? diagnostics.items[0] : NULL,
              "report.fest, line 2: .festl can't have blank lines.");

    run(SOURCE_FESTL, "comment hi\n");
    CHECK(diagnostics.count == 1);
    CHECK_STR(diagnostics.count ? diagnostics.items[0] : NULL,
              "report.fest, line 1: .festl can't have comments.");

    /* A final line break doesn't make a blank last line. */
    run(SOURCE_FESTL, "assign memory 1 as text\n");
    CHECK(diagnostics.count == 0);

    /* Block quote bodies may hold blank lines. */
    run(SOURCE_FESTL, "set memory 1 to block quote\n\nend quote\n");
    CHECK(diagnostics.count == 0);
}

static void error_limit(void)
{
    char source[25 * 8 + 1];
    source[0] = '\0';
    for (int i = 0; i < 25; i++) {
        strcat(source, "banana\n");
    }
    fest(source);
    CHECK(diagnostics.count == DIAG_LIMIT);
    CHECK(returned == DIAG_LIMIT);
    CHECK_STR(diagnostics.count ? diagnostics.items[DIAG_LIMIT - 1] : NULL,
              "report.fest, line 20: \"banana\" isn't a statement.");
}

static void several_errors_in_order(void)
{
    fest("sett\nprint ok\nmemory 1\n");
    CHECK(diagnostics.count == 2);
    CHECK_STR(diagnostics.count > 1 ? diagnostics.items[1] : NULL,
              "report.fest, line 3: \"memory\" can't start a line.");
}

void test_first_word(void)
{
    diagnostics_init(&diagnostics);
    a_valid_program();
    case_and_line_endings();
    unknown_first_words();
    words_that_cannot_start_a_line();
    after_then_and_do();
    after_else();
    blocks_and_labels();
    after_attempt_and_without_blocking();
    missing_then_and_do();
    quotes();
    block_quotes();
    festl_form();
    error_limit();
    several_errors_in_order();
    diagnostics_free(&diagnostics);
}
