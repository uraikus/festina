#include "reverse.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lexer.h"
#include "lines.h"

typedef struct {
    char *data;
    size_t length, capacity;
    bool failed;
} Output;

/* An IF, WHILE or NONBLOCKING that is still open. */
typedef struct {
    size_t end;   /* the index of its END */
    bool block;   /* its current part was opened with `start` */
    bool loop;    /* a WHILE or FOR_EACH */
    bool context; /* a block that runs on its own, which no `stop loop` leaves */
    size_t opened; /* the instruction that opened it */
    size_t label; /* NONBLOCKING and ATTEMPT: the number in its label; 0 for no label */
    bool attempt; /* an ATTEMPT, whose label reads `attempt_1` */
} Frame;

typedef struct {
    const char *file;
    const FnbProgram *program;
    Diagnostics *out;
    Output output;
    size_t index;    /* the instruction being written */
    size_t depth;    /* how many `start` blocks are open */
    bool mid_line;   /* `then`, `do` or `else` has started the line */
    bool unwritable; /* an instruction held text .festl can't spell */
    /* For each IF, WHILE and NONBLOCKING, where its ELSE and END are;
     * SIZE_MAX for none. */
    size_t *else_at, *end_at;
    /* For each NONBLOCKING that some WAIT names, the number its label
     * carries; 0 for the rest. FNB keeps no labels, so one is made up:
     * `block_1` for the first non-blocking block, and so on. */
    size_t *label_at;
    /* The same for each ATTEMPT that a line names and that is not the last
     * to have ended above that line in its context: `attempt_1` for the
     * first attempt, and so on. Other lines read it without a label. */
    size_t *attempt_label;
    Frame *frames;
    size_t frame_count;
    TokenList scratch;
} Reverser;

/* ---- Output ---- */

static void put(Output *output, const char *text, size_t length)
{
    if (output->failed) {
        return;
    }
    if (output->length + length + 1 > output->capacity) {
        size_t capacity = output->capacity ? output->capacity : 1024;
        while (capacity < output->length + length + 1) {
            capacity *= 2;
        }
        char *data = malloc(capacity);
        if (data == NULL) {
            output->failed = true;
            return;
        }
        if (output->length > 0) {
            memcpy(data, output->data, output->length);
        }
        free(output->data);
        output->data = data;
        output->capacity = capacity;
    }
    if (length > 0) {
        memcpy(output->data + output->length, text, length);
    }
    output->length += length;
}

static void put_text(Output *output, const char *text)
{
    put(output, text, strlen(text));
}

static void put_indent(Reverser *r)
{
    for (size_t i = 0; i < r->depth; i++) {
        put_text(&r->output, "    ");
    }
}

/* Starts a statement: on a new line unless `then`, `do` or `else` waits. */
static void begin(Reverser *r)
{
    if (!r->mid_line) {
        put_indent(r);
    }
    r->mid_line = false;
}

static void put_slot(Reverser *r, uint64_t slot)
{
    char text[32];
    snprintf(text, sizeof text, "memory %lu", (unsigned long)slot);
    put_text(&r->output, text);
}

static const char *type_words(unsigned type)
{
    switch (type) {
    case FNB_INTEGER:
        return "an integer";
    case FNB_DECIMAL:
        return "a decimal";
    case FNB_BOOLEAN:
        return "a boolean";
    case FNB_FILE:
        return "a file";
    case FNB_THING:
        return "a thing";
    case FNB_GROUP:
        return "a group";
    default:
        return "text";
    }
}

/* What a group holds, as `a group of` names it. */
static const char *item_words(unsigned type, bool many)
{
    switch (type) {
    case FNB_INTEGER:
        return many ? "integers" : "integer";
    case FNB_DECIMAL:
        return many ? "decimals" : "decimal";
    case FNB_BOOLEAN:
        return many ? "booleans" : "boolean";
    case FNB_THING:
        return many ? "things" : "thing";
    default:
        return "text";
    }
}

/* A read: get memory N as <type>. */
static void put_read(Reverser *r, uint64_t slot, unsigned type)
{
    put_text(&r->output, "get ");
    put_slot(r, slot);
    put_text(&r->output, " as ");
    put_text(&r->output, type_words(type));
}

/* ---- Numbers ---- */

void reverse_format_decimal(double value, char *buffer)
{
    if (value == 0) {
        strcpy(buffer, signbit(value) ? "-0.0" : "0.0");
        return;
    }
    /* The fewest digits that read back as the same number, as d.ddde±xx. */
    char scientific[40];
    for (int digits = 0; digits <= 16; digits++) {
        snprintf(scientific, sizeof scientific, "%.*e", digits, value);
        if (strtod(scientific, NULL) == value) {
            break;
        }
    }
    char digits[24];
    size_t count = 0;
    const char *at = scientific;
    bool negative = *at == '-';
    if (negative) {
        at++;
    }
    for (; *at != 'e' && *at != '\0'; at++) {
        if (*at != '.' && count < sizeof digits - 1) {
            digits[count++] = *at;
        }
    }
    long exponent = *at == 'e' ? strtol(at + 1, NULL, 10) : 0;
    while (count > 1 && digits[count - 1] == '0') {
        count--; /* zeros after the last digit say nothing */
    }

    /* The number is digits[0].digits[1..] times ten to the exponent. */
    char *write = buffer;
    if (negative) {
        *write++ = '-';
    }
    if (exponent < 0) {
        *write++ = '0';
        *write++ = '.';
        for (long i = -1; i > exponent; i--) {
            *write++ = '0';
        }
        memcpy(write, digits, count);
        write += count;
    } else {
        size_t whole = (size_t)exponent + 1; /* digits before the point */
        for (size_t i = 0; i < whole; i++) {
            *write++ = i < count ? digits[i] : '0';
        }
        *write++ = '.';
        if (count > whole) {
            memcpy(write, digits + whole, count - whole);
            write += count - whole;
        } else {
            *write++ = '0';
        }
    }
    *write = '\0';
}

static void put_integer(Reverser *r, uint64_t bits)
{
    char text[32];
    snprintf(text, sizeof text, "%lld", (long long)(int64_t)bits);
    put_text(&r->output, text);
}

static void put_decimal(Reverser *r, uint64_t bits)
{
    double value;
    char text[REVERSE_DECIMAL_SIZE];
    memcpy(&value, &bits, sizeof value);
    reverse_format_decimal(value, text);
    put_text(&r->output, text);
}

/* ---- Text ---- */

static bool word_is(const char *text, size_t length, const char *word)
{
    size_t size = strlen(word);
    if (length < size || (length > size && text[size] != ' ')) {
        return false;
    }
    for (size_t i = 0; i < size; i++) {
        char c = text[i];
        if (((c >= 'A' && c <= 'Z') ? c - 'A' + 'a' : c) != word[i]) {
            return false;
        }
    }
    return true;
}

