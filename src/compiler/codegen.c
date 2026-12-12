#include "codegen.h"

#include <stdlib.h>
#include <string.h>

/* One assigned slot: where it lives and what it holds. */
typedef struct {
    uint32_t id; /* 0 marks an empty entry */
    /* Its storage for each type it is ever assigned, by type code. Which
     * one is in use at an instruction is the instruction's own type: every
     * opcode is typed, and the loader has checked each against the slot. */
    LLVMValueRef storage[FNB_FILE + 1];
} Slot;

/* An IF or WHILE that is still open. */
typedef struct {
    bool loop;
    bool has_else;
    LLVMBasicBlockRef head;  /* WHILE: where its condition is tested */
    LLVMBasicBlockRef other; /* where a false condition goes */
    LLVMBasicBlockRef end;   /* IF with an ELSE: where both parts meet */
} Frame;

typedef struct {
    LLVMContextRef context;
    LLVMModuleRef module;
    LLVMBuilderRef builder;  /* where instructions go */
    LLVMBuilderRef allocas;  /* the entry block, which holds every slot */
    LLVMValueRef function;
    const FnbProgram *program;
    const size_t *lines;
    size_t index; /* the instruction being compiled */

    LLVMTypeRef i1, i8, i32, i64, f64, ptr, text, file;

    Slot *slots;
    size_t slot_capacity; /* a power of two */
    uint32_t *cleared;    /* slots some instruction clears (6.4) */
    size_t cleared_count;
    Frame *frames;
    size_t frame_count, frame_capacity;
    /* Text made for one instruction, such as an environment variable's
     * value, to release once the instruction has used it. */
    LLVMValueRef temporaries[4];
    size_t temporary_count;
    bool out_of_memory;
} CompilerContext;

typedef void (*InstructionHandler)(CompilerContext *ctx, const FnbInstruction *instruction);

/* ---- Slots ---- */

static Slot *slot_of(CompilerContext *ctx, uint64_t id)
{
    size_t at = ((size_t)id * 2654435761u) & (ctx->slot_capacity - 1);
    while (ctx->slots[at].id != 0 && ctx->slots[at].id != id) {
        at = (at + 1) & (ctx->slot_capacity - 1);
    }
    ctx->slots[at].id = (uint32_t)id;
    return &ctx->slots[at];
}

/* A slot that is ever cleared stays in memory: its loads and stores are
 * volatile, so the optimizer can't keep copies in registers. */
static bool is_cleared(const CompilerContext *ctx, uint64_t id)
{
    for (size_t i = 0; i < ctx->cleared_count; i++) {
        if (ctx->cleared[i] == id) {
            return true;
        }
    }
    return false;
}

static LLVMTypeRef type_of(const CompilerContext *ctx, unsigned type)
{
    switch (type) {
    case FNB_INTEGER:
        return ctx->i64;
    case FNB_DECIMAL:
        return ctx->f64;
    case FNB_BOOLEAN:
        return ctx->i1;
    case FNB_FILE:
        return ctx->file;
    default:
        return ctx->text;
    }
}

/* The slot's storage for `type`, made in the entry block on first use.
 * Text and files start as empty records, and are empty whenever the slot
 * isn't assigned, so releasing them is always safe. */
static LLVMValueRef storage_of(CompilerContext *ctx, Slot *slot, unsigned type)
{
    if (slot->storage[type] == NULL) {
        LLVMTypeRef held = type_of(ctx, type);
        slot->storage[type] = LLVMBuildAlloca(ctx->allocas, held, "slot");
        if (type == FNB_TEXT || type == FNB_FILE) {
            LLVMBuildStore(ctx->allocas, LLVMConstNull(held), slot->storage[type]);
        }
    }
    return slot->storage[type];
}

static LLVMValueRef load(CompilerContext *ctx, Slot *slot, unsigned type)
{
    LLVMValueRef value =
        LLVMBuildLoad2(ctx->builder, type_of(ctx, type), storage_of(ctx, slot, type), "");
    LLVMSetVolatile(value, is_cleared(ctx, slot->id));
    return value;
}

static void store(CompilerContext *ctx, Slot *slot, unsigned type, LLVMValueRef value)
{
    LLVMValueRef instruction = LLVMBuildStore(ctx->builder, value, storage_of(ctx, slot, type));
    LLVMSetVolatile(instruction, is_cleared(ctx, slot->id));
}

/* ---- Small builders ---- */

static LLVMValueRef integer(const CompilerContext *ctx, uint64_t value)
{
    return LLVMConstInt(ctx->i64, value, 0);
}

/* Where the instruction came from, for failure messages. */
static LLVMValueRef location(const CompilerContext *ctx)
{
    size_t where = ctx->lines != NULL ? ctx->lines[ctx->index] : ctx->index;
    return LLVMConstInt(ctx->i32, where, 0);
}

/* Calls a libfestrt function, declaring it on first use. */
static LLVMValueRef call(CompilerContext *ctx, const char *name, LLVMTypeRef result,
                         LLVMValueRef *arguments, unsigned count)
{
    LLVMTypeRef parameters[8];
    for (unsigned i = 0; i < count; i++) {
        parameters[i] = LLVMTypeOf(arguments[i]);
    }
    LLVMTypeRef type = LLVMFunctionType(result, parameters, count, 0);
    LLVMValueRef function = LLVMGetNamedFunction(ctx->module, name);
    bool declared = function != NULL;
    if (!declared) {
        function = LLVMAddFunction(ctx->module, name, type);
    }
    LLVMValueRef made = LLVMBuildCall2(ctx->builder, type, function, arguments, count, "");
    /* C passes and returns a bool as a whole byte holding 0 or 1, so every
     * one-bit value that crosses into libfestrt is marked zero-extended. */
    unsigned zeroext = LLVMGetEnumAttributeKindForName("zeroext", 7);
    for (unsigned i = 0; i <= count; i++) {
        LLVMTypeRef crossing = i == 0 ? result : parameters[i - 1];
        if (crossing != ctx->i1) {
            continue;
        }
        LLVMAttributeRef attribute = LLVMCreateEnumAttribute(ctx->context, zeroext, 0);
        if (!declared) {
            LLVMAddAttributeAtIndex(function, i, attribute);
        }
        LLVMAddCallSiteAttribute(made, i, attribute);
    }
    return made;
}

