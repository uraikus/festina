/* The FNB binary format: opcodes, layout and a writer
 * (specification.md 5.3 and 5.6). */
#ifndef FESTINA_FNB_H
#define FESTINA_FNB_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define FNB_VERSION_MAJOR 0
#define FNB_VERSION_MINOR 1
#define FNB_HEADER_SIZE 56
#define FNB_INSTRUCTION_SIZE 12
#define FNB_OPERAND_SIZE 8

/* Instruction flags. */
#define FNB_VALUE_CONSTANT 0x0001 /* the value operand is a constant */
#define FNB_VALUE_WIDEN 0x0002    /* the value is an integer slot, widened to a decimal */

/* Type codes, reused by opcode numbers and by text parts. */
typedef enum {
    FNB_TEXT = 1,
    FNB_INTEGER = 2,
    FNB_DECIMAL = 3,
    FNB_BOOLEAN = 4,
    FNB_FILE = 5,
    FNB_THING = 6,
    FNB_GROUP = 7
} FnbType;

/* Where a text value comes from when it is neither a slot nor a constant:
 * bits 4 to 7 of an instruction's flags, and bits 20 to 23 (left) and 24 to
 * 27 (right) of a condition's comparison operand (5.4 and 5.6). */
#define FNB_SOURCE_ENV 1 /* an environment variable; the operand is its name */
/* A property of the request being answered (3.16). The operand is the
 * name for a parameter or a header, and 0 for the others. */
#define FNB_SOURCE_METHOD 2
#define FNB_SOURCE_PATH 3
#define FNB_SOURCE_QUERY 4
#define FNB_SOURCE_PARAMETER 5
#define FNB_SOURCE_HEADER 6
#define FNB_SOURCE_PROTOCOL 7
#define FNB_SOURCE_BODY 8
#define FNB_SOURCE_ADDRESS 9
#define FNB_SOURCE_PORT 10
/* A property of a thing. The operand holds the thing's slot in its high
 * half and, in its low half, where the property's name is in the
 * constants: one byte of length, then the name. The value is read as the
 * type the instruction works on. */
#define FNB_SOURCE_PROPERTY 11
/* Inside ON_ERROR: the failure the block was started for (3.22). */
#define FNB_SOURCE_ERROR_MESSAGE 12
#define FNB_SOURCE_ERROR_LINE 13
/* A random value (3.20). The operand says which kind in its top four
 * bits. Below them, RANDOM_TEXT keeps its count of characters, and
 * RANDOM_INTEGER and RANDOM_DECIMAL their two bounds, in 28 bits each: a
 * slot when its flag is set, and otherwise where 8 bytes of the constants
 * hold the number. A decimal's bound may be an integer slot, widened. */
#define FNB_SOURCE_RANDOM 14
#define FNB_SOURCE_LAST 14
#define FNB_RANDOM_TEXT 1
#define FNB_RANDOM_UUID 2
#define FNB_RANDOM_UUID7 3
#define FNB_RANDOM_INTEGER 4
#define FNB_RANDOM_DECIMAL 5
#define FNB_RANDOM_KIND_SHIFT 60
#define FNB_RANDOM_FIRST_SLOT (UINT64_C(1) << 59)
#define FNB_RANDOM_SECOND_SLOT (UINT64_C(1) << 58)
#define FNB_RANDOM_FIRST_WIDEN (UINT64_C(1) << 57)
#define FNB_RANDOM_SECOND_WIDEN (UINT64_C(1) << 56)
#define FNB_RANDOM_FIRST_SHIFT 28
#define FNB_RANDOM_BOUND_MASK UINT64_C(0xFFFFFFF)
#define FNB_VALUE_SOURCE_SHIFT 4
#define FNB_VALUE_SOURCE_MASK 0x00F0
#define FNB_VALUE_FROM_ENV (FNB_SOURCE_ENV << FNB_VALUE_SOURCE_SHIFT)
#define FNB_LEFT_SOURCE_SHIFT 20
#define FNB_RIGHT_SOURCE_SHIFT 24

