/* Loading and verifying .fnb files (specification.md 5.5). */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "contexts.h"
#include "flow.h"
#include "borrows.h"
#include "fnb.h"
#include "routes.h"

typedef enum {
    FORM_ASSIGN,        /* a slot, which gets the opcode's type */
    FORM_SLOT,          /* a slot of the opcode's type */
    FORM_RELEASE,       /* a slot of any type, which stops being assigned */
    FORM_SLOT_VALUE,    /* a target slot, then a slot or a constant */
    FORM_TEXT_CONSTANT, /* a text constant */
    FORM_PARTS,         /* pairs of operands, one pair per text part */
    FORM_SLOT_PARTS,    /* a target text slot, then the pairs */
    FORM_WRITE,         /* a file slot or a path constant, then the slot to write */
    FORM_SLOT_CONSTANT, /* a slot of the opcode's type, then a text constant */
    FORM_CONDITIONS,    /* three operands per condition, and a block opens */
    FORM_NONE,          /* no operands: ELSE, END and NONBLOCKING */
    FORM_WAIT,          /* the index of a NONBLOCKING instruction */
    FORM_SLOTS,         /* one or more slots of any type: LOCK and UNLOCK */
    FORM_NUMBER,        /* a whole number: an integer slot, a constant, or text read
                           from the environment or the request */
    FORM_NAME_VALUE,    /* a name as a text constant, then a text value */
    FORM_FOR_EACH,      /* a group, then the slots the loop gives the item and its index */
    FORM_PROPERTY,      /* a property of a thing, then the value it takes */
    FORM_SLOT_PROPERTY, /* a slot, then the property it is filled from */
    FORM_PLACE,         /* a thing's slot, a group of things, and a place in it */
    FORM_POSITION,      /* an integer slot, a group of things, and a thing's slot */
    FORM_LOOP,          /* the index of a WHILE or FOR_EACH instruction */
    FORM_TEXT_VALUE,    /* text: a text slot, a constant, or a source */
    FORM_CONNECT,       /* text as FORM_TEXT_VALUE has it, then a count from 1 to 1000 */
    FORM_SECURE_PORT,   /* a number as FORM_NUMBER has it, then two paths, each a kind
                           and a value */
    FORM_REQUEST,       /* a request to another server (see FNB_REQUEST_METHOD) */
    FORM_ATTEMPT,       /* the index of an ATTEMPT instruction */
    FORM_SLOT_ATTEMPT   /* a slot, then the index of an ATTEMPT instruction */
} OperandForm;

typedef struct {
    uint16_t opcode;
    const char *name;
    OperandForm form;
    uint8_t target; /* the type of the slot the instruction works on */
    uint8_t value;  /* FORM_SLOT_VALUE: the type of its value */
    uint16_t flags; /* the flags it may set */
    uint16_t use;   /* what its file slot must be opened for */
} OpcodeInfo;

#define CONSTANT FNB_VALUE_CONSTANT
#define WIDEN FNB_VALUE_WIDEN
#define ENV FNB_VALUE_SOURCE_MASK /* its text value may come from the environment or the
                                    request being answered */