#define CALL(ctx, name, result, ...)                                                     \
    call(ctx, name, result, (LLVMValueRef[]){__VA_ARGS__},                               \
         sizeof((LLVMValueRef[]){__VA_ARGS__}) / sizeof(LLVMValueRef))

static LLVMTypeRef nothing(const CompilerContext *ctx)
{
    return LLVMVoidTypeInContext(ctx->context);
}

/* A text constant as a private global, and its length. */
static LLVMValueRef constant_text(CompilerContext *ctx, uint64_t packed, LLVMValueRef *length)
{
    size_t bytes;
    const char *text = fnb_constant_text(ctx->program, packed, &bytes);
    *length = integer(ctx, bytes);
    LLVMValueRef value = LLVMConstStringInContext(ctx->context, text, (unsigned)bytes, 1);
    LLVMValueRef global = LLVMAddGlobal(ctx->module, LLVMTypeOf(value), "text");
    LLVMSetInitializer(global, value);
    LLVMSetGlobalConstant(global, 1);
    LLVMSetLinkage(global, LLVMPrivateLinkage);
    LLVMSetUnnamedAddress(global, LLVMGlobalUnnamedAddr);
    return global;
}

/* The buffer and length of a text slot. */
static LLVMValueRef text_data(CompilerContext *ctx, Slot *slot, LLVMValueRef *length)
{
    bool is_volatile = is_cleared(ctx, slot->id);
    LLVMValueRef storage = storage_of(ctx, slot, FNB_TEXT);
    LLVMValueRef data_at = LLVMBuildStructGEP2(ctx->builder, ctx->text, storage, 0, "");
    LLVMValueRef length_at = LLVMBuildStructGEP2(ctx->builder, ctx->text, storage, 1, "");
    LLVMValueRef data = LLVMBuildLoad2(ctx->builder, ctx->ptr, data_at, "");
    *length = LLVMBuildLoad2(ctx->builder, ctx->i64, length_at, "");
    LLVMSetVolatile(data, is_volatile);
    LLVMSetVolatile(*length, is_volatile);
    return data;
}

/* An empty text record on the stack, for building text before it is used. */
static LLVMValueRef temporary_text(CompilerContext *ctx)
{
    LLVMValueRef storage = LLVMBuildAlloca(ctx->allocas, ctx->text, "parts");
    LLVMBuildStore(ctx->builder, LLVMConstNull(ctx->text), storage);
    return storage;
}

/* Reads an environment variable into a temporary, and gives its text. */
static LLVMValueRef env_text(CompilerContext *ctx, uint64_t name, LLVMValueRef *length);

/* Releases the text made for the instruction just compiled. */
static void release_temporaries(CompilerContext *ctx)
{
    for (size_t i = 0; i < ctx->temporary_count; i++) {
        CALL(ctx, "festrt_text_free", nothing(ctx), ctx->temporaries[i]);
    }
    ctx->temporary_count = 0;
}

/* Appends a value to text, as `print` would show it. */
static void append(CompilerContext *ctx, LLVMValueRef text, unsigned type, LLVMValueRef value,
                   LLVMValueRef length)
{
    switch (type) {
    case FNB_INTEGER:
        CALL(ctx, "festrt_append_integer", nothing(ctx), text, value);
        break;
    case FNB_DECIMAL:
        CALL(ctx, "festrt_append_decimal", nothing(ctx), text, value);
        break;
    case FNB_BOOLEAN:
        CALL(ctx, "festrt_append_boolean", nothing(ctx), text, value);
        break;
    default:
        CALL(ctx, "festrt_append_text", nothing(ctx), text, value, length);
        break;
    }
}

/* Appends the parts in operands[first..] to `text`. */
static void append_parts(CompilerContext *ctx, const FnbInstruction *instruction, size_t first,
                         LLVMValueRef text)
{
    for (size_t i = first; i + 1 < instruction->operand_count; i += 2) {
        uint64_t kind = fnb_operand(instruction, i);
        uint64_t value = fnb_operand(instruction, i + 1);
        LLVMValueRef length = NULL;
        if (kind == FNB_PART_CONSTANT) {
            LLVMValueRef data = constant_text(ctx, value, &length);
            append(ctx, text, FNB_TEXT, data, length);
        } else if (kind == FNB_TEXT) {
            LLVMValueRef data = text_data(ctx, slot_of(ctx, value), &length);
            append(ctx, text, FNB_TEXT, data, length);
        } else {
            append(ctx, text, (unsigned)kind, load(ctx, slot_of(ctx, value), (unsigned)kind), NULL);
        }
    }
}

/* Builds the text of the parts in operands[first..] into a temporary. */
static LLVMValueRef build_parts(CompilerContext *ctx, const FnbInstruction *instruction,
                                size_t first)
{
    LLVMValueRef text = temporary_text(ctx);
    append_parts(ctx, instruction, first, text);
    return text;
}

static LLVMValueRef env_text(CompilerContext *ctx, uint64_t name, LLVMValueRef *length)
{
    LLVMValueRef name_length = NULL;
    LLVMValueRef name_data = constant_text(ctx, name, &name_length);
    LLVMValueRef text = temporary_text(ctx);
    CALL(ctx, "festrt_env_get", nothing(ctx), text, name_data, name_length, location(ctx));
    if (ctx->temporary_count < sizeof ctx->temporaries / sizeof ctx->temporaries[0]) {
        ctx->temporaries[ctx->temporary_count++] = text;
    }
    LLVMValueRef data_at = LLVMBuildStructGEP2(ctx->builder, ctx->text, text, 0, "");
    LLVMValueRef length_at = LLVMBuildStructGEP2(ctx->builder, ctx->text, text, 1, "");
    *length = LLVMBuildLoad2(ctx->builder, ctx->i64, length_at, "");
    return LLVMBuildLoad2(ctx->builder, ctx->ptr, data_at, "");
}