/* What a file handle is used for, in MEMORY_ASSIGN_FILE's flags (5.6). */
#define FNB_FILE_READ 0x0100
#define FNB_FILE_WRITE 0x0200
#define FNB_FILE_APPEND 0x0400
#define FNB_FILE_USES 0x0700

/* What a group holds, in MEMORY_ASSIGN_GROUP's flags: a type code (5.6). */
#define FNB_GROUP_ITEM_SHIFT 8
#define FNB_GROUP_ITEM_MASK 0x0F00

/* File operation codes, the high four bits of a file opcode's low byte. */
typedef enum { FNB_WRITE = 1, FNB_APPEND = 2, FNB_READ_FILE = 3 } FnbFileOperation;

/* Comparison codes, the high four bits of a comparison opcode's low byte. */
typedef enum {
    FNB_EQUALS = 1,
    FNB_DOES_NOT_EQUAL = 2,
    FNB_GREATER_THAN = 3,
    FNB_LESS_THAN = 4,
    FNB_GREATER_EQUAL = 5,
    FNB_LESS_EQUAL = 6
} FnbComparison;

/* A condition's first operand: a comparison opcode in the low 16 bits,
 * and these bits (specification.md 5.4). */
#define FNB_LEFT_CONSTANT (UINT64_C(1) << 16)
#define FNB_RIGHT_CONSTANT (UINT64_C(1) << 17)
#define FNB_LEFT_WIDEN (UINT64_C(1) << 18)
#define FNB_RIGHT_WIDEN (UINT64_C(1) << 19)
#define FNB_CONDITION_OPERANDS 3
#define FNB_MAX_CONDITIONS 21845 /* three operands each, in a 16-bit count */

#define FNB_PART_CONSTANT 0 /* a text part that is a constant, not a slot */