static const OpcodeInfo opcodes[] = {
    {OP_MEMORY_ASSIGN + FNB_TEXT, "MEMORY_ASSIGN_TEXT", FORM_ASSIGN, FNB_TEXT, 0, 0, 0},
    {OP_MEMORY_ASSIGN + FNB_INTEGER, "MEMORY_ASSIGN_INTEGER", FORM_ASSIGN, FNB_INTEGER, 0, 0, 0},
    {OP_MEMORY_ASSIGN + FNB_DECIMAL, "MEMORY_ASSIGN_DECIMAL", FORM_ASSIGN, FNB_DECIMAL, 0, 0, 0},
    {OP_MEMORY_ASSIGN + FNB_BOOLEAN, "MEMORY_ASSIGN_BOOLEAN", FORM_ASSIGN, FNB_BOOLEAN, 0, 0, 0},

    {OP_MEMORY_ASSIGN + FNB_FILE, "MEMORY_ASSIGN_FILE", FORM_ASSIGN, FNB_FILE, 0, FNB_FILE_USES,
     0},
    {OP_MEMORY_SET_FILE, "MEMORY_SET_FILE", FORM_SLOT_VALUE, FNB_FILE, FNB_FILE, CONSTANT, 0},
    {OP_CONVERT_PAIR(FNB_TEXT, FNB_FILE), "CONVERT_TEXT_TO_FILE", FORM_SLOT_VALUE, FNB_FILE,
     FNB_TEXT, CONSTANT | ENV, 0},
    {OP_CONVERT_PAIR(FNB_FILE, FNB_TEXT), "CONVERT_FILE_TO_TEXT", FORM_SLOT_VALUE, FNB_TEXT,
     FNB_FILE, 0, FNB_FILE_READ},
    {OP_FILE_AS(FNB_WRITE, FNB_TEXT), "WRITE_TEXT", FORM_WRITE, 0, FNB_TEXT, CONSTANT,
     FNB_FILE_WRITE},
    {OP_FILE_AS(FNB_WRITE, FNB_INTEGER), "WRITE_INTEGER", FORM_WRITE, 0, FNB_INTEGER, CONSTANT,
     FNB_FILE_WRITE},
    {OP_FILE_AS(FNB_WRITE, FNB_DECIMAL), "WRITE_DECIMAL", FORM_WRITE, 0, FNB_DECIMAL, CONSTANT,
     FNB_FILE_WRITE},
    {OP_FILE_AS(FNB_WRITE, FNB_BOOLEAN), "WRITE_BOOLEAN", FORM_WRITE, 0, FNB_BOOLEAN, CONSTANT,
     FNB_FILE_WRITE},
    {OP_FILE_AS(FNB_APPEND, FNB_TEXT), "APPEND_TEXT", FORM_WRITE, 0, FNB_TEXT, CONSTANT,
     FNB_FILE_APPEND},
    {OP_FILE_AS(FNB_APPEND, FNB_INTEGER), "APPEND_INTEGER", FORM_WRITE, 0, FNB_INTEGER,
     CONSTANT, FNB_FILE_APPEND},
    {OP_FILE_AS(FNB_APPEND, FNB_DECIMAL), "APPEND_DECIMAL", FORM_WRITE, 0, FNB_DECIMAL,
     CONSTANT, FNB_FILE_APPEND},
    {OP_FILE_AS(FNB_APPEND, FNB_BOOLEAN), "APPEND_BOOLEAN", FORM_WRITE, 0, FNB_BOOLEAN,
     CONSTANT, FNB_FILE_APPEND},
    {OP_READ_FILE_TEXT, "READ_FILE_TEXT", FORM_SLOT_CONSTANT, FNB_TEXT, 0, 0, 0},
    {OP_MEMORY_SET_TEXT, "MEMORY_SET_TEXT", FORM_SLOT_VALUE, FNB_TEXT, FNB_TEXT, CONSTANT | ENV, 0},
    {OP_MEMORY_SET_TEXT_PARTS, "MEMORY_SET_TEXT_PARTS", FORM_SLOT_PARTS, FNB_TEXT, 0, 0, 0},
    {OP_MEMORY_SET_INTEGER, "MEMORY_SET_INTEGER", FORM_SLOT_VALUE, FNB_INTEGER, FNB_INTEGER,
     CONSTANT, 0},
    {OP_MEMORY_SET_DECIMAL, "MEMORY_SET_DECIMAL", FORM_SLOT_VALUE, FNB_DECIMAL, FNB_DECIMAL,
     CONSTANT, 0},
    {OP_MEMORY_SET_BOOLEAN, "MEMORY_SET_BOOLEAN", FORM_SLOT_VALUE, FNB_BOOLEAN, FNB_BOOLEAN,
     CONSTANT, 0},

    /* The conversion table of specification.md 3.4, for the types built so far. */
    {OP_CONVERT_PAIR(FNB_TEXT, FNB_INTEGER), "CONVERT_TEXT_TO_INTEGER", FORM_SLOT_VALUE,
     FNB_INTEGER, FNB_TEXT, CONSTANT | ENV, 0},
    {OP_CONVERT_PAIR(FNB_TEXT, FNB_DECIMAL), "CONVERT_TEXT_TO_DECIMAL", FORM_SLOT_VALUE,
     FNB_DECIMAL, FNB_TEXT, CONSTANT | ENV, 0},
    {OP_CONVERT_PAIR(FNB_TEXT, FNB_BOOLEAN), "CONVERT_TEXT_TO_BOOLEAN", FORM_SLOT_VALUE,
     FNB_BOOLEAN, FNB_TEXT, CONSTANT | ENV, 0},
    {OP_CONVERT_PAIR(FNB_INTEGER, FNB_TEXT), "CONVERT_INTEGER_TO_TEXT", FORM_SLOT_VALUE,
     FNB_TEXT, FNB_INTEGER, CONSTANT, 0},
    {OP_CONVERT_PAIR(FNB_INTEGER, FNB_DECIMAL), "CONVERT_INTEGER_TO_DECIMAL", FORM_SLOT_VALUE,
     FNB_DECIMAL, FNB_INTEGER, CONSTANT, 0},
    {OP_CONVERT_PAIR(FNB_DECIMAL, FNB_TEXT), "CONVERT_DECIMAL_TO_TEXT", FORM_SLOT_VALUE,
     FNB_TEXT, FNB_DECIMAL, CONSTANT, 0},
    {OP_CONVERT_PAIR(FNB_DECIMAL, FNB_INTEGER), "CONVERT_DECIMAL_TO_INTEGER", FORM_SLOT_VALUE,
     FNB_INTEGER, FNB_DECIMAL, CONSTANT, 0},
    {OP_CONVERT_PAIR(FNB_BOOLEAN, FNB_TEXT), "CONVERT_BOOLEAN_TO_TEXT", FORM_SLOT_VALUE,
     FNB_TEXT, FNB_BOOLEAN, CONSTANT, 0},

    {OP_PRINT_TEXT, "PRINT_TEXT", FORM_SLOT, FNB_TEXT, 0, ENV, 0},
    {OP_PRINT_TEXT_CONSTANT, "PRINT_TEXT_CONSTANT", FORM_TEXT_CONSTANT, 0, 0, 0, 0},
    {OP_PRINT_TEXT_PARTS, "PRINT_TEXT_PARTS", FORM_PARTS, 0, 0, 0, 0},
    {OP_PRINT_INTEGER, "PRINT_INTEGER", FORM_SLOT, FNB_INTEGER, 0, 0, 0},
    {OP_PRINT_DECIMAL, "PRINT_DECIMAL", FORM_SLOT, FNB_DECIMAL, 0, 0, 0},
    {OP_PRINT_BOOLEAN, "PRINT_BOOLEAN", FORM_SLOT, FNB_BOOLEAN, 0, 0, 0},

    {OP_MEMORY_FREE, "MEMORY_FREE", FORM_RELEASE, 0, 0, 0, 0},
    {OP_MEMORY_CLEAR, "MEMORY_CLEAR", FORM_RELEASE, 0, 0, 0, 0},

    {OP_IF, "IF", FORM_CONDITIONS, 0, 0, 0, 0},
    {OP_WHILE, "WHILE", FORM_CONDITIONS, 0, 0, 0, 0},
    {OP_ELSE, "ELSE", FORM_NONE, 0, 0, 0, 0},
    {OP_END, "END", FORM_NONE, 0, 0, 0, 0},
    {OP_ADD_INTEGER, "ADD_INTEGER", FORM_SLOT_VALUE, FNB_INTEGER, FNB_INTEGER, CONSTANT, 0},
    {OP_ADD_DECIMAL, "ADD_DECIMAL", FORM_SLOT_VALUE, FNB_DECIMAL, FNB_DECIMAL,
     CONSTANT | WIDEN, 0},
    {OP_SUBTRACT_INTEGER, "SUBTRACT_INTEGER", FORM_SLOT_VALUE, FNB_INTEGER, FNB_INTEGER,
     CONSTANT, 0},
    {OP_SUBTRACT_DECIMAL, "SUBTRACT_DECIMAL", FORM_SLOT_VALUE, FNB_DECIMAL, FNB_DECIMAL,
     CONSTANT | WIDEN, 0},
    {OP_MULTIPLY_INTEGER, "MULTIPLY_INTEGER", FORM_SLOT_VALUE, FNB_INTEGER, FNB_INTEGER,
     CONSTANT, 0},
    {OP_MULTIPLY_DECIMAL, "MULTIPLY_DECIMAL", FORM_SLOT_VALUE, FNB_DECIMAL, FNB_DECIMAL,
     CONSTANT | WIDEN, 0},
    {OP_DIVIDE_INTEGER, "DIVIDE_INTEGER", FORM_SLOT_VALUE, FNB_INTEGER, FNB_INTEGER, CONSTANT, 0},
    {OP_DIVIDE_DECIMAL, "DIVIDE_DECIMAL", FORM_SLOT_VALUE, FNB_DECIMAL, FNB_DECIMAL,
     CONSTANT | WIDEN, 0},

    {OP_READ_INPUT + FNB_TEXT, "READ_INPUT_TEXT", FORM_SLOT, FNB_TEXT, 0, 0, 0},
    {OP_READ_INPUT + FNB_INTEGER, "READ_INPUT_INTEGER", FORM_SLOT, FNB_INTEGER, 0, 0, 0},
    {OP_READ_INPUT + FNB_DECIMAL, "READ_INPUT_DECIMAL", FORM_SLOT, FNB_DECIMAL, 0, 0, 0},
    {OP_READ_INPUT + FNB_BOOLEAN, "READ_INPUT_BOOLEAN", FORM_SLOT, FNB_BOOLEAN, 0, 0, 0},

    {OP_FOR_EACH, "FOR_EACH", FORM_FOR_EACH, 0, 0, FNB_GROUP_ITEM_MASK, 0},
    {OP_STOP_LOOP, "STOP_LOOP", FORM_LOOP, 0, 0, 0, 0},
    {OP_MEMORY_ASSIGN + FNB_GROUP, "MEMORY_ASSIGN_GROUP", FORM_ASSIGN, FNB_GROUP, 0,
     FNB_GROUP_ITEM_MASK, 0},
    {OP_PRINT_GROUP, "PRINT_GROUP", FORM_SLOT, FNB_GROUP, 0, 0, 0},
    {OP_GROUP_ADD + FNB_TEXT, "GROUP_ADD_TEXT", FORM_SLOT_VALUE, FNB_GROUP, FNB_TEXT,
     CONSTANT | ENV, 0},
    {OP_GROUP_ADD + FNB_INTEGER, "GROUP_ADD_INTEGER", FORM_SLOT_VALUE, FNB_GROUP, FNB_INTEGER,
     CONSTANT, 0},
    {OP_GROUP_ADD + FNB_DECIMAL, "GROUP_ADD_DECIMAL", FORM_SLOT_VALUE, FNB_GROUP, FNB_DECIMAL,
     CONSTANT, 0},
    {OP_GROUP_ADD + FNB_BOOLEAN, "GROUP_ADD_BOOLEAN", FORM_SLOT_VALUE, FNB_GROUP, FNB_BOOLEAN,
     CONSTANT, 0},
    {OP_GROUP_ADD + FNB_THING, "GROUP_ADD_THING", FORM_SLOT_VALUE, FNB_GROUP, FNB_THING, 0, 0},
    {OP_GROUP_INDEX, "GROUP_INDEX", FORM_PLACE, FNB_THING, 0, CONSTANT, 0},
    {OP_GROUP_EXTRACT, "GROUP_EXTRACT", FORM_PLACE, FNB_THING, 0, CONSTANT, 0},
    {OP_GROUP_POSITION, "GROUP_POSITION", FORM_POSITION, FNB_INTEGER, 0, 0, 0},
    {OP_GROUP_REMOVE, "GROUP_REMOVE", FORM_SLOT_VALUE, FNB_GROUP, FNB_INTEGER, CONSTANT, 0},
    {OP_GROUP_COUNT, "GROUP_COUNT", FORM_SLOT_VALUE, FNB_INTEGER, FNB_GROUP, 0, 0},

    {OP_MEMORY_ASSIGN + FNB_THING, "MEMORY_ASSIGN_THING", FORM_ASSIGN, FNB_THING, 0, 0, 0},
    {OP_PRINT_THING, "PRINT_THING", FORM_SLOT, FNB_THING, 0, 0, 0},
    {OP_SET_PROPERTY + FNB_TEXT, "SET_PROPERTY_TEXT", FORM_PROPERTY, FNB_THING, FNB_TEXT,
     CONSTANT | ENV, 0},
    {OP_SET_PROPERTY + FNB_INTEGER, "SET_PROPERTY_INTEGER", FORM_PROPERTY, FNB_THING,
     FNB_INTEGER, CONSTANT, 0},
    {OP_SET_PROPERTY + FNB_DECIMAL, "SET_PROPERTY_DECIMAL", FORM_PROPERTY, FNB_THING,
     FNB_DECIMAL, CONSTANT, 0},
    {OP_SET_PROPERTY + FNB_BOOLEAN, "SET_PROPERTY_BOOLEAN", FORM_PROPERTY, FNB_THING,
     FNB_BOOLEAN, CONSTANT, 0},
    {OP_SET_PROPERTY + FNB_THING, "SET_PROPERTY_THING", FORM_PROPERTY, FNB_THING, FNB_THING, 0,
     0},
    {OP_SET_PROPERTY + FNB_GROUP, "SET_PROPERTY_GROUP", FORM_PROPERTY, FNB_THING, FNB_GROUP, 0,
     0},
    {OP_GET_PROPERTY + FNB_THING, "GET_PROPERTY_THING", FORM_SLOT_PROPERTY, FNB_THING, 0, 0, 0},
    {OP_GET_PROPERTY + FNB_GROUP, "GET_PROPERTY_GROUP", FORM_SLOT_PROPERTY, FNB_GROUP, 0, 0, 0},
    {OP_CONVERT_PAIR(FNB_TEXT, FNB_THING), "CONVERT_TEXT_TO_THING", FORM_SLOT_VALUE, FNB_THING,
     FNB_TEXT, CONSTANT | ENV, 0},
    {OP_CONVERT_PAIR(FNB_TEXT, FNB_GROUP), "CONVERT_TEXT_TO_GROUP", FORM_SLOT_VALUE, FNB_GROUP,
     FNB_TEXT, CONSTANT | ENV, 0},
    {OP_CONVERT_PAIR(FNB_THING, FNB_TEXT), "CONVERT_THING_TO_TEXT", FORM_SLOT_VALUE, FNB_TEXT,
     FNB_THING, 0, 0},
    {OP_CONVERT_PAIR(FNB_GROUP, FNB_TEXT), "CONVERT_GROUP_TO_TEXT", FORM_SLOT_VALUE, FNB_TEXT,
     FNB_GROUP, 0, 0},
    {OP_RESPOND_THING, "RESPOND_THING", FORM_SLOT, FNB_THING, 0, 0, 0},
    {OP_RESPOND_GROUP, "RESPOND_GROUP", FORM_SLOT, FNB_GROUP, 0, 0, 0},

    {OP_NONBLOCKING, "NONBLOCKING", FORM_NONE, 0, 0, 0, 0},
    {OP_WAIT, "WAIT", FORM_WAIT, 0, 0, 0, 0},
    {OP_LOCK, "LOCK", FORM_SLOTS, 0, 0, 0, 0},
    {OP_UNLOCK, "UNLOCK", FORM_SLOTS, 0, 0, 0, 0},

    {OP_OPEN_PORT, "OPEN_PORT", FORM_NUMBER, 0, 0, CONSTANT | ENV, 0},
    {OP_ON_REQUEST, "ON_REQUEST", FORM_NONE, 0, 0, 0, 0},
    {OP_ON_ROUTE, "ON_ROUTE", FORM_TEXT_CONSTANT, 0, 0, 0, 0},
    {OP_USE_ROUTE, "USE_ROUTE", FORM_NONE, 0, 0, 0, 0},
    {OP_SET_STATUS, "SET_STATUS", FORM_NUMBER, 0, 0, CONSTANT | ENV, 0},
    {OP_OPEN_PORT_SECURE, "OPEN_PORT_SECURE", FORM_SECURE_PORT, 0, 0, CONSTANT | ENV, 0},
    {OP_SET_HEADER, "SET_HEADER", FORM_NAME_VALUE, 0, 0, CONSTANT | ENV, 0},
    {OP_RESPOND_TEXT, "RESPOND_TEXT", FORM_SLOT, FNB_TEXT, 0, ENV, 0},
    {OP_RESPOND_TEXT_CONSTANT, "RESPOND_TEXT_CONSTANT", FORM_TEXT_CONSTANT, 0, 0, 0, 0},
    {OP_RESPOND_TEXT_PARTS, "RESPOND_TEXT_PARTS", FORM_PARTS, 0, 0, 0, 0},
    {OP_RESPOND_INTEGER, "RESPOND_INTEGER", FORM_SLOT, FNB_INTEGER, 0, 0, 0},
    {OP_RESPOND_DECIMAL, "RESPOND_DECIMAL", FORM_SLOT, FNB_DECIMAL, 0, 0, 0},
    {OP_RESPOND_BOOLEAN, "RESPOND_BOOLEAN", FORM_SLOT, FNB_BOOLEAN, 0, 0, 0},
    {OP_RESPOND_FILE, "RESPOND_FILE", FORM_TEXT_CONSTANT, 0, 0, 0, 0},
    {OP_RESPOND_STATUS, "RESPOND_STATUS", FORM_NUMBER, 0, 0, CONSTANT | ENV, 0},

    {OP_CONNECT_SQLITE, "CONNECT_SQLITE", FORM_TEXT_VALUE, 0, 0, CONSTANT | ENV, 0},
    {OP_CONNECT_POSTGRES, "CONNECT_POSTGRES", FORM_CONNECT, 0, 0, CONSTANT | ENV, 0},
    {OP_DISCONNECT, "DISCONNECT", FORM_NONE, 0, 0, 0, 0},
    {OP_REQUEST, "REQUEST", FORM_REQUEST, 0, 0, 0, 0},
    {OP_REQUEST_INTO, "REQUEST_INTO", FORM_REQUEST, FNB_THING, 0, 0, 0},
    {OP_QUERY, "QUERY", FORM_PARTS, 0, 0, 0, 0},
    {OP_QUERY_ROWS, "QUERY_ROWS", FORM_SLOT_PARTS, FNB_GROUP, 0, 0, 0},
    {OP_UNSAFE_QUERY, "UNSAFE_QUERY", FORM_PARTS, 0, 0, 0, 0},
    {OP_UNSAFE_QUERY_ROWS, "UNSAFE_QUERY_ROWS", FORM_SLOT_PARTS, FNB_GROUP, 0, 0, 0},
    {OP_CHANGED_ROWS, "CHANGED_ROWS", FORM_SLOT, FNB_INTEGER, 0, 0, 0},

    {OP_ATTEMPT, "ATTEMPT", FORM_NONE, 0, 0, 0, 0},
    {OP_ON_ERROR, "ON_ERROR", FORM_NONE, 0, 0, 0, 0},
    {OP_ATTEMPT_MESSAGE, "ATTEMPT_MESSAGE", FORM_SLOT_ATTEMPT, FNB_TEXT, 0, 0, 0},
    {OP_ATTEMPT_LINE, "ATTEMPT_LINE", FORM_SLOT_ATTEMPT, FNB_INTEGER, 0, 0, 0},
    {OP_PRINT_ATTEMPT_MESSAGE, "PRINT_ATTEMPT_MESSAGE", FORM_ATTEMPT, 0, 0, 0, 0},
    {OP_PRINT_ATTEMPT_LINE, "PRINT_ATTEMPT_LINE", FORM_ATTEMPT, 0, 0, 0, 0},
};

static const OpcodeInfo *info_of(uint16_t opcode)
{
    for (size_t i = 0; i < sizeof opcodes / sizeof opcodes[0]; i++) {
        if (opcodes[i].opcode == opcode) {
            return &opcodes[i];
        }
    }
    return NULL;
}

const char *fnb_opcode_name(uint16_t opcode)
{
    const OpcodeInfo *info = info_of(opcode);
    return info != NULL ? info->name : NULL;
}

size_t fnb_random_slots(uint64_t operand, uint32_t slots[2])
{
    size_t count = 0;
    if (operand & FNB_RANDOM_FIRST_SLOT) {
        slots[count++] = (uint32_t)((operand >> FNB_RANDOM_FIRST_SHIFT) & FNB_RANDOM_BOUND_MASK);
    }
    if (operand & FNB_RANDOM_SECOND_SLOT) {
        slots[count++] = (uint32_t)(operand & FNB_RANDOM_BOUND_MASK);
    }
    return count;
}

