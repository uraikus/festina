/* Splits one source line into tokens (specification.md 3.4, 3.5).
 *
 * The lexer only finds token boundaries. Which tokens form a literal value
 * is decided later by each verb's pattern, which reads the raw text between
 * token offsets, so unquoted text keeps its exact spacing. */
#ifndef FESTINA_LEXER_H
#define FESTINA_LEXER_H

#include <stdbool.h>
#include <stddef.h>

typedef enum {
    TOKEN_WORD,   /* any other run of characters up to a space or tab */
    TOKEN_NAME,   /* $, a letter or underscore, then letters, digits, underscores */
    TOKEN_NUMBER, /* digits, an optional leading minus, at most one decimal point */
    TOKEN_QUOTED  /* single-quoted text, quotes included; '' inside is one apostrophe */
} TokenKind;

typedef struct {
    TokenKind kind;
    size_t start;  /* byte offset into the line */
    size_t length; /* in bytes, quotes included for TOKEN_QUOTED */
} Token;

typedef struct {
    Token *items;
    size_t count;
    size_t capacity;
} TokenList;

typedef enum {
    LEX_OK,
    LEX_UNCLOSED_QUOTE, /* tokens before the open quote are kept */
    LEX_OUT_OF_MEMORY
} LexResult;

void token_list_init(TokenList *list);
void token_list_free(TokenList *list);

/* Tokenizes `length` bytes of `line`, replacing whatever `out` held. */
LexResult lex_line(const char *line, size_t length, TokenList *out);

/* True when `token` is a TOKEN_WORD that equals `word`, ignoring ASCII case. */
bool token_is(const char *line, const Token *token, const char *word);

#endif