typedef enum {
    OP_MEMORY_ASSIGN = 0x0100, /* plus the type code */
    OP_MEMORY_SET_TEXT = 0x0201,
    OP_MEMORY_SET_TEXT_PARTS = 0x0202,
    OP_MEMORY_SET_INTEGER = 0x0203,
    OP_MEMORY_SET_DECIMAL = 0x0204,
    OP_MEMORY_SET_BOOLEAN = 0x0205,
    OP_MEMORY_SET_FILE = 0x0206,
    OP_CONVERT = 0x0300, /* plus source code * 16 + target code */
    OP_PRINT_TEXT = 0x0401,
    OP_PRINT_TEXT_CONSTANT = 0x0402,
    OP_PRINT_TEXT_PARTS = 0x0403,
    OP_PRINT_INTEGER = 0x0404,
    OP_PRINT_DECIMAL = 0x0405,
    OP_PRINT_BOOLEAN = 0x0406,
    OP_PRINT_THING = 0x0407,
    OP_PRINT_GROUP = 0x0408,
    OP_FILE = 0x0500, /* plus operation code * 16 + the value's type code */
    OP_READ_FILE_TEXT = 0x0531,
    OP_MEMORY_FREE = 0x0601,
    OP_MEMORY_CLEAR = 0x0602,
    OP_IF = 0x0701,
    OP_WHILE = 0x0702,
    OP_FOR_EACH = 0x0703,  /* operands: the group, the item's slot, the index's slot */
    OP_STOP_LOOP = 0x0706, /* its operand is the index of the loop's WHILE or FOR_EACH */
    OP_ELSE = 0x0704,
    OP_END = 0x0705,
    OP_COMPARE = 0x0800, /* plus comparison code * 16 + type code */
    OP_INPUT_REMAINS = 0x0A06, /* a condition with no values (5.4) */
    OP_ENV_HAS = 0x0B01,       /* a condition whose left operand is a name (5.4) */
    OP_ADD_INTEGER = 0x0901,
    OP_ADD_DECIMAL = 0x0902,
    OP_SUBTRACT_INTEGER = 0x0903,
    OP_SUBTRACT_DECIMAL = 0x0904,
    OP_MULTIPLY_INTEGER = 0x0905,
    OP_MULTIPLY_DECIMAL = 0x0906,
    OP_DIVIDE_INTEGER = 0x0907,
    OP_DIVIDE_DECIMAL = 0x0908,
    OP_READ_INPUT = 0x0A00, /* plus the type code, text to boolean */
    OP_PRINT_INPUT_LINE = 0x0A05,
    OP_NONBLOCKING = 0x0C01, /* opens a non-blocking block, which END closes */
    OP_WAIT = 0x0C02,        /* its operand is the index of a NONBLOCKING instruction */
    OP_LOCK = 0x0C03,        /* its operands are slots */
    OP_UNLOCK = 0x0C04,
    OP_GROUP_ADD = 0x0E00, /* plus the item's type code: text to boolean, and thing */
    OP_GROUP_REMOVE = 0x0E11,
    OP_GROUP_COUNT = 0x0E12,
    OP_GROUP_INDEX = 0x0E13,    /* operands: the thing's slot, the group, the place */
    OP_GROUP_EXTRACT = 0x0E14,  /* the same operands */
    OP_GROUP_POSITION = 0x0E15, /* operands: an integer slot, the group, the thing's slot */
    OP_SET_PROPERTY = 0x0E20, /* plus the value's type code: text to boolean, thing, group */
    OP_GET_PROPERTY = 0x0E40, /* plus thing or group: a slot of that type, then the property */
    OP_HAS_PROPERTY = 0x0E31, /* a condition whose left operand is a property (5.4) */
    OP_IS_EMPTY = 0x0E32,     /* a condition whose left operand is a thing's or a group's slot */
    OP_OPEN_PORT = 0x0D01,
    OP_ON_REQUEST = 0x0D02, /* opens the request block, which END closes */
    OP_ON_ROUTE = 0x0D03,   /* opens a route's block; its operand is the route's path */
    OP_USE_ROUTE = 0x0D04,
    OP_SET_STATUS = 0x0D05,
    OP_SET_HEADER = 0x0D06,
    OP_OPEN_PORT_SECURE = 0x0D07, /* a port that serves HTTPS: the port as OPEN_PORT has
                                     it, then the certificate's path and the key's, each
                                     as one of the kinds below and its value */
    OP_RESPOND_TEXT = 0x0D11, /* the RESPOND opcodes follow the PRINT ones */
    OP_RESPOND_TEXT_CONSTANT = 0x0D12,
    OP_RESPOND_TEXT_PARTS = 0x0D13,
    OP_RESPOND_INTEGER = 0x0D14,
    OP_RESPOND_DECIMAL = 0x0D15,
    OP_RESPOND_BOOLEAN = 0x0D16,
    OP_RESPOND_THING = 0x0D17,
    OP_RESPOND_GROUP = 0x0D18,
    OP_RESPOND_FILE = 0x0D19,
    OP_RESPOND_STATUS = 0x0D1A,
    OP_CONNECT_SQLITE = 0x0F01, /* its operand is the path, as text */
    OP_CONNECT_POSTGRES = 0x0F02, /* the connection string, as text, then how many
                                     connections the pool may hold */
    OP_DISCONNECT = 0x0F03,
    OP_QUERY = 0x0F11,             /* the SQL as text parts; a slot part is a value */
    OP_QUERY_ROWS = 0x0F12,        /* a group of things, then the parts */
    OP_UNSAFE_QUERY = 0x0F13,      /* the same, with each value pasted into the SQL */
    OP_UNSAFE_QUERY_ROWS = 0x0F14,
    OP_CHANGED_ROWS = 0x0F21, /* an integer slot, which takes the count */
    /* Error handling (3.22). What reads an attempt names it by the index
     * of its ATTEMPT instruction, as WAIT names a block. */
    OP_ATTEMPT = 0x1001,         /* opens an attempt, which END closes */
    OP_ON_ERROR = 0x1002,        /* opens the block for failures no attempt catches */
    OP_ATTEMPT_FAILED = 0x1011,  /* a condition whose left operand is an attempt (5.4) */
    OP_ATTEMPT_MESSAGE = 0x1021, /* a text slot, then the attempt */
    OP_ATTEMPT_LINE = 0x1022,    /* an integer slot, then the attempt */
    OP_PRINT_ATTEMPT_MESSAGE = 0x1023, /* the attempt */
    OP_PRINT_ATTEMPT_LINE = 0x1024,
    /* Requests to other servers (3.21); their operands are set out below. */
    OP_REQUEST = 0x1101,
    OP_REQUEST_INTO = 0x1102 /* a thing's slot, which takes the reply, then the same */
} Opcode;