void fnb_slot_uses(uint16_t opcode, uint16_t flags, const uint64_t *operands, size_t count,
                   void (*visit)(void *context, uint32_t slot, FnbUse use), void *context)
{
    const OpcodeInfo *info = info_of(opcode);
    if (info == NULL || count == 0) {
        return;
    }
    bool named = (flags & ENV) != 0; /* the value is an environment variable's name */
    size_t parts = count;            /* where text parts begin */
    unsigned from = (unsigned)(flags & ENV) >> FNB_VALUE_SOURCE_SHIFT;
    if (from == FNB_SOURCE_PROPERTY || from == FNB_SOURCE_RANDOM) {
        /* The value is a property, which reads the thing it belongs to, or
         * a random value, which reads the slots that bound it. */
        size_t at = info->form == FORM_SLOT || info->form == FORM_NUMBER ||
                            info->form == FORM_TEXT_VALUE || info->form == FORM_CONNECT ||
                            info->form == FORM_SECURE_PORT
                        ? 0
                        : 1;
        uint32_t bounds[2];
        if (at < count && from == FNB_SOURCE_PROPERTY) {
            visit(context, (uint32_t)(operands[at] >> 32), FNB_USE_READ);
        } else if (at < count) {
            for (size_t i = 0, n = fnb_random_slots(operands[at], bounds); i < n; i++) {
                visit(context, bounds[i], FNB_USE_READ);
            }
        }
    }
    switch (info->form) {
    case FORM_ASSIGN:
        visit(context, (uint32_t)operands[0], FNB_USE_ASSIGN);
        break;
    case FORM_RELEASE:
        visit(context, (uint32_t)operands[0], FNB_USE_RELEASE);
        break;
    case FORM_SLOT:
        if (!named) {
            /* READ_INPUT and CHANGED_ROWS give the slot its value. */
            bool gives = (opcode & 0xFF00) == OP_READ_INPUT || opcode == OP_CHANGED_ROWS;
            visit(context, (uint32_t)operands[0], gives ? FNB_USE_WRITE : FNB_USE_READ);
        }
        break;
    case FORM_SLOT_VALUE:
        visit(context, (uint32_t)operands[0], FNB_USE_WRITE);
        if (count > 1 && !named && !(flags & CONSTANT)) {
            visit(context, (uint32_t)operands[1], FNB_USE_READ);
        }
        break;
    case FORM_PARTS:
        parts = 0;
        break;
    case FORM_SLOT_PARTS:
        visit(context, (uint32_t)operands[0], FNB_USE_WRITE);
        parts = 1;
        break;
    case FORM_WRITE:
        if (!(flags & CONSTANT)) {
            visit(context, (uint32_t)operands[0], FNB_USE_WRITE); /* the handle moves on */
        }
        if (count > 1) {
            visit(context, (uint32_t)operands[1], FNB_USE_READ);
        }
        break;
    case FORM_SLOT_CONSTANT:
        visit(context, (uint32_t)operands[0], FNB_USE_WRITE);
        break;
    case FORM_NUMBER:
    case FORM_TEXT_VALUE:
    case FORM_CONNECT:
    case FORM_SECURE_PORT:
        if (!named && !(flags & CONSTANT)) {
            visit(context, (uint32_t)operands[0], FNB_USE_READ);
        }
        for (size_t i = 1; info->form == FORM_SECURE_PORT && i + 1 < count; i += 2) {
            if (operands[i] == FNB_PATH_SLOT) {
                visit(context, (uint32_t)operands[i + 1], FNB_USE_READ);
            }
        }
        break;
    case FORM_SLOT_ATTEMPT:
        if (count > 0) {
            visit(context, (uint32_t)operands[0], FNB_USE_WRITE);
        }
        break;
    case FORM_REQUEST: {
        size_t at = opcode == OP_REQUEST_INTO ? 1 : 0;
        if (count < at + FNB_REQUEST_OPERANDS) {
            break;
        }
        if (at == 1) {
            visit(context, (uint32_t)operands[0], FNB_USE_WRITE);
        }
        if (operands[at + FNB_REQUEST_BODY] != 0) {
            visit(context, (uint32_t)operands[at + FNB_REQUEST_BODY + 1], FNB_USE_READ);
        }
        if (operands[at + FNB_REQUEST_HEADERS] != 0) {
            visit(context, (uint32_t)operands[at + FNB_REQUEST_HEADERS + 1], FNB_USE_READ);
        }
        if (operands[at + FNB_REQUEST_TIMEOUT] == FNB_TIMEOUT_SLOT) {
            visit(context, (uint32_t)operands[at + FNB_REQUEST_TIMEOUT + 1], FNB_USE_READ);
        }
        if (operands[at + FNB_REQUEST_ADDRESS] == FNB_ADDRESS_SLOT) {
            visit(context, (uint32_t)operands[at + FNB_REQUEST_ADDRESS + 1], FNB_USE_READ);
        } else if (operands[at + FNB_REQUEST_ADDRESS] == FNB_ADDRESS_PARTS) {
            parts = at + FNB_REQUEST_ADDRESS + 1;
        }
        break;
    }
    case FORM_ATTEMPT:
        break;
    case FORM_SLOT_PROPERTY:
        if (count == 2) {
            visit(context, (uint32_t)operands[0], FNB_USE_WRITE);
            visit(context, (uint32_t)(operands[1] >> 32), FNB_USE_READ);
        }
        break;
    case FORM_PLACE:
        if (count == 3) {
            visit(context, (uint32_t)operands[0], FNB_USE_WRITE);
            visit(context, (uint32_t)operands[1],
                  opcode == OP_GROUP_EXTRACT ? FNB_USE_WRITE : FNB_USE_READ);
            if (!(flags & CONSTANT)) {
                visit(context, (uint32_t)operands[2], FNB_USE_READ);
            }
        }
        break;
    case FORM_POSITION:
        if (count == 3) {
            visit(context, (uint32_t)operands[0], FNB_USE_WRITE);
            visit(context, (uint32_t)operands[1], FNB_USE_READ);
            visit(context, (uint32_t)operands[2], FNB_USE_READ);
        }
        break;
    case FORM_PROPERTY:
        visit(context, (uint32_t)(operands[0] >> 32), FNB_USE_WRITE);
        if (count > 1 && !named && !(flags & CONSTANT)) {
            visit(context, (uint32_t)operands[1], FNB_USE_READ);
        }
        break;
    case FORM_FOR_EACH:
        if (count == 3) {
            visit(context, (uint32_t)operands[0], FNB_USE_READ);
            visit(context, (uint32_t)operands[1], FNB_USE_ASSIGN);
            visit(context, (uint32_t)operands[2], FNB_USE_ASSIGN);
        }
        break;
    case FORM_NAME_VALUE:
        if (count > 1 && !named && !(flags & CONSTANT)) {
            visit(context, (uint32_t)operands[1], FNB_USE_READ);
        }
        break;
    case FORM_CONDITIONS:
        for (size_t i = 0; i + 2 < count; i += FNB_CONDITION_OPERANDS) {
            uint64_t comparison = operands[i];
            if (comparison == OP_INPUT_REMAINS || comparison == OP_ENV_HAS ||
                comparison == OP_ATTEMPT_FAILED) {
                continue;
            }
            if (comparison == OP_HAS_PROPERTY || comparison == OP_IS_EMPTY) {
                visit(context,
                      (uint32_t)(comparison == OP_HAS_PROPERTY ? operands[i + 1] >> 32
                                                            : operands[i + 1]),
                      FNB_USE_READ);
                continue;
            }
            unsigned left_source = (unsigned)((comparison >> FNB_LEFT_SOURCE_SHIFT) & 0xF);
            unsigned right_source = (unsigned)((comparison >> FNB_RIGHT_SOURCE_SHIFT) & 0xF);
            uint32_t bounds[2];
            for (size_t side = 1; side <= 2; side++) {
                if ((side == 1 ? left_source : right_source) == FNB_SOURCE_RANDOM) {
                    for (size_t b = 0, n = fnb_random_slots(operands[i + side], bounds); b < n;
                         b++) {
                        visit(context, bounds[b], FNB_USE_READ);
                    }
                }
            }
            if (left_source == FNB_SOURCE_PROPERTY) {
                visit(context, (uint32_t)(operands[i + 1] >> 32), FNB_USE_READ);
            } else if (!(comparison & FNB_LEFT_CONSTANT) && left_source == 0) {
                visit(context, (uint32_t)operands[i + 1], FNB_USE_READ);
            }
            if (right_source == FNB_SOURCE_PROPERTY) {
                visit(context, (uint32_t)(operands[i + 2] >> 32), FNB_USE_READ);
            } else if (!(comparison & FNB_RIGHT_CONSTANT) && right_source == 0) {
                visit(context, (uint32_t)operands[i + 2], FNB_USE_READ);
            }
        }
        break;
    default:
        break;
    }
    for (size_t i = parts; i + 1 < count; i += 2) {
        if (operands[i] != FNB_PART_CONSTANT) {
            visit(context, (uint32_t)operands[i + 1], FNB_USE_READ);
        }
    }
}

/* Whether a value source is a property of the request being answered. */
static bool from_request(unsigned source)
{
    return source > FNB_SOURCE_ENV && source < FNB_SOURCE_PROPERTY;
}

/* Whether it is the message or the line of the failure an ON_ERROR runs for. */
static bool from_error(unsigned source)
{
    return source == FNB_SOURCE_ERROR_MESSAGE || source == FNB_SOURCE_ERROR_LINE;
}

bool fnb_reads_error(uint16_t opcode, uint16_t flags, const uint64_t *operands, size_t count)
{
    const OpcodeInfo *info = info_of(opcode);
    if (info == NULL) {
        return false;
    }
    if (info->form != FORM_CONDITIONS) {
        return from_error((flags & ENV) >> FNB_VALUE_SOURCE_SHIFT);
    }
    for (size_t i = 0; i + 2 < count; i += FNB_CONDITION_OPERANDS) {
        uint64_t comparison = operands[i];
        if (comparison != OP_INPUT_REMAINS && comparison != OP_ENV_HAS &&
            comparison != OP_HAS_PROPERTY && comparison != OP_IS_EMPTY &&
            comparison != OP_ATTEMPT_FAILED &&
            (from_error((unsigned)((comparison >> FNB_LEFT_SOURCE_SHIFT) & 0xF)) ||
             from_error((unsigned)((comparison >> FNB_RIGHT_SOURCE_SHIFT) & 0xF)))) {
            return true;
        }
    }
    return false;
}

bool fnb_reads_request(uint16_t opcode, uint16_t flags, const uint64_t *operands, size_t count)
{
    const OpcodeInfo *info = info_of(opcode);
    if (info == NULL) {
        return false;
    }
    if (info->form != FORM_CONDITIONS) {
        return from_request((flags & ENV) >> FNB_VALUE_SOURCE_SHIFT);
    }
    for (size_t i = 0; i + 2 < count; i += FNB_CONDITION_OPERANDS) {
        uint64_t comparison = operands[i];
        if (comparison != OP_INPUT_REMAINS && comparison != OP_ENV_HAS &&
            comparison != OP_HAS_PROPERTY && comparison != OP_IS_EMPTY &&
            comparison != OP_ATTEMPT_FAILED &&
            (from_request((unsigned)((comparison >> FNB_LEFT_SOURCE_SHIFT) & 0xF)) ||
             from_request((unsigned)((comparison >> FNB_RIGHT_SOURCE_SHIFT) & 0xF)))) {
            return true;
        }
    }
    return false;
}

/* The characters HTTP allows in a header's name; a parameter's name is
 * held to the same, which keeps both one plain word in source. */
bool fnb_request_name(const char *name, size_t length)
{
    for (size_t i = 0; i < length; i++) {
        char c = name[i];
        bool allowed = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                       (c != '\0' && strchr("!#$%&*+-.^_`|~", c) != NULL);
        if (!allowed) {
            return false;
        }
    }
    return length > 0;
}