/* Whether text reads back the same without quotes (specification.md 8). */
static bool plain(const char *text, size_t length)
{
    if (length == 0 || text[0] == ' ' || text[length - 1] == ' ') {
        return false;
    }
    for (size_t i = 0; i < length; i++) {
        unsigned char c = (unsigned char)text[i];
        if (c < 0x20 || c == 0x7F || c == '$') {
            return false; /* a tab, another control character, or a name's mark */
        }
        if (c == '\'' && (i == 0 || text[i - 1] == ' ')) {
            return false; /* it would open a quote */
        }
    }
    static const char *const taken[] = {"get", "memory", "block", "input", "file", "the", "status"};
    for (size_t i = 0; i < sizeof taken / sizeof taken[0]; i++) {
        if (word_is(text, length, taken[i])) {
            return false;
        }
    }
    return true;
}

static bool has_line_break(const char *text, size_t length)
{
    return length > 0 && memchr(text, '\n', length) != NULL;
}

/* Text on one line: as it stands when that is safe and `may_be_plain`
 * allows, and in single quotes otherwise. */
static void put_literal(Reverser *r, uint64_t packed, bool may_be_plain)
{
    size_t length;
    const char *text = fnb_constant_text(r->program, packed, &length);
    if (has_line_break(text, length)) {
        r->unwritable = true;
        return;
    }
    if (may_be_plain && plain(text, length)) {
        put(&r->output, text, length);
        return;
    }
    put_text(&r->output, "'");
    for (size_t i = 0; i < length; i++) {
        put(&r->output, text + i, 1);
        if (text[i] == '\'') {
            put_text(&r->output, "'");
        }
    }
    put_text(&r->output, "'");
}

/* One piece of a block quote's text: braces doubled, and each line break
 * followed by the block's indentation. */
static void put_quoted_text(Reverser *r, const char *text, size_t length)
{
    for (size_t i = 0; i < length; i++) {
        put(&r->output, text + i, 1);
        if (text[i] == '{' || text[i] == '}') {
            put(&r->output, text + i, 1);
        } else if (text[i] == '\n') {
            put_indent(r);
        }
    }
}

/* Writes ` block quote`, the lines of the parts in operands[first..], and
 * `end quote`. `single` is a lone text constant in place of parts. */
static void put_block_quote(Reverser *r, const FnbInstruction *instruction, size_t first,
                            const uint64_t *single)
{
    put_text(&r->output, "block quote\n");
    size_t start = r->output.length;
    put_indent(r);
    if (single != NULL) {
        size_t length;
        const char *text = fnb_constant_text(r->program, *single, &length);
        put_quoted_text(r, text, length);
    }
    for (size_t i = first; single == NULL && i + 1 < instruction->operand_count; i += 2) {
        uint64_t kind = fnb_operand(instruction, i);
        uint64_t value = fnb_operand(instruction, i + 1);
        if (kind == FNB_PART_CONSTANT) {
            size_t length;
            const char *text = fnb_constant_text(r->program, value, &length);
            put_quoted_text(r, text, length);
        } else {
            put_text(&r->output, "{");
            put_read(r, value, (unsigned)kind);
            put_text(&r->output, "}");
        }
    }
    /* No line may lose a carriage return at its end, or close the quote. */
    size_t line = start;
    for (size_t i = start; i <= r->output.length && !r->output.failed; i++) {
        if (i < r->output.length && r->output.data[i] != '\n') {
            continue;
        }
        if ((i > line && r->output.data[i - 1] == '\r') ||
            line_is_end_quote(r->output.data + line, i - line, &r->scratch)) {
            r->unwritable = true;
        }
        line = i + 1;
    }
    put_text(&r->output, "\n");
    put_indent(r);
    put_text(&r->output, "end quote");
}

/* `get <name> from env`, or `env has <name>` after its own words. A name
 * that isn't one plain word can't be written. */
static void put_env_name(Reverser *r, uint64_t packed)
{
    size_t length;
    const char *name = fnb_constant_text(r->program, packed, &length);
    bool word = length > 0 && name[0] != '\'' && name[0] != '$';
    for (size_t i = 0; word && i < length; i++) {
        unsigned char c = (unsigned char)name[i];
        word = c > 0x20 && c != 0x7F;
    }
    if (!word) {
        r->unwritable = true;
        return;
    }
    put(&r->output, name, length);
}

static void put_env_read(Reverser *r, uint64_t packed)
{
    put_text(&r->output, "get ");
    put_env_name(r, packed);
    put_text(&r->output, " from env");
}

/* A value read from outside the program: an environment variable, or a
 * property of the request (3.16). */
/* A property operand: `<name> of memory N`. */
static void put_property(Reverser *r, uint64_t operand)
{
    size_t length;
    const char *name = fnb_property_name(r->program, operand, &length);
    /* The loader has checked the names are plain words. A path is kept
     * outermost first, and written innermost first: `city of address of`. */
    size_t end = length;
    while (end > 0) {
        size_t start = end;
        while (start > 0 && name[start - 1] != '.') {
            start--;
        }
        put(&r->output, name + start, end - start);
        put_text(&r->output, " of ");
        end = start > 0 ? start - 1 : 0;
    }
    put_slot(r, operand >> 32);
}

/* One bound of a random value: a read of its slot, or its number. */
static void put_random_bound(Reverser *r, uint64_t operand, bool second, bool decimal)
{
    uint64_t field = (second ? operand : operand >> FNB_RANDOM_FIRST_SHIFT) &
                     FNB_RANDOM_BOUND_MASK;
    bool widen = (operand & (second ? FNB_RANDOM_SECOND_WIDEN : FNB_RANDOM_FIRST_WIDEN)) != 0;
    if (operand & (second ? FNB_RANDOM_SECOND_SLOT : FNB_RANDOM_FIRST_SLOT)) {
        put_read(r, field, decimal && !widen ? (unsigned)FNB_DECIMAL : (unsigned)FNB_INTEGER);
    } else if (decimal) {
        put_decimal(r, fnb_constant_number(r->program, field));
    } else {
        put_integer(r, fnb_constant_number(r->program, field));
    }
}

/* Whether a random value's operand makes a number. */
static bool random_number(uint64_t operand)
{
    unsigned kind = (unsigned)(operand >> FNB_RANDOM_KIND_SHIFT);
    return kind == FNB_RANDOM_INTEGER || kind == FNB_RANDOM_DECIMAL;
}

