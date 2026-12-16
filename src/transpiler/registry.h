/* The keyword registry: every opcode word and phrase, with its category
 * (specification.md 4). Phrases are matched word by word in a trie. */
#ifndef FESTINA_REGISTRY_H
#define FESTINA_REGISTRY_H

#include <stdbool.h>
#include <stddef.h>

#include "lexer.h"

typedef enum { OPCAT_LEAD, OPCAT_INNER, OPCAT_DUAL } OpcodeCategory;

typedef enum {
    KW_NONE = 0,

    /* Lead: only as a line's first word. */
    KW_WHILE,
    KW_FOR_EACH,
    KW_ELSE,
    KW_END,
    KW_END_QUOTE,
    KW_COMMENT,
    KW_WITHOUT_BLOCKING,
    KW_ATTEMPT,
    KW_ON,

    /* Dual: as a first word, or after then, do, else, attempt or without blocking. */
    KW_ASSIGN,
    KW_SET,
    KW_PRINT,
    KW_WRITE,
    KW_APPEND,
    KW_ADD,
    KW_SUBTRACT,
    KW_MULTIPLY,
    KW_DIVIDE,
    KW_OPEN,
    KW_CONNECT,
    KW_DISCONNECT,
    KW_QUERY,
    KW_UNSAFE_QUERY,
    KW_REQUEST,
    KW_EXTRACT,
    KW_REMOVE,
    KW_RESPOND,
    KW_USE_ROUTE,
    KW_LOCK,
    KW_UNLOCK,
    KW_WAIT_FOR,
    KW_STOP_LOOP,
    KW_FREE,
    KW_CLEAR,
    KW_IF,

    /* Inner: only after another opcode. */
    KW_MEMORY,
    KW_GET,
    KW_START,
    KW_BLOCK_QUOTE,
    KW_INPUT,
    KW_PORT,
    KW_THE,
    KW_THIS,
    KW_INDEX,
    KW_COUNT_OF,
    KW_POSITION_OF,
    KW_CHANGED_ROWS,
    KW_HAS,
    KW_IS_EMPTY,
    KW_EQUALS,
    KW_DOES_NOT_EQUAL,
    KW_GREATER_THAN,
    KW_LESS_THAN,
    KW_GREATER_EQUAL,
    KW_LESS_EQUAL,
    KW_AND,

    KW_COUNT
} Keyword;

/* One word of a phrase. `keyword` is KW_NONE when the words so far only
 * begin a longer phrase, as "for" begins "for each". */
typedef struct KeywordNode {
    const char *word;
    Keyword keyword;
    OpcodeCategory category;
    const struct KeywordNode *first_child;
    const struct KeywordNode *next_sibling;
} KeywordNode;

typedef struct {
    Keyword keyword;
    OpcodeCategory category;
    size_t word_count; /* how many tokens the phrase used */
} KeywordMatch;

/* Finds the longest phrase of TOKEN_WORDs that starts at tokens[at]. */
bool registry_match(const char *line, const Token *tokens, size_t count, size_t at,
                    KeywordMatch *out);

/* The phrase as written in source, such as "without blocking". */
const char *keyword_text(Keyword keyword);

/* The lead or dual word nearest to `word`, for a did-you-mean hint, or NULL
 * when none is within two letter changes and fewer changes than `word` has
 * letters (specification.md 5.7). */
const char *registry_suggest(const char *word, size_t length);

#endif