/* The instruction's value operand: a constant of `type`, a slot's value, or
 * an environment variable. Text comes back as its buffer, with its length
 * in `*length`. */
static LLVMValueRef value_operand(CompilerContext *ctx, const FnbInstruction *instruction,
                                  unsigned type, LLVMValueRef *length)
{
    uint64_t operand = fnb_operand(instruction, 1);
    if (instruction->flags & FNB_VALUE_FROM_ENV) {
        return env_text(ctx, operand, length);
    }
    if (!(instruction->flags & FNB_VALUE_CONSTANT)) {
        Slot *slot = slot_of(ctx, operand);
        return type == FNB_TEXT ? text_data(ctx, slot, length) : load(ctx, slot, type);
    }
    double decimal;
    switch (type) {
    case FNB_TEXT:
        return constant_text(ctx, operand, length);
    case FNB_DECIMAL:
        memcpy(&decimal, &operand, sizeof decimal);
        return LLVMConstReal(ctx->f64, decimal);
    case FNB_BOOLEAN:
        return LLVMConstInt(ctx->i1, operand, 0);
    default:
        return integer(ctx, operand);
    }
}

/* Branches to a call of `fail_function`, which never returns, when
 * `failed` is true, and carries on otherwise. */
static void fail_if(CompilerContext *ctx, LLVMValueRef failed, const char *fail_function)
{
    LLVMBasicBlockRef fail = LLVMAppendBasicBlockInContext(ctx->context, ctx->function, "fail");
    LLVMBasicBlockRef next = LLVMAppendBasicBlockInContext(ctx->context, ctx->function, "next");
    LLVMBuildCondBr(ctx->builder, failed, fail, next);
    LLVMPositionBuilderAtEnd(ctx->builder, fail);
    CALL(ctx, fail_function, nothing(ctx), location(ctx));
    LLVMBuildUnreachable(ctx->builder);
    LLVMPositionBuilderAtEnd(ctx->builder, next);
}

/* ---- Handlers, one per opcode (specification.md 5.6) ---- */

static void compile_assign(CompilerContext *ctx, const FnbInstruction *instruction)
{
    Slot *slot = slot_of(ctx, fnb_operand(instruction, 0));
    unsigned type = (unsigned)(instruction->opcode - OP_MEMORY_ASSIGN);
    if (type == FNB_TEXT) {
        storage_of(ctx, slot, type); /* empty already: a slot not assigned holds no text */
    } else if (type == FNB_FILE) {
        /* What the handle is used for decides how its file opens (5.6). */
        CALL(ctx, "festrt_file_assign", nothing(ctx), storage_of(ctx, slot, type),
             LLVMConstInt(ctx->i32, (instruction->flags & FNB_FILE_USES) >> 8, 0));
    } else {
        store(ctx, slot, type, LLVMConstNull(type_of(ctx, type))); /* the default value (3.3) */
    }
}

static void compile_set(CompilerContext *ctx, const FnbInstruction *instruction)
{
    Slot *slot = slot_of(ctx, fnb_operand(instruction, 0));
    unsigned type = instruction->opcode == OP_MEMORY_SET_TEXT      ? FNB_TEXT
                    : instruction->opcode == OP_MEMORY_SET_INTEGER ? FNB_INTEGER
                    : instruction->opcode == OP_MEMORY_SET_DECIMAL ? FNB_DECIMAL
                                                                   : FNB_BOOLEAN;
    LLVMValueRef length = NULL;
    LLVMValueRef value = value_operand(ctx, instruction, type, &length);
    if (type == FNB_TEXT) {
        CALL(ctx, "festrt_text_set", nothing(ctx), storage_of(ctx, slot, FNB_TEXT), value, length);
    } else {
        store(ctx, slot, type, value);
    }
}

static void compile_set_file(CompilerContext *ctx, const FnbInstruction *instruction)
{
    Slot *slot = slot_of(ctx, fnb_operand(instruction, 0));
    LLVMValueRef file = storage_of(ctx, slot, FNB_FILE);
    if (instruction->flags & FNB_VALUE_CONSTANT) {
        LLVMValueRef length = NULL;
        LLVMValueRef path = constant_text(ctx, fnb_operand(instruction, 1), &length);
        CALL(ctx, "festrt_file_set_path", nothing(ctx), file, path, length);
    } else {
        /* A copy takes the path only: it is a handle of its own (3.8). */
        Slot *source = slot_of(ctx, fnb_operand(instruction, 1));
        CALL(ctx, "festrt_file_copy", nothing(ctx), file, storage_of(ctx, source, FNB_FILE));
    }
}

/* The text of the slot in operand `index`, whose type is `type`: a text
 * slot's own buffer, or the value written as `print` shows it. `*made` is
 * the temporary text to free afterwards, or NULL. */
static LLVMValueRef written_text(CompilerContext *ctx, const FnbInstruction *instruction,
                                 size_t index, unsigned type, LLVMValueRef *length,
                                 LLVMValueRef *made)
{
    Slot *slot = slot_of(ctx, fnb_operand(instruction, index));
    *made = NULL;
    if (type == FNB_TEXT) {
        return text_data(ctx, slot, length);
    }
    *made = temporary_text(ctx);
    append(ctx, *made, type, load(ctx, slot, type), NULL);
    LLVMValueRef data_at = LLVMBuildStructGEP2(ctx->builder, ctx->text, *made, 0, "");
    LLVMValueRef length_at = LLVMBuildStructGEP2(ctx->builder, ctx->text, *made, 1, "");
    *length = LLVMBuildLoad2(ctx->builder, ctx->i64, length_at, "");
    return LLVMBuildLoad2(ctx->builder, ctx->ptr, data_at, "");
}

