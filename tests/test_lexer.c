/* Tokenizing one line (specification.md 3.4, 3.5). */
#include <string.h>

#include "check.h"
#include "lexer.h"

static TokenList tokens;
static LexResult result;
static const char *line;

static void lex(const char *text)
{
    line = text;
    result = lex_line(text, strlen(text), &tokens);
}

static int is_token(size_t index, TokenKind kind, const char *text)
{
    if (index >= tokens.count) {
        return 0;
    }
    const Token *token = &tokens.items[index];
    return token->kind == kind && token->length == strlen(text) &&
           memcmp(line + token->start, text, token->length) == 0;
}

static void words_names_numbers(void)
{
    lex("set $counter to 32");
    CHECK(result == LEX_OK);
    CHECK(tokens.count == 4);
    CHECK(is_token(0, TOKEN_WORD, "set"));
    CHECK(is_token(1, TOKEN_NAME, "$counter"));
    CHECK(is_token(2, TOKEN_WORD, "to"));
    CHECK(is_token(3, TOKEN_NUMBER, "32"));

    lex("\tprint   memory 1  ");
    CHECK(result == LEX_OK);
    CHECK(tokens.count == 3);
    CHECK(is_token(0, TOKEN_WORD, "print"));
    CHECK(is_token(1, TOKEN_WORD, "memory"));
    CHECK(is_token(2, TOKEN_NUMBER, "1"));
    CHECK(tokens.count > 0 && tokens.items[0].start == 1);

    lex("");
    CHECK(result == LEX_OK);
    CHECK(tokens.count == 0);

    lex("   \t ");
    CHECK(result == LEX_OK);
    CHECK(tokens.count == 0);
}

static void numbers(void)
{
    lex("-4 3.5 3.5.1 - 1e5 007");
    CHECK(result == LEX_OK);
    CHECK(tokens.count == 6);
    CHECK(is_token(0, TOKEN_NUMBER, "-4"));
    CHECK(is_token(1, TOKEN_NUMBER, "3.5"));
    CHECK(is_token(2, TOKEN_WORD, "3.5.1"));
    CHECK(is_token(3, TOKEN_WORD, "-"));
    CHECK(is_token(4, TOKEN_WORD, "1e5"));
    CHECK(is_token(5, TOKEN_NUMBER, "007"));

    lex("3. .5");
    CHECK(is_token(0, TOKEN_WORD, "3."));
    CHECK(is_token(1, TOKEN_WORD, ".5"));
}

static void names(void)
{
    lex("$name's $user_2 $ $$5");
    CHECK(result == LEX_OK);
    CHECK(tokens.count == 5);
    CHECK(is_token(0, TOKEN_NAME, "$name"));
    CHECK(is_token(1, TOKEN_WORD, "'s"));
    CHECK(is_token(2, TOKEN_NAME, "$user_2"));
    CHECK(is_token(3, TOKEN_WORD, "$"));
    CHECK(is_token(4, TOKEN_WORD, "$$5"));

    /* A name starts with a letter or an underscore (3.1). */
    lex("$5 $_x $9lives");
    CHECK(tokens.count == 3);
    CHECK(is_token(0, TOKEN_WORD, "$5"));
    CHECK(is_token(1, TOKEN_NAME, "$_x"));
    CHECK(is_token(2, TOKEN_WORD, "$9lives"));
}

static void quotes(void)
{
    lex("set $label to '32'");
    CHECK(result == LEX_OK);
    CHECK(is_token(3, TOKEN_QUOTED, "'32'"));

    lex("'It''s fine' and 'a b'");
    CHECK(result == LEX_OK);
    CHECK(tokens.count == 3);
    CHECK(is_token(0, TOKEN_QUOTED, "'It''s fine'"));
    CHECK(is_token(1, TOKEN_WORD, "and"));
    CHECK(is_token(2, TOKEN_QUOTED, "'a b'"));

    lex("''");
    CHECK(result == LEX_OK);
    CHECK(tokens.count == 1);
    CHECK(is_token(0, TOKEN_QUOTED, "''"));

    lex("'abc'def");
    CHECK(tokens.count == 2);
    CHECK(is_token(0, TOKEN_QUOTED, "'abc'"));
    CHECK(is_token(1, TOKEN_WORD, "def"));
}

static void apostrophes_inside_words(void)
{
    /* A quote opens only at the start of a word (3.4). */
    lex("set $note to It's fine");
    CHECK(result == LEX_OK);
    CHECK(tokens.count == 5);
    CHECK(is_token(3, TOKEN_WORD, "It's"));
    CHECK(is_token(4, TOKEN_WORD, "fine"));
}

static void unclosed_quotes(void)
{
    lex("if $name equals 'Bob then print x");
    CHECK(result == LEX_UNCLOSED_QUOTE);
    CHECK(tokens.count == 3);

    lex("'''");
    CHECK(result == LEX_UNCLOSED_QUOTE);
}

static void comparing_words(void)
{
    lex("THEN 'then' Then $then");
    CHECK(tokens.count == 4);
    if (tokens.count < 4) {
        return;
    }
    CHECK(token_is(line, &tokens.items[0], "then"));
    CHECK(!token_is(line, &tokens.items[1], "then"));
    CHECK(token_is(line, &tokens.items[2], "then"));
    CHECK(!token_is(line, &tokens.items[3], "then"));
    CHECK(!token_is(line, &tokens.items[0], "the"));
}

void test_lexer(void)
{
    token_list_init(&tokens);
    words_names_numbers();
    numbers();
    names();
    quotes();
    apostrophes_inside_words();
    unclosed_quotes();
    comparing_words();
    token_list_free(&tokens);
}