/* A value read from a source; `type` is what a property is read as. */
static void put_source_read(Reverser *r, unsigned source, uint64_t packed, unsigned type)
{
    if (source == FNB_SOURCE_RANDOM) {
        unsigned kind = (unsigned)(packed >> FNB_RANDOM_KIND_SHIFT);
        if (kind == FNB_RANDOM_TEXT) {
            put_text(&r->output, "get random text of ");
            put_random_bound(r, packed, false, false);
            put_text(&r->output, " characters");
        } else if (random_number(packed)) {
            bool decimal = kind == FNB_RANDOM_DECIMAL;
            put_text(&r->output, decimal ? "get random decimal between "
                                         : "get random number between ");
            put_random_bound(r, packed, false, decimal);
            put_text(&r->output, " and ");
            put_random_bound(r, packed, true, decimal);
        } else {
            put_text(&r->output, kind == FNB_RANDOM_UUID7 ? "get random uuid7"
                                                          : "get random uuid");
        }
        return;
    }
    if (source == FNB_SOURCE_PROPERTY) {
        put_text(&r->output, "get ");
        put_property(r, packed);
        put_text(&r->output, " as ");
        put_text(&r->output, type_words(type));
        return;
    }
    static const char *const words[] = {
        [FNB_SOURCE_METHOD] = "the method",     [FNB_SOURCE_PATH] = "the path",
        [FNB_SOURCE_QUERY] = "the query",       [FNB_SOURCE_PROTOCOL] = "the protocol",
        [FNB_SOURCE_BODY] = "the body",         [FNB_SOURCE_ADDRESS] = "the address",
        [FNB_SOURCE_PORT] = "the port",         [FNB_SOURCE_ERROR_MESSAGE] = "the message",
        [FNB_SOURCE_ERROR_LINE] = "the line",
    };
    if (source == FNB_SOURCE_ENV) {
        put_env_read(r, packed);
    } else if (source == FNB_SOURCE_PARAMETER || source == FNB_SOURCE_HEADER) {
        size_t length;
        const char *name = fnb_constant_text(r->program, packed, &length);
        put_text(&r->output, "the ");
        put(&r->output, name, length); /* the loader has checked it is one plain word */
        put_text(&r->output, source == FNB_SOURCE_HEADER ? " header" : " parameter");
    } else if (source <= FNB_SOURCE_LAST && words[source] != NULL) {
        put_text(&r->output, words[source]);
    }
}

/* The source the instruction's flags name; 0 for none. */
static unsigned source_of(const FnbInstruction *instruction)
{
    return (unsigned)(instruction->flags & FNB_VALUE_SOURCE_MASK) >> FNB_VALUE_SOURCE_SHIFT;
}

/* The one operand of OPEN_PORT, SET_STATUS and RESPOND_STATUS. */
static void put_number(Reverser *r, const FnbInstruction *instruction);

/* A text constant as a whole value after `set … to` or `print`. */
static void put_text_value(Reverser *r, const FnbInstruction *instruction, uint64_t packed)
{
    size_t length;
    const char *text = fnb_constant_text(r->program, packed, &length);
    if (has_line_break(text, length)) {
        put_block_quote(r, instruction, 0, &packed);
    } else {
        put_literal(r, packed, true);
    }
}

/* A constant of `type`, where a text constant may not be a block quote. */
static void put_constant(Reverser *r, uint64_t value, unsigned type, bool may_be_plain)
{
    switch (type) {
    case FNB_INTEGER:
        put_integer(r, value);
        break;
    case FNB_DECIMAL:
        put_decimal(r, value);
        break;
    case FNB_BOOLEAN:
        put_text(&r->output, value ? "true" : "false");
        break;
    default:
        put_literal(r, value, may_be_plain);
        break;
    }
}

/* The one text operand of CONNECT_SQLITE: a constant, a text slot, or a
 * source. */
static void put_text_operand(Reverser *r, const FnbInstruction *instruction)
{
    uint64_t operand = fnb_operand(instruction, 0);
    if (source_of(instruction) != 0) {
        put_source_read(r, source_of(instruction), operand, FNB_TEXT);
    } else if (instruction->flags & FNB_VALUE_CONSTANT) {
        put_literal(r, operand, true);
    } else {
        put_read(r, operand, FNB_TEXT);
    }
}

/* A path of OPEN_PORT_SECURE. One with a space in it goes in quotes, so
 * that no word of it is read as the line's own. */
static void put_path(Reverser *r, uint64_t kind, uint64_t value)
{
    if (kind == FNB_PATH_SLOT) {
        put_read(r, value, FNB_TEXT);
    } else if (kind == FNB_PATH_ENV) {
        put_env_read(r, value);
    } else {
        size_t length;
        const char *text = fnb_constant_text(r->program, value, &length);
        put_literal(r, value, memchr(text, ' ', length) == NULL);
    }
}

/* A request to another server (3.21): its method, its address, and after
 * `with` its body, headers and timeout. */
static void put_request(Reverser *r, const FnbInstruction *instruction)
{
    size_t at = instruction->opcode == OP_REQUEST_INTO ? 1 : 0;
    uint64_t body = fnb_operand(instruction, at + FNB_REQUEST_BODY);
    uint64_t headers = fnb_operand(instruction, at + FNB_REQUEST_HEADERS);
    uint64_t timeout = fnb_operand(instruction, at + FNB_REQUEST_TIMEOUT);
    uint64_t address = fnb_operand(instruction, at + FNB_REQUEST_ADDRESS);
    uint64_t first = fnb_operand(instruction, at + FNB_REQUEST_ADDRESS + 1);
    const char *joiner = " with ";
    if (at == 1) {
        put_text(&r->output, "set ");
        put_slot(r, fnb_operand(instruction, 0));
        put_text(&r->output, " from ");
    }
    put_text(&r->output, "request ");
    put_text(&r->output,
             fnb_method_word((unsigned)fnb_operand(instruction, at + FNB_REQUEST_METHOD)));
    put_text(&r->output, " ");
    if (address == FNB_ADDRESS_SLOT) {
        put_read(r, first, FNB_TEXT);
    } else if (address == FNB_ADDRESS_ENV) {
        put_env_read(r, first);
    } else {
        for (size_t i = at + FNB_REQUEST_ADDRESS + 1; i + 1 < instruction->operand_count;
             i += 2) {
            uint64_t kind = fnb_operand(instruction, i);
            uint64_t value = fnb_operand(instruction, i + 1);
            if (kind == FNB_PART_CONSTANT) {
                size_t length;
                const char *text = fnb_constant_text(r->program, value, &length);
                for (size_t c = 0; c < length; c++) {
                    put(&r->output, text + c, 1);
                    if (text[c] == '{' || text[c] == '}') {
                        put(&r->output, text + c, 1);
                    }
                }
            } else {
                put_text(&r->output, "{");
                put_read(r, value, (unsigned)kind);
                put_text(&r->output, "}");
            }
        }
    }
    if (body != 0) {
        put_text(&r->output, joiner);
        put_read(r, fnb_operand(instruction, at + FNB_REQUEST_BODY + 1), (unsigned)body);
        joiner = " and ";
    }
    if (headers != 0) {
        put_text(&r->output, joiner);
        put_text(&r->output, "headers ");
        put_read(r, fnb_operand(instruction, at + FNB_REQUEST_HEADERS + 1), FNB_THING);
        joiner = " and ";
    }
    if (timeout != FNB_TIMEOUT_DEFAULT) {
        uint64_t seconds = fnb_operand(instruction, at + FNB_REQUEST_TIMEOUT + 1);
        put_text(&r->output, joiner);
        put_text(&r->output, "timeout ");
        if (timeout == FNB_TIMEOUT_SLOT) {
            put_read(r, seconds, FNB_INTEGER);
        } else {
            put_integer(r, seconds);
        }
        put_text(&r->output, " seconds");
    }
}

