/* The keyword registry and its categories (specification.md 4). */
#include <string.h>

#include "check.h"
#include "registry.h"

static TokenList tokens;

static int match(const char *text, size_t at, Keyword keyword, OpcodeCategory category,
                 size_t word_count)
{
    lex_line(text, strlen(text), &tokens);
    KeywordMatch found;
    if (!registry_match(text, tokens.items, tokens.count, at, &found)) {
        return 0;
    }
    return found.keyword == keyword && found.category == category &&
           found.word_count == word_count;
}

static int no_match(const char *text, size_t at)
{
    lex_line(text, strlen(text), &tokens);
    KeywordMatch found;
    return !registry_match(text, tokens.items, tokens.count, at, &found);
}

static void lead_words(void)
{
    CHECK(match("while $a less than 3 do print $a", 0, KW_WHILE, OPCAT_LEAD, 1));
    CHECK(match("for each thing in $group do print this name", 0, KW_FOR_EACH, OPCAT_LEAD, 2));
    CHECK(match("else print x", 0, KW_ELSE, OPCAT_LEAD, 1));
    CHECK(match("end", 0, KW_END, OPCAT_LEAD, 1));
    CHECK(match("end report", 0, KW_END, OPCAT_LEAD, 1));
    CHECK(match("end quote", 0, KW_END_QUOTE, OPCAT_LEAD, 2));
    CHECK(match("comment hello", 0, KW_COMMENT, OPCAT_LEAD, 1));
    CHECK(match("without blocking start", 0, KW_WITHOUT_BLOCKING, OPCAT_LEAD, 2));
    CHECK(match("attempt start", 0, KW_ATTEMPT, OPCAT_LEAD, 1));
    CHECK(match("on request start", 0, KW_ON, OPCAT_LEAD, 1));
}

static void dual_words(void)
{
    static const struct {
        const char *text;
        Keyword keyword;
        size_t words;
    } duals[] = {
        {"assign $a as text", KW_ASSIGN, 1},
        {"set $a to 1", KW_SET, 1},
        {"print $a", KW_PRINT, 1},
        {"write $a to file x", KW_WRITE, 1},
        {"append $a to file x", KW_APPEND, 1},
        {"add 1 to $a", KW_ADD, 1},
        {"subtract 1 from $a", KW_SUBTRACT, 1},
        {"multiply $a by 2", KW_MULTIPLY, 1},
        {"divide $a by 2", KW_DIVIDE, 1},
        {"open port 8080", KW_OPEN, 1},
        {"connect to sqlite x", KW_CONNECT, 1},
        {"disconnect", KW_DISCONNECT, 1},
        {"query select 1", KW_QUERY, 1},
        {"unsafe query delete from $t", KW_UNSAFE_QUERY, 2},
        {"request get https://example.com", KW_REQUEST, 1},
        {"extract index 1 of $g to $t", KW_EXTRACT, 1},
        {"remove index 1 of $g", KW_REMOVE, 1},
        {"respond with status 404", KW_RESPOND, 1},
        {"lock $a", KW_LOCK, 1},
        {"unlock $a", KW_UNLOCK, 1},
        {"wait for load", KW_WAIT_FOR, 2},
        {"stop loop", KW_STOP_LOOP, 2},
        {"free $a", KW_FREE, 1},
        {"clear $a", KW_CLEAR, 1},
        {"if $a equals 1 then print $a", KW_IF, 1},
    };
    for (size_t i = 0; i < sizeof duals / sizeof duals[0]; i++) {
        CHECK(match(duals[i].text, 0, duals[i].keyword, OPCAT_DUAL, duals[i].words));
    }
}