/* What turns a PRINT opcode into the RESPOND opcode for the same value. */
#define OP_RESPOND_FROM_PRINT (OP_RESPOND_TEXT - OP_PRINT_TEXT)

#define OP_CONVERT_PAIR(source, target) (OP_CONVERT + (source) * 16 + (target))
#define OP_COMPARE_AS(comparison, type) (OP_COMPARE + (comparison) * 16 + (type))
#define OP_FILE_AS(operation, type) (OP_FILE + (operation) * 16 + (type))

typedef struct {
    uint8_t *instructions;
    size_t instruction_bytes, instruction_capacity;
    uint8_t *operands;
    size_t operand_bytes, operand_capacity;
    uint8_t *constants;
    size_t constant_bytes, constant_capacity;
    uint32_t highest_id;
    /* The source line of each instruction, for run-time failure messages. */
    size_t current_line;
    size_t *lines;
    size_t line_count, line_capacity;
    bool out_of_memory;
    bool too_large; /* past what the format's 32-bit fields hold */
} FnbWriter;

void fnb_writer_init(FnbWriter *writer);
void fnb_writer_free(FnbWriter *writer);

/* Notes a slot ID, for the header's highest memory ID. */
void fnb_use_slot(FnbWriter *writer, uint32_t slot);

/* Stores constant text and returns it packed: offset low, length high. */
uint64_t fnb_text(FnbWriter *writer, const char *text, size_t length);

/* Stores the 8 bytes of a number among the constants and returns where:
 * a bound of a random value (see FNB_SOURCE_RANDOM). */
uint64_t fnb_number(FnbWriter *writer, uint64_t bits);

/* Stores a property's name and returns the operand that names it on the
 * thing in `slot` (see FNB_SOURCE_PROPERTY). The name is 1 to 255 bytes. */
uint64_t fnb_property(FnbWriter *writer, uint32_t slot, const char *name, size_t length);

/* Adds one instruction with its operands. */
void fnb_emit(FnbWriter *writer, uint16_t opcode, uint16_t flags, const uint64_t *operands,
              size_t count);

/* How many instructions have been added, and a way to set the flags of
 * one of them once more is known about it. */
size_t fnb_instruction_count(const FnbWriter *writer);
void fnb_set_flags(FnbWriter *writer, size_t instruction, uint16_t flags);

/* Builds the file into a new buffer the caller frees. Returns false when
 * the writer ran out of memory or the program is too large. */
bool fnb_finish(FnbWriter *writer, uint8_t **bytes, size_t *length);

/* What REQUEST holds, in this order; REQUEST_INTO has the reply's slot
 * before it. */
#define FNB_REQUEST_METHOD 0  /* one of the methods below */
#define FNB_REQUEST_BODY 1    /* 0 for none, or the type code of the slot that follows:
                                 text, a thing or a group */
#define FNB_REQUEST_HEADERS 3 /* 0 for none, or 1 and a thing's slot */
#define FNB_REQUEST_TIMEOUT 5 /* one of the kinds below, and its value */
#define FNB_REQUEST_ADDRESS 7 /* one of the kinds below, and the address */
#define FNB_REQUEST_OPERANDS 9 /* the fewest a request has */

#define FNB_METHOD_GET 1
#define FNB_METHOD_POST 2
#define FNB_METHOD_PUT 3
#define FNB_METHOD_PATCH 4
#define FNB_METHOD_DELETE 5
#define FNB_METHOD_HEAD 6
#define FNB_METHOD_OPTIONS 7

#define FNB_TIMEOUT_DEFAULT 0  /* 30 seconds; its value is 0 */
#define FNB_TIMEOUT_CONSTANT 1 /* seconds, from 1 to 86400 */
#define FNB_TIMEOUT_SLOT 2     /* an integer slot */
#define FNB_TIMEOUT_MOST 86400