/* A query: its SQL on the one line, braces doubled, and each value as a
 * read between braces. SQL that one line can't hold, or that the line's
 * ends would trim, can't be written. */
static void put_query(Reverser *r, const FnbInstruction *instruction)
{
    bool unsafe = instruction->opcode == OP_UNSAFE_QUERY ||
                  instruction->opcode == OP_UNSAFE_QUERY_ROWS;
    bool rows = instruction->opcode == OP_QUERY_ROWS ||
                instruction->opcode == OP_UNSAFE_QUERY_ROWS;
    if (rows) {
        put_text(&r->output, "set ");
        put_slot(r, fnb_operand(instruction, 0));
        put_text(&r->output, " from ");
    }
    put_text(&r->output, unsafe ? "unsafe query " : "query ");
    size_t start = r->output.length;
    for (size_t i = rows ? 1 : 0; i + 1 < instruction->operand_count; i += 2) {
        uint64_t kind = fnb_operand(instruction, i);
        uint64_t value = fnb_operand(instruction, i + 1);
        if (kind == FNB_PART_CONSTANT) {
            size_t length;
            const char *text = fnb_constant_text(r->program, value, &length);
            if (has_line_break(text, length)) {
                r->unwritable = true;
            }
            for (size_t at = 0; at < length; at++) {
                put(&r->output, text + at, 1);
                if (text[at] == '{' || text[at] == '}') {
                    put(&r->output, text + at, 1);
                }
            }
        } else {
            put_text(&r->output, "{");
            put_read(r, value, (unsigned)kind);
            put_text(&r->output, "}");
        }
    }
    size_t end = r->output.length;
    if (r->output.failed) {
        return;
    }
    if (end == start || r->output.data[start] == ' ' || r->output.data[start] == '\t' ||
        r->output.data[end - 1] == ' ' || r->output.data[end - 1] == '\t' ||
        r->output.data[end - 1] == '\r') {
        r->unwritable = true;
    }
    /* Nor can a line whose quotes the lexer would find unclosed. */
    if (lex_line(r->output.data + start, end - start, &r->scratch) != LEX_OK) {
        r->unwritable = true;
    }
}

static void put_attempt_label(Reverser *r, uint64_t attempt);

/* ---- Statements ---- */

static void put_condition(Reverser *r, const FnbInstruction *instruction)
{
    static const char *const words[] = {"equals",       "does not equal",
                                        "greater than", "less than",
                                        "greater than or equal to",
                                        "less than or equal to"};
    for (size_t i = 0; i + 2 < instruction->operand_count; i += FNB_CONDITION_OPERANDS) {
        uint64_t comparison = fnb_operand(instruction, i);
        unsigned type = (unsigned)(comparison & 0xF);
        unsigned which = (unsigned)((comparison >> 4) & 0xF) - FNB_EQUALS;
        if (i > 0) {
            put_text(&r->output, " and ");
        }
        if (comparison == OP_INPUT_REMAINS) {
            put_text(&r->output, "input remains");
            continue;
        }
        if (comparison == OP_ENV_HAS) {
            put_text(&r->output, "env has ");
            put_env_name(r, fnb_operand(instruction, i + 1));
            continue;
        }
        if (comparison == OP_HAS_PROPERTY) {
            size_t length;
            uint64_t property = fnb_operand(instruction, i + 1);
            const char *name = fnb_property_name(r->program, property, &length);
            put_slot(r, property >> 32);
            put_text(&r->output, " has ");
            put(&r->output, name, length);
            continue;
        }
        if (comparison == OP_IS_EMPTY) {
            put_slot(r, fnb_operand(instruction, i + 1));
            put_text(&r->output, " is empty");
            continue;
        }
        if (comparison == OP_ATTEMPT_FAILED) {
            put_text(&r->output, "attempt");
            put_attempt_label(r, fnb_operand(instruction, i + 1));
            put_text(&r->output, " failed");
            continue;
        }
        for (int side = 0; side < 2; side++) {
            uint64_t value = fnb_operand(instruction, i + 1 + (size_t)side);
            bool constant = (comparison & (side == 0 ? FNB_LEFT_CONSTANT : FNB_RIGHT_CONSTANT)) != 0;
            bool widen = (comparison & (side == 0 ? FNB_LEFT_WIDEN : FNB_RIGHT_WIDEN)) != 0;
            unsigned source = (unsigned)(
                (comparison >> (side == 0 ? FNB_LEFT_SOURCE_SHIFT : FNB_RIGHT_SOURCE_SHIFT)) & 0xF);
            if (source != 0) {
                put_source_read(r, source, value, type);
            } else if (constant) {
                put_constant(r, value, type, false); /* text in a condition is quoted */
            } else {
                put_read(r, value, widen ? (unsigned)FNB_INTEGER : type);
            }
            if (side == 0) {
                put_text(&r->output, " ");
                put_text(&r->output, which < 6 ? words[which] : "equals");
                put_text(&r->output, " ");
            }
        }
    }
}

/* The value operand of a set, a conversion or arithmetic. */
static void put_value(Reverser *r, const FnbInstruction *instruction, unsigned type,
                      bool may_be_plain)
{
    uint64_t value = fnb_operand(instruction, 1);
    if (source_of(instruction) != 0) {
        put_source_read(r, source_of(instruction), value, type);
    } else if (instruction->flags & FNB_VALUE_CONSTANT) {
        put_constant(r, value, type, may_be_plain);
    } else {
        put_read(r, value, (instruction->flags & FNB_VALUE_WIDEN) ? (unsigned)FNB_INTEGER : type);
    }
}

static void put_set(Reverser *r, const FnbInstruction *instruction, const char *connector)
{
    put_text(&r->output, "set ");
    put_slot(r, fnb_operand(instruction, 0));
    put_text(&r->output, connector);
}

static void put_label(Reverser *r, size_t number)
{
    char text[40];
    snprintf(text, sizeof text, "block_%lu", (unsigned long)number);
    put_text(&r->output, text);
}

/* ` attempt_1`, for an attempt that carries a label; nothing for others. */
static void put_attempt_label(Reverser *r, uint64_t attempt)
{
    size_t number = attempt < r->program->instruction_count ? r->attempt_label[attempt] : 0;
    if (number != 0) {
        char text[40];
        snprintf(text, sizeof text, " attempt_%lu", (unsigned long)number);
        put_text(&r->output, text);
    }
}