static void compile_write(CompilerContext *ctx, const FnbInstruction *instruction)
{
    unsigned type = instruction->opcode & 0xF;
    LLVMValueRef append_flag =
        LLVMConstInt(ctx->i1, ((instruction->opcode >> 4) & 0xF) == FNB_APPEND, 0);
    LLVMValueRef length = NULL, made = NULL;
    LLVMValueRef data = written_text(ctx, instruction, 1, type, &length, &made);
    if (instruction->flags & FNB_VALUE_CONSTANT) {
        LLVMValueRef path_length = NULL;
        LLVMValueRef path = constant_text(ctx, fnb_operand(instruction, 0), &path_length);
        CALL(ctx, "festrt_path_write", nothing(ctx), path, path_length, data, length,
             append_flag, location(ctx));
    } else {
        Slot *file = slot_of(ctx, fnb_operand(instruction, 0));
        CALL(ctx, "festrt_file_write", nothing(ctx), storage_of(ctx, file, FNB_FILE), data,
             length, append_flag, location(ctx));
    }
    if (made != NULL) {
        CALL(ctx, "festrt_text_free", nothing(ctx), made);
    }
}

static void compile_read_file(CompilerContext *ctx, const FnbInstruction *instruction)
{
    Slot *slot = slot_of(ctx, fnb_operand(instruction, 0));
    LLVMValueRef length = NULL;
    LLVMValueRef path = constant_text(ctx, fnb_operand(instruction, 1), &length);
    CALL(ctx, "festrt_path_read", nothing(ctx), path, length, storage_of(ctx, slot, FNB_TEXT),
         location(ctx));
}

static void compile_set_text_parts(CompilerContext *ctx, const FnbInstruction *instruction)
{
    uint64_t target = fnb_operand(instruction, 0);
    Slot *slot = slot_of(ctx, target);
    /* Text that starts with the slot's own text and never reads it again
     * is an append: the rest is added in place, so a loop that grows text
     * a piece at a time doesn't copy the whole of it each time round. */
    bool grows = fnb_operand(instruction, 1) == FNB_TEXT && fnb_operand(instruction, 2) == target;
    for (size_t i = 3; grows && i + 1 < instruction->operand_count; i += 2) {
        grows = !(fnb_operand(instruction, i) == FNB_TEXT &&
                  fnb_operand(instruction, i + 1) == target);
    }
    if (grows) {
        append_parts(ctx, instruction, 3, storage_of(ctx, slot, FNB_TEXT));
        return;
    }
    /* Otherwise the text is built apart from the slot, which may be one of
     * its parts. */
    LLVMValueRef text = build_parts(ctx, instruction, 1);
    CALL(ctx, "festrt_text_move", nothing(ctx), storage_of(ctx, slot, FNB_TEXT), text);
}

static void compile_convert(CompilerContext *ctx, const FnbInstruction *instruction)
{
    unsigned source = (instruction->opcode >> 4) & 0xF;
    unsigned target = instruction->opcode & 0xF;
    Slot *slot = slot_of(ctx, fnb_operand(instruction, 0));
    LLVMValueRef length = NULL;
    if (source == FNB_FILE) {
        /* Reads from the handle's position to the end of the file. */
        Slot *file = slot_of(ctx, fnb_operand(instruction, 1));
        CALL(ctx, "festrt_file_read", nothing(ctx), storage_of(ctx, file, FNB_FILE),
             storage_of(ctx, slot, FNB_TEXT), location(ctx));
        return;
    }
    LLVMValueRef value = value_operand(ctx, instruction, source, &length);
    if (target == FNB_FILE) {
        CALL(ctx, "festrt_file_set_path", nothing(ctx), storage_of(ctx, slot, FNB_FILE), value,
             length);
        return;
    }

    if (target == FNB_TEXT) {
        LLVMValueRef text = temporary_text(ctx);
        append(ctx, text, source, value, NULL);
        CALL(ctx, "festrt_text_move", nothing(ctx), storage_of(ctx, slot, FNB_TEXT), text);
    } else if (source == FNB_TEXT) {
        const char *function = target == FNB_INTEGER   ? "festrt_text_to_integer"
                               : target == FNB_DECIMAL ? "festrt_text_to_decimal"
                                                       : "festrt_text_to_boolean";
        store(ctx, slot, target,
              CALL(ctx, function, type_of(ctx, target), value, length, location(ctx)));
    } else if (target == FNB_DECIMAL) {
        store(ctx, slot, target, LLVMBuildSIToFP(ctx->builder, value, ctx->f64, ""));
    } else {
        store(ctx, slot, target,
              CALL(ctx, "festrt_decimal_to_integer", ctx->i64, value, location(ctx)));
    }
}

static void compile_print(CompilerContext *ctx, const FnbInstruction *instruction)
{
    Slot *slot = slot_of(ctx, fnb_operand(instruction, 0));
    LLVMValueRef length = NULL;
    switch (instruction->opcode) {
    case OP_PRINT_INTEGER:
        CALL(ctx, "festrt_print_integer", nothing(ctx), load(ctx, slot, FNB_INTEGER));
        break;
    case OP_PRINT_DECIMAL:
        CALL(ctx, "festrt_print_decimal", nothing(ctx), load(ctx, slot, FNB_DECIMAL));
        break;
    case OP_PRINT_BOOLEAN:
        CALL(ctx, "festrt_print_boolean", nothing(ctx), load(ctx, slot, FNB_BOOLEAN));
        break;
    default: {
        LLVMValueRef data = (instruction->flags & FNB_VALUE_FROM_ENV)
                                ? env_text(ctx, fnb_operand(instruction, 0), &length)
                                : text_data(ctx, slot, &length);
        CALL(ctx, "festrt_print_text", nothing(ctx), data, length);
        break;
    }
    }
}

static void compile_print_text_constant(CompilerContext *ctx, const FnbInstruction *instruction)
{
    LLVMValueRef length = NULL;
    LLVMValueRef data = constant_text(ctx, fnb_operand(instruction, 0), &length);
    CALL(ctx, "festrt_print_text", nothing(ctx), data, length);
}