static void inner_words(void)
{
    CHECK(match("memory 1", 0, KW_MEMORY, OPCAT_INNER, 1));
    CHECK(match("get memory 1 as text", 0, KW_GET, OPCAT_INNER, 1));
    CHECK(match("start", 0, KW_START, OPCAT_INNER, 1));
    CHECK(match("block quote", 0, KW_BLOCK_QUOTE, OPCAT_INNER, 2));
    CHECK(match("input", 0, KW_INPUT, OPCAT_INNER, 1));
    CHECK(match("port", 0, KW_PORT, OPCAT_INNER, 1));
    CHECK(match("the path", 0, KW_THE, OPCAT_INNER, 1));
    CHECK(match("this index", 0, KW_THIS, OPCAT_INNER, 1));
    CHECK(match("index 1 of $g", 0, KW_INDEX, OPCAT_INNER, 1));
    CHECK(match("count of $g", 0, KW_COUNT_OF, OPCAT_INNER, 2));
    CHECK(match("position of $t in $g", 0, KW_POSITION_OF, OPCAT_INNER, 2));
    CHECK(match("changed rows", 0, KW_CHANGED_ROWS, OPCAT_INNER, 2));
    CHECK(match("has name", 0, KW_HAS, OPCAT_INNER, 1));
    CHECK(match("is empty", 0, KW_IS_EMPTY, OPCAT_INNER, 2));
    CHECK(match("equals 1", 0, KW_EQUALS, OPCAT_INNER, 1));
    CHECK(match("does not equal 1", 0, KW_DOES_NOT_EQUAL, OPCAT_INNER, 3));
    CHECK(match("greater than 1", 0, KW_GREATER_THAN, OPCAT_INNER, 2));
    CHECK(match("greater than or equal to 1", 0, KW_GREATER_EQUAL, OPCAT_INNER, 5));
    CHECK(match("less than 1", 0, KW_LESS_THAN, OPCAT_INNER, 2));
    CHECK(match("less than or equal to 1", 0, KW_LESS_EQUAL, OPCAT_INNER, 5));
    CHECK(match("and", 0, KW_AND, OPCAT_INNER, 1));
}

static void matching_details(void)
{
    /* Matching starts at any token and ignores case. */
    CHECK(match("if $a equals 1 then WITHOUT Blocking", 5, KW_WITHOUT_BLOCKING, OPCAT_LEAD, 2));
    CHECK(match("SET $a TO 1", 0, KW_SET, OPCAT_DUAL, 1));

    /* A phrase's first word alone is no match. */
    CHECK(no_match("unsafe", 0));
    CHECK(no_match("without", 0));
    CHECK(no_match("for every", 0));
    CHECK(no_match("greater 1", 0));

    /* The longest phrase wins, and a partial longer phrase falls back. */
    CHECK(match("greater than or 1", 0, KW_GREATER_THAN, OPCAT_INNER, 2));

    /* Only bare words match. */
    CHECK(no_match("'set' $a", 0));
    CHECK(no_match("$set", 0));
    CHECK(no_match("banana", 0));
    CHECK(no_match("set", 1));
}

static void phrase_text(void)
{
    CHECK_STR(keyword_text(KW_WAIT_FOR), "wait for");
    CHECK_STR(keyword_text(KW_WITHOUT_BLOCKING), "without blocking");
    CHECK_STR(keyword_text(KW_GREATER_EQUAL), "greater than or equal to");
    CHECK_STR(keyword_text(KW_IF), "if");
}

static void suggestions(void)
{
    CHECK_STR(registry_suggest("sett", 4), "set");
    CHECK_STR(registry_suggest("PRNT", 4), "print");
    CHECK_STR(registry_suggest("whle", 4), "while");
    CHECK_STR(registry_suggest("atempt", 6), "attempt");
    CHECK_STR(registry_suggest("ad", 2), "add");
    CHECK_STR(registry_suggest("x", 1), NULL);
    CHECK_STR(registry_suggest("banana", 6), NULL);
    /* Inner words are never suggested: "memry" is closest to "memory". */
    CHECK_STR(registry_suggest("memry", 5), NULL);
}

void test_registry(void)
{
    token_list_init(&tokens);
    lead_words();
    dual_words();
    inner_words();
    matching_details();
    phrase_text();
    suggestions();
    token_list_free(&tokens);
}