/* Writes one statement that opens and closes no block, without its line
 * break. */
static void put_statement(Reverser *r, const FnbInstruction *instruction)
{
    unsigned opcode = instruction->opcode;
    unsigned family = opcode >> 8, low = opcode & 0xFF;
    uint64_t first = instruction->operand_count > 0 ? fnb_operand(instruction, 0) : 0;
    if (opcode == OP_STOP_LOOP) {
        /* .festl says how many loops out the loop is, when it isn't the
         * innermost. */
        size_t out = 0;
        for (size_t i = r->frame_count; i > 0 && !r->frames[i - 1].context; i--) {
            if (r->frames[i - 1].loop) {
                out++;
                if (r->frames[i - 1].opened == first) {
                    break;
                }
            }
        }
        put_text(&r->output, "stop loop");
        if (out > 1) {
            char number[32];
            snprintf(number, sizeof number, " %lu", (unsigned long)out);
            put_text(&r->output, number);
        }
        return;
    }
    if (opcode == OP_PRINT_GROUP || opcode == OP_PRINT_THING) {
        put_text(&r->output, "print ");
        put_read(r, first, opcode == OP_PRINT_GROUP ? FNB_GROUP : FNB_THING);
        return;
    }
    if (opcode == OP_RESPOND_GROUP || opcode == OP_RESPOND_THING) {
        put_text(&r->output, "respond with ");
        put_read(r, first, opcode == OP_RESPOND_GROUP ? FNB_GROUP : FNB_THING);
        return;
    }
    if (opcode == OP_GET_PROPERTY + FNB_THING || opcode == OP_GET_PROPERTY + FNB_GROUP) {
        put_text(&r->output, "set ");
        put_slot(r, first);
        put_text(&r->output, " from get ");
        put_property(r, fnb_operand(instruction, 1));
        put_text(&r->output, " as ");
        put_text(&r->output, type_words((unsigned)(opcode - OP_GET_PROPERTY)));
        return;
    }
    if (opcode >= OP_SET_PROPERTY + FNB_TEXT && opcode <= OP_SET_PROPERTY + FNB_GROUP) {
        unsigned type = (unsigned)(opcode - OP_SET_PROPERTY);
        put_text(&r->output, "set ");
        put_property(r, first);
        put_text(&r->output, " as ");
        put_text(&r->output, type_words(type));
        put_text(&r->output, " to ");
        if (type == FNB_TEXT && (instruction->flags & FNB_VALUE_CONSTANT)) {
            /* A property takes its text on one line. */
            put_literal(r, fnb_operand(instruction, 1), true);
        } else {
            put_value(r, instruction, type, false);
        }
        return;
    }
    if (opcode == OP_GROUP_COUNT) {
        put_set(r, instruction, " to count of ");
        put_slot(r, fnb_operand(instruction, 1));
        return;
    }
    if (opcode == OP_GROUP_INDEX || opcode == OP_GROUP_EXTRACT) {
        /* set memory T from index <place> of memory G, and
         * extract index <place> of memory G to memory T */
        uint64_t place = fnb_operand(instruction, 2);
        if (opcode == OP_GROUP_INDEX) {
            put_text(&r->output, "set ");
            put_slot(r, first);
            put_text(&r->output, " from index ");
        } else {
            put_text(&r->output, "extract index ");
        }
        if (instruction->flags & FNB_VALUE_CONSTANT) {
            put_integer(r, place);
        } else {
            put_read(r, place, FNB_INTEGER);
        }
        put_text(&r->output, " of ");
        put_slot(r, fnb_operand(instruction, 1));
        if (opcode == OP_GROUP_EXTRACT) {
            put_text(&r->output, " to ");
            put_slot(r, first);
        }
        return;
    }
    if (opcode == OP_GROUP_POSITION) {
        put_text(&r->output, "set ");
        put_slot(r, first);
        put_text(&r->output, " to position of ");
        put_slot(r, fnb_operand(instruction, 2));
        put_text(&r->output, " in ");
        put_slot(r, fnb_operand(instruction, 1));
        return;
    }
    if (opcode == OP_GROUP_REMOVE) {
        put_text(&r->output, "remove index ");
        put_value(r, instruction, FNB_INTEGER, false);
        put_text(&r->output, " of ");
        put_slot(r, first);
        return;
    }
    if (family == OP_GROUP_ADD >> 8) {
        put_text(&r->output, "add ");
        if (low == FNB_TEXT && (instruction->flags & FNB_VALUE_CONSTANT)) {
            put_text_value(r, instruction, fnb_operand(instruction, 1));
        } else {
            put_value(r, instruction, low, false);
        }
        put_text(&r->output, " to ");
        put_slot(r, first);
        return;
    }
    switch (family) {
    case OP_MEMORY_ASSIGN >> 8:
        if (low == FNB_GROUP) {
            put_text(&r->output, "assign ");
            put_slot(r, first);
            put_text(&r->output, " as a group of ");
            put_text(&r->output,
                     item_words((instruction->flags & FNB_GROUP_ITEM_MASK) >> FNB_GROUP_ITEM_SHIFT,
                                true));
            return;
        }
        put_text(&r->output, "assign ");
        put_slot(r, first);
        put_text(&r->output, " as ");
        put_text(&r->output, type_words(low));
        return;
    case OP_MEMORY_SET_TEXT >> 8:
        if (opcode == OP_MEMORY_SET_TEXT_PARTS) {
            put_set(r, instruction, " to ");
            put_block_quote(r, instruction, 1, NULL);
        } else if (opcode == OP_MEMORY_SET_TEXT && (instruction->flags & FNB_VALUE_CONSTANT)) {
            put_set(r, instruction, " to ");
            put_text_value(r, instruction, fnb_operand(instruction, 1));
        } else {
            unsigned type = opcode == OP_MEMORY_SET_TEXT      ? FNB_TEXT
                            : opcode == OP_MEMORY_SET_INTEGER ? FNB_INTEGER
                            : opcode == OP_MEMORY_SET_DECIMAL ? FNB_DECIMAL
                            : opcode == OP_MEMORY_SET_BOOLEAN ? FNB_BOOLEAN
                                                              : FNB_FILE;
            /* A random number becomes text with `from`, like any number. */
            bool converted = type == FNB_TEXT &&
                             source_of(instruction) == FNB_SOURCE_RANDOM &&
                             random_number(fnb_operand(instruction, 1));
            put_set(r, instruction, converted ? " from " : " to ");
            put_value(r, instruction, type, true);
        }
        return;
    case OP_CONVERT >> 8:
        /* A conversion is a set with `from`; quoted text stays text when
         * it is read again, whatever it spells. */
        put_set(r, instruction, " from ");
        /* A property is read as the type of the slot it goes into. */
        put_value(r, instruction,
                  source_of(instruction) == FNB_SOURCE_PROPERTY && (low & 0xF) >= FNB_INTEGER &&
                          (low & 0xF) <= FNB_BOOLEAN
                      ? (low & 0xF)
                      : (low >> 4),
                  false);
        return;
    case OP_ATTEMPT >> 8:
        if (opcode == OP_ATTEMPT_MESSAGE || opcode == OP_ATTEMPT_LINE) {
            put_text(&r->output, "set ");
            put_slot(r, first);
            put_text(&r->output, opcode == OP_ATTEMPT_LINE ? " to line of attempt"
                                                           : " to message of attempt");
            put_attempt_label(r, fnb_operand(instruction, 1));
        } else {
            put_text(&r->output, opcode == OP_PRINT_ATTEMPT_LINE ? "print line of attempt"
                                                                 : "print message of attempt");
            put_attempt_label(r, first);
        }
        return;
    case OP_REQUEST >> 8:
        put_request(r, instruction);
        return;
    case OP_CONNECT_SQLITE >> 8:
        if (opcode == OP_CONNECT_SQLITE) {
            put_text(&r->output, "connect to sqlite ");
            put_text_operand(r, instruction);
            return;
        }
        if (opcode == OP_CONNECT_POSTGRES) {
            put_text(&r->output, "connect to postgres ");
            size_t start = r->output.length;
            put_text_operand(r, instruction);
            /* A pool of 10 goes unsaid, unless the text before it could
             * then be read as ending with a pool's size of its own. */
            bool said = fnb_operand(instruction, 1) != 10;
            for (size_t i = start; !said && i + 11 <= r->output.length; i++) {
                said = word_is(r->output.data + i, 11, "connections");
            }
            if (said) {
                char pool[48];
                snprintf(pool, sizeof pool, " with %lu connections",
                         (unsigned long)fnb_operand(instruction, 1));
                put_text(&r->output, pool);
            }
            return;
        }
        if (opcode == OP_DISCONNECT) {
            put_text(&r->output, "disconnect");
            return;
        }
        if (opcode == OP_CHANGED_ROWS) {
            put_text(&r->output, "set ");
            put_slot(r, first);
            put_text(&r->output, " to changed rows");
            return;
        }
        put_query(r, instruction);
        return;
    case OP_OPEN_PORT >> 8:
        if (opcode == OP_OPEN_PORT) {
            put_text(&r->output, "open port ");
            put_number(r, instruction);
            return;
        }
        if (opcode == OP_OPEN_PORT_SECURE) {
            put_text(&r->output, "open port ");
            put_number(r, instruction);
            put_text(&r->output, " with certificate ");
            put_path(r, fnb_operand(instruction, 1), fnb_operand(instruction, 2));
            put_text(&r->output, " and key ");
            put_path(r, fnb_operand(instruction, 3), fnb_operand(instruction, 4));
            return;
        }
        if (opcode == OP_USE_ROUTE) {
            put_text(&r->output, "use route");
            return;
        }
        if (opcode == OP_SET_STATUS) {
            put_text(&r->output, "set the http code to ");
            put_number(r, instruction);
            return;
        }
        if (opcode == OP_SET_HEADER) {
            size_t length;
            const char *name = fnb_constant_text(r->program, first, &length);
            put_text(&r->output, "set the ");
            put(&r->output, name, length);
            put_text(&r->output, " header to ");
            put_value(r, instruction, FNB_TEXT, true);
            return;
        }
        if (opcode == OP_RESPOND_STATUS) {
            put_text(&r->output, "respond with status ");
            put_number(r, instruction);
            return;
        }
        if (opcode == OP_RESPOND_FILE) {
            put_text(&r->output, "respond with file ");
            put_literal(r, first, true);
            return;
        }
        /* The other RESPOND opcodes are written as their PRINT twins are. */
        opcode -= OP_RESPOND_FROM_PRINT;
        put_text(&r->output, "respond with ");
        goto shown;
    case OP_PRINT_TEXT >> 8:
        put_text(&r->output, "print ");
    shown:
        if (opcode == OP_PRINT_TEXT_CONSTANT) {
            put_text_value(r, instruction, first);
        } else if (opcode == OP_PRINT_TEXT_PARTS) {
            put_block_quote(r, instruction, 0, NULL);
        } else if (source_of(instruction) != 0) {
            put_source_read(r, source_of(instruction), first, FNB_TEXT);
        } else {
            put_read(r, first,
                     opcode == OP_PRINT_INTEGER   ? FNB_INTEGER
                     : opcode == OP_PRINT_DECIMAL ? FNB_DECIMAL
                     : opcode == OP_PRINT_BOOLEAN ? FNB_BOOLEAN
                                                  : FNB_TEXT);
        }
        return;
    case OP_FILE >> 8:
        if (opcode == OP_READ_FILE_TEXT) {
            put_set(r, instruction, " from file ");
            put_literal(r, fnb_operand(instruction, 1), true);
            return;
        }
        put_text(&r->output, (low >> 4) == FNB_APPEND ? "append " : "write ");
        put_read(r, fnb_operand(instruction, 1), low & 0xF);
        put_text(&r->output, " to ");
        if (instruction->flags & FNB_VALUE_CONSTANT) {
            put_text(&r->output, "file ");
            put_literal(r, first, true);
        } else {
            put_slot(r, first);
        }
        return;
    case OP_MEMORY_FREE >> 8:
        put_text(&r->output, opcode == OP_MEMORY_CLEAR ? "clear " : "free ");
        put_slot(r, first);
        return;
    case OP_WAIT >> 8:
        if (opcode == OP_WAIT) {
            put_text(&r->output, "wait for ");
            put_label(r, first < r->program->instruction_count ? r->label_at[first] : 0);
            return;
        }
        put_text(&r->output, opcode == OP_LOCK ? "lock " : "unlock ");
        for (size_t i = 0; i < instruction->operand_count; i++) {
            put_text(&r->output, i > 0 ? " and " : "");
            put_slot(r, fnb_operand(instruction, i));
        }
        return;
    case OP_ADD_INTEGER >> 8: {
        /* Odd opcodes are the integer forms, in pairs: add, subtract,
         * multiply, divide. */
        unsigned operation = (opcode - OP_ADD_INTEGER) / 2;
        unsigned type = (opcode - OP_ADD_INTEGER) % 2 == 0 ? FNB_INTEGER : FNB_DECIMAL;
        if (operation < 2) {
            put_text(&r->output, operation == 0 ? "add " : "subtract ");
            put_value(r, instruction, type, false);
            put_text(&r->output, operation == 0 ? " to " : " from ");
            put_slot(r, first);
        } else {
            put_text(&r->output, operation == 2 ? "multiply " : "divide ");
            put_slot(r, first);
            put_text(&r->output, " by ");
            put_value(r, instruction, type, false);
        }
        return;
    }
    default: /* input */
        put_set(r, instruction, " from input");
        return;
    }
}