static void compile_print_text_parts(CompilerContext *ctx, const FnbInstruction *instruction)
{
    LLVMValueRef text = build_parts(ctx, instruction, 0);
    LLVMValueRef data_at = LLVMBuildStructGEP2(ctx->builder, ctx->text, text, 0, "");
    LLVMValueRef length_at = LLVMBuildStructGEP2(ctx->builder, ctx->text, text, 1, "");
    CALL(ctx, "festrt_print_text", nothing(ctx),
         LLVMBuildLoad2(ctx->builder, ctx->ptr, data_at, ""),
         LLVMBuildLoad2(ctx->builder, ctx->i64, length_at, ""));
    CALL(ctx, "festrt_text_free", nothing(ctx), text);
}

static void compile_free(CompilerContext *ctx, const FnbInstruction *instruction)
{
    /* Only text holds anything to release, and releasing empty text does
     * nothing, so the slot's current type doesn't need to be known. */
    Slot *slot = slot_of(ctx, fnb_operand(instruction, 0));
    if (slot->storage[FNB_TEXT] != NULL) {
        CALL(ctx, "festrt_text_free", nothing(ctx), slot->storage[FNB_TEXT]);
    }
    if (slot->storage[FNB_FILE] != NULL) {
        CALL(ctx, "festrt_file_free", nothing(ctx), slot->storage[FNB_FILE]);
    }
}

static void compile_clear(CompilerContext *ctx, const FnbInstruction *instruction)
{
    Slot *slot = slot_of(ctx, fnb_operand(instruction, 0));
    LLVMTypeRef overloads[2] = {ctx->ptr, ctx->i64};
    unsigned id = LLVMLookupIntrinsicID("llvm.memset", 11);
    LLVMValueRef memset_function = LLVMGetIntrinsicDeclaration(ctx->module, id, overloads, 2);
    /* Every storage the slot has is zeroed: the one in use, and any that
     * held an earlier type. */
    for (unsigned type = FNB_TEXT; type <= FNB_FILE; type++) {
        if (slot->storage[type] == NULL) {
            continue;
        }
        if (type == FNB_TEXT) {
            CALL(ctx, "festrt_text_clear", nothing(ctx), slot->storage[type]);
        } else if (type == FNB_FILE) {
            CALL(ctx, "festrt_file_clear", nothing(ctx), slot->storage[type]);
        }
        /* A volatile memset, which optimization can never remove (6.4). */
        LLVMValueRef arguments[4] = {slot->storage[type], LLVMConstInt(ctx->i8, 0, 0),
                                     LLVMSizeOf(type_of(ctx, type)), LLVMConstInt(ctx->i1, 1, 0)};
        LLVMBuildCall2(ctx->builder, LLVMIntrinsicGetType(ctx->context, id, overloads, 2),
                       memset_function, arguments, 4, "");
    }
}

static void compile_arithmetic(CompilerContext *ctx, const FnbInstruction *instruction)
{
    /* Odd opcodes are the integer forms: ADD, SUBTRACT, MULTIPLY, DIVIDE. */
    unsigned operation = (unsigned)(instruction->opcode - OP_ADD_INTEGER) / 2;
    Slot *slot = slot_of(ctx, fnb_operand(instruction, 0));
    unsigned type = (instruction->opcode - OP_ADD_INTEGER) % 2 == 0 ? FNB_INTEGER : FNB_DECIMAL;
    LLVMValueRef length = NULL;
    LLVMValueRef left = load(ctx, slot, type);
    LLVMValueRef right = value_operand(
        ctx, instruction, (instruction->flags & FNB_VALUE_WIDEN) ? FNB_INTEGER : type, &length);

    if (type == FNB_DECIMAL) {
        if (instruction->flags & FNB_VALUE_WIDEN) {
            right = LLVMBuildSIToFP(ctx->builder, right, ctx->f64, "");
        }
        LLVMValueRef result;
        switch (operation) {
        case 0:
            result = LLVMBuildFAdd(ctx->builder, left, right, "");
            break;
        case 1:
            result = LLVMBuildFSub(ctx->builder, left, right, "");
            break;
        case 2:
            result = LLVMBuildFMul(ctx->builder, left, right, "");
            break;
        default:
            fail_if(ctx,
                    LLVMBuildFCmp(ctx->builder, LLVMRealOEQ, right, LLVMConstReal(ctx->f64, 0), ""),
                    "festrt_fail_divide");
            result = LLVMBuildFDiv(ctx->builder, left, right, "");
            break;
        }
        store(ctx, slot, type, result);
        return;
    }

    if (operation == 3) {
        fail_if(ctx, LLVMBuildICmp(ctx->builder, LLVMIntEQ, right, integer(ctx, 0), ""),
                "festrt_fail_divide");
        /* The one quotient that doesn't fit: the lowest integer over -1. */
        LLVMValueRef lowest =
            LLVMBuildICmp(ctx->builder, LLVMIntEQ, left, integer(ctx, UINT64_C(1) << 63), "");
        LLVMValueRef minus_one =
            LLVMBuildICmp(ctx->builder, LLVMIntEQ, right, integer(ctx, UINT64_MAX), "");
        fail_if(ctx, LLVMBuildAnd(ctx->builder, lowest, minus_one, ""), "festrt_fail_overflow");
        store(ctx, slot, type, LLVMBuildSDiv(ctx->builder, left, right, ""));
        return;
    }

    /* The overflow-checking intrinsics give the result and a flag. */
    static const char *const names[] = {"llvm.sadd.with.overflow", "llvm.ssub.with.overflow",
                                        "llvm.smul.with.overflow"};
    unsigned id = LLVMLookupIntrinsicID(names[operation], strlen(names[operation]));
    LLVMValueRef function = LLVMGetIntrinsicDeclaration(ctx->module, id, &ctx->i64, 1);
    LLVMValueRef arguments[2] = {left, right};
    LLVMValueRef pair =
        LLVMBuildCall2(ctx->builder, LLVMIntrinsicGetType(ctx->context, id, &ctx->i64, 1),
                       function, arguments, 2, "");
    LLVMValueRef result = LLVMBuildExtractValue(ctx->builder, pair, 0, "");
    fail_if(ctx, LLVMBuildExtractValue(ctx->builder, pair, 1, ""), "festrt_fail_overflow");
    store(ctx, slot, type, result);
}

