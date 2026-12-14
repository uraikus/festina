/* Block structure: the events each line gives (specification.md 3.10,
 * 3.12 and 5.6). */
#include <stdio.h>
#include <string.h>

#include "blocks.h"
#include "check.h"
#include "lexer.h"

static char seen[1024];

/* Feeds a program to a tracker and writes its events, one word each, with
 * a `/` where each line ends. */
static const char *events_of(const char *source)
{
    static const char *const names[] = {"if",      "else",       "while", "for",       "background",
                                        "attempt", "request",    "error", "route",     "other",
                                        "statement", "end",      "IF",    "WHILE",     "FOR",
                                        "BACKGROUND", "ATTEMPT", "REQUEST", "ERROR",   "ROUTE",
                                        "OTHER"};
    BlockTracker tracker;
    TokenList tokens;
    blocks_init(&tracker, "app.fest", NULL);
    token_list_init(&tokens);
    seen[0] = '\0';
    size_t line_number = 0;
    const char *line = source;
    for (;;) {
        const char *end = strchr(line, '\n');
        bool last = end == NULL;
        if (!last) {
            line_number++;
            if (lex_line(line, (size_t)(end - line), &tokens) == LEX_OK && tokens.count > 0) {
                blocks_line(&tracker, line_number, line, tokens.items, tokens.count);
            } else {
                tracker.event_count = 0;
            }
        } else {
            blocks_finish(&tracker);
        }
        for (size_t i = 0; i < tracker.event_count; i++) {
            size_t used = strlen(seen);
            const BlockEvent *event = &tracker.events[i];
            snprintf(seen + used, sizeof seen - used, "%s%s ", names[event->kind],
                     event->starts ? "+" : "");
        }
        if (last) {
            break;
        }
        size_t used = strlen(seen);
        snprintf(seen + used, sizeof seen - used, "/ ");
        line = end + 1;
    }
    blocks_free(&tracker);
    token_list_free(&tokens);
    return seen;
}

static void one_line_forms(void)
{
    /* An `if` stays open until the next line shows whether `else` follows. */
    CHECK_STR(events_of("if $a equals 1 then print $a\nprint $a\n"),
              "if statement / IF statement / ");
    CHECK_STR(events_of("if $a equals 1 then print $a\n"), "if statement / IF ");
    CHECK_STR(events_of("if $a equals 1 then print $a\nelse print $b\nprint $c\n"),
              "if statement / else statement IF / statement / ");
    CHECK_STR(events_of("while $a less than 3 do add 1 to $a\n"), "while statement WHILE / ");
    CHECK_STR(events_of("print $a\n"), "statement / ");
}

static void block_forms(void)
{
    CHECK_STR(events_of("if $a equals 1 then start\nprint $a\nend\nprint $b\n"),
              "if+ / statement / end / IF statement / ");
    CHECK_STR(events_of("if $a equals 1 then start x\nend x\nelse start\nprint $a\nend\n"),
              "if+ / end / else+ / statement / end IF / ");
    CHECK_STR(events_of("while $a less than 3 do start\nadd 1 to $a\nend\n"),
              "while+ / statement / end WHILE / ");
    CHECK_STR(events_of("on request start\nrespond with 1\nend\n"),
              "request+ / statement / end REQUEST / ");
    CHECK_STR(events_of("on route '/a' start\nrespond with 1\nend\n"),
              "route+ / statement / end ROUTE / ");
    CHECK_STR(events_of("on error start\nprint 1\nend\n"), "error+ / statement / end ERROR / ");
    CHECK_STR(events_of("on timer start\nprint 1\nend\n"), "other / statement / end OTHER / ");
    /* A block still open where the file ends is closed there. */
    CHECK_STR(events_of("while $a less than 3 do start\nif $a equals 1 then start\n"),
              "while+ / if+ / IF WHILE ");
}

static void else_if_chains(void)
{
    /* Each `else if` is an `else` holding an `if`: one close per `if`. */
    CHECK_STR(events_of("if $a equals 1 then print 1\n"
                        "else if $a equals 2 then print 2\n"
                        "else if $a equals 3 then print 3\n"
                        "else print 4\n"
                        "print 5\n"),
              "if statement / else if statement / else if statement / "
              "else statement IF IF IF / statement / ");
    CHECK_STR(events_of("if $a equals 1 then print 1\nelse if $a equals 2 then print 2\nprint 5\n"),
              "if statement / else if statement / IF IF statement / ");
    CHECK_STR(events_of("if $a equals 1 then start\nend\n"
                        "else if $a equals 2 then start\nend\n"
                        "else start\nend\n"),
              "if+ / end / else if+ / end / else+ / end IF IF / ");
    /* A one-line if inside a block closes before the block's end. */
    CHECK_STR(events_of("while $a less than 3 do start\nif $a equals 1 then print 1\nend\n"),
              "while+ / if statement / IF end WHILE / ");
}

static void where_events_point(void)
{
    BlockTracker tracker;
    TokenList tokens;
    blocks_init(&tracker, "app.fest", NULL);
    token_list_init(&tokens);
    const char *line = "if $a equals 1 and $b less than 2 then print $a";
    CHECK(lex_line(line, strlen(line), &tokens) == LEX_OK);
    blocks_line(&tracker, 4, line, tokens.items, tokens.count);
    CHECK(tracker.event_count == 2);
    /* The condition is the tokens between `if` and `then`. */
    CHECK(tracker.events[0].from == 1 && tracker.events[0].to == 9);
    CHECK(tracker.events[1].from == 10 && tracker.events[1].line == 4);
    const char *next = "print $b";
    CHECK(lex_line(next, strlen(next), &tokens) == LEX_OK);
    blocks_line(&tracker, 7, next, tokens.items, tokens.count);
    /* The close belongs to the line where the `if` ended. */
    CHECK(tracker.event_count == 2 && tracker.events[0].kind == BLOCK_CLOSE_IF &&
          tracker.events[0].line == 4);
    blocks_free(&tracker);
    token_list_free(&tokens);
}

void test_blocks(void)
{
    one_line_forms();
    block_forms();
    else_if_chains();
    where_events_point();
}