static void put_number(Reverser *r, const FnbInstruction *instruction)
{
    uint64_t value = fnb_operand(instruction, 0);
    if (source_of(instruction) != 0) {
        put_source_read(r, source_of(instruction), value, FNB_TEXT);
    } else if (instruction->flags & FNB_VALUE_CONSTANT) {
        put_integer(r, value);
    } else {
        put_read(r, value, FNB_INTEGER);
    }
}

/* ---- Blocks ---- */

static bool opens_block(const Reverser *r, size_t index)
{
    uint16_t opcode = fnb_instruction(r->program, index).opcode;
    return opcode == OP_IF || opcode == OP_WHILE || opcode == OP_FOR_EACH ||
           opcode == OP_NONBLOCKING || opcode == OP_ON_REQUEST || opcode == OP_ON_ROUTE ||
           opcode == OP_ON_ERROR ||
           opcode == OP_ATTEMPT;
}

/* Writes what follows `then`, `do` or `else` for a body that runs from
 * `first` up to `end`: nothing for one statement, which then follows on
 * the same line, and `start` for anything else. */
static void open_body(Reverser *r, Frame *frame, size_t first, size_t end)
{
    frame->block = frame->label != 0 || !(end == first + 1 && !opens_block(r, first));
    if (frame->block) {
        put_text(&r->output, "start");
        if (frame->label != 0 && frame->attempt) {
            put_attempt_label(r, frame->opened);
        } else if (frame->label != 0) {
            put_text(&r->output, " ");
            put_label(r, frame->label);
        }
        put_text(&r->output, "\n");
        r->depth++;
    }
    r->mid_line = !frame->block;
}