static void compile_read_input(CompilerContext *ctx, const FnbInstruction *instruction)
{
    Slot *slot = slot_of(ctx, fnb_operand(instruction, 0));
    unsigned type = (unsigned)(instruction->opcode - OP_READ_INPUT);
    switch (type) {
    case FNB_INTEGER:
        store(ctx, slot, type, CALL(ctx, "festrt_read_input_integer", ctx->i64, location(ctx)));
        break;
    case FNB_DECIMAL:
        store(ctx, slot, type, CALL(ctx, "festrt_read_input_decimal", ctx->f64, location(ctx)));
        break;
    case FNB_BOOLEAN:
        store(ctx, slot, type, CALL(ctx, "festrt_read_input_boolean", ctx->i1, location(ctx)));
        break;
    default:
        CALL(ctx, "festrt_read_input_text", nothing(ctx), storage_of(ctx, slot, FNB_TEXT),
             location(ctx));
        break;
    }
}

/* One side of a comparison of `type`: a constant, or a slot's value, which
 * `widen` turns from an integer into a decimal. */
static LLVMValueRef compared(CompilerContext *ctx, unsigned type, uint64_t operand,
                             bool is_constant, bool widen, unsigned source,
                             LLVMValueRef *length)
{
    double decimal;
    if (source == FNB_SOURCE_ENV) {
        return env_text(ctx, operand, length);
    }
    if (!is_constant) {
        Slot *slot = slot_of(ctx, operand);
        if (type == FNB_TEXT) {
            return text_data(ctx, slot, length);
        }
        if (widen) {
            return LLVMBuildSIToFP(ctx->builder, load(ctx, slot, FNB_INTEGER), ctx->f64, "");
        }
        return load(ctx, slot, type);
    }
    switch (type) {
    case FNB_TEXT:
        return constant_text(ctx, operand, length);
    case FNB_DECIMAL:
        memcpy(&decimal, &operand, sizeof decimal);
        return LLVMConstReal(ctx->f64, decimal);
    case FNB_BOOLEAN:
        return LLVMConstInt(ctx->i1, operand, 0);
    default:
        return integer(ctx, operand);
    }
}

/* Tests the instruction's conditions in order. The first false one jumps
 * to `other`, which is how `and` short-circuits (5.4); when all are true,
 * the code that follows runs. */
static void compile_conditions(CompilerContext *ctx, const FnbInstruction *instruction,
                               LLVMBasicBlockRef other)
{
    static const LLVMIntPredicate integers[] = {LLVMIntEQ,  LLVMIntNE,  LLVMIntSGT,
                                                LLVMIntSLT, LLVMIntSGE, LLVMIntSLE};
    static const LLVMRealPredicate decimals[] = {LLVMRealOEQ, LLVMRealUNE, LLVMRealOGT,
                                                 LLVMRealOLT, LLVMRealOGE, LLVMRealOLE};
    for (size_t i = 0; i + 2 < instruction->operand_count; i += FNB_CONDITION_OPERANDS) {
        uint64_t comparison = fnb_operand(instruction, i);
        unsigned type = (unsigned)(comparison & 0xF);
        unsigned which = (unsigned)((comparison >> 4) & 0xF) - FNB_EQUALS;
        LLVMValueRef left_length = NULL, right_length = NULL;
        LLVMValueRef left = NULL, right = NULL;
        LLVMValueRef holds;
        if (comparison != OP_INPUT_REMAINS && comparison != OP_ENV_HAS) {
            left = compared(ctx, type, fnb_operand(instruction, i + 1),
                            (comparison & FNB_LEFT_CONSTANT) != 0,
                            (comparison & FNB_LEFT_WIDEN) != 0,
                            (unsigned)((comparison >> FNB_LEFT_SOURCE_SHIFT) & 0xF), &left_length);
            right = compared(ctx, type, fnb_operand(instruction, i + 2),
                             (comparison & FNB_RIGHT_CONSTANT) != 0,
                             (comparison & FNB_RIGHT_WIDEN) != 0,
                             (unsigned)((comparison >> FNB_RIGHT_SOURCE_SHIFT) & 0xF),
                             &right_length);
        }
        if (comparison == OP_INPUT_REMAINS) {
            holds = call(ctx, "festrt_input_remains", ctx->i1, NULL, 0);
        } else if (comparison == OP_ENV_HAS) {
            LLVMValueRef name_length = NULL;
            LLVMValueRef name = constant_text(ctx, fnb_operand(instruction, i + 1), &name_length);
            holds = CALL(ctx, "festrt_env_has", ctx->i1, name, name_length);
        } else if (type == FNB_DECIMAL) {
            holds = LLVMBuildFCmp(ctx->builder, decimals[which], left, right, "");
        } else if (type == FNB_TEXT) {
            LLVMValueRef order = CALL(ctx, "festrt_text_compare", ctx->i32, left, left_length,
                                      right, right_length);
            holds = LLVMBuildICmp(ctx->builder, integers[which], order,
                                  LLVMConstInt(ctx->i32, 0, 0), "");
        } else {
            holds = LLVMBuildICmp(ctx->builder, integers[which], left, right, "");
        }
        /* Text read for the comparison is released on both ways out. */
        release_temporaries(ctx);
        LLVMBasicBlockRef next =
            LLVMAppendBasicBlockInContext(ctx->context, ctx->function, "holds");
        LLVMBuildCondBr(ctx->builder, holds, next, other);
        LLVMPositionBuilderAtEnd(ctx->builder, next);
    }
}

static Frame *open_frame(CompilerContext *ctx)
{
    if (ctx->frame_count == ctx->frame_capacity) {
        size_t capacity = ctx->frame_capacity ? ctx->frame_capacity * 2 : 16;
        Frame *frames = realloc(ctx->frames, capacity * sizeof *frames);
        if (frames == NULL) {
            ctx->out_of_memory = true;
            return NULL;
        }
        ctx->frames = frames;
        ctx->frame_capacity = capacity;
    }
    Frame *frame = &ctx->frames[ctx->frame_count++];
    memset(frame, 0, sizeof *frame);
    return frame;
}

