#include "registry.h"

#include <string.h>

#define MAX_PHRASE_WORDS 5

typedef struct {
    const char *words[MAX_PHRASE_WORDS + 1]; /* NULL-terminated */
    const char *text;
    Keyword keyword;
    OpcodeCategory category;
} Phrase;

/* Every opcode word and phrase (specification.md 4). Lead and dual words
 * come first, in the order did-you-mean hints prefer them. */
static const Phrase phrases[] = {
    {{"while"}, "while", KW_WHILE, OPCAT_LEAD},
    {{"for", "each"}, "for each", KW_FOR_EACH, OPCAT_LEAD},
    {{"else"}, "else", KW_ELSE, OPCAT_LEAD},
    {{"end"}, "end", KW_END, OPCAT_LEAD},
    {{"end", "quote"}, "end quote", KW_END_QUOTE, OPCAT_LEAD},
    {{"comment"}, "comment", KW_COMMENT, OPCAT_LEAD},
    {{"without", "blocking"}, "without blocking", KW_WITHOUT_BLOCKING, OPCAT_LEAD},
    {{"attempt"}, "attempt", KW_ATTEMPT, OPCAT_LEAD},
    {{"on"}, "on", KW_ON, OPCAT_LEAD},

    {{"assign"}, "assign", KW_ASSIGN, OPCAT_DUAL},
    {{"set"}, "set", KW_SET, OPCAT_DUAL},
    {{"print"}, "print", KW_PRINT, OPCAT_DUAL},
    {{"write"}, "write", KW_WRITE, OPCAT_DUAL},
    {{"append"}, "append", KW_APPEND, OPCAT_DUAL},
    {{"add"}, "add", KW_ADD, OPCAT_DUAL},
    {{"subtract"}, "subtract", KW_SUBTRACT, OPCAT_DUAL},
    {{"multiply"}, "multiply", KW_MULTIPLY, OPCAT_DUAL},
    {{"divide"}, "divide", KW_DIVIDE, OPCAT_DUAL},
    {{"open"}, "open", KW_OPEN, OPCAT_DUAL},
    {{"connect"}, "connect", KW_CONNECT, OPCAT_DUAL},
    {{"disconnect"}, "disconnect", KW_DISCONNECT, OPCAT_DUAL},
    {{"query"}, "query", KW_QUERY, OPCAT_DUAL},
    {{"unsafe", "query"}, "unsafe query", KW_UNSAFE_QUERY, OPCAT_DUAL},
    {{"request"}, "request", KW_REQUEST, OPCAT_DUAL},
    {{"extract"}, "extract", KW_EXTRACT, OPCAT_DUAL},
    {{"remove"}, "remove", KW_REMOVE, OPCAT_DUAL},
    {{"respond"}, "respond", KW_RESPOND, OPCAT_DUAL},
    {{"use", "route"}, "use route", KW_USE_ROUTE, OPCAT_DUAL},
    {{"lock"}, "lock", KW_LOCK, OPCAT_DUAL},
    {{"unlock"}, "unlock", KW_UNLOCK, OPCAT_DUAL},
    {{"wait", "for"}, "wait for", KW_WAIT_FOR, OPCAT_DUAL},
    {{"stop", "loop"}, "stop loop", KW_STOP_LOOP, OPCAT_DUAL},
    {{"free"}, "free", KW_FREE, OPCAT_DUAL},
    {{"clear"}, "clear", KW_CLEAR, OPCAT_DUAL},
    {{"if"}, "if", KW_IF, OPCAT_DUAL},

    {{"memory"}, "memory", KW_MEMORY, OPCAT_INNER},
    {{"get"}, "get", KW_GET, OPCAT_INNER},
    {{"start"}, "start", KW_START, OPCAT_INNER},
    {{"block", "quote"}, "block quote", KW_BLOCK_QUOTE, OPCAT_INNER},
    {{"input"}, "input", KW_INPUT, OPCAT_INNER},
    {{"port"}, "port", KW_PORT, OPCAT_INNER},
    {{"the"}, "the", KW_THE, OPCAT_INNER},
    {{"this"}, "this", KW_THIS, OPCAT_INNER},
    {{"index"}, "index", KW_INDEX, OPCAT_INNER},
    {{"count", "of"}, "count of", KW_COUNT_OF, OPCAT_INNER},
    {{"position", "of"}, "position of", KW_POSITION_OF, OPCAT_INNER},
    {{"changed", "rows"}, "changed rows", KW_CHANGED_ROWS, OPCAT_INNER},
    {{"has"}, "has", KW_HAS, OPCAT_INNER},
    {{"is", "empty"}, "is empty", KW_IS_EMPTY, OPCAT_INNER},
    {{"equals"}, "equals", KW_EQUALS, OPCAT_INNER},
    {{"does", "not", "equal"}, "does not equal", KW_DOES_NOT_EQUAL, OPCAT_INNER},
    {{"greater", "than"}, "greater than", KW_GREATER_THAN, OPCAT_INNER},
    {{"less", "than"}, "less than", KW_LESS_THAN, OPCAT_INNER},
    {{"greater", "than", "or", "equal", "to"}, "greater than or equal to", KW_GREATER_EQUAL,
     OPCAT_INNER},
    {{"less", "than", "or", "equal", "to"}, "less than or equal to", KW_LESS_EQUAL, OPCAT_INNER},
    {{"and"}, "and", KW_AND, OPCAT_INNER},
};