static void close_body(Reverser *r, const Frame *frame)
{
    if (frame->block) {
        r->depth--;
        put_indent(r);
        put_text(&r->output, "end");
        if (frame->label != 0 && frame->attempt) {
            put_attempt_label(r, frame->opened);
        } else if (frame->label != 0) {
            put_text(&r->output, " ");
            put_label(r, frame->label);
        }
        put_text(&r->output, "\n");
    }
}

/* Finds each IF's ELSE and each IF's and WHILE's END. The loader has
 * checked that they pair up. */
static bool pair_blocks(Reverser *r)
{
    size_t count = r->program->instruction_count;
    size_t *open = malloc((count + 1) * sizeof *open);
    r->else_at = malloc((count + 1) * sizeof *r->else_at);
    r->end_at = malloc((count + 1) * sizeof *r->end_at);
    r->frames = malloc((count + 1) * sizeof *r->frames);
    r->label_at = calloc(count + 1, sizeof *r->label_at);
    r->attempt_label = calloc(count + 1, sizeof *r->attempt_label);
    size_t *ended = malloc((count + 1) * sizeof *ended); /* the attempts that have ended */
    if (open == NULL || r->else_at == NULL || r->end_at == NULL || r->frames == NULL ||
        r->label_at == NULL || r->attempt_label == NULL || ended == NULL) {
        free(open);
        free(ended);
        return false;
    }
    /* Which attempts need a label: follow the blocks as the loader does,
     * and see whether each line that names an attempt names the last one
     * to have ended in its context. `ended` holds pairs: the attempt, and
     * the instruction that opens its context, or SIZE_MAX. */
    size_t open_count = 0, ended_count = 0, attempts = 0;
    for (size_t i = 0; i < count; i++) {
        FnbInstruction instruction = fnb_instruction(r->program, i);
        uint16_t opcode = instruction.opcode;
        size_t context = SIZE_MAX;
        for (size_t k = open_count; k > 0 && context == SIZE_MAX; k--) {
            uint16_t opener = fnb_instruction(r->program, open[k - 1]).opcode;
            if (opener == OP_NONBLOCKING || opener == OP_ON_REQUEST || opener == OP_ON_ROUTE ||
                opener == OP_ON_ERROR) {
                context = open[k - 1];
            }
        }
        size_t latest = SIZE_MAX;
        for (size_t k = ended_count; k > 0 && latest == SIZE_MAX; k -= 2) {
            if (ended[k - 1] == context) {
                latest = ended[k - 2];
            }
        }
        /* Each attempt this line names, when it isn't that one. */
#define NAMES(attempt)                                                                   \
    do {                                                                                 \
        uint64_t named = (attempt);                                                      \
        if (named != latest && named < count) {                                          \
            r->attempt_label[named] = 1; /* numbered once all are known */               \
        }                                                                                \
    } while (0)
        if (opcode == OP_IF || opcode == OP_WHILE) {
            for (size_t k = 0; k + 2 < instruction.operand_count; k += FNB_CONDITION_OPERANDS) {
                if (fnb_operand(&instruction, k) == OP_ATTEMPT_FAILED) {
                    NAMES(fnb_operand(&instruction, k + 1));
                }
            }
        } else if ((opcode == OP_ATTEMPT_MESSAGE || opcode == OP_ATTEMPT_LINE) &&
                   instruction.operand_count == 2) {
            NAMES(fnb_operand(&instruction, 1));
        } else if ((opcode == OP_PRINT_ATTEMPT_MESSAGE || opcode == OP_PRINT_ATTEMPT_LINE) &&
                   instruction.operand_count == 1) {
            NAMES(fnb_operand(&instruction, 0));
        }
#undef NAMES
        if (opens_block(r, i)) {
            open[open_count++] = i;
        } else if (opcode == OP_END && open_count > 0) {
            size_t closed = open[--open_count];
            if (fnb_instruction(r->program, closed).opcode == OP_ATTEMPT) {
                ended[ended_count++] = closed;
                ended[ended_count++] = context;
            }
        }
    }
    free(ended);
    for (size_t i = 0; i < count; i++) {
        if (fnb_instruction(r->program, i).opcode == OP_ATTEMPT) {
            attempts++;
            r->attempt_label[i] = r->attempt_label[i] != 0 ? attempts : 0;
        } else {
            r->attempt_label[i] = 0; /* a damaged file may name what is no attempt */
        }
    }
    size_t depth = 0;
    /* A WAIT names a block above it, so the blocks are numbered first. */
    size_t blocks = 0;
    for (size_t i = 0; i < count; i++) {
        FnbInstruction instruction = fnb_instruction(r->program, i);
        if (instruction.opcode == OP_NONBLOCKING) {
            open[blocks++] = i;
        }
    }
    for (size_t i = 0; i < count; i++) {
        FnbInstruction instruction = fnb_instruction(r->program, i);
        uint64_t target = instruction.operand_count > 0 ? fnb_operand(&instruction, 0) : 0;
        if (instruction.opcode != OP_WAIT || target >= count) {
            continue;
        }
        /* Which block in order the target is. */
        size_t low = 0, high = blocks;
        while (low < high) {
            size_t middle = low + (high - low) / 2;
            if (open[middle] < target) {
                low = middle + 1;
            } else {
                high = middle;
            }
        }
        if (low < blocks && open[low] == target) {
            r->label_at[target] = low + 1;
        }
    }
    for (size_t i = 0; i < count; i++) {
        uint16_t opcode = fnb_instruction(r->program, i).opcode;
        r->else_at[i] = SIZE_MAX;
        r->end_at[i] = SIZE_MAX;
        if (opcode == OP_IF || opcode == OP_WHILE || opcode == OP_FOR_EACH ||
            opcode == OP_NONBLOCKING || opcode == OP_ON_REQUEST || opcode == OP_ON_ROUTE ||
           opcode == OP_ON_ERROR ||
            opcode == OP_ATTEMPT) {
            open[depth++] = i;
        } else if (opcode == OP_ELSE && depth > 0) {
            r->else_at[open[depth - 1]] = i;
        } else if (opcode == OP_END && depth > 0) {
            r->end_at[open[--depth]] = i;
        }
    }
    free(open);
    return true;
}