bool fnb_property_word(const char *name, size_t length)
{
    static const char *const taken[] = {"and", "equals", "does", "greater", "less",
                                        "memory", "of", "has", "as", "to", "from"};
    if (length == 0 || length > 255) {
        return false;
    }
    /* A path is words with dots between, each a name of its own. */
    const char *dot = memchr(name, '.', length);
    if (dot != NULL) {
        size_t first = (size_t)(dot - name);
        return fnb_property_word(name, first) &&
               fnb_property_word(dot + 1, length - first - 1);
    }
    for (size_t i = 0; i < length; i++) {
        unsigned char c = (unsigned char)name[i];
        bool letter = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c >= 0x80;
        if (!letter && (i == 0 || !((c >= '0' && c <= '9') || c == '-'))) {
            return false;
        }
    }
    for (size_t i = 0; i < sizeof taken / sizeof taken[0]; i++) {
        size_t at = 0;
        while (at < length && taken[i][at] != '\0' &&
               (name[at] | 0x20) == taken[i][at]) {
            at++;
        }
        if (at == length && taken[i][at] == '\0') {
            return false;
        }
    }
    return true;
}

static uint64_t little(const uint8_t *at, size_t bytes)
{
    uint64_t value = 0;
    for (size_t i = 0; i < bytes; i++) {
        value |= (uint64_t)at[i] << (8 * i);
    }
    return value;
}

FnbInstruction fnb_instruction(const FnbProgram *program, size_t index)
{
    const uint8_t *at = program->bytes + program->instructions + index * FNB_INSTRUCTION_SIZE;
    FnbInstruction instruction;
    instruction.opcode = (uint16_t)little(at, 2);
    instruction.flags = (uint16_t)little(at + 2, 2);
    instruction.operand_count = (size_t)little(at + 8, 2);
    instruction.operands =
        program->bytes + program->operands + (size_t)little(at + 4, 4) * FNB_OPERAND_SIZE;
    return instruction;
}

uint64_t fnb_operand(const FnbInstruction *instruction, size_t index)
{
    return little(instruction->operands + index * FNB_OPERAND_SIZE, FNB_OPERAND_SIZE);
}

const char *fnb_property_name(const FnbProgram *program, uint64_t operand, size_t *length)
{
    const uint8_t *at = program->bytes + program->constants + (size_t)(operand & 0xFFFFFFFFu);
    *length = at[0];
    return (const char *)at + 1;
}

const char *fnb_constant_text(const FnbProgram *program, uint64_t packed, size_t *length)
{
    *length = (size_t)(packed >> 32);
    return (const char *)program->bytes + program->constants + (size_t)(packed & 0xFFFFFFFFu);
}

uint64_t fnb_constant_number(const FnbProgram *program, uint64_t at)
{
    return little(program->bytes + program->constants + (size_t)at, 8);
}

static const char *type_text(unsigned type)
{
    switch (type) {
    case FNB_TEXT:
        return "text";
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
        return "no type";
    }
}

/* Well-formed UTF-8: no stray or missing continuation bytes, no overlong
 * forms, no surrogates, nothing past U+10FFFF. */
static bool valid_utf8(const uint8_t *text, size_t length)
{
    size_t i = 0;
    while (i < length) {
        uint8_t lead = text[i];
        size_t extra;
        uint32_t least;
        uint32_t point;
        if (lead < 0x80) {
            i++;
            continue;
        } else if ((lead & 0xE0) == 0xC0) {
            extra = 1;
            least = 0x80;
            point = lead & 0x1Fu;
        } else if ((lead & 0xF0) == 0xE0) {
            extra = 2;
            least = 0x800;
            point = lead & 0x0Fu;
        } else if ((lead & 0xF8) == 0xF0) {
            extra = 3;
            least = 0x10000;
            point = lead & 0x07u;
        } else {
            return false;
        }
        if (i + extra >= length) {
            return false;
        }
        for (size_t k = 1; k <= extra; k++) {
            if ((text[i + k] & 0xC0) != 0x80) {
                return false;
            }
            point = (point << 6) | (text[i + k] & 0x3Fu);
        }
        if (point < least || point > 0x10FFFF || (point >= 0xD800 && point <= 0xDFFF)) {
            return false;
        }
        i += extra + 1;
    }
    return true;
}

typedef struct {
    const char *file;
    Diagnostics *out;
    const FnbProgram *program;
    size_t index; /* the instruction being checked */
    const OpcodeInfo *info;
    /* Each slot's state, by the rules phase 1 follows (3.9); an assigned
     * slot's tag is its type. It holds only slots the file's operands name,
     * so no slot number in a hostile file can make it large. */
    Flow flow;
    uint32_t conflict; /* a slot whose paths disagree; 0 for none */
    /* The blocks that are open, innermost last: what END closes, which
     * loop a STOP_LOOP may name, and which groups are being looped over. */
    struct OpenBlock *open;
    size_t open_count, open_capacity;
    Borrows borrows; /* the slots that show a thing some group holds (3.19) */
    /* The contexts the program runs in (3.15), and whether one of their
     * rules was broken: the first is reported, as everything here is. */
    Contexts contexts;
    bool context_failed;
    RouteSet routes; /* the paths of the ON_ROUTE blocks so far */
    uint64_t *operands; /* the instruction's operands, for the contexts */
    size_t operand_capacity;
    /* Every ATTEMPT read so far. */
    struct LoadedAttempt {
        size_t opened;  /* its instruction */
        size_t context; /* the context it sits in */
        bool closed;
    } *attempts;
    size_t attempt_count, attempt_capacity;
} Loader;

struct OpenBlock {
    enum { OPEN_IF, OPEN_WHILE, OPEN_FOR_EACH, OPEN_CONTEXT, OPEN_ATTEMPT } kind;
    size_t opened;     /* its instruction */
    size_t flow_depth; /* how many blocks the flow had open before it */
    uint32_t group, item, index; /* OPEN_FOR_EACH */
};

#define FAIL(l, ...)                                                                     \
    (diagnostics_add_plain((l)->out, __VA_ARGS__), false)

#define HERE "%s, instruction %lu: "

static bool open_block(Loader *l, int kind, uint32_t group, uint32_t item, uint32_t index)
{
    if (l->open_count == l->open_capacity) {
        size_t capacity = l->open_capacity ? l->open_capacity * 2 : 16;
        struct OpenBlock *open = realloc(l->open, capacity * sizeof *open);
        if (open == NULL) {
            l->out->out_of_memory = true;
            return false;
        }
        l->open = open;
        l->open_capacity = capacity;
    }
    struct OpenBlock *block = &l->open[l->open_count++];
    block->kind = kind;
    block->opened = l->index;
    block->flow_depth = flow_depth(&l->flow);
    block->group = group;
    block->item = item;
    block->index = index;
    return true;
}

/* A group may not change while a loop goes over it (3.19). */
static bool not_looped_over(Loader *l, uint32_t slot)
{
    for (size_t i = 0; i < l->open_count; i++) {
        if (l->open[i].kind == OPEN_FOR_EACH && l->open[i].group == slot) {
            return FAIL(l, HERE "memory %lu is being looped over, and can't change here.", l->file,
                        (unsigned long)l->index, (unsigned long)slot);
        }
    }
    return true;
}

/* GROUP_ADD and GROUP_REMOVE: what is added is what the group holds, and
 * no loop is going over the group. */
static bool group_takes(Loader *l, uint32_t slot)
{
    unsigned held = (flow_get(&l->flow, slot).tag >> FNB_GROUP_ITEM_SHIFT) & 0xF;
    if (l->info->opcode != OP_GROUP_REMOVE && held != l->info->value) {
        return FAIL(l, HERE "memory %lu is a group of %s, but %s adds %s.", l->file,
                    (unsigned long)l->index, (unsigned long)slot, type_text(held), l->info->name,
                    type_text(l->info->value));
    }
    return not_looped_over(l, slot);
}

/* Whether the slot is one an open FOR_EACH gave its item or its index. */
static bool loop_slot(void *context, uint32_t slot)
{
    const Loader *l = context;
    for (size_t i = 0; i < l->open_count; i++) {
        if (l->open[i].kind == OPEN_FOR_EACH &&
            (l->open[i].item == slot || l->open[i].index == slot)) {
            return true;
        }
    }
    return false;
}

/* A slot operand that names a slot of this file. */
static bool slot_operand(Loader *l, uint64_t operand, uint32_t *slot)
{
    if (operand == 0 || operand > l->program->highest_id) {
        return FAIL(l, HERE "memory %llu is no slot of this file.", l->file,
                    (unsigned long)l->index, (unsigned long long)operand);
    }
    *slot = (uint32_t)operand;
    return true;
}

/* A slot operand whose slot is assigned, with type `needed` (0 for any). */
static bool typed_slot(Loader *l, uint64_t operand, unsigned needed, uint32_t *slot)
{
    if (!slot_operand(l, operand, slot)) {
        return false;
    }
    FlowState state = flow_get(&l->flow, *slot);
    if (state.status != FLOW_LIVE) {
        return FAIL(l,
                    state.status == FLOW_MAYBE ? HERE "memory %lu might not be assigned here."
                                               : HERE "memory %lu isn't assigned.",
                    l->file, (unsigned long)l->index, (unsigned long)*slot);
    }
    /* A slot's tag is its type, and for a file what it is opened for. */
    if (needed != 0 && (state.tag & 0xFF) != needed) {
        return FAIL(l, HERE "memory %lu is %s, but %s needs %s.", l->file,
                    (unsigned long)l->index, (unsigned long)*slot, type_text(state.tag & 0xFF),
                    l->info->name, type_text(needed));
    }
    return true;
}

/* A file slot operand whose assign opened it for this instruction's use. */
static bool file_slot(Loader *l, uint64_t operand, uint32_t *slot)
{
    if (!typed_slot(l, operand, FNB_FILE, slot)) {
        return false;
    }
    unsigned use = l->info->use;
    if (use != 0 && (flow_get(&l->flow, *slot).tag & use) == 0) {
        return FAIL(l, HERE "memory %lu isn't opened for %s.", l->file, (unsigned long)l->index,
                    (unsigned long)*slot,
                    use == FNB_FILE_READ ? "reading" : use == FNB_FILE_WRITE ? "writing"
                                                                             : "appending");
    }
    return true;
}

static bool text_constant(Loader *l, uint64_t packed)
{
    uint64_t offset = packed & 0xFFFFFFFFu;
    uint64_t length = packed >> 32;
    if (offset + length > l->program->constant_bytes) {
        return FAIL(l, HERE "its text lies outside the file.", l->file,
                    (unsigned long)l->index);
    }
    if (!valid_utf8(l->program->bytes + l->program->constants + offset, (size_t)length)) {
        return FAIL(l, HERE "its text isn't valid UTF-8.", l->file, (unsigned long)l->index);
    }
    return true;
}

/* A property operand: a thing's slot, and a name of 1 to 255 bytes that
 * lies inside the constants. */
static bool property_operand(Loader *l, uint64_t operand)
{
    uint32_t slot;
    if (!typed_slot(l, operand >> 32, FNB_THING, &slot)) {
        return false;
    }
    uint64_t offset = operand & 0xFFFFFFFFu;
    const uint8_t *constants = l->program->bytes + l->program->constants;
    if (offset >= l->program->constant_bytes || constants[offset] == 0 ||
        offset + 1 + constants[offset] > l->program->constant_bytes) {
        return FAIL(l, HERE "its text lies outside the file.", l->file,
                    (unsigned long)l->index);
    }
    if (!valid_utf8(constants + offset + 1, constants[offset])) {
        return FAIL(l, HERE "its text isn't valid UTF-8.", l->file, (unsigned long)l->index);
    }
    if (!fnb_property_word((const char *)constants + offset + 1, constants[offset])) {
        return FAIL(l, HERE "the instruction is damaged.", l->file, (unsigned long)l->index);
    }
    return true;
}

/* One bound of a random value: an integer slot, a decimal slot where
 * `decimal`, an integer slot widened to one, or a number in the constants. */
static bool random_bound(Loader *l, uint64_t bound, bool is_slot, bool widen, bool decimal)
{
    uint32_t slot;
    if (is_slot) {
        return typed_slot(l, bound, decimal && !widen ? (unsigned)FNB_DECIMAL
                                                      : (unsigned)FNB_INTEGER, &slot);
    }
    if (bound + 8 > l->program->constant_bytes) {
        return FAIL(l, HERE "its number lies outside the file.", l->file,
                    (unsigned long)l->index);
    }
    if (decimal) {
        uint64_t bits = fnb_constant_number(l->program, bound);
        double value;
        memcpy(&value, &bits, sizeof value);
        if (!isfinite(value)) {
            return FAIL(l, HERE "its constant is damaged.", l->file, (unsigned long)l->index);
        }
    }
    return true;
}