static void compile_if(CompilerContext *ctx, const FnbInstruction *instruction)
{
    Frame *frame = open_frame(ctx);
    if (frame != NULL) {
        frame->other = LLVMAppendBasicBlockInContext(ctx->context, ctx->function, "else");
        compile_conditions(ctx, instruction, frame->other);
    }
}

static void compile_while(CompilerContext *ctx, const FnbInstruction *instruction)
{
    Frame *frame = open_frame(ctx);
    if (frame != NULL) {
        frame->loop = true;
        frame->head = LLVMAppendBasicBlockInContext(ctx->context, ctx->function, "while");
        frame->other = LLVMAppendBasicBlockInContext(ctx->context, ctx->function, "done");
        LLVMBuildBr(ctx->builder, frame->head);
        LLVMPositionBuilderAtEnd(ctx->builder, frame->head);
        compile_conditions(ctx, instruction, frame->other);
    }
}

static void compile_else(CompilerContext *ctx, const FnbInstruction *instruction)
{
    (void)instruction;
    if (ctx->frame_count == 0) {
        return;
    }
    Frame *frame = &ctx->frames[ctx->frame_count - 1];
    frame->has_else = true;
    frame->end = LLVMAppendBasicBlockInContext(ctx->context, ctx->function, "end");
    LLVMBuildBr(ctx->builder, frame->end);
    LLVMPositionBuilderAtEnd(ctx->builder, frame->other);
}

static void compile_end(CompilerContext *ctx, const FnbInstruction *instruction)
{
    (void)instruction;
    if (ctx->frame_count == 0) {
        return;
    }
    Frame frame = ctx->frames[--ctx->frame_count];
    /* A loop goes back to its test; an IF falls through to what follows. */
    LLVMBasicBlockRef next = frame.loop ? frame.other : frame.has_else ? frame.end : frame.other;
    LLVMBuildBr(ctx->builder, frame.loop ? frame.head : next);
    LLVMPositionBuilderAtEnd(ctx->builder, next);
}

/* The dispatch table: indexed by opcode, as specification.md 6.1 asks. */
#define TABLE_SIZE 0x0A06

static const InstructionHandler instruction_table[TABLE_SIZE] = {
    [OP_MEMORY_ASSIGN + FNB_TEXT] = compile_assign,
    [OP_MEMORY_ASSIGN + FNB_INTEGER] = compile_assign,
    [OP_MEMORY_ASSIGN + FNB_DECIMAL] = compile_assign,
    [OP_MEMORY_ASSIGN + FNB_BOOLEAN] = compile_assign,
    [OP_MEMORY_ASSIGN + FNB_FILE] = compile_assign,
    [OP_MEMORY_SET_FILE] = compile_set_file,
    [OP_CONVERT_PAIR(FNB_TEXT, FNB_FILE)] = compile_convert,
    [OP_CONVERT_PAIR(FNB_FILE, FNB_TEXT)] = compile_convert,
    [OP_FILE_AS(FNB_WRITE, FNB_TEXT)] = compile_write,
    [OP_FILE_AS(FNB_WRITE, FNB_INTEGER)] = compile_write,
    [OP_FILE_AS(FNB_WRITE, FNB_DECIMAL)] = compile_write,
    [OP_FILE_AS(FNB_WRITE, FNB_BOOLEAN)] = compile_write,
    [OP_FILE_AS(FNB_APPEND, FNB_TEXT)] = compile_write,
    [OP_FILE_AS(FNB_APPEND, FNB_INTEGER)] = compile_write,
    [OP_FILE_AS(FNB_APPEND, FNB_DECIMAL)] = compile_write,
    [OP_FILE_AS(FNB_APPEND, FNB_BOOLEAN)] = compile_write,
    [OP_READ_FILE_TEXT] = compile_read_file,
    [OP_MEMORY_SET_TEXT] = compile_set,
    [OP_MEMORY_SET_TEXT_PARTS] = compile_set_text_parts,
    [OP_MEMORY_SET_INTEGER] = compile_set,
    [OP_MEMORY_SET_DECIMAL] = compile_set,
    [OP_MEMORY_SET_BOOLEAN] = compile_set,
    [OP_CONVERT_PAIR(FNB_TEXT, FNB_INTEGER)] = compile_convert,
    [OP_CONVERT_PAIR(FNB_TEXT, FNB_DECIMAL)] = compile_convert,
    [OP_CONVERT_PAIR(FNB_TEXT, FNB_BOOLEAN)] = compile_convert,
    [OP_CONVERT_PAIR(FNB_INTEGER, FNB_TEXT)] = compile_convert,
    [OP_CONVERT_PAIR(FNB_INTEGER, FNB_DECIMAL)] = compile_convert,
    [OP_CONVERT_PAIR(FNB_DECIMAL, FNB_TEXT)] = compile_convert,
    [OP_CONVERT_PAIR(FNB_DECIMAL, FNB_INTEGER)] = compile_convert,
    [OP_CONVERT_PAIR(FNB_BOOLEAN, FNB_TEXT)] = compile_convert,
    [OP_PRINT_TEXT] = compile_print,
    [OP_PRINT_TEXT_CONSTANT] = compile_print_text_constant,
    [OP_PRINT_TEXT_PARTS] = compile_print_text_parts,
    [OP_PRINT_INTEGER] = compile_print,
    [OP_PRINT_DECIMAL] = compile_print,
    [OP_PRINT_BOOLEAN] = compile_print,
    [OP_MEMORY_FREE] = compile_free,
    [OP_MEMORY_CLEAR] = compile_clear,
    [OP_IF] = compile_if,
    [OP_WHILE] = compile_while,
    [OP_ELSE] = compile_else,
    [OP_END] = compile_end,
    [OP_ADD_INTEGER] = compile_arithmetic,
    [OP_ADD_DECIMAL] = compile_arithmetic,
    [OP_SUBTRACT_INTEGER] = compile_arithmetic,
    [OP_SUBTRACT_DECIMAL] = compile_arithmetic,
    [OP_MULTIPLY_INTEGER] = compile_arithmetic,
    [OP_MULTIPLY_DECIMAL] = compile_arithmetic,
    [OP_DIVIDE_INTEGER] = compile_arithmetic,
    [OP_DIVIDE_DECIMAL] = compile_arithmetic,
    [OP_READ_INPUT + FNB_TEXT] = compile_read_input,
    [OP_READ_INPUT + FNB_INTEGER] = compile_read_input,
    [OP_READ_INPUT + FNB_DECIMAL] = compile_read_input,
    [OP_READ_INPUT + FNB_BOOLEAN] = compile_read_input,
};