static void write_program(Reverser *r)
{
    size_t count = r->program->instruction_count;
    for (r->index = 0; r->index < count && !r->output.failed; r->index++) {
        size_t i = r->index;
        FnbInstruction instruction = fnb_instruction(r->program, i);
        Frame *top = r->frame_count > 0 ? &r->frames[r->frame_count - 1] : NULL;
        size_t before = r->output.length;
        r->unwritable = false;
        switch (instruction.opcode) {
        case OP_IF:
        case OP_WHILE: {
            if (r->end_at[i] == SIZE_MAX) {
                break; /* the loader rules this out */
            }
            bool is_if = instruction.opcode == OP_IF;
            begin(r);
            put_text(&r->output, is_if ? "if " : "while ");
            put_condition(r, &instruction);
            put_text(&r->output, is_if ? " then " : " do ");
            Frame *frame = &r->frames[r->frame_count++];
            frame->end = r->end_at[i];
            frame->label = 0;
            frame->loop = !is_if;
            frame->context = false;
            frame->opened = i;
            open_body(r, frame, i + 1, r->else_at[i] != SIZE_MAX ? r->else_at[i] : r->end_at[i]);
            break;
        }
        case OP_FOR_EACH: {
            if (r->end_at[i] == SIZE_MAX || instruction.operand_count != 3) {
                break; /* the loader rules this out */
            }
            begin(r);
            put_text(&r->output, "for each ");
            put_text(&r->output,
                     item_words((instruction.flags & FNB_GROUP_ITEM_MASK) >> FNB_GROUP_ITEM_SHIFT,
                                false));
            put_text(&r->output, " in ");
            put_slot(r, fnb_operand(&instruction, 0));
            put_text(&r->output, " as ");
            put_slot(r, fnb_operand(&instruction, 1));
            put_text(&r->output, " at ");
            put_slot(r, fnb_operand(&instruction, 2));
            put_text(&r->output, " do ");
            Frame *frame = &r->frames[r->frame_count++];
            frame->end = r->end_at[i];
            frame->label = 0;
            frame->loop = true;
            frame->context = false;
            frame->opened = i;
            open_body(r, frame, i + 1, r->end_at[i]);
            break;
        }
        case OP_ON_REQUEST:
        case OP_ON_ERROR:
        case OP_ON_ROUTE: {
            if (r->end_at[i] == SIZE_MAX) {
                break; /* the loader rules this out */
            }
            begin(r);
            if (instruction.opcode == OP_ON_ROUTE) {
                put_text(&r->output, "on route ");
                put_literal(r, fnb_operand(&instruction, 0), false); /* always in quotes */
                put_text(&r->output, " start\n");
            } else {
                put_text(&r->output, instruction.opcode == OP_ON_ERROR ? "on error start\n"
                                                                       : "on request start\n");
            }
            Frame *frame = &r->frames[r->frame_count++];
            frame->end = r->end_at[i];
            frame->label = 0;
            frame->block = true;
            frame->loop = false;
            frame->context = true;
            frame->opened = i;
            r->depth++;
            break;
        }
        case OP_ATTEMPT:
        case OP_NONBLOCKING: {
            if (r->end_at[i] == SIZE_MAX) {
                break; /* the loader rules this out */
            }
            bool attempt = instruction.opcode == OP_ATTEMPT;
            begin(r);
            put_text(&r->output, attempt ? "attempt " : "without blocking ");
            Frame *frame = &r->frames[r->frame_count++];
            frame->end = r->end_at[i];
            frame->label = attempt ? r->attempt_label[i] : r->label_at[i];
            frame->attempt = attempt;
            frame->loop = false;
            frame->context = !attempt;
            frame->opened = i;
            open_body(r, frame, i + 1, r->end_at[i]);
            break;
        }
        case OP_ELSE:
            if (top == NULL) {
                break;
            }
            close_body(r, top);
            begin(r);
            put_text(&r->output, "else ");
            if (i + 1 < top->end && fnb_instruction(r->program, i + 1).opcode == OP_IF &&
                r->end_at[i + 1] == top->end - 1) {
                /* Nothing but an `if`: it carries on the line, as `else if`. */
                top->block = false;
                r->mid_line = true;
            } else {
                open_body(r, top, i + 1, top->end);
            }
            break;
        case OP_END:
            if (top != NULL) {
                close_body(r, top);
                r->frame_count--;
            }
            break;
        default:
            begin(r);
            put_statement(r, &instruction);
            put_text(&r->output, "\n");
            break;
        }
        if (r->unwritable) {
            r->output.length = before;
            diagnostics_add_plain(r->out,
                                  "%s, instruction %lu: its text can't be written in .festl.",
                                  r->file, (unsigned long)i);
            return;
        }
    }
}

bool reverse_transpile(const char *file, const FnbProgram *program, char **festl,
                       size_t *length, Diagnostics *out)
{
    *festl = NULL;
    *length = 0;
    Reverser r;
    memset(&r, 0, sizeof r);
    r.file = file;
    r.program = program;
    r.out = out;
    token_list_init(&r.scratch);
    size_t before = out->count;
    bool ok = pair_blocks(&r);
    if (ok) {
        put(&r.output, "", 0);
        write_program(&r);
        ok = !r.output.failed;
    }
    if (!ok) {
        out->out_of_memory = true;
    }
    ok = ok && out->count == before && !out->out_of_memory;
    if (ok) {
        *festl = r.output.data;
        *length = r.output.length;
    } else {
        free(r.output.data);
    }
    free(r.else_at);
    free(r.end_at);
    free(r.label_at);
    free(r.attempt_label);
    free(r.frames);
    token_list_free(&r.scratch);
    return ok;
}