#define PHRASE_COUNT (sizeof phrases / sizeof phrases[0])

/* The trie holds one node per distinct word position, so it never needs
 * more nodes than the phrases have words. */
static KeywordNode nodes[PHRASE_COUNT * MAX_PHRASE_WORDS];
static const KeywordNode *root;
static bool built;

static KeywordNode *child_named(const KeywordNode *first, const char *word)
{
    for (const KeywordNode *node = first; node != NULL; node = node->next_sibling) {
        if (strcmp(node->word, word) == 0) {
            return (KeywordNode *)node;
        }
    }
    return NULL;
}

/* Builds the trie on first use. The transpiler is single-threaded. */
static void build(void)
{
    size_t used = 0;
    for (size_t p = 0; p < PHRASE_COUNT; p++) {
        const KeywordNode **level = &root;
        KeywordNode *node = NULL;
        for (size_t w = 0; phrases[p].words[w] != NULL; w++) {
            node = child_named(*level, phrases[p].words[w]);
            if (node == NULL) {
                node = &nodes[used++];
                *node = (KeywordNode){phrases[p].words[w], KW_NONE, OPCAT_INNER, NULL, *level};
                *level = node;
            }
            level = &node->first_child;
        }
        if (node == NULL) {
            continue; /* a phrase with no words; the table has none */
        }
        node->keyword = phrases[p].keyword;
        node->category = phrases[p].category;
    }
    built = true;
}

bool registry_match(const char *line, const Token *tokens, size_t count, size_t at,
                    KeywordMatch *out)
{
    if (!built) {
        build();
    }
    bool found = false;
    const KeywordNode *level = root;
    for (size_t i = at; i < count && level != NULL; i++) {
        const KeywordNode *node = level;
        while (node != NULL && !token_is(line, &tokens[i], node->word)) {
            node = node->next_sibling;
        }
        if (node == NULL) {
            break;
        }
        if (node->keyword != KW_NONE) {
            *out = (KeywordMatch){node->keyword, node->category, i - at + 1};
            found = true;
        }
        level = node->first_child;
    }
    return found;
}

const char *keyword_text(Keyword keyword)
{
    for (size_t p = 0; p < PHRASE_COUNT; p++) {
        if (phrases[p].keyword == keyword) {
            return phrases[p].text;
        }
    }
    return "";
}

static char lower(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

#define MAX_SUGGEST_LENGTH 32

/* Letter changes (insertions, deletions, substitutions) between two words,
 * ignoring case. */
static size_t edit_distance(const char *a, size_t a_length, const char *b)
{
    size_t b_length = strlen(b);
    size_t row[MAX_SUGGEST_LENGTH + 1];
    for (size_t j = 0; j <= b_length; j++) {
        row[j] = j;
    }
    for (size_t i = 1; i <= a_length; i++) {
        size_t diagonal = row[0];
        row[0] = i;
        for (size_t j = 1; j <= b_length; j++) {
            size_t above = row[j];
            size_t cost = lower(a[i - 1]) == b[j - 1] ? 0 : 1;
            size_t best = diagonal + cost;
            if (above + 1 < best) {
                best = above + 1;
            }
            if (row[j - 1] + 1 < best) {
                best = row[j - 1] + 1;
            }
            row[j] = best;
            diagonal = above;
        }
    }
    return row[b_length];
}

const char *registry_suggest(const char *word, size_t length)
{
    if (length == 0 || length > MAX_SUGGEST_LENGTH) {
        return NULL;
    }
    const char *best = NULL;
    size_t best_distance = 3; /* within two letter changes */
    for (size_t p = 0; p < PHRASE_COUNT; p++) {
        if (phrases[p].category == OPCAT_INNER) {
            continue;
        }
        const char *candidate = phrases[p].words[0];
        size_t distance = edit_distance(word, length, candidate);
        if (distance < best_distance && distance < length) {
            best = candidate;
            best_distance = distance;
        }
    }
    return best;
}