/* Marks the failure functions as never returning, once they are declared. */
static void mark_noreturn(CompilerContext *ctx, const char *name)
{
    LLVMValueRef function = LLVMGetNamedFunction(ctx->module, name);
    if (function != NULL) {
        unsigned kind = LLVMGetEnumAttributeKindForName("noreturn", 8);
        LLVMAddAttributeAtIndex(function, (LLVMAttributeIndex)LLVMAttributeFunctionIndex,
                                LLVMCreateEnumAttribute(ctx->context, kind, 0));
    }
}

LLVMModuleRef compile_program(LLVMContextRef context, const FnbProgram *program,
                              const size_t *lines)
{
    CompilerContext ctx;
    memset(&ctx, 0, sizeof ctx);
    ctx.context = context;
    ctx.program = program;
    ctx.lines = lines;
    ctx.i1 = LLVMInt1TypeInContext(context);
    ctx.i8 = LLVMInt8TypeInContext(context);
    ctx.i32 = LLVMInt32TypeInContext(context);
    ctx.i64 = LLVMInt64TypeInContext(context);
    ctx.f64 = LLVMDoubleTypeInContext(context);
    ctx.ptr = LLVMPointerTypeInContext(context, 0);
    LLVMTypeRef fields[3] = {ctx.ptr, ctx.i64, ctx.i64};
    ctx.text = LLVMStructTypeInContext(context, fields, 3, 0);
    /* libfestrt's FestFile: a path, its length, a descriptor, a state, a
     * buffer, how full it is, and links to the other open files. */
    LLVMTypeRef file_fields[8] = {ctx.ptr, ctx.i64, ctx.i32, ctx.i32,
                                  ctx.ptr, ctx.i64, ctx.ptr, ctx.ptr};
    ctx.file = LLVMStructTypeInContext(context, file_fields, 8, 0);

    /* The loader has checked every slot, so the table only needs room for
     * as many slots as there are operands. */
    ctx.slot_capacity = 16;
    while (ctx.slot_capacity < 2 * (program->operand_count + 1)) {
        ctx.slot_capacity *= 2;
    }
    ctx.slots = calloc(ctx.slot_capacity, sizeof *ctx.slots);
    ctx.cleared = calloc(program->instruction_count + 1, sizeof *ctx.cleared);
    if (ctx.slots == NULL || ctx.cleared == NULL) {
        free(ctx.slots);
        free(ctx.cleared);
        return NULL;
    }
    for (size_t i = 0; i < program->instruction_count; i++) {
        FnbInstruction instruction = fnb_instruction(program, i);
        if (instruction.opcode == OP_MEMORY_CLEAR) {
            ctx.cleared[ctx.cleared_count++] = (uint32_t)fnb_operand(&instruction, 0);
        }
    }

    ctx.module = LLVMModuleCreateWithNameInContext("festina", context);
    ctx.function = LLVMAddFunction(ctx.module, FESTINA_MAIN,
                                   LLVMFunctionType(LLVMVoidTypeInContext(context), NULL, 0, 0));
    LLVMBasicBlockRef entry = LLVMAppendBasicBlockInContext(context, ctx.function, "entry");
    LLVMBasicBlockRef body = LLVMAppendBasicBlockInContext(context, ctx.function, "body");
    ctx.allocas = LLVMCreateBuilderInContext(context);
    ctx.builder = LLVMCreateBuilderInContext(context);
    LLVMPositionBuilderAtEnd(ctx.allocas, entry);
    LLVMPositionBuilderAtEnd(ctx.builder, body);

    for (ctx.index = 0; ctx.index < program->instruction_count; ctx.index++) {
        FnbInstruction instruction = fnb_instruction(program, ctx.index);
        /* The loader accepts only opcodes it knows; a missing handler here
         * would be a fault in this table, and the instruction is skipped. */
        if (instruction.opcode < TABLE_SIZE && instruction_table[instruction.opcode] != NULL) {
            instruction_table[instruction.opcode](&ctx, &instruction);
            release_temporaries(&ctx);
        }
    }

    /* Text still assigned when the program ends is released (6.3). */
    for (size_t i = 0; i < ctx.slot_capacity; i++) {
        if (ctx.slots[i].id != 0 && ctx.slots[i].storage[FNB_TEXT] != NULL) {
            CALL(&ctx, "festrt_text_free", nothing(&ctx), ctx.slots[i].storage[FNB_TEXT]);
        }
        /* Files still open when the program ends are closed (3.8). */
        if (ctx.slots[i].id != 0 && ctx.slots[i].storage[FNB_FILE] != NULL) {
            CALL(&ctx, "festrt_file_free", nothing(&ctx), ctx.slots[i].storage[FNB_FILE]);
        }
    }
    LLVMBuildRetVoid(ctx.builder);
    LLVMBuildBr(ctx.allocas, body);
    mark_noreturn(&ctx, "festrt_fail_overflow");
    mark_noreturn(&ctx, "festrt_fail_divide");

    LLVMDisposeBuilder(ctx.builder);
    LLVMDisposeBuilder(ctx.allocas);
    free(ctx.slots);
    free(ctx.cleared);
    free(ctx.frames);
    if (ctx.out_of_memory) {
        LLVMDisposeModule(ctx.module);
        return NULL;
    }
    return ctx.module;
}