/* A random value's operand (see FNB_SOURCE_RANDOM). `type` is what the
 * comparison it stands in is made in, or 0 where it is read as text or
 * converted: a whole number compares as an integer or a decimal, a decimal
 * as a decimal, and random text and UUIDs as text. */
static bool random_operand(Loader *l, uint64_t operand, unsigned type)
{
    unsigned kind = (unsigned)(operand >> FNB_RANDOM_KIND_SHIFT);
    bool first_slot = (operand & FNB_RANDOM_FIRST_SLOT) != 0;
    bool second_slot = (operand & FNB_RANDOM_SECOND_SLOT) != 0;
    bool first_widen = (operand & FNB_RANDOM_FIRST_WIDEN) != 0;
    bool second_widen = (operand & FNB_RANDOM_SECOND_WIDEN) != 0;
    uint64_t first = (operand >> FNB_RANDOM_FIRST_SHIFT) & FNB_RANDOM_BOUND_MASK;
    uint64_t second = operand & FNB_RANDOM_BOUND_MASK;
    bool numbered = kind == FNB_RANDOM_INTEGER || kind == FNB_RANDOM_DECIMAL;
    bool decimal = kind == FNB_RANDOM_DECIMAL;
    bool fits = type == 0 || (type == FNB_TEXT && !numbered) ||
                (type == FNB_DECIMAL && numbered) ||
                (type == FNB_INTEGER && kind == FNB_RANDOM_INTEGER);
    if (kind < FNB_RANDOM_TEXT || kind > FNB_RANDOM_DECIMAL || !fits ||
        ((first_widen || second_widen) && !decimal) || (first_widen && !first_slot) ||
        (second_widen && !second_slot) ||
        (!numbered && (second_slot || second != 0)) ||
        ((kind == FNB_RANDOM_UUID || kind == FNB_RANDOM_UUID7) && (first_slot || first != 0))) {
        return FAIL(l, HERE "the instruction is damaged.", l->file, (unsigned long)l->index);
    }
    if (kind == FNB_RANDOM_UUID || kind == FNB_RANDOM_UUID7) {
        return true;
    }
    if (!random_bound(l, first, first_slot, first_widen, decimal) ||
        (numbered && !random_bound(l, second, second_slot, second_widen, decimal))) {
        return false;
    }
    /* Numbers written out are in order, and a count is no less than 0,
     * as the source that wrote them was held to. */
    uint64_t low = first_slot ? 0 : fnb_constant_number(l->program, first);
    uint64_t high = second_slot || !numbered ? 0 : fnb_constant_number(l->program, second);
    double low_decimal, high_decimal;
    memcpy(&low_decimal, &low, sizeof low_decimal);
    memcpy(&high_decimal, &high, sizeof high_decimal);
    if ((kind == FNB_RANDOM_TEXT && !first_slot && (int64_t)low < 0) ||
        (numbered && !first_slot && !second_slot &&
         (decimal ? low_decimal > high_decimal : (int64_t)low > (int64_t)high))) {
        return FAIL(l, HERE "its random value's numbers are out of range.", l->file,
                    (unsigned long)l->index);
    }
    return true;
}

static bool source_operand(Loader *l, unsigned source, uint64_t operand);

/* The certificate's path and the key's in OPEN_PORT_SECURE: each a kind,
 * then text among the constants, a text slot, or a name in the environment. */
static bool secure_paths(Loader *l, const FnbInstruction *instruction)
{
    uint32_t slot;
    for (size_t i = 1; i <= 3; i += 2) {
        uint64_t kind = fnb_operand(instruction, i), value = fnb_operand(instruction, i + 1);
        if (kind > FNB_PATH_ENV) {
            return FAIL(l, HERE "the instruction is damaged.", l->file, (unsigned long)l->index);
        }
        if (!(kind == FNB_PATH_CONSTANT ? text_constant(l, value)
              : kind == FNB_PATH_SLOT   ? typed_slot(l, value, FNB_TEXT, &slot)
                                        : source_operand(l, FNB_SOURCE_ENV, value))) {
            return false;
        }
    }
    return true;
}

/* The operand of a value that comes from `source`: a name where the
 * source has one, and nothing otherwise. */
static bool source_operand(Loader *l, unsigned source, uint64_t operand)
{
    if (source == FNB_SOURCE_PROPERTY) {
        return property_operand(l, operand);
    }
    if (source == FNB_SOURCE_RANDOM) {
        return random_operand(l, operand, 0);
    }
    if (source == FNB_SOURCE_ENV) {
        return text_constant(l, operand);
    }
    if (source == FNB_SOURCE_PARAMETER || source == FNB_SOURCE_HEADER) {
        if (!text_constant(l, operand)) {
            return false;
        }
        size_t length;
        const char *name = fnb_constant_text(l->program, operand, &length);
        if (fnb_request_name(name, length)) {
            return true;
        }
    } else if (source >= FNB_SOURCE_METHOD && source <= FNB_SOURCE_LAST && operand == 0) {
        return true;
    }
    return FAIL(l, HERE "the instruction is damaged.", l->file, (unsigned long)l->index);
}

static bool constant(Loader *l, uint64_t value, unsigned type)
{
    double decimal;
    switch (type) {
    case FNB_TEXT:
    case FNB_FILE: /* a path */
        return text_constant(l, value);
    case FNB_BOOLEAN:
        if (value <= 1) {
            return true;
        }
        break;
    case FNB_DECIMAL:
        memcpy(&decimal, &value, sizeof decimal);
        if (isfinite(decimal)) {
            return true;
        }
        break;
    default:
        return true; /* every 64-bit pattern is an integer */
    }
    return FAIL(l, HERE "its constant is damaged.", l->file, (unsigned long)l->index);
}

static bool check_parts(Loader *l, const FnbInstruction *instruction, size_t first)
{
    for (size_t i = first; i + 1 < instruction->operand_count; i += 2) {
        uint64_t kind = fnb_operand(instruction, i);
        uint64_t value = fnb_operand(instruction, i + 1);
        uint32_t entry;
        if (kind == FNB_PART_CONSTANT) {
            if (!text_constant(l, value)) {
                return false;
            }
        } else if (kind > FNB_BOOLEAN) {
            return FAIL(l, HERE "its constant is damaged.", l->file, (unsigned long)l->index);
        } else if (!typed_slot(l, value, (unsigned)kind, &entry)) {
            return false;
        }
    }
    return true;
}

/* A request to another server (3.21): REQUEST's operands, which
 * REQUEST_INTO has after the slot of the thing that takes the reply. */
static bool check_request(Loader *l, const FnbInstruction *instruction)
{
    size_t at = instruction->opcode == OP_REQUEST_INTO ? 1 : 0;
    uint32_t slot;
    if (at == 1 && !typed_slot(l, fnb_operand(instruction, 0), FNB_THING, &slot)) {
        return false;
    }
    uint64_t method = fnb_operand(instruction, at + FNB_REQUEST_METHOD);
    uint64_t body = fnb_operand(instruction, at + FNB_REQUEST_BODY);
    uint64_t headers = fnb_operand(instruction, at + FNB_REQUEST_HEADERS);
    uint64_t timeout = fnb_operand(instruction, at + FNB_REQUEST_TIMEOUT);
    uint64_t seconds = fnb_operand(instruction, at + FNB_REQUEST_TIMEOUT + 1);
    uint64_t address = fnb_operand(instruction, at + FNB_REQUEST_ADDRESS);
    uint64_t first = fnb_operand(instruction, at + FNB_REQUEST_ADDRESS + 1);
    size_t count = instruction->operand_count - at;
    if (method < FNB_METHOD_GET || method > FNB_METHOD_OPTIONS ||
        (body != 0 && body != FNB_TEXT && body != FNB_THING && body != FNB_GROUP) ||
        headers > 1 || timeout > FNB_TIMEOUT_SLOT || address > FNB_ADDRESS_ENV ||
        (body == 0 && fnb_operand(instruction, at + FNB_REQUEST_BODY + 1) != 0) ||
        (headers == 0 && fnb_operand(instruction, at + FNB_REQUEST_HEADERS + 1) != 0) ||
        (timeout == FNB_TIMEOUT_DEFAULT && seconds != 0) ||
        (address == FNB_ADDRESS_PARTS ? count % 2 != 0 : count != FNB_REQUEST_OPERANDS)) {
        return FAIL(l, HERE "the instruction is damaged.", l->file, (unsigned long)l->index);
    }
    if (body != 0 && !typed_slot(l, fnb_operand(instruction, at + FNB_REQUEST_BODY + 1),
                                 (unsigned)body, &slot)) {
        return false;
    }
    if (headers != 0 && !typed_slot(l, fnb_operand(instruction, at + FNB_REQUEST_HEADERS + 1),
                                    FNB_THING, &slot)) {
        return false;
    }
    if (timeout == FNB_TIMEOUT_CONSTANT && (seconds < 1 || seconds > FNB_TIMEOUT_MOST)) {
        return FAIL(l, HERE "a request waits from 1 to 86400 seconds.", l->file,
                    (unsigned long)l->index);
    }
    if (timeout == FNB_TIMEOUT_SLOT && !typed_slot(l, seconds, FNB_INTEGER, &slot)) {
        return false;
    }
    if (address == FNB_ADDRESS_SLOT) {
        return typed_slot(l, first, FNB_TEXT, &slot);
    }
    if (address == FNB_ADDRESS_ENV) {
        return source_operand(l, FNB_SOURCE_ENV, first);
    }
    /* A written address: it starts with a constant that says where the
     * request goes, so that no value can; and no constant holds a space,
     * which no source can write there. */
    if (!check_parts(l, instruction, at + FNB_REQUEST_ADDRESS + 1)) {
        return false;
    }
    for (size_t i = at + FNB_REQUEST_ADDRESS + 1; i + 1 < instruction->operand_count; i += 2) {
        size_t length = 0;
        const char *text = fnb_operand(instruction, i) == FNB_PART_CONSTANT
                               ? fnb_constant_text(l->program, fnb_operand(instruction, i + 1),
                                                   &length)
                               : NULL;
        bool starts = i > at + FNB_REQUEST_ADDRESS + 1;
        if (!starts && text != NULL) {
            starts = (length >= 7 && fnb_address_scheme(text, length) != 0);
        }
        for (size_t c = 0; text != NULL && c < length; c++) {
            if ((unsigned char)text[c] <= ' ' || text[c] == 0x7F) {
                starts = false;
            }
        }
        if (!starts) {
            return FAIL(l, HERE "its address is damaged.", l->file, (unsigned long)l->index);
        }
    }
    return true;
}

/* The context an instruction sits in: the index of the NONBLOCKING,
 * ON_REQUEST or ON_ROUTE that opens it, or SIZE_MAX for the main program. */
static size_t context_now(const Loader *l)
{
    for (size_t i = l->open_count; i > 0; i--) {
        if (l->open[i - 1].kind == OPEN_CONTEXT) {
            return l->open[i - 1].opened;
        }
    }
    return SIZE_MAX;
}

/* An operand that names an attempt: one that closed above this
 * instruction, in the same context, since that is where what it caught
 * is kept (3.22). */
static bool attempt_operand(Loader *l, uint64_t operand)
{
    for (size_t i = 0; i < l->attempt_count; i++) {
        if (l->attempts[i].opened == operand) {
            if (!l->attempts[i].closed || l->attempts[i].context != context_now(l)) {
                break;
            }
            return true;
        }
    }
    return FAIL(l, HERE "it names no attempt that ended above it in this context.", l->file,
                (unsigned long)l->index);
}

