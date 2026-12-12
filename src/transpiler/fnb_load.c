/* Loading and verifying .fnb files (specification.md 5.5). */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "flow.h"
#include "fnb.h"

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
    FORM_NONE           /* no operands: ELSE and END */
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
#define ENV FNB_VALUE_FROM_ENV /* its text value may come from the environment */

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

const char *fnb_constant_text(const FnbProgram *program, uint64_t packed, size_t *length)
{
    *length = (size_t)(packed >> 32);
    return (const char *)program->bytes + program->constants + (size_t)(packed & 0xFFFFFFFFu);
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
} Loader;

#define FAIL(l, ...)                                                                     \
    (diagnostics_add_plain((l)->out, __VA_ARGS__), false)

#define HERE "%s, instruction %lu: "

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

/* The conditions of an IF or WHILE (5.4). */
static bool check_conditions(Loader *l, const FnbInstruction *instruction)
{
    for (size_t i = 0; i + 2 < instruction->operand_count; i += FNB_CONDITION_OPERANDS) {
        uint64_t comparison = fnb_operand(instruction, i);
        uint64_t left = fnb_operand(instruction, i + 1);
        uint64_t right = fnb_operand(instruction, i + 2);
        /* The two conditions that compare nothing. */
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
        /* A side that comes from the environment is text, and is neither a
         * constant nor widened. */
        if (left_source > FNB_SOURCE_ENV || right_source > FNB_SOURCE_ENV ||
            ((left_source || right_source) && type != FNB_TEXT) ||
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
        if (!(left_constant ? constant(l, left, type)
                            : typed_slot(l, left, left_widen ? (unsigned)FNB_INTEGER : type,
                                         &slot)) ||
            !(right_constant ? constant(l, right, type)
                             : typed_slot(l, right, right_widen ? (unsigned)FNB_INTEGER : type,
                                          &slot))) {
            return false;
        }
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

static bool check_instruction(Loader *l)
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
        counted = count == 2;
        break;
    case FORM_CONDITIONS:
        counted = count >= FNB_CONDITION_OPERANDS && count % FNB_CONDITION_OPERANDS == 0;
        break;
    case FORM_NONE:
        counted = count == 0;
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
        if (opcode == OP_IF) {
            flow_if(&l->flow);
        } else {
            flow_while(&l->flow);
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
        if (flow_depth(&l->flow) == 0) {
            return FAIL(l, HERE "END has nothing to close.", l->file, (unsigned long)l->index);
        }
        flow_end(&l->flow, &handler);
        if (l->conflict != 0) {
            return FAIL(l, HERE "memory %lu has a different state on each path.", l->file,
                        (unsigned long)l->index, (unsigned long)l->conflict);
        }
        return true;
    }
    uint64_t operand = fnb_operand(&instruction, 0);
    uint32_t slot;
    FlowState state;
    if (flags & ENV) {
        /* The value is an environment variable: its name stands where the
         * slot or constant would, and it is neither of those. */
        if (flags & (CONSTANT | WIDEN)) {
            return FAIL(l, HERE "the instruction is damaged.", l->file, (unsigned long)l->index);
        }
        if (l->info->form == FORM_SLOT) {
            return text_constant(l, operand);
        }
        return typed_slot(l, operand, l->info->target, &slot) &&
               text_constant(l, fnb_operand(&instruction, 1));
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
        flow_set(&l->flow, slot, FLOW_LIVE, l->info->target | (flags & FNB_FILE_USES));
        return true;
    case FORM_SLOT:
        return typed_slot(l, operand, l->info->target, &slot);
    case FORM_RELEASE:
        if (!typed_slot(l, operand, 0, &slot)) {
            return false;
        }
        flow_set(&l->flow, slot, FLOW_NONE, 0);
        return true;
    case FORM_TEXT_CONSTANT:
        return text_constant(l, operand);
    case FORM_PARTS:
        return check_parts(l, &instruction, 0);
    case FORM_SLOT_PARTS:
        return typed_slot(l, operand, l->info->target, &slot) &&
               check_parts(l, &instruction, 1);
    case FORM_SLOT_VALUE:
        if (!typed_slot(l, operand, l->info->target, &slot)) {
            return false;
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
    default:
        break;
    }
    return true;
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
    bool ok = true;
    for (loader.index = 0; ok && loader.index < program->instruction_count; loader.index++) {
        ok = check_instruction(&loader);
    }
    if (ok && flow_depth(&loader.flow) > 0) {
        diagnostics_add_plain(out, "%s: a block is never closed.", file);
        ok = false;
    }
    if (loader.flow.out_of_memory) {
        out->out_of_memory = true;
        ok = false;
    }
    flow_free(&loader.flow);
    return ok;
}