#define FNB_ADDRESS_PARTS 0 /* text parts follow, as PRINT_TEXT_PARTS has them: the first
                               is a constant that starts with http:// or https://, and a
                               slot's value is percent-encoded where it stands */
#define FNB_ADDRESS_SLOT 1  /* a text slot, used as it is */
#define FNB_ADDRESS_ENV 2   /* the name of an environment variable */

/* How many bytes of `text` are `http://` or `https://`, ignoring case: 7,
 * 8, or 0 when it starts with neither. */
size_t fnb_address_scheme(const char *text, size_t length);
/* The method a word names, ignoring case, or 0; and a method's word. */
unsigned fnb_method(const char *word, size_t length);
const char *fnb_method_word(unsigned method);

/* How OPEN_PORT_SECURE holds a path. */
#define FNB_PATH_CONSTANT 0 /* text among the constants */
#define FNB_PATH_SLOT 1     /* a text slot */
#define FNB_PATH_ENV 2      /* the name of an environment variable */

/* ---- Loading (specification.md 5.5) ---- */

/* The slots a random value's operand reads (see FNB_SOURCE_RANDOM): how
 * many, with each in `slots`. */
size_t fnb_random_slots(uint64_t operand, uint32_t slots[2]);


#include "diag.h"

/* A verified .fnb file. It points into the bytes it was loaded from. */
typedef struct {
    const uint8_t *bytes;
    size_t length;
    uint32_t highest_id;
    size_t instruction_count;
    size_t instructions; /* offsets into bytes */
    size_t operands;
    size_t operand_count;
    size_t constants;
    size_t constant_bytes;
} FnbProgram;

typedef struct {
    uint16_t opcode;
    uint16_t flags;
    size_t operand_count;
    const uint8_t *operands;
} FnbInstruction;

/* Checks every byte of a .fnb file. Returns false, after adding the first
 * problem to `out`, when the file must not be compiled. */
bool fnb_load(const char *file, const uint8_t *bytes, size_t length, FnbProgram *program,
              Diagnostics *out);

/* Instruction `index` of a loaded program, and one of its operands. */
FnbInstruction fnb_instruction(const FnbProgram *program, size_t index);
uint64_t fnb_operand(const FnbInstruction *instruction, size_t index);

/* The text a packed text constant names; it has no terminator. */
const char *fnb_constant_text(const FnbProgram *program, uint64_t packed, size_t *length);
/* The 8 bytes of a number kept among the constants at `at`, as fnb_number
 * stored them. */
uint64_t fnb_constant_number(const FnbProgram *program, uint64_t at);
/* Whether a property can have this name: one word of letters, digits, `_`
 * and `-` that starts with a letter or `_`, and is none of the words a
 * condition or a read is built from. Bytes past ASCII count as letters. A
 * path of such names with dots between, outermost first, counts too. */
bool fnb_property_word(const char *name, size_t length);
/* The name a property operand carries, once the loader has checked it;
 * the thing's slot is the operand's high half. */
const char *fnb_property_name(const FnbProgram *program, uint64_t operand, size_t *length);

/* An opcode's name, such as "MEMORY_SET_INTEGER", or NULL for none. */
const char *fnb_opcode_name(uint16_t opcode);

/* What an instruction does with a slot. */
typedef enum { FNB_USE_READ, FNB_USE_WRITE, FNB_USE_ASSIGN, FNB_USE_RELEASE } FnbUse;

/* Whether the instruction reads a property of the request, and whether
 * `name` can be the name of a header or a parameter. */
bool fnb_reads_request(uint16_t opcode, uint16_t flags, const uint64_t *operands, size_t count);
/* Whether it reads the message or the line of the failure an ON_ERROR runs
 * for (3.22). */
bool fnb_reads_error(uint16_t opcode, uint16_t flags, const uint64_t *operands, size_t count);
bool fnb_request_name(const char *name, size_t length);

/* Calls `visit` for each slot an instruction reads or changes. The slots
 * LOCK and UNLOCK name aren't uses. */
void fnb_slot_uses(uint16_t opcode, uint16_t flags, const uint64_t *operands, size_t count,
                   void (*visit)(void *context, uint32_t slot, FnbUse use), void *context);

#endif