/* The conditions of an IF or WHILE (5.4). */
static bool check_conditions(Loader *l, const FnbInstruction *instruction)
{
    for (size_t i = 0; i + 2 < instruction->operand_count; i += FNB_CONDITION_OPERANDS) {
        uint64_t comparison = fnb_operand(instruction, i);
        uint64_t left = fnb_operand(instruction, i + 1);
        uint64_t right = fnb_operand(instruction, i + 2);
        /* The two conditions that compare nothing. */
        if (comparison == OP_HAS_PROPERTY || comparison == OP_IS_EMPTY) {
            uint32_t thing = 0;
            if (right != 0) {
                return FAIL(l, HERE "its condition is damaged.", l->file,
                            (unsigned long)l->index);
            }
            if (!(comparison == OP_HAS_PROPERTY ? property_operand(l, left)
                                                : typed_slot(l, left, 0, &thing))) {
                return false;
            }
            unsigned held =
                comparison == OP_IS_EMPTY ? flow_get(&l->flow, thing).tag & 0xFF : FNB_THING;
            if (held != FNB_THING && held != FNB_GROUP) {
                return FAIL(l, HERE "memory %lu is %s, but IS_EMPTY needs a thing or a group.",
                            l->file, (unsigned long)l->index, (unsigned long)thing,
                            type_text(held));
            }
            continue;
        }
        if (comparison == OP_ATTEMPT_FAILED) {
            if (right != 0) {
                return FAIL(l, HERE "its condition is damaged.", l->file,
                            (unsigned long)l->index);
            }
            if (!attempt_operand(l, left)) {
                return false;
            }
            continue;
        }
        if (comparison == OP_INPUT_REMAINS || comparison == OP_ENV_HAS) {
            if (right != 0 || (comparison == OP_INPUT_REMAINS && left != 0)) {
                return FAIL(l, HERE "its condition is damaged.", l->file,
                            (unsigned long)l->index);
            }
            if (comparison == OP_ENV_HAS && !text_constant(l, left)) {
                return false;
            }
            continue;
        }
        unsigned type = (unsigned)(comparison & 0xF);
        unsigned which = (unsigned)((comparison >> 4) & 0xF);
        bool left_constant = (comparison & FNB_LEFT_CONSTANT) != 0;
        bool right_constant = (comparison & FNB_RIGHT_CONSTANT) != 0;
        bool left_widen = (comparison & FNB_LEFT_WIDEN) != 0;
        bool right_widen = (comparison & FNB_RIGHT_WIDEN) != 0;
        unsigned left_source = (unsigned)((comparison >> FNB_LEFT_SOURCE_SHIFT) & 0xF);
        unsigned right_source = (unsigned)((comparison >> FNB_RIGHT_SOURCE_SHIFT) & 0xF);
        /* A side that comes from the environment or the request is text,
         * and is neither a constant nor widened. A property is read as
         * the type the comparison is made in. */
        if (left_source > FNB_SOURCE_LAST || right_source > FNB_SOURCE_LAST ||
            (((left_source && left_source != FNB_SOURCE_PROPERTY &&
               left_source != FNB_SOURCE_RANDOM) ||
              (right_source && right_source != FNB_SOURCE_PROPERTY &&
               right_source != FNB_SOURCE_RANDOM)) &&
             type != FNB_TEXT) ||
            (left_source && (left_constant || left_widen)) ||
            (right_source && (right_constant || right_widen))) {
            return FAIL(l, HERE "its condition is damaged.", l->file, (unsigned long)l->index);
        }
        left_constant = left_constant || left_source != 0; /* a name is a text constant */
        right_constant = right_constant || right_source != 0;
        if ((comparison >> 28) != 0 || ((comparison >> 8) & 0xFF) != (OP_COMPARE >> 8) ||
            which < FNB_EQUALS || which > FNB_LESS_EQUAL || type < FNB_TEXT ||
            type > FNB_BOOLEAN || (type == FNB_BOOLEAN && which > FNB_DOES_NOT_EQUAL) ||
            ((left_widen || right_widen) && type != FNB_DECIMAL) ||
            (left_widen && left_constant) || (right_widen && right_constant)) {
            return FAIL(l, HERE "its condition is damaged.", l->file, (unsigned long)l->index);
        }
        uint32_t slot;
        if (!(left_source == FNB_SOURCE_RANDOM ? random_operand(l, left, type)
              : left_source      ? source_operand(l, left_source, left)
              : left_constant ? constant(l, left, type)
                              : typed_slot(l, left, left_widen ? (unsigned)FNB_INTEGER : type,
                                           &slot)) ||
            !(right_source == FNB_SOURCE_RANDOM ? random_operand(l, right, type)
              : right_source      ? source_operand(l, right_source, right)
              : right_constant ? constant(l, right, type)
                               : typed_slot(l, right, right_widen ? (unsigned)FNB_INTEGER : type,
                                            &slot))) {
            return false;
        }
    }
    return true;
}

/* A header's name, as a text constant. */
static bool header_name(Loader *l, uint64_t operand)
{
    if (!text_constant(l, operand)) {
        return false;
    }
    size_t length;
    const char *name = fnb_constant_text(l->program, operand, &length);
    if (!fnb_request_name(name, length)) {
        return FAIL(l, HERE "the instruction is damaged.", l->file, (unsigned long)l->index);
    }
    return true;
}

/* Paths that meet must agree about every slot. */
static void state_problem(void *context, FlowProblem problem, uint32_t slot, uint32_t first,
                          uint32_t second)
{
    Loader *l = context;
    (void)problem;
    (void)first;
    (void)second;
    if (l->conflict == 0) {
        l->conflict = slot;
    }
}

/* A rule about contexts was broken (3.15). */
static void context_problem(void *context, ContextProblem problem, size_t index, uint32_t slot,
                            uint32_t other_slot, size_t other_index)
{
    Loader *l = context;
    (void)other_slot;
    (void)other_index;
    if (l->context_failed) {
        return;
    }
    l->context_failed = true;
    const char *file = l->file;
    unsigned long at = (unsigned long)index, memory = (unsigned long)slot;
    switch (problem) {
    case CONTEXT_WAIT_UNKNOWN:
    case CONTEXT_WAIT_OTHER:
        diagnostics_add_plain(l->out, HERE "WAIT names no block this context started.", file, at);
        break;
    case CONTEXT_WAIT_LOCKED:
        diagnostics_add_plain(l->out, HERE "WAIT while memory %lu is locked.", file, at, memory);
        break;
    case CONTEXT_LOCK_HELD:
        diagnostics_add_plain(l->out, HERE "LOCK while memory %lu is locked.", file, at, memory);
        break;
    case CONTEXT_LOCK_TWICE:
        diagnostics_add_plain(l->out, HERE "LOCK names memory %lu twice.", file, at, memory);
        break;
    case CONTEXT_UNLOCK_NOT_HELD:
        diagnostics_add_plain(l->out, HERE "memory %lu isn't locked here.", file, at, memory);
        break;
    case CONTEXT_UNLOCK_OUTSIDE:
        diagnostics_add_plain(l->out, HERE "memory %lu was locked outside this block.", file, at,
                              memory);
        break;
    case CONTEXT_LOCK_LEFT:
        diagnostics_add_plain(l->out, HERE "memory %lu is still locked where this block ends.",
                              file, at, memory);
        break;
    case CONTEXT_LOCK_NEVER:
        diagnostics_add_plain(l->out, HERE "memory %lu is locked and never unlocked.", file, at,
                              memory);
        break;
    case CONTEXT_NEEDS_LOCK:
        diagnostics_add_plain(l->out,
                              HERE "memory %lu can be used by another context at the same "
                                   "time, and isn't locked.",
                              file, at, memory);
        break;
    case CONTEXT_FREED_IN_USE:
        diagnostics_add_plain(l->out, HERE "a block that uses memory %lu may still be running.",
                              file, at, memory);
        break;
    case CONTEXT_THE_OUTSIDE:
    case CONTEXT_RESPOND_OUTSIDE:
    case CONTEXT_SET_OUTSIDE:
    case CONTEXT_RESPOND_IN_BLOCK:
    case CONTEXT_SET_IN_BLOCK:
        diagnostics_add_plain(l->out, HERE "%s belongs inside ON_REQUEST, and not in a block inside it.",
                              file, at, l->info->name);
        break;
    case CONTEXT_RESPOND_TWICE:
    case CONTEXT_RESPOND_MAYBE_TWICE:
    case CONTEXT_RESPOND_IN_LOOP:
    case CONTEXT_RESPOND_MISSING:
        diagnostics_add_plain(l->out, HERE "a request must get one response on every path.", file,
                              at);
        break;
    case CONTEXT_SET_AFTER_RESPONSE:
        diagnostics_add_plain(l->out, HERE "%s comes after the response.", file, at, l->info->name);
        break;
    case CONTEXT_PORT_UNANSWERED:
        diagnostics_add_plain(l->out, HERE "OPEN_PORT in a program with no ON_REQUEST.", file, at);
        break;
    case CONTEXT_ROUTE_INSIDE:
        diagnostics_add_plain(l->out, HERE "ON_ROUTE belongs outside every block.", file, at);
        break;
    case CONTEXT_USE_ROUTE_OUTSIDE:
        diagnostics_add_plain(l->out, HERE "USE_ROUTE belongs inside ON_REQUEST, and not in a block inside it.",
                              file, at);
        break;
    case CONTEXT_USE_WITHOUT_ROUTES:
        diagnostics_add_plain(l->out, HERE "USE_ROUTE in a program with no ON_ROUTE.", file, at);
        break;
    case CONTEXT_ROUTES_UNUSED:
        diagnostics_add_plain(l->out, HERE "ON_ROUTE in a program with no USE_ROUTE.", file, at);
        break;
    case CONTEXT_REQUEST_TWICE:
    case CONTEXT_REQUEST_INSIDE:
        diagnostics_add_plain(l->out, HERE "a program has one ON_REQUEST, outside every block.",
                              file, at);
        break;
    case CONTEXT_ERROR_TWICE:
    case CONTEXT_ERROR_INSIDE:
        diagnostics_add_plain(l->out, HERE "a program has one ON_ERROR, outside every block.",
                              file, at);
        break;
    case CONTEXT_ERROR_OUTSIDE:
        diagnostics_add_plain(l->out, HERE "%s reads a failure, and belongs inside ON_ERROR, "
                                           "and not in a block inside it.",
                              file, at, l->info->name);
        break;
    }
}

/* Shows the instruction, which has passed every other check, to the rules
 * about contexts. */
static bool check_contexts(Loader *l, const FnbInstruction *instruction)
{
    size_t count = instruction->operand_count;
    if (count > l->operand_capacity) {
        uint64_t *operands = realloc(l->operands, count * sizeof *operands);
        if (operands == NULL) {
            l->out->out_of_memory = true;
            return false;
        }
        l->operands = operands;
        l->operand_capacity = count;
    }
    for (size_t i = 0; i < count; i++) {
        l->operands[i] = fnb_operand(instruction, i);
    }
    contexts_instruction(&l->contexts, l->index, instruction->opcode, instruction->flags,
                         l->operands, count);
    return !l->context_failed;
}

static bool check_operands(Loader *l);

static bool check_instruction(Loader *l)
{
    if (!check_operands(l)) {
        return false;
    }
    FnbInstruction instruction = fnb_instruction(l->program, l->index);
    return check_contexts(l, &instruction);
}

static bool check_operands(Loader *l)
{
    const FnbProgram *program = l->program;
    const uint8_t *at = program->bytes + program->instructions + l->index * FNB_INSTRUCTION_SIZE;
    uint16_t opcode = (uint16_t)little(at, 2);
    uint16_t flags = (uint16_t)little(at + 2, 2);
    uint64_t first = little(at + 4, 4);
    size_t count = (size_t)little(at + 8, 2);

    l->info = info_of(opcode);
    if (l->info == NULL) {
        return FAIL(l, HERE "unknown opcode 0x%04x.", l->file, (unsigned long)l->index,
                    (unsigned)opcode);
    }
    if (little(at + 10, 2) != 0 || (flags & ~l->info->flags) != 0 ||
        (flags & (CONSTANT | WIDEN)) == (CONSTANT | WIDEN)) {
        return FAIL(l, HERE "the instruction is damaged.", l->file, (unsigned long)l->index);
    }
    if (first + count > program->operand_count) {
        return FAIL(l, HERE "its operands lie outside the file.", l->file,
                    (unsigned long)l->index);
    }

    bool counted;
    switch (l->info->form) {
    case FORM_SLOT_VALUE:
        counted = count == 2;
        break;
    case FORM_PARTS:
        counted = count >= 2 && count % 2 == 0;
        break;
    case FORM_SLOT_PARTS:
        counted = count >= 3 && count % 2 == 1;
        break;
    case FORM_WRITE:
    case FORM_SLOT_CONSTANT:
    case FORM_NAME_VALUE:
        counted = count == 2;
        break;
    case FORM_CONDITIONS:
        counted = count >= FNB_CONDITION_OPERANDS && count % FNB_CONDITION_OPERANDS == 0;
        break;
    case FORM_NONE:
        counted = count == 0;
        break;
    case FORM_SLOTS:
        counted = count >= 1;
        break;
    case FORM_FOR_EACH:
        counted = count == 3;
        break;
    case FORM_PROPERTY:
    case FORM_SLOT_PROPERTY:
    case FORM_SLOT_ATTEMPT:
    case FORM_CONNECT:
        counted = count == 2;
        break;
    case FORM_PLACE:
    case FORM_POSITION:
        counted = count == 3;
        break;
    case FORM_SECURE_PORT:
        counted = count == 5;
        break;
    case FORM_REQUEST:
        counted = count >= FNB_REQUEST_OPERANDS + (opcode == OP_REQUEST_INTO ? 1u : 0u);
        break;
    default:
        counted = count == 1;
        break;
    }
    if (!counted) {
        return FAIL(l, HERE "%s has the wrong number of operands.", l->file,
                    (unsigned long)l->index, l->info->name);
    }

    FnbInstruction instruction = fnb_instruction(program, l->index);
    FlowHandler handler = {l, state_problem, NULL};
    if (l->info->form == FORM_CONDITIONS) {
        if (!check_conditions(l, &instruction)) {
            return false;
        }
        if (!open_block(l, opcode == OP_IF ? OPEN_IF : OPEN_WHILE, 0, 0, 0)) {
            return false;
        }
        if (opcode == OP_IF) {
            flow_if(&l->flow);
        } else {
            flow_while(&l->flow);
        }
        return true;
    }
    if (opcode == OP_NONBLOCKING || opcode == OP_ON_REQUEST || opcode == OP_ON_ERROR) {
        if (!open_block(l, OPEN_CONTEXT, 0, 0, 0)) {
            return false;
        }
        flow_block(&l->flow);
        return true;
    }
    if (opcode == OP_FOR_EACH) {
        /* The loop gives two slots their values: the item, of the type the
         * group holds, and its index. They are assigned for the loop's
         * body and for nothing else. */
        uint32_t group, item, index;
        if (!typed_slot(l, fnb_operand(&instruction, 0), FNB_GROUP, &group) ||
            !slot_operand(l, fnb_operand(&instruction, 1), &item) ||
            !slot_operand(l, fnb_operand(&instruction, 2), &index)) {
            return false;
        }
        if (item == index || flow_get(&l->flow, item).status != FLOW_NONE ||
            flow_get(&l->flow, index).status != FLOW_NONE) {
            return FAIL(l, HERE "FOR_EACH needs two slots of its own for the item and the index.",
                        l->file, (unsigned long)l->index);
        }
        unsigned held = (flow_get(&l->flow, group).tag >> FNB_GROUP_ITEM_SHIFT) & 0xF;
        if (held != (unsigned)(flags & FNB_GROUP_ITEM_MASK) >> FNB_GROUP_ITEM_SHIFT) {
            return FAIL(l, HERE "memory %lu is a group of %s, but FOR_EACH goes over another type.",
                        l->file, (unsigned long)l->index, (unsigned long)group, type_text(held));
        }
        flow_set(&l->flow, item, FLOW_LIVE, held);
        flow_set(&l->flow, index, FLOW_LIVE, FNB_INTEGER);
        if (!open_block(l, OPEN_FOR_EACH, group, item, index)) {
            return false;
        }
        flow_while(&l->flow);
        return true;
    }
    if (opcode == OP_STOP_LOOP) {
        /* It names a loop around it, in the same context, and leaves every
         * slot as that loop found it. */
        uint64_t target = fnb_operand(&instruction, 0);
        const struct OpenBlock *loop = NULL;
        for (size_t i = l->open_count; i > 0 && loop == NULL; i--) {
            const struct OpenBlock *block = &l->open[i - 1];
            if (block->kind == OPEN_CONTEXT) {
                break;
            }
            if (block->kind == OPEN_ATTEMPT) {
                /* An attempt is left through its end and no other way. */
                return FAIL(l, HERE "STOP_LOOP can't leave an attempt.", l->file,
                            (unsigned long)l->index);
            }
            if ((block->kind == OPEN_WHILE || block->kind == OPEN_FOR_EACH) &&
                block->opened == target) {
                loop = block;
            }
        }
        if (loop == NULL) {
            return FAIL(l, HERE "STOP_LOOP names no loop around it.", l->file,
                        (unsigned long)l->index);
        }
        uint32_t changed = 0;
        if (!flow_unchanged_since(&l->flow, loop->flow_depth, loop_slot, l, &changed)) {
            return FAIL(l, HERE "memory %lu has a different state on each path.", l->file,
                        (unsigned long)l->index, (unsigned long)changed);
        }
        return true;
    }
    if (opcode == OP_ON_ROUTE) {
        /* Its path follows the rules of 3.16, and no route before it has
         * the same shape. */
        uint64_t packed = fnb_operand(&instruction, 0);
        if (!text_constant(l, packed)) {
            return false;
        }
        size_t path_length, other = 0;
        char piece[64];
        const char *path = fnb_constant_text(program, packed, &path_length);
        RouteProblem problem = routes_add(&l->routes, path, path_length, l->index, &other, piece);
        if (problem == ROUTE_SAME_SHAPE) {
            return FAIL(l, HERE "this route has the same shape as the one at instruction %lu.",
                        l->file, (unsigned long)l->index, (unsigned long)other);
        }
        if (problem != ROUTE_OK) {
            return FAIL(l, HERE "its path is no route's path.", l->file, (unsigned long)l->index);
        }
        if (!open_block(l, OPEN_CONTEXT, 0, 0, 0)) {
            return false;
        }
        flow_block(&l->flow);
        return true;
    }
    if (opcode == OP_ATTEMPT) {
        if (l->attempt_count == l->attempt_capacity) {
            size_t capacity = l->attempt_capacity ? l->attempt_capacity * 2 : 8;
            struct LoadedAttempt *attempts = realloc(l->attempts, capacity * sizeof *attempts);
            if (attempts == NULL) {
                l->out->out_of_memory = true;
                return false;
            }
            l->attempts = attempts;
            l->attempt_capacity = capacity;
        }
        l->attempts[l->attempt_count++] =
            (struct LoadedAttempt){l->index, context_now(l), false};
        if (!open_block(l, OPEN_ATTEMPT, 0, 0, 0)) {
            return false;
        }
        flow_attempt(&l->flow);
        return true;
    }
    if (l->info->form == FORM_ATTEMPT) {
        return attempt_operand(l, fnb_operand(&instruction, 0));
    }
    if (l->info->form == FORM_SLOT_ATTEMPT) {
        uint32_t target;
        return typed_slot(l, fnb_operand(&instruction, 0), l->info->target, &target) &&
               attempt_operand(l, fnb_operand(&instruction, 1));
    }
    if ((opcode >= OP_RESPOND_TEXT && opcode <= OP_RESPOND_STATUS) || opcode == OP_USE_ROUTE) {
        /* A response or a route's turn can't sit inside an attempt, where
         * a failure could come after it (3.22). */
        for (size_t i = l->open_count; i > 0 && l->open[i - 1].kind != OPEN_CONTEXT; i--) {
            if (l->open[i - 1].kind == OPEN_ATTEMPT) {
                return FAIL(l, HERE "%s can't be inside an attempt.", l->file,
                            (unsigned long)l->index, l->info->name);
            }
        }
    }
    if (opcode == OP_USE_ROUTE || opcode == OP_DISCONNECT) {
        return true;
    }
    if (opcode == OP_WAIT) {
        /* Which block a context may wait for is a rule about contexts; that
         * the operand names a block at all is checked here. */
        uint64_t target = fnb_operand(&instruction, 0);
        if (target >= l->index ||
            fnb_instruction(program, (size_t)target).opcode != OP_NONBLOCKING) {
            return FAIL(l, HERE "WAIT names no block this context started.", l->file,
                        (unsigned long)l->index);
        }
        return true;
    }
    if (l->info->form == FORM_SLOTS) {
        for (size_t i = 0; i < count; i++) {
            uint32_t locked;
            if (!typed_slot(l, fnb_operand(&instruction, i), 0, &locked)) {
                return false;
            }
        }
        return true;
    }
    if (l->info->form == FORM_NONE) {
        if (opcode == OP_ELSE) {
            if (!flow_in_if_without_else(&l->flow)) {
                return FAIL(l, HERE "ELSE has no IF to belong to.", l->file,
                            (unsigned long)l->index);
            }
            flow_else(&l->flow, &handler);
            return true;
        }
        if (flow_depth(&l->flow) == 0 || l->open_count == 0) {
            return FAIL(l, HERE "END has nothing to close.", l->file, (unsigned long)l->index);
        }
        struct OpenBlock closed = l->open[--l->open_count];
        flow_end(&l->flow, &handler);
        for (size_t i = 0; closed.kind == OPEN_ATTEMPT && i < l->attempt_count; i++) {
            if (l->attempts[i].opened == closed.opened) {
                l->attempts[i].closed = true;
            }
        }
        if (closed.kind == OPEN_FOR_EACH) {
            flow_set(&l->flow, closed.item, FLOW_NONE, 0);
            flow_set(&l->flow, closed.index, FLOW_NONE, 0);
        }
        if (l->conflict != 0) {
            return FAIL(l, HERE "memory %lu has a different state on each path.", l->file,
                        (unsigned long)l->index, (unsigned long)l->conflict);
        }
        return true;
    }
    uint64_t operand = fnb_operand(&instruction, 0);
    uint32_t slot;
    FlowState state;
    if (l->info->form == FORM_SLOT_PROPERTY) {
        /* A thing's or a group's slot, filled from a property; a group
         * that a loop is going over doesn't change. */
        return typed_slot(l, operand, l->info->target, &slot) &&
               (l->info->target != FNB_GROUP || not_looped_over(l, slot)) &&
               property_operand(l, fnb_operand(&instruction, 1));
    }
    if (l->info->form == FORM_PLACE || l->info->form == FORM_POSITION) {
        /* A thing and a group of things; with them, a place in the group,
         * or the integer slot that takes the thing's position. */
        bool place = l->info->form == FORM_PLACE;
        uint32_t group, other;
        if (!typed_slot(l, operand, l->info->target, &slot) ||
            !typed_slot(l, fnb_operand(&instruction, 1), FNB_GROUP, &group)) {
            return false;
        }
        if (((flow_get(&l->flow, group).tag >> FNB_GROUP_ITEM_SHIFT) & 0xF) != FNB_THING) {
            return FAIL(l, HERE "memory %lu is no group of things, which %s needs.", l->file,
                        (unsigned long)l->index, (unsigned long)group, l->info->name);
        }
        if (opcode == OP_GROUP_EXTRACT && !not_looped_over(l, group)) {
            return false;
        }
        return (place && (flags & CONSTANT)) ||
               typed_slot(l, fnb_operand(&instruction, 2),
                          place ? (unsigned)FNB_INTEGER : (unsigned)FNB_THING, &other);
    }
    if (l->info->form == FORM_PROPERTY) {
        /* The property, then what it takes: a slot or a constant of the
         * opcode's type, or text from a source. */
        uint64_t value = fnb_operand(&instruction, 1);
        if ((flags & ENV) && (flags & CONSTANT)) {
            return FAIL(l, HERE "the instruction is damaged.", l->file, (unsigned long)l->index);
        }
        return property_operand(l, operand) &&
               ((flags & ENV)        ? source_operand(l, (unsigned)(flags & ENV) >>
                                                             FNB_VALUE_SOURCE_SHIFT, value)
                : (flags & CONSTANT) ? constant(l, value, l->info->value)
                                     : typed_slot(l, value, l->info->value, &slot));
    }
    if (flags & ENV) {
        /* The value is an environment variable: its name stands where the
         * slot or constant would, and it is neither of those. */
        unsigned source = (unsigned)(flags & ENV) >> FNB_VALUE_SOURCE_SHIFT;
        if (flags & (CONSTANT | WIDEN)) {
            return FAIL(l, HERE "the instruction is damaged.", l->file, (unsigned long)l->index);
        }
        if (l->info->form == FORM_CONNECT &&
            (fnb_operand(&instruction, 1) < 1 || fnb_operand(&instruction, 1) > 1000)) {
            return FAIL(l, HERE "a pool holds from 1 to 1000 connections.", l->file,
                        (unsigned long)l->index);
        }
        if (l->info->form == FORM_SLOT || l->info->form == FORM_NUMBER ||
            l->info->form == FORM_TEXT_VALUE || l->info->form == FORM_CONNECT) {
            return source_operand(l, source, operand);
        }
        if (l->info->form == FORM_SECURE_PORT) {
            return source_operand(l, source, operand) && secure_paths(l, &instruction);
        }
        if (l->info->form == FORM_NAME_VALUE) {
            return header_name(l, operand) &&
                   source_operand(l, source, fnb_operand(&instruction, 1));
        }
        if (source == FNB_SOURCE_RANDOM && (opcode & 0xFF00) == OP_CONVERT) {
            /* A random number converts as the number it is: a whole one to
             * an integer or a decimal, and a decimal to a decimal. */
            unsigned kind = (unsigned)(fnb_operand(&instruction, 1) >> FNB_RANDOM_KIND_SHIFT);
            if ((kind == FNB_RANDOM_INTEGER && l->info->target != FNB_INTEGER &&
                 l->info->target != FNB_DECIMAL) ||
                (kind == FNB_RANDOM_DECIMAL && l->info->target != FNB_DECIMAL)) {
                return FAIL(l, HERE "the instruction is damaged.", l->file,
                            (unsigned long)l->index);
            }
        }
        return typed_slot(l, operand, l->info->target, &slot) &&
               ((opcode & 0xFF00) != OP_GROUP_ADD || group_takes(l, slot)) &&
               (opcode != OP_CONVERT_PAIR(FNB_TEXT, FNB_GROUP) || not_looped_over(l, slot)) &&
               source_operand(l, source, fnb_operand(&instruction, 1));
    }
    switch (l->info->form) {
    case FORM_ASSIGN:
        if (!slot_operand(l, operand, &slot)) {
            return false;
        }
        state = flow_get(&l->flow, slot);
        if (state.status != FLOW_NONE) {
            return FAIL(l,
                        state.status == FLOW_LIVE
                            ? HERE "memory %lu is already assigned."
                            : HERE "memory %lu might already be assigned here.",
                        l->file, (unsigned long)l->index, (unsigned long)slot);
        }
        if (l->info->target == FNB_GROUP) {
            /* A group says what it holds: text, integers, decimals or booleans. */
            unsigned held = (flags & FNB_GROUP_ITEM_MASK) >> FNB_GROUP_ITEM_SHIFT;
            if ((held < FNB_TEXT || held > FNB_BOOLEAN) && held != FNB_THING) {
                return FAIL(l, HERE "the instruction is damaged.", l->file,
                            (unsigned long)l->index);
            }
        }
        flow_set(&l->flow, slot, FLOW_LIVE, l->info->target | (flags & l->info->flags));
        return true;
    case FORM_SLOT:
        return typed_slot(l, operand, l->info->target, &slot);
    case FORM_RELEASE:
        if (!typed_slot(l, operand, 0, &slot)) {
            return false;
        }
        if (!flow_owned(&l->flow, slot)) {
            return FAIL(l, HERE "memory %lu was assigned outside this block.", l->file,
                        (unsigned long)l->index, (unsigned long)slot);
        }
        if (!not_looped_over(l, slot)) {
            return false;
        }
        flow_set(&l->flow, slot, FLOW_NONE, 0);
        return true;
    case FORM_TEXT_CONSTANT:
        return text_constant(l, operand);
    case FORM_PARTS:
        return check_parts(l, &instruction, 0);
    case FORM_SLOT_PARTS:
        if (!typed_slot(l, operand, l->info->target, &slot)) {
            return false;
        }
        if (l->info->target == FNB_GROUP) {
            /* A query's rows go into a group of things, which no loop is
             * going over. */
            unsigned held = (flow_get(&l->flow, slot).tag >> FNB_GROUP_ITEM_SHIFT) & 0xF;
            if (held != FNB_THING) {
                return FAIL(l, HERE "memory %lu is a group of %s, but %s gives things.",
                            l->file, (unsigned long)l->index, (unsigned long)slot,
                            type_text(held), l->info->name);
            }
            if (!not_looped_over(l, slot)) {
                return false;
            }
        }
        return check_parts(l, &instruction, 1);
    case FORM_CONNECT:
        if (fnb_operand(&instruction, 1) < 1 || fnb_operand(&instruction, 1) > 1000) {
            return FAIL(l, HERE "a pool holds from 1 to 1000 connections.", l->file,
                        (unsigned long)l->index);
        }
        return (flags & CONSTANT) ? text_constant(l, operand)
                                  : typed_slot(l, operand, FNB_TEXT, &slot);
    case FORM_TEXT_VALUE:
        return (flags & CONSTANT) ? text_constant(l, operand)
                                  : typed_slot(l, operand, FNB_TEXT, &slot);
    case FORM_SLOT_VALUE:
        if (!typed_slot(l, operand, l->info->target, &slot)) {
            return false;
        }
        if ((opcode & 0xFF00) == OP_GROUP_ADD && opcode != OP_GROUP_COUNT &&
            !group_takes(l, slot)) {
            return false;
        }
        if (opcode == OP_CONVERT_PAIR(FNB_TEXT, FNB_GROUP) && !not_looped_over(l, slot)) {
            return false; /* reading a list into a group changes it */
        }
        if (flags & CONSTANT) {
            return constant(l, fnb_operand(&instruction, 1), l->info->value);
        }
        if (l->info->value == FNB_FILE) {
            return file_slot(l, fnb_operand(&instruction, 1), &slot);
        }
        return typed_slot(l, fnb_operand(&instruction, 1),
                          (flags & WIDEN) ? (unsigned)FNB_INTEGER : l->info->value, &slot);
    case FORM_WRITE:
        return ((flags & CONSTANT) ? text_constant(l, operand) : file_slot(l, operand, &slot)) &&
               typed_slot(l, fnb_operand(&instruction, 1), l->info->value, &slot);
    case FORM_SLOT_CONSTANT:
        return typed_slot(l, operand, l->info->target, &slot) &&
               text_constant(l, fnb_operand(&instruction, 1));
    case FORM_NUMBER:
    case FORM_SECURE_PORT:
        if (l->info->form == FORM_SECURE_PORT && !secure_paths(l, &instruction)) {
            return false;
        }
        if (!(flags & CONSTANT)) {
            return typed_slot(l, operand, FNB_INTEGER, &slot);
        }
        /* A port is 1 to 65535, and an http code 100 to 599. */
        if (opcode == OP_OPEN_PORT || opcode == OP_OPEN_PORT_SECURE
                ? (operand < 1 || operand > 65535)
                : (operand < 100 || operand > 599)) {
            return FAIL(l, HERE "its constant is damaged.", l->file, (unsigned long)l->index);
        }
        return true;
    case FORM_NAME_VALUE:
        if (!header_name(l, operand)) {
            return false;
        }
        return (flags & CONSTANT) ? text_constant(l, fnb_operand(&instruction, 1))
                                  : typed_slot(l, fnb_operand(&instruction, 1), FNB_TEXT, &slot);
    case FORM_REQUEST:
        return check_request(l, &instruction);
    default:
        break;
    }
    return true;
}

/* Follows which slots show a thing that a group holds, as phase 2 does,
 * for the instruction just checked: such a slot is freed before its group
 * is (3.19). */
static bool follow_things(Loader *l)
{
    FnbInstruction instruction = fnb_instruction(l->program, l->index);
    uint32_t first = instruction.operand_count > 0 ? (uint32_t)fnb_operand(&instruction, 0) : 0;
    uint32_t second = instruction.operand_count > 1 ? (uint32_t)fnb_operand(&instruction, 1) : 0;
    uint32_t shown;
    bool ok = true;
    if (instruction.opcode == OP_GROUP_ADD + FNB_THING) {
        ok = borrows_set(&l->borrows, second, first);
    } else if (instruction.opcode == OP_GROUP_INDEX) {
        ok = borrows_set(&l->borrows, first, second);
    } else if (instruction.opcode == OP_GROUP_EXTRACT ||
               (instruction.opcode & 0xFF00) == OP_MEMORY_ASSIGN) {
        ok = borrows_set(&l->borrows, first, 0);
    } else if (instruction.opcode == OP_MEMORY_FREE || instruction.opcode == OP_MEMORY_CLEAR) {
        while (borrows_take(&l->borrows, first, &shown)) {
            if (flow_get(&l->flow, shown).status == FLOW_LIVE) {
                return FAIL(l, HERE "memory %lu shows a thing of memory %lu, and is freed "
                                    "before it.",
                            l->file, (unsigned long)l->index, (unsigned long)shown,
                            (unsigned long)first);
            }
        }
        ok = borrows_set(&l->borrows, first, 0);
    }
    if (!ok) {
        l->out->out_of_memory = true;
    }
    return ok;
}

/* Reads the header into `program`; false when it can't be trusted. */
static bool read_header(const uint8_t *bytes, size_t length, FnbProgram *program)
{
    uint64_t instructions = little(bytes + 16, 4), instruction_bytes = little(bytes + 20, 4);
    uint64_t operands = little(bytes + 24, 4), operand_bytes = little(bytes + 28, 4);
    uint64_t constants = little(bytes + 32, 4), constant_bytes = little(bytes + 36, 4);
    uint64_t debug = little(bytes + 40, 4), debug_bytes = little(bytes + 44, 4);

    if (little(bytes + 8, 4) != 0 || little(bytes + 48, 8) != 0) {
        return false;
    }
    if (instructions != FNB_HEADER_SIZE || instruction_bytes % FNB_INSTRUCTION_SIZE != 0 ||
        operands % 8 != 0 || operand_bytes % FNB_OPERAND_SIZE != 0 || constants % 8 != 0) {
        return false;
    }
    if (operands < instructions + instruction_bytes || constants < operands + operand_bytes ||
        constants + constant_bytes > length) {
        return false;
    }
    if (debug_bytes == 0 ? debug != 0
                         : (debug % 8 != 0 || debug < constants + constant_bytes ||
                            debug + debug_bytes > length)) {
        return false;
    }
    program->bytes = bytes;
    program->length = length;
    program->highest_id = (uint32_t)little(bytes + 12, 4);
    program->instructions = (size_t)instructions;
    program->instruction_count = (size_t)(instruction_bytes / FNB_INSTRUCTION_SIZE);
    program->operands = (size_t)operands;
    program->operand_count = (size_t)(operand_bytes / FNB_OPERAND_SIZE);
    program->constants = (size_t)constants;
    program->constant_bytes = (size_t)constant_bytes;
    return true;
}

bool fnb_load(const char *file, const uint8_t *bytes, size_t length, FnbProgram *program,
              Diagnostics *out)
{
    memset(program, 0, sizeof *program);
    if (length < FNB_HEADER_SIZE || memcmp(bytes, "FNB", 4) != 0) {
        diagnostics_add_plain(out, "%s: this isn't an FNB file.", file);
        return false;
    }
    unsigned major = (unsigned)little(bytes + 4, 2);
    unsigned minor = (unsigned)little(bytes + 6, 2);
    if (major != FNB_VERSION_MAJOR || minor > FNB_VERSION_MINOR) {
        diagnostics_add_plain(out,
                              "%s: this is FNB version %u.%u, and this festina reads version "
                              "%d.%d and older.",
                              file, major, minor, FNB_VERSION_MAJOR, FNB_VERSION_MINOR);
        return false;
    }
    if (!read_header(bytes, length, program)) {
        diagnostics_add_plain(out, "%s: the header is damaged.", file);
        return false;
    }

    Loader loader;
    memset(&loader, 0, sizeof loader);
    loader.file = file;
    loader.out = out;
    loader.program = program;
    flow_init(&loader.flow);
    routes_init(&loader.routes);
    contexts_init(&loader.contexts, context_problem, &loader);
    bool ok = true;
    for (loader.index = 0; ok && loader.index < program->instruction_count; loader.index++) {
        ok = check_instruction(&loader) && follow_things(&loader);
    }
    if (ok && flow_depth(&loader.flow) > 0) {
        diagnostics_add_plain(out, "%s: a block is never closed.", file);
        ok = false;
    }
    if (ok) {
        contexts_finish(&loader.contexts, program->instruction_count);
        ok = !loader.context_failed;
    }
    if (loader.flow.out_of_memory || loader.contexts.out_of_memory ||
        loader.routes.out_of_memory) {
        out->out_of_memory = true;
        ok = false;
    }
    flow_free(&loader.flow);
    contexts_free(&loader.contexts);
    routes_free(&loader.routes);
    free(loader.operands);
    free(loader.attempts);
    free(loader.open);
    borrows_free(&loader.borrows);
    return ok;
}
