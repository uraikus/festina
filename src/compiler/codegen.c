#include "codegen.h"

#include "routes.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* One assigned slot: where it lives and what it holds. */
typedef struct {
    uint32_t id; /* 0 marks an empty entry */
    /* Its storage for each type it is ever assigned, by type code. Which
     * one is in use at an instruction is the instruction's own type: every
     * opcode is typed, and the loader has checked each against the slot. */
    LLVMValueRef storage[FNB_GROUP + 1];
    size_t owner;  /* the function that assigned it, by its serial number */
    unsigned type; /* the type its latest assign gave it */
} Slot;

/* An IF, WHILE or NONBLOCKING that is still open. */
typedef struct {
    bool loop;
    bool block; /* NONBLOCKING and ON_REQUEST: its body is a function of its own */
    bool request; /* ON_REQUEST: the function is handed to the http kit */
    bool route;   /* ON_ROUTE: the function is one `use route` may call */
    size_t opened; /* the instruction that opened it */
    bool has_else;
    LLVMBasicBlockRef head;  /* WHILE: where its condition is tested */
    LLVMBasicBlockRef other; /* where a false condition goes */
    LLVMBasicBlockRef end;   /* IF with an ELSE: where both parts meet */
    LLVMValueRef item_text;  /* FOR_EACH over text or things: the item's storage, let go
                                of where the loop ends */
    bool item_thing;         /* that item is a thing */
    bool error;               /* ON_ERROR: the function is handed to libfestrt */
    bool attempt;             /* ATTEMPT (3.22) */
    LLVMBasicBlockRef caught; /* ATTEMPT: where a failure inside it goes */
} Frame;

/* What an attempt keeps for the lines that read it: in the frame of the
 * function it sits in. */
typedef struct {
    size_t index; /* its ATTEMPT instruction */
    LLVMValueRef failed, message, line;
} Attempt;

/* Storage a block reaches in a context around it. */
typedef struct {
    LLVMValueRef outer; /* the storage, in the function that owns it */
    size_t owner;       /* that function's serial number */
    LLVMValueRef local; /* a pointer to it, in this function */
} Capture;

/* Text or a file a function's slots hold, to release where it ends. */
typedef struct {
    LLVMValueRef storage;
    unsigned type;
} Owned;

/* One function being built: the main program, or the body of a
 * non-blocking block (specification.md 6.6). */
typedef struct {
    LLVMValueRef function;
    LLVMBuilderRef builder, allocas;
    size_t serial;
    size_t block;   /* the index of its NONBLOCKING instruction */
    bool coroutine; /* it can pause: every block, and the main program when
                       the program has any */
    LLVMValueRef id, handle;
    LLVMValueRef runtime; /* its FestContext in libfestrt */
    LLVMValueRef outer;   /* a block's parameter: pointers to the storage it
                             reaches in the contexts around it */
    LLVMBasicBlockRef cleanup, suspend;
    unsigned kind; /* 0 the main program, 1 a non-blocking block, 2 a request's or a
                      route's block, 3 the `on error` block */
    LLVMBasicBlockRef failed; /* where a failure no attempt catches goes; made when
                                 first needed */
    Capture *captures;
    size_t capture_count, capture_capacity;
    Owned *owned;
    size_t owned_count, owned_capacity;
} Function;

/* One piece of a route's path, and one route (specification.md 3.16). */
typedef struct {
    const char *text; /* without the colon of a parameter */
    size_t length;
    bool parameter;
} RoutePiece;

typedef struct {
    size_t index; /* its ON_ROUTE instruction */
    LLVMValueRef function;
    /* In the main program's frame: a pointer to what the route's function
     * is started with, filled where the route's block ends. */
    LLVMValueRef outer_slot;
    RoutePiece *pieces;
    size_t piece_count;
} Route;

typedef struct {
    LLVMContextRef context;
    LLVMModuleRef module;
    /* The function being built now: the innermost of `functions`. */
    LLVMBuilderRef builder;  /* where instructions go */
    LLVMBuilderRef allocas;  /* the entry block, which holds every slot */
    LLVMValueRef function;
    Function *functions; /* the main program, then each block that is open */
    size_t function_count, function_capacity;
    size_t serials; /* how many functions have been begun */
    Route *routes; /* every ON_ROUTE, in order */
    size_t route_count;
    const Route *route; /* the one whose block is being compiled */
    /* The request block's function and what it is started with, kept until
     * the last of the request and route blocks has ended: requests are
     * answered from there on, when every route is ready. */
    LLVMValueRef request_function, request_outer;
    size_t last_handler; /* the last ON_REQUEST or ON_ROUTE instruction */
    const FnbProgram *program;
    const size_t *lines;
    size_t index; /* the instruction being compiled */

    LLVMTypeRef i1, i8, i32, i64, f64, ptr, text, file, group;

    Slot *slots;
    size_t slot_capacity; /* a power of two */
    uint32_t *cleared;    /* slots some instruction clears (6.4) */
    size_t cleared_count;
    Frame *frames;
    size_t frame_count, frame_capacity;
    bool attempts; /* the program has an ATTEMPT or an ON_ERROR */
    bool on_error; /* the program has an ON_ERROR */
    Attempt *attempt_list;
    size_t attempt_count, attempt_capacity;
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
    case FNB_THING:
        return ctx->ptr; /* a pointer to libfestrt's FestThing, or nothing */
    case FNB_GROUP:
        return ctx->group;
    default:
        return ctx->text;
    }
}

static Function *current(CompilerContext *ctx)
{
    return &ctx->functions[ctx->function_count - 1];
}

/* Storage of type `type` in the function being built, made in its entry
 * block. Text and files start as empty records, and are empty whenever the
 * slot isn't assigned, so releasing them is always safe; the function
 * releases them where it ends. */
static LLVMValueRef new_storage(CompilerContext *ctx, unsigned type)
{
    Function *f = current(ctx);
    LLVMTypeRef held = type_of(ctx, type);
    LLVMValueRef storage = LLVMBuildAlloca(ctx->allocas, held, "slot");
    if (type == FNB_TEXT || type == FNB_FILE || type == FNB_GROUP || type == FNB_THING) {
        LLVMBuildStore(ctx->allocas, LLVMConstNull(held), storage);
        if (f->owned_count == f->owned_capacity) {
            size_t capacity = f->owned_capacity ? f->owned_capacity * 2 : 16;
            Owned *owned = realloc(f->owned, capacity * sizeof *owned);
            if (owned == NULL) {
                ctx->out_of_memory = true;
                return storage;
            }
            f->owned = owned;
            f->owned_capacity = capacity;
        }
        f->owned[f->owned_count++] = (Owned){storage, type};
    }
    return storage;
}

/* A pointer, in function `at`, to storage that the function with serial
 * number `owner` holds. A block reaches the slots of the contexts around
 * it through pointers its starter hands it (6.6); each is read once, in
 * the block's entry, and which ones a block needs is found as its body is
 * compiled. */
static LLVMValueRef reach(CompilerContext *ctx, size_t at, LLVMValueRef storage, size_t owner)
{
    Function *f = &ctx->functions[at];
    if (f->serial == owner || at == 0) {
        return storage;
    }
    for (size_t i = 0; i < f->capture_count; i++) {
        if (f->captures[i].outer == storage) {
            return f->captures[i].local;
        }
    }
    if (f->capture_count == f->capture_capacity) {
        size_t capacity = f->capture_capacity ? f->capture_capacity * 2 : 8;
        Capture *captures = realloc(f->captures, capacity * sizeof *captures);
        if (captures == NULL) {
            ctx->out_of_memory = true;
            return storage;
        }
        f->captures = captures;
        f->capture_capacity = capacity;
    }
    LLVMValueRef index = LLVMConstInt(ctx->i64, f->capture_count, 0);
    LLVMValueRef place = LLVMBuildGEP2(f->allocas, ctx->ptr, f->outer, &index, 1, "");
    LLVMValueRef local = LLVMBuildLoad2(f->allocas, ctx->ptr, place, "outer");
    f->captures[f->capture_count++] = (Capture){storage, owner, local};
    return local;
}

/* The slot's storage for `type`, as the function being built reaches it. */
static LLVMValueRef storage_of(CompilerContext *ctx, Slot *slot, unsigned type)
{
    if (slot->storage[type] == NULL) {
        /* The loader has seen an assign before every use, and the assign
         * makes the storage; this keeps a program that slipped past it
         * from reaching for storage that isn't there. */
        for (unsigned other = 0; other <= FNB_GROUP; other++) {
            if (slot->storage[other] != NULL && slot->owner != current(ctx)->serial) {
                return new_storage(ctx, type);
            }
        }
        slot->owner = current(ctx)->serial;
        slot->storage[type] = new_storage(ctx, type);
    }
    return reach(ctx, ctx->function_count - 1, slot->storage[type], slot->owner);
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

/* Reads text from outside the program into a temporary, and gives it: an
 * environment variable, or a property of the request being answered. */
static void leave_if_failed(CompilerContext *ctx);
static LLVMValueRef source_text(CompilerContext *ctx, unsigned source, uint64_t name,
                                LLVMValueRef *length);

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

/* ---- Properties (specification.md 3.19) ---- */

/* The thing a property operand names: the pointer its slot holds. */
static LLVMValueRef thing_of(CompilerContext *ctx, uint64_t operand)
{
    Slot *slot = slot_of(ctx, operand >> 32);
    return LLVMBuildLoad2(ctx->builder, ctx->ptr, storage_of(ctx, slot, FNB_THING), "");
}

/* The name a property operand carries, as constant bytes. */
static LLVMValueRef property_name(CompilerContext *ctx, uint64_t operand, LLVMValueRef *length)
{
    size_t size;
    const char *name = fnb_property_name(ctx->program, operand, &size);
    *length = integer(ctx, size);
    LLVMValueRef value = LLVMConstStringInContext(ctx->context, name, (unsigned)size, 1);
    LLVMValueRef global = LLVMAddGlobal(ctx->module, LLVMTypeOf(value), "name");
    LLVMSetInitializer(global, value);
    LLVMSetGlobalConstant(global, 1);
    LLVMSetLinkage(global, LLVMPrivateLinkage);
    LLVMSetUnnamedAddress(global, LLVMGlobalUnnamedAddr);
    return global;
}

/* A property read as a number or a boolean. */
static LLVMValueRef property_as(CompilerContext *ctx, uint64_t operand, unsigned type)
{
    LLVMValueRef length = NULL;
    LLVMValueRef name = property_name(ctx, operand, &length);
    return CALL(ctx,
                type == FNB_INTEGER   ? "festrt_thing_get_integer"
                : type == FNB_DECIMAL ? "festrt_thing_get_decimal"
                                      : "festrt_thing_get_boolean",
                type_of(ctx, type), thing_of(ctx, operand), name, length, location(ctx));
}

/* One bound of a random value: a slot's number, widened where the
 * operand says so, or a number from the constants. */
static LLVMValueRef random_bound(CompilerContext *ctx, uint64_t operand, bool second,
                                 bool decimal)
{
    uint64_t field = (second ? operand : operand >> FNB_RANDOM_FIRST_SHIFT) &
                     FNB_RANDOM_BOUND_MASK;
    bool is_slot = (operand & (second ? FNB_RANDOM_SECOND_SLOT : FNB_RANDOM_FIRST_SLOT)) != 0;
    bool widen = (operand & (second ? FNB_RANDOM_SECOND_WIDEN : FNB_RANDOM_FIRST_WIDEN)) != 0;
    if (is_slot && widen) {
        return LLVMBuildSIToFP(ctx->builder, load(ctx, slot_of(ctx, field), FNB_INTEGER),
                               ctx->f64, "");
    }
    if (is_slot) {
        return load(ctx, slot_of(ctx, field), decimal ? FNB_DECIMAL : FNB_INTEGER);
    }
    uint64_t bits = fnb_constant_number(ctx->program, field);
    if (decimal) {
        double value;
        memcpy(&value, &bits, sizeof value);
        return LLVMConstReal(ctx->f64, value);
    }
    return integer(ctx, bits);
}

static unsigned random_kind(uint64_t operand)
{
    return (unsigned)(operand >> FNB_RANDOM_KIND_SHIFT);
}

/* A random number (3.20): an integer for RANDOM_INTEGER and a decimal for
 * RANDOM_DECIMAL, or a decimal for either when `as_decimal`. */
static LLVMValueRef random_number(CompilerContext *ctx, uint64_t operand, bool as_decimal)
{
    bool decimal = random_kind(operand) == FNB_RANDOM_DECIMAL;
    LLVMValueRef first = random_bound(ctx, operand, false, decimal);
    LLVMValueRef second = random_bound(ctx, operand, true, decimal);
    LLVMValueRef number =
        CALL(ctx, decimal ? "festrt_random_decimal" : "festrt_random_integer",
             decimal ? ctx->f64 : ctx->i64, first, second, location(ctx));
    return as_decimal && !decimal ? LLVMBuildSIToFP(ctx->builder, number, ctx->f64, "") : number;
}

static bool random_is_number(uint64_t operand)
{
    return random_kind(operand) == FNB_RANDOM_INTEGER ||
           random_kind(operand) == FNB_RANDOM_DECIMAL;
}

static LLVMValueRef source_text(CompilerContext *ctx, unsigned source, uint64_t name,
                                LLVMValueRef *length)
{
    if (source == FNB_SOURCE_RANDOM) {
        /* A random value as text: random text and UUIDs are text, and a
         * number is written as `print` would write it. */
        LLVMValueRef text = temporary_text(ctx);
        unsigned kind = random_kind(name);
        if (kind == FNB_RANDOM_TEXT) {
            CALL(ctx, "festrt_random_text", nothing(ctx), text,
                 random_bound(ctx, name, false, false), location(ctx));
        } else if (random_is_number(name)) {
            LLVMValueRef number = random_number(ctx, name, false);
            leave_if_failed(ctx); /* before the text holds anything to free */
            append(ctx, text, kind == FNB_RANDOM_DECIMAL ? FNB_DECIMAL : FNB_INTEGER, number,
                   NULL);
        } else {
            CALL(ctx, "festrt_random_uuid", nothing(ctx), text,
                 LLVMConstInt(ctx->i1, kind == FNB_RANDOM_UUID7, 0));
        }
        if (ctx->temporary_count < sizeof ctx->temporaries / sizeof ctx->temporaries[0]) {
            ctx->temporaries[ctx->temporary_count++] = text;
        }
        leave_if_failed(ctx); /* before the instruction does anything with it */
        LLVMValueRef data_at = LLVMBuildStructGEP2(ctx->builder, ctx->text, text, 0, "");
        LLVMValueRef length_at = LLVMBuildStructGEP2(ctx->builder, ctx->text, text, 1, "");
        *length = LLVMBuildLoad2(ctx->builder, ctx->i64, length_at, "");
        return LLVMBuildLoad2(ctx->builder, ctx->ptr, data_at, "");
    }
    /* Inside a route, a parameter the route's path names is that piece of
     * the request's path, and comes before the query's (3.16). */
    if (source == FNB_SOURCE_PARAMETER && ctx->route != NULL) {
        size_t wanted_length;
        const char *wanted = fnb_constant_text(ctx->program, name, &wanted_length);
        for (size_t i = 0; i < ctx->route->piece_count; i++) {
            const RoutePiece *piece = &ctx->route->pieces[i];
            if (piece->parameter && piece->length == wanted_length &&
                memcmp(piece->text, wanted, wanted_length) == 0) {
                LLVMValueRef text = temporary_text(ctx);
                CALL(ctx, "festkit_http_piece", nothing(ctx), current(ctx)->runtime,
                     integer(ctx, i), text);
                if (ctx->temporary_count < sizeof ctx->temporaries / sizeof ctx->temporaries[0]) {
                    ctx->temporaries[ctx->temporary_count++] = text;
                }
                LLVMValueRef data_at = LLVMBuildStructGEP2(ctx->builder, ctx->text, text, 0, "");
                LLVMValueRef length_at = LLVMBuildStructGEP2(ctx->builder, ctx->text, text, 1, "");
                *length = LLVMBuildLoad2(ctx->builder, ctx->i64, length_at, "");
                return LLVMBuildLoad2(ctx->builder, ctx->ptr, data_at, "");
            }
        }
    }
    if (source == FNB_SOURCE_PROPERTY) {
        LLVMValueRef text = temporary_text(ctx);
        LLVMValueRef property_length = NULL;
        LLVMValueRef property = property_name(ctx, name, &property_length);
        CALL(ctx, "festrt_thing_get_text", nothing(ctx), thing_of(ctx, name), property,
             property_length, text, location(ctx));
        if (ctx->temporary_count < sizeof ctx->temporaries / sizeof ctx->temporaries[0]) {
            ctx->temporaries[ctx->temporary_count++] = text;
        }
        leave_if_failed(ctx); /* before the instruction does anything with it */
        LLVMValueRef data_at = LLVMBuildStructGEP2(ctx->builder, ctx->text, text, 0, "");
        LLVMValueRef length_at = LLVMBuildStructGEP2(ctx->builder, ctx->text, text, 1, "");
        *length = LLVMBuildLoad2(ctx->builder, ctx->i64, length_at, "");
        return LLVMBuildLoad2(ctx->builder, ctx->ptr, data_at, "");
    }
    LLVMValueRef name_length = integer(ctx, 0);
    LLVMValueRef name_data = LLVMConstNull(ctx->ptr);
    if (source == FNB_SOURCE_ENV || source == FNB_SOURCE_PARAMETER ||
        source == FNB_SOURCE_HEADER) {
        name_data = constant_text(ctx, name, &name_length);
    }
    LLVMValueRef text = temporary_text(ctx);
    if (source == FNB_SOURCE_ENV) {
        CALL(ctx, "festrt_env_get", nothing(ctx), text, name_data, name_length, location(ctx));
    } else if (source == FNB_SOURCE_ERROR_MESSAGE || source == FNB_SOURCE_ERROR_LINE) {
        LLVMValueRef runtime = current(ctx)->runtime;
        CALL(ctx, "festrt_error_text", nothing(ctx),
             runtime != NULL ? runtime : LLVMConstNull(ctx->ptr), text,
             LLVMConstInt(ctx->i1, source == FNB_SOURCE_ERROR_LINE, 0));
    } else {
        LLVMValueRef runtime = current(ctx)->runtime;
        CALL(ctx, "festkit_http_request_text", nothing(ctx),
             runtime != NULL ? runtime : LLVMConstNull(ctx->ptr), text,
             LLVMConstInt(ctx->i32, source, 0), name_data, name_length);
    }
    if (ctx->temporary_count < sizeof ctx->temporaries / sizeof ctx->temporaries[0]) {
        ctx->temporaries[ctx->temporary_count++] = text;
    }
    leave_if_failed(ctx); /* before the instruction does anything with it */
    LLVMValueRef data_at = LLVMBuildStructGEP2(ctx->builder, ctx->text, text, 0, "");
    LLVMValueRef length_at = LLVMBuildStructGEP2(ctx->builder, ctx->text, text, 1, "");
    *length = LLVMBuildLoad2(ctx->builder, ctx->i64, length_at, "");
    return LLVMBuildLoad2(ctx->builder, ctx->ptr, data_at, "");
}

static unsigned source_of(const FnbInstruction *instruction)
{
    return (unsigned)(instruction->flags & FNB_VALUE_SOURCE_MASK) >> FNB_VALUE_SOURCE_SHIFT;
}

/* The instruction's value operand: a constant of `type`, a slot's value, or
 * an environment variable. Text comes back as its buffer, with its length
 * in `*length`. */
static LLVMValueRef value_operand(CompilerContext *ctx, const FnbInstruction *instruction,
                                  unsigned type, LLVMValueRef *length)
{
    uint64_t operand = fnb_operand(instruction, 1);
    if (instruction->flags & FNB_VALUE_SOURCE_MASK) {
        return source_text(ctx, source_of(instruction), operand, length);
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
static Attempt *attempt_at(CompilerContext *ctx, uint64_t index);

/* The innermost attempt open in the function being built; NULL for none.
 * A block inside an attempt is a function of its own, and is not in it. */
static Frame *attempt_around(CompilerContext *ctx)
{
    for (size_t i = ctx->frame_count; i > 0 && !ctx->frames[i - 1].block; i--) {
        if (ctx->frames[i - 1].attempt) {
            return &ctx->frames[i - 1];
        }
    }
    return NULL;
}

/* Whether a failure outside every attempt is kept here for `on error`:
 * anywhere in a program that has the block, but inside the block itself. */
static bool handles_failures(CompilerContext *ctx)
{
    return ctx->on_error && current(ctx)->kind != 3;
}

/* Tells libfestrt whether the code that follows keeps its failures. */
static void catch_as_here(CompilerContext *ctx)
{
    if (ctx->attempts) {
        LLVMValueRef runtime = current(ctx)->runtime;
        CALL(ctx, "festrt_catch", nothing(ctx),
             runtime != NULL ? runtime : LLVMConstNull(ctx->ptr),
             LLVMConstInt(ctx->i1, attempt_around(ctx) != NULL || handles_failures(ctx), 0));
    }
}

/* Where a failure goes that is met here: the end of the attempt around
 * this code, or, in a program with `on error`, the end of the function's
 * work. NULL when a failure here stops the program. */
static LLVMBasicBlockRef failure_goes(CompilerContext *ctx)
{
    Frame *attempt = attempt_around(ctx);
    if (attempt != NULL) {
        return attempt->caught;
    }
    if (!handles_failures(ctx)) {
        return NULL;
    }
    Function *f = current(ctx);
    if (f->failed == NULL) {
        f->failed = LLVMAppendBasicBlockInContext(ctx->context, f->function, "failed");
    }
    return f->failed;
}

/* Inside an attempt, leaves it when the instruction before this failed. */
static void leave_if_failed(CompilerContext *ctx)
{
    LLVMBasicBlockRef goes = failure_goes(ctx);
    if (goes == NULL) {
        return;
    }
    LLVMBasicBlockRef next = LLVMAppendBasicBlockInContext(ctx->context, ctx->function, "went");
    LLVMBuildCondBr(ctx->builder, call(ctx, "festrt_failing", ctx->i1, NULL, 0), goes, next);
    LLVMPositionBuilderAtEnd(ctx->builder, next);
}

static void fail_if(CompilerContext *ctx, LLVMValueRef failed, const char *fail_function)
{
    LLVMBasicBlockRef fail = LLVMAppendBasicBlockInContext(ctx->context, ctx->function, "fail");
    LLVMBasicBlockRef next = LLVMAppendBasicBlockInContext(ctx->context, ctx->function, "next");
    LLVMBuildCondBr(ctx->builder, failed, fail, next);
    LLVMPositionBuilderAtEnd(ctx->builder, fail);
    CALL(ctx, fail_function, nothing(ctx), location(ctx));
    LLVMBasicBlockRef goes = failure_goes(ctx);
    if (goes != NULL) {
        LLVMBuildBr(ctx->builder, goes); /* the failure is kept */
    } else {
        LLVMBuildUnreachable(ctx->builder);
    }
    LLVMPositionBuilderAtEnd(ctx->builder, next);
}

/* ---- Functions and coroutines (specification.md 6.6) ---- */

static LLVMValueRef intrinsic(CompilerContext *ctx, const char *name, LLVMTypeRef *overloads,
                              size_t overload_count, LLVMTypeRef *type)
{
    unsigned id = LLVMLookupIntrinsicID(name, strlen(name));
    *type = LLVMIntrinsicGetType(ctx->context, id, overloads, overload_count);
    return LLVMGetIntrinsicDeclaration(ctx->module, id, overloads, overload_count);
}

/* Begins a function and makes it the one being built. A coroutine starts
 * by making the frame its slots live in while it is paused, and telling
 * libfestrt that a context has begun. */
static bool begin_function(CompilerContext *ctx, const char *name, bool coroutine, bool block,
                           LLVMValueRef declared)
{
    if (ctx->function_count == ctx->function_capacity) {
        size_t capacity = ctx->function_capacity ? ctx->function_capacity * 2 : 8;
        Function *functions = realloc(ctx->functions, capacity * sizeof *functions);
        if (functions == NULL) {
            ctx->out_of_memory = true;
            return false;
        }
        ctx->functions = functions;
        ctx->function_capacity = capacity;
    }
    Function *f = &ctx->functions[ctx->function_count++];
    memset(f, 0, sizeof *f);
    f->serial = ++ctx->serials;
    f->block = ctx->index;
    f->coroutine = coroutine;
    f->kind = block ? 1 : 0;
    f->failed = NULL;
    LLVMTypeRef parameters[2] = {ctx->ptr, ctx->ptr}; /* the starter's context, and `outer` */
    f->function =
        declared != NULL
            ? declared
            : LLVMAddFunction(ctx->module, name,
                              LLVMFunctionType(LLVMVoidTypeInContext(ctx->context), parameters,
                                               block ? 2 : 0, 0));
    if (block) {
        LLVMSetLinkage(f->function, LLVMInternalLinkage);
        f->outer = LLVMGetParam(f->function, 1);
    }
    LLVMBasicBlockRef entry = LLVMAppendBasicBlockInContext(ctx->context, f->function, "entry");
    LLVMBasicBlockRef body = LLVMAppendBasicBlockInContext(ctx->context, f->function, "body");
    f->allocas = LLVMCreateBuilderInContext(ctx->context);
    f->builder = LLVMCreateBuilderInContext(ctx->context);
    LLVMPositionBuilderAtEnd(f->allocas, entry);
    LLVMPositionBuilderAtEnd(f->builder, body);
    ctx->function = f->function;
    ctx->allocas = f->allocas;
    ctx->builder = f->allocas; /* what follows goes into the entry block */
    if (coroutine) {
        unsigned kind = LLVMGetEnumAttributeKindForName("presplitcoroutine", 17);
        LLVMAddAttributeAtIndex(f->function, (LLVMAttributeIndex)LLVMAttributeFunctionIndex,
                                LLVMCreateEnumAttribute(ctx->context, kind, 0));
        LLVMTypeRef type;
        LLVMValueRef function = intrinsic(ctx, "llvm.coro.id", NULL, 0, &type);
        LLVMValueRef none = LLVMConstNull(ctx->ptr);
        LLVMValueRef id_arguments[4] = {LLVMConstInt(ctx->i32, 0, 0), none, none, none};
        f->id = LLVMBuildCall2(f->allocas, type, function, id_arguments, 4, "id");
        function = intrinsic(ctx, "llvm.coro.size", &ctx->i64, 1, &type);
        LLVMValueRef size = LLVMBuildCall2(f->allocas, type, function, NULL, 0, "size");
        LLVMValueRef memory = CALL(ctx, "festrt_frame_alloc", ctx->ptr, size);
        function = intrinsic(ctx, "llvm.coro.begin", NULL, 0, &type);
        LLVMValueRef begin_arguments[2] = {f->id, memory};
        f->handle = LLVMBuildCall2(f->allocas, type, function, begin_arguments, 2, "handle");
        f->runtime = CALL(ctx, "festrt_context_start", ctx->ptr,
                          block ? LLVMGetParam(f->function, 0) : none, f->handle,
                          LLVMConstInt(ctx->i64, f->block, 0));
        if (ctx->attempts) {
            /* Whoever starts it may be inside an attempt; it is not. With
             * `on error`, a failure anywhere is kept. */
            CALL(ctx, "festrt_catch", nothing(ctx), f->runtime,
                 LLVMConstInt(ctx->i1, ctx->on_error, 0));
        }
        f->cleanup = LLVMAppendBasicBlockInContext(ctx->context, f->function, "cleanup");
        f->suspend = LLVMAppendBasicBlockInContext(ctx->context, f->function, "suspend");
    }
    ctx->builder = f->builder;
    return true;
}

/* Pauses the coroutine being built when `needed` is true: control goes
 * back to whoever started or resumed it, and what follows runs when
 * libfestrt resumes it. */
static void pause_when(CompilerContext *ctx, LLVMValueRef needed)
{
    Function *f = current(ctx);
    if (!f->coroutine) {
        return;
    }
    LLVMBasicBlockRef pause = LLVMAppendBasicBlockInContext(ctx->context, ctx->function, "pause");
    LLVMBasicBlockRef resumed =
        LLVMAppendBasicBlockInContext(ctx->context, ctx->function, "resumed");
    LLVMBuildCondBr(ctx->builder, needed, pause, resumed);
    LLVMPositionBuilderAtEnd(ctx->builder, pause);
    LLVMTypeRef type;
    LLVMValueRef function = intrinsic(ctx, "llvm.coro.suspend", NULL, 0, &type);
    LLVMValueRef arguments[2] = {LLVMConstNull(LLVMTokenTypeInContext(ctx->context)),
                                 LLVMConstInt(ctx->i1, 0, 0)};
    LLVMValueRef state = LLVMBuildCall2(ctx->builder, type, function, arguments, 2, "");
    /* 0: resumed. 1: destroyed, which libfestrt never does. Otherwise the
     * coroutine has paused, and the function returns. */
    LLVMValueRef ways = LLVMBuildSwitch(ctx->builder, state, f->suspend, 2);
    LLVMAddCase(ways, LLVMConstInt(ctx->i8, 0, 0), resumed);
    LLVMAddCase(ways, LLVMConstInt(ctx->i8, 1, 0), f->cleanup);
    LLVMPositionBuilderAtEnd(ctx->builder, resumed);
}

/* Ends the function being built, and goes back to the one around it. */
static void end_function(CompilerContext *ctx)
{
    Function *f = current(ctx);
    LLVMValueRef context = f->runtime != NULL ? f->runtime : LLVMConstNull(ctx->ptr);
    if (ctx->attempts) {
        /* Nothing asks after a failure from here on, so none is kept. */
        CALL(ctx, "festrt_catch", nothing(ctx), context, LLVMConstInt(ctx->i1, 0, 0));
    }
    if (f->failed != NULL) {
        /* A failure no attempt caught ends the function's work here: a
         * request is answered 500, and `on error` runs (3.22). */
        LLVMBasicBlockRef ending =
            LLVMAppendBasicBlockInContext(ctx->context, f->function, "ending");
        LLVMBuildBr(ctx->builder, ending);
        LLVMPositionBuilderAtEnd(ctx->builder, f->failed);
        CALL(ctx, "festrt_catch", nothing(ctx), context, LLVMConstInt(ctx->i1, 0, 0));
        if (f->kind == 2) {
            CALL(ctx, "festkit_http_respond_status", nothing(ctx), context, integer(ctx, 500));
        }
        CALL(ctx, "festrt_uncaught", nothing(ctx), context, LLVMConstInt(ctx->i32, f->kind, 0));
        LLVMBuildBr(ctx->builder, ending);
        LLVMPositionBuilderAtEnd(ctx->builder, ending);
    }
    if (f->coroutine) {
        /* A context waits for the blocks it started before it ends (3.15):
         * they may still be using its slots. */
        pause_when(ctx, CALL(ctx, "festrt_wait_all", ctx->i1, f->runtime));
    }
    /* Text still assigned where the program ends is released, and files
     * still open are closed (3.8, 6.3). A block has freed its own already,
     * and releasing what is empty does nothing. */
    for (size_t i = 0; i < f->owned_count; i++) {
        CALL(ctx,
             f->owned[i].type == FNB_TEXT    ? "festrt_text_free"
             : f->owned[i].type == FNB_THING ? "festrt_thing_free"
             : f->owned[i].type == FNB_GROUP ? "festrt_group_free"
                                             : "festrt_file_free",
             nothing(ctx), f->owned[i].storage);
    }
    if (f->coroutine) {
        CALL(ctx, "festrt_context_end", nothing(ctx), f->runtime);
        LLVMBuildBr(ctx->builder, f->cleanup);
        LLVMPositionBuilderAtEnd(ctx->builder, f->cleanup);
        LLVMTypeRef type;
        LLVMValueRef function = intrinsic(ctx, "llvm.coro.free", NULL, 0, &type);
        LLVMValueRef free_arguments[2] = {f->id, f->handle};
        LLVMValueRef memory = LLVMBuildCall2(ctx->builder, type, function, free_arguments, 2, "");
        CALL(ctx, "festrt_frame_free", nothing(ctx), memory);
        LLVMBuildBr(ctx->builder, f->suspend);
        LLVMPositionBuilderAtEnd(ctx->builder, f->suspend);
        function = intrinsic(ctx, "llvm.coro.end", NULL, 0, &type);
        LLVMValueRef end_arguments[3] = {f->handle, LLVMConstInt(ctx->i1, 0, 0),
                                         LLVMConstNull(LLVMTokenTypeInContext(ctx->context))};
        LLVMBuildCall2(ctx->builder, type, function, end_arguments, LLVMCountParamTypes(type),
                       "");
    }
    LLVMBuildRetVoid(ctx->builder);
    LLVMBuildBr(f->allocas, LLVMGetNextBasicBlock(LLVMGetEntryBasicBlock(f->function)));
    LLVMDisposeBuilder(f->builder);
    LLVMDisposeBuilder(f->allocas);
    free(f->owned);
    f->owned = NULL;
    ctx->function_count--;
    if (ctx->function_count > 0) {
        Function *outer = current(ctx);
        ctx->function = outer->function;
        ctx->builder = outer->builder;
        ctx->allocas = outer->allocas;
    }
}

/* ---- Handlers, one per opcode (specification.md 5.6) ---- */

static void compile_assign(CompilerContext *ctx, const FnbInstruction *instruction)
{
    Slot *slot = slot_of(ctx, fnb_operand(instruction, 0));
    unsigned type = (unsigned)(instruction->opcode - OP_MEMORY_ASSIGN);
    /* A slot belongs to the context that assigns it: its storage is that
     * function's own, and new for each run of a block (3.15). */
    if (slot->owner != current(ctx)->serial) {
        memset(slot->storage, 0, sizeof slot->storage);
        slot->owner = current(ctx)->serial;
    }
    slot->type = type;
    if (type == FNB_TEXT) {
        storage_of(ctx, slot, type); /* empty already: a slot not assigned holds no text */
    } else if (type == FNB_THING) {
        CALL(ctx, "festrt_thing_assign", nothing(ctx), storage_of(ctx, slot, type));
    } else if (type == FNB_GROUP) {
        /* A group says what it holds (3.19). */
        CALL(ctx, "festrt_group_assign", nothing(ctx), storage_of(ctx, slot, type),
             LLVMConstInt(ctx->i32,
                          (instruction->flags & FNB_GROUP_ITEM_MASK) >> FNB_GROUP_ITEM_SHIFT, 0));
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
    if ((instruction->flags & FNB_VALUE_CONSTANT) && ctx->function_count > 1) {
        /* Inside a non-blocking block the write is handed to libfestrt's
         * pool with a copy of the text, and the block pauses until it is
         * done (3.15). */
        LLVMValueRef path_length = NULL;
        LLVMValueRef path = constant_text(ctx, fnb_operand(instruction, 0), &path_length);
        LLVMValueRef runtime = current(ctx)->runtime;
        CALL(ctx, "festrt_path_write_start", nothing(ctx), runtime, path, path_length, data,
             length, append_flag, location(ctx));
        if (made != NULL) {
            CALL(ctx, "festrt_text_free", nothing(ctx), made);
        }
        leave_if_failed(ctx); /* then nothing was handed over to wait for */
        pause_when(ctx, LLVMConstInt(ctx->i1, 1, 0));
        CALL(ctx, "festrt_path_write_finish", nothing(ctx), runtime, path, path_length,
             location(ctx));
        return;
    }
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
    if (ctx->function_count > 1) {
        /* Inside a non-blocking block: read by the pool while the block is
         * paused, then put into the slot (3.15). */
        LLVMValueRef runtime = current(ctx)->runtime;
        CALL(ctx, "festrt_path_read_start", nothing(ctx), runtime, path, length, location(ctx));
        leave_if_failed(ctx); /* then nothing was handed over to wait for */
        pause_when(ctx, LLVMConstInt(ctx->i1, 1, 0));
        CALL(ctx, "festrt_path_read_finish", nothing(ctx), runtime,
             storage_of(ctx, slot, FNB_TEXT), path, length, location(ctx));
        return;
    }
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
    if (source == FNB_THING || source == FNB_GROUP) {
        /* A thing or a group as text is its JSON (3.21). */
        Slot *from = slot_of(ctx, fnb_operand(instruction, 1));
        if (source == FNB_THING) {
            CALL(ctx, "festkit_json_from_thing", nothing(ctx),
                 thing_of(ctx, fnb_operand(instruction, 1) << 32),
                 storage_of(ctx, slot, FNB_TEXT));
        } else {
            CALL(ctx, "festkit_json_from_group", nothing(ctx), storage_of(ctx, from, FNB_GROUP),
                 storage_of(ctx, slot, FNB_TEXT));
        }
        return;
    }
    if (target == FNB_THING || target == FNB_GROUP) {
        /* Text read as JSON: an object into a thing, a list into a group. */
        LLVMValueRef json = value_operand(ctx, instruction, FNB_TEXT, &length);
        CALL(ctx, target == FNB_THING ? "festkit_json_to_thing" : "festkit_json_to_group",
             nothing(ctx), json, length, storage_of(ctx, slot, target), location(ctx));
        release_temporaries(ctx);
        return;
    }
    if (source_of(instruction) == FNB_SOURCE_RANDOM &&
        random_is_number(fnb_operand(instruction, 1)) &&
        (target == FNB_DECIMAL ||
         (target == FNB_INTEGER &&
          random_kind(fnb_operand(instruction, 1)) == FNB_RANDOM_INTEGER))) {
        /* A random number is a number already, and is not made text first. */
        store(ctx, slot, target,
              random_number(ctx, fnb_operand(instruction, 1), target == FNB_DECIMAL));
        return;
    }
    if (source_of(instruction) == FNB_SOURCE_PROPERTY && target != FNB_FILE &&
        target != FNB_TEXT) {
        /* A property knows its own type, so it converts from that and not
         * from its text. */
        store(ctx, slot, target, property_as(ctx, fnb_operand(instruction, 1), target));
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
        LLVMValueRef data = (instruction->flags & FNB_VALUE_SOURCE_MASK)
                                ? source_text(ctx, source_of(instruction),
                                              fnb_operand(instruction, 0), &length)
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
    if (slot->owner != current(ctx)->serial) {
        return; /* only the context that assigned a slot frees it; the loader checks */
    }
    if (slot->storage[FNB_TEXT] != NULL) {
        CALL(ctx, "festrt_text_free", nothing(ctx), slot->storage[FNB_TEXT]);
    }
    if (slot->storage[FNB_FILE] != NULL) {
        CALL(ctx, "festrt_file_free", nothing(ctx), slot->storage[FNB_FILE]);
    }
    if (slot->storage[FNB_GROUP] != NULL) {
        CALL(ctx, "festrt_group_free", nothing(ctx), slot->storage[FNB_GROUP]);
    }
    if (slot->storage[FNB_THING] != NULL) {
        CALL(ctx, "festrt_thing_free", nothing(ctx), slot->storage[FNB_THING]);
    }
}

static void compile_clear(CompilerContext *ctx, const FnbInstruction *instruction)
{
    Slot *slot = slot_of(ctx, fnb_operand(instruction, 0));
    if (slot->owner != current(ctx)->serial) {
        return;
    }
    LLVMTypeRef overloads[2] = {ctx->ptr, ctx->i64};
    unsigned id = LLVMLookupIntrinsicID("llvm.memset", 11);
    LLVMValueRef memset_function = LLVMGetIntrinsicDeclaration(ctx->module, id, overloads, 2);
    /* Every storage the slot has is zeroed: the one in use, and any that
     * held an earlier type. */
    for (unsigned type = FNB_TEXT; type <= FNB_GROUP; type++) {
        if (slot->storage[type] == NULL) {
            continue;
        }
        if (type == FNB_TEXT) {
            CALL(ctx, "festrt_text_clear", nothing(ctx), slot->storage[type]);
        } else if (type == FNB_THING) {
            CALL(ctx, "festrt_thing_clear", nothing(ctx), slot->storage[type]);
        } else if (type == FNB_GROUP) {
            CALL(ctx, "festrt_group_clear", nothing(ctx), slot->storage[type]);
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
    if (source == FNB_SOURCE_PROPERTY && type != FNB_TEXT) {
        return property_as(ctx, operand, type);
    }
    if (source == FNB_SOURCE_RANDOM && type != FNB_TEXT) {
        return random_number(ctx, operand, type == FNB_DECIMAL);
    }
    if (source != 0) {
        return source_text(ctx, source, operand, length);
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
        unsigned left_source = (unsigned)((comparison >> FNB_LEFT_SOURCE_SHIFT) & 0xF);
        unsigned right_source = (unsigned)((comparison >> FNB_RIGHT_SOURCE_SHIFT) & 0xF);
        bool valued = comparison != OP_INPUT_REMAINS && comparison != OP_ENV_HAS &&
                      comparison != OP_HAS_PROPERTY && comparison != OP_IS_EMPTY &&
                      comparison != OP_ATTEMPT_FAILED;
        if (valued && (type == FNB_INTEGER || type == FNB_DECIMAL) &&
            (left_source == FNB_SOURCE_PROPERTY) != (right_source == FNB_SOURCE_PROPERTY)) {
            /* A property beside a number: it carries its own type, so the
             * runtime compares them, exactly when both are integers and as
             * decimals otherwise. The answer is the property's order
             * against the number, or 2 when there is none. */
            bool property_left = left_source == FNB_SOURCE_PROPERTY;
            uint64_t property = fnb_operand(instruction, i + (property_left ? 1 : 2));
            LLVMValueRef ignored = NULL, name_length = NULL;
            LLVMValueRef number =
                compared(ctx, type, fnb_operand(instruction, i + (property_left ? 2 : 1)),
                         (comparison & (property_left ? FNB_RIGHT_CONSTANT : FNB_LEFT_CONSTANT)) !=
                             0,
                         (comparison & (property_left ? FNB_RIGHT_WIDEN : FNB_LEFT_WIDEN)) != 0,
                         (property_left ? right_source : left_source) == FNB_SOURCE_RANDOM
                             ? (unsigned)FNB_SOURCE_RANDOM
                             : 0u,
                         &ignored);
            if (type == FNB_DECIMAL) {
                number = LLVMBuildBitCast(ctx->builder, number, ctx->i64, "");
            }
            LLVMValueRef name = property_name(ctx, property, &name_length);
            LLVMValueRef order =
                CALL(ctx, "festrt_thing_compare_number", ctx->i32, thing_of(ctx, property), name,
                     name_length, number, LLVMConstInt(ctx->i1, type == FNB_DECIMAL, 0),
                     location(ctx));
            /* Which orders make the comparison hold, with the property on
             * the left: equals, does not equal, greater, less, at least,
             * at most. On the right, greater and less change places. */
            static const int swapped[] = {0, 1, 3, 2, 5, 4};
            unsigned asked = property_left ? which : (unsigned)swapped[which < 6 ? which : 0];
            LLVMValueRef zero = LLVMConstInt(ctx->i32, 0, 0);
            LLVMValueRef one = LLVMConstInt(ctx->i32, 1, 0);
            LLVMValueRef below = LLVMConstInt(ctx->i32, (unsigned long long)-1, 1);
            LLVMValueRef is_equal = LLVMBuildICmp(ctx->builder, LLVMIntEQ, order, zero, "");
            LLVMValueRef is_more = LLVMBuildICmp(ctx->builder, LLVMIntEQ, order, one, "");
            LLVMValueRef is_less = LLVMBuildICmp(ctx->builder, LLVMIntEQ, order, below, "");
            holds = asked == 0   ? is_equal
                    : asked == 1 ? LLVMBuildNot(ctx->builder, is_equal, "")
                    : asked == 2 ? is_more
                    : asked == 3 ? is_less
                    : asked == 4 ? LLVMBuildOr(ctx->builder, is_equal, is_more, "")
                                 : LLVMBuildOr(ctx->builder, is_equal, is_less, "");
            release_temporaries(ctx);
            LLVMBasicBlockRef next =
                LLVMAppendBasicBlockInContext(ctx->context, ctx->function, "holds");
            LLVMBuildCondBr(ctx->builder, holds, next, other);
            LLVMPositionBuilderAtEnd(ctx->builder, next);
            continue;
        }
        if (valued) {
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
        if (comparison == OP_HAS_PROPERTY) {
            uint64_t property = fnb_operand(instruction, i + 1);
            LLVMValueRef name_length = NULL;
            LLVMValueRef name = property_name(ctx, property, &name_length);
            holds = CALL(ctx, "festrt_thing_has", ctx->i1, thing_of(ctx, property), name,
                         name_length, location(ctx));
        } else if (comparison == OP_IS_EMPTY) {
            /* A thing with no properties, or a group with no items. */
            Slot *slot = slot_of(ctx, fnb_operand(instruction, i + 1));
            if (slot->type == FNB_GROUP) {
                holds = LLVMBuildICmp(ctx->builder, LLVMIntEQ,
                                      CALL(ctx, "festrt_group_count", ctx->i64,
                                           storage_of(ctx, slot, FNB_GROUP)),
                                      integer(ctx, 0), "");
            } else {
                holds = CALL(ctx, "festrt_thing_empty", ctx->i1,
                             thing_of(ctx, fnb_operand(instruction, i + 1) << 32));
            }
        } else if (comparison == OP_ATTEMPT_FAILED) {
            const Attempt *attempt = attempt_at(ctx, fnb_operand(instruction, i + 1));
            holds = attempt != NULL
                        ? LLVMBuildLoad2(ctx->builder, ctx->i1, attempt->failed, "")
                        : LLVMConstInt(ctx->i1, 0, 0);
        } else if (comparison == OP_INPUT_REMAINS) {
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
    frame->opened = ctx->index;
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

/* ---- Groups and the loops over them (specification.md 3.19) ---- */

/* A slot the instruction itself assigns, as MEMORY_ASSIGN would. */
static LLVMValueRef own_storage(CompilerContext *ctx, uint64_t id, unsigned type)
{
    Slot *slot = slot_of(ctx, id);
    if (slot->owner != current(ctx)->serial) {
        memset(slot->storage, 0, sizeof slot->storage);
        slot->owner = current(ctx)->serial;
    }
    slot->type = type;
    return storage_of(ctx, slot, type);
}

static void compile_for_each(CompilerContext *ctx, const FnbInstruction *instruction)
{
    Slot *group = slot_of(ctx, fnb_operand(instruction, 0));
    /* The type the loop goes over, which the loader has checked is what
     * the group holds. */
    unsigned held = (unsigned)(instruction->flags & FNB_GROUP_ITEM_MASK) >> FNB_GROUP_ITEM_SHIFT;
    if ((held < FNB_TEXT || held > FNB_BOOLEAN) && held != FNB_THING) {
        held = FNB_TEXT;
    }
    LLVMValueRef item = own_storage(ctx, fnb_operand(instruction, 1), held);
    LLVMValueRef index = own_storage(ctx, fnb_operand(instruction, 2), FNB_INTEGER);
    LLVMBuildStore(ctx->builder, integer(ctx, 0), index);
    Frame *frame = open_frame(ctx);
    if (frame == NULL) {
        return;
    }
    frame->loop = true;
    frame->item_text = held == FNB_TEXT || held == FNB_THING ? item : NULL;
    frame->item_thing = held == FNB_THING;
    frame->head = LLVMAppendBasicBlockInContext(ctx->context, ctx->function, "each");
    frame->other = LLVMAppendBasicBlockInContext(ctx->context, ctx->function, "done");
    LLVMBasicBlockRef body = LLVMAppendBasicBlockInContext(ctx->context, ctx->function, "item");
    LLVMBuildBr(ctx->builder, frame->head);
    LLVMPositionBuilderAtEnd(ctx->builder, frame->head);
    /* The group is read afresh each time round: a block the loop paused
     * for may have added to it. */
    LLVMValueRef more = CALL(ctx, "festrt_group_next", ctx->i1,
                             storage_of(ctx, group, FNB_GROUP), index, item,
                             LLVMConstInt(ctx->i32, held, 0));
    LLVMBuildCondBr(ctx->builder, more, body, frame->other);
    LLVMPositionBuilderAtEnd(ctx->builder, body);
}

static void compile_stop_loop(CompilerContext *ctx, const FnbInstruction *instruction)
{
    /* The loader has checked that the loop is open around this line, in
     * this same function. */
    uint64_t opened = fnb_operand(instruction, 0);
    for (size_t i = ctx->frame_count; i > 0 && !ctx->frames[i - 1].block; i--) {
        const Frame *frame = &ctx->frames[i - 1];
        if (frame->loop && frame->opened == opened) {
            /* The loops inside it end here too, and their items with them. */
            for (size_t inner = ctx->frame_count; inner > i; inner--) {
                if (ctx->frames[inner - 1].item_text != NULL) {
                    CALL(ctx,
                         ctx->frames[inner - 1].item_thing ? "festrt_thing_free"
                                                           : "festrt_text_free",
                         nothing(ctx), ctx->frames[inner - 1].item_text);
                }
            }
            LLVMBuildBr(ctx->builder, frame->other);
            /* What follows on this path is never reached. */
            LLVMPositionBuilderAtEnd(
                ctx->builder,
                LLVMAppendBasicBlockInContext(ctx->context, ctx->function, "stopped"));
            return;
        }
    }
}

static void compile_group_add(CompilerContext *ctx, const FnbInstruction *instruction)
{
    Slot *group = slot_of(ctx, fnb_operand(instruction, 0));
    unsigned type = (unsigned)(instruction->opcode - OP_GROUP_ADD);
    LLVMValueRef storage = storage_of(ctx, group, FNB_GROUP);
    LLVMValueRef length = NULL;
    if (type == FNB_THING) {
        /* The group holds the slot's thing, and so does the slot. */
        CALL(ctx, "festrt_group_add_thing", nothing(ctx), storage,
             thing_of(ctx, fnb_operand(instruction, 1) << 32));
        return;
    }
    LLVMValueRef value = value_operand(ctx, instruction, type, &length);
    if (type == FNB_TEXT) {
        CALL(ctx, "festrt_group_add_text", nothing(ctx), storage, value, length);
        release_temporaries(ctx);
        return;
    }
    if (type == FNB_DECIMAL) {
        value = LLVMBuildBitCast(ctx->builder, value, ctx->i64, "");
    } else if (type == FNB_BOOLEAN) {
        value = LLVMBuildZExt(ctx->builder, value, ctx->i64, "");
    }
    CALL(ctx, "festrt_group_add_bits", nothing(ctx), storage, value);
}

static void compile_group_remove(CompilerContext *ctx, const FnbInstruction *instruction)
{
    Slot *group = slot_of(ctx, fnb_operand(instruction, 0));
    LLVMValueRef length = NULL;
    CALL(ctx, "festrt_group_remove", nothing(ctx), storage_of(ctx, group, FNB_GROUP),
         value_operand(ctx, instruction, FNB_INTEGER, &length), location(ctx));
}

/* GROUP_INDEX and GROUP_EXTRACT: the thing's slot, the group, the place. */
static void compile_group_place(CompilerContext *ctx, const FnbInstruction *instruction)
{
    Slot *thing = slot_of(ctx, fnb_operand(instruction, 0));
    Slot *group = slot_of(ctx, fnb_operand(instruction, 1));
    uint64_t operand = fnb_operand(instruction, 2);
    LLVMValueRef place = (instruction->flags & FNB_VALUE_CONSTANT)
                             ? integer(ctx, operand)
                             : load(ctx, slot_of(ctx, operand), FNB_INTEGER);
    if (instruction->opcode == OP_GROUP_INDEX) {
        CALL(ctx, "festrt_group_index", nothing(ctx), storage_of(ctx, group, FNB_GROUP), place,
             storage_of(ctx, thing, FNB_THING));
    } else {
        CALL(ctx, "festrt_group_extract", nothing(ctx), storage_of(ctx, group, FNB_GROUP), place,
             storage_of(ctx, thing, FNB_THING), location(ctx));
    }
}

static void compile_group_position(CompilerContext *ctx, const FnbInstruction *instruction)
{
    Slot *group = slot_of(ctx, fnb_operand(instruction, 1));
    store(ctx, slot_of(ctx, fnb_operand(instruction, 0)), FNB_INTEGER,
          CALL(ctx, "festrt_group_position", ctx->i64, storage_of(ctx, group, FNB_GROUP),
               thing_of(ctx, fnb_operand(instruction, 2) << 32)));
}

static void compile_group_count(CompilerContext *ctx, const FnbInstruction *instruction)
{
    Slot *group = slot_of(ctx, fnb_operand(instruction, 1));
    store(ctx, slot_of(ctx, fnb_operand(instruction, 0)), FNB_INTEGER,
          CALL(ctx, "festrt_group_count", ctx->i64, storage_of(ctx, group, FNB_GROUP)));
}

static void compile_print_thing(CompilerContext *ctx, const FnbInstruction *instruction)
{
    CALL(ctx, "festkit_json_print_thing", nothing(ctx),
         thing_of(ctx, fnb_operand(instruction, 0) << 32));
}

/* SET_PROPERTY_…: the property, then a value of the opcode's type. */
static void compile_set_property(CompilerContext *ctx, const FnbInstruction *instruction)
{
    uint64_t property = fnb_operand(instruction, 0);
    unsigned type = (unsigned)(instruction->opcode - OP_SET_PROPERTY);
    LLVMValueRef name_length = NULL, length = NULL;
    LLVMValueRef name = property_name(ctx, property, &name_length);
    if (type == FNB_THING || type == FNB_GROUP) {
        /* The property holds the slot's thing with it, or a copy of its group. */
        uint64_t held = fnb_operand(instruction, 1);
        CALL(ctx, type == FNB_THING ? "festrt_thing_set_thing" : "festrt_thing_set_group",
             nothing(ctx), thing_of(ctx, property), name, name_length,
             type == FNB_THING ? thing_of(ctx, held << 32)
                               : storage_of(ctx, slot_of(ctx, held), FNB_GROUP),
             location(ctx));
        return;
    }
    LLVMValueRef value = value_operand(ctx, instruction, type, &length);
    LLVMValueRef thing = thing_of(ctx, property);
    if (type == FNB_TEXT) {
        CALL(ctx, "festrt_thing_set_text", nothing(ctx), thing, name, name_length, value, length,
             location(ctx));
        release_temporaries(ctx);
        return;
    }
    if (type == FNB_DECIMAL) {
        value = LLVMBuildBitCast(ctx->builder, value, ctx->i64, "");
    } else if (type == FNB_BOOLEAN) {
        value = LLVMBuildZExt(ctx->builder, value, ctx->i64, "");
    }
    CALL(ctx, "festrt_thing_set_bits", nothing(ctx), thing, name, name_length,
         LLVMConstInt(ctx->i32, type, 0), value, location(ctx));
}

/* GET_PROPERTY_THING and GET_PROPERTY_GROUP: a slot, then the property. */
static void compile_get_property(CompilerContext *ctx, const FnbInstruction *instruction)
{
    unsigned type = (unsigned)(instruction->opcode - OP_GET_PROPERTY);
    Slot *slot = slot_of(ctx, fnb_operand(instruction, 0));
    uint64_t property = fnb_operand(instruction, 1);
    LLVMValueRef name_length = NULL;
    LLVMValueRef name = property_name(ctx, property, &name_length);
    CALL(ctx, type == FNB_THING ? "festkit_json_get_thing" : "festkit_json_get_group",
         nothing(ctx), thing_of(ctx, property), name, name_length, storage_of(ctx, slot, type),
         location(ctx));
}

static void compile_print_group(CompilerContext *ctx, const FnbInstruction *instruction)
{
    Slot *group = slot_of(ctx, fnb_operand(instruction, 0));
    CALL(ctx, "festkit_json_print_group", nothing(ctx), storage_of(ctx, group, FNB_GROUP));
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

/* ---- Requests (specification.md 3.16) ---- */

/* The one operand of OPEN_PORT, SET_STATUS and RESPOND_STATUS, as an
 * integer: a constant, an integer slot, or text read from the environment
 * or the request and converted. */
static LLVMValueRef number_operand(CompilerContext *ctx, const FnbInstruction *instruction)
{
    uint64_t operand = fnb_operand(instruction, 0);
    if (instruction->flags & FNB_VALUE_SOURCE_MASK) {
        LLVMValueRef length = NULL;
        LLVMValueRef data = source_text(ctx, source_of(instruction), operand, &length);
        return CALL(ctx, "festrt_text_to_integer", ctx->i64, data, length, location(ctx));
    }
    if (instruction->flags & FNB_VALUE_CONSTANT) {
        return integer(ctx, operand);
    }
    return load(ctx, slot_of(ctx, operand), FNB_INTEGER);
}

static LLVMValueRef runtime_of(CompilerContext *ctx)
{
    LLVMValueRef runtime = current(ctx)->runtime;
    return runtime != NULL ? runtime : LLVMConstNull(ctx->ptr);
}

static void compile_open_port(CompilerContext *ctx, const FnbInstruction *instruction)
{
    CALL(ctx, "festkit_http_open_port", nothing(ctx), runtime_of(ctx),
         number_operand(ctx, instruction), location(ctx));
}

/* A path of OPEN_PORT_SECURE, as text and its length. */
static LLVMValueRef path_operand(CompilerContext *ctx, const FnbInstruction *instruction,
                                 size_t at, LLVMValueRef *length)
{
    uint64_t kind = fnb_operand(instruction, at), value = fnb_operand(instruction, at + 1);
    if (kind == FNB_PATH_SLOT) {
        return text_data(ctx, slot_of(ctx, value), length);
    }
    if (kind == FNB_PATH_ENV) {
        return source_text(ctx, FNB_SOURCE_ENV, value, length);
    }
    return constant_text(ctx, value, length);
}

static void compile_open_port_secure(CompilerContext *ctx, const FnbInstruction *instruction)
{
    LLVMValueRef certificate_length = NULL, key_length = NULL;
    LLVMValueRef port = number_operand(ctx, instruction);
    LLVMValueRef certificate = path_operand(ctx, instruction, 1, &certificate_length);
    LLVMValueRef key = path_operand(ctx, instruction, 3, &key_length);
    /* The port is encrypted, which is the tls kit's work. */
    call(ctx, "festkit_tls_use", nothing(ctx), NULL, 0);
    CALL(ctx, "festkit_http_open_port_secure", nothing(ctx), runtime_of(ctx), port, certificate,
         certificate_length, key, key_length, location(ctx));
}

static void compile_set_status(CompilerContext *ctx, const FnbInstruction *instruction)
{
    CALL(ctx, "festkit_http_set_status", nothing(ctx), runtime_of(ctx),
         number_operand(ctx, instruction), location(ctx));
}

static void compile_set_header(CompilerContext *ctx, const FnbInstruction *instruction)
{
    LLVMValueRef name_length = NULL, length = NULL;
    LLVMValueRef name = constant_text(ctx, fnb_operand(instruction, 0), &name_length);
    LLVMValueRef value = value_operand(ctx, instruction, FNB_TEXT, &length);
    CALL(ctx, "festkit_http_set_header", nothing(ctx), runtime_of(ctx), name, name_length, value,
         length);
}

/* The RESPOND opcodes that send a value: the value is made into text as
 * its PRINT twin would show it. */
static void compile_respond(CompilerContext *ctx, const FnbInstruction *instruction)
{
    unsigned twin = instruction->opcode - OP_RESPOND_FROM_PRINT;
    uint64_t first = fnb_operand(instruction, 0);
    LLVMValueRef length = NULL, data, made = NULL;
    if (twin == OP_PRINT_THING || twin == OP_PRINT_GROUP) {
        /* A thing or a group goes out as JSON, and says so (3.21). */
        made = temporary_text(ctx);
        if (twin == OP_PRINT_THING) {
            CALL(ctx, "festkit_json_from_thing", nothing(ctx), thing_of(ctx, first << 32), made);
        } else {
            CALL(ctx, "festkit_json_from_group", nothing(ctx),
                 storage_of(ctx, slot_of(ctx, first), FNB_GROUP), made);
        }
        LLVMValueRef data_at = LLVMBuildStructGEP2(ctx->builder, ctx->text, made, 0, "");
        LLVMValueRef length_at = LLVMBuildStructGEP2(ctx->builder, ctx->text, made, 1, "");
        CALL(ctx, "festkit_http_respond_json", nothing(ctx), runtime_of(ctx),
             LLVMBuildLoad2(ctx->builder, ctx->ptr, data_at, ""),
             LLVMBuildLoad2(ctx->builder, ctx->i64, length_at, ""));
        CALL(ctx, "festrt_text_free", nothing(ctx), made);
        return;
    }
    if (twin == OP_PRINT_TEXT_CONSTANT) {
        data = constant_text(ctx, first, &length);
    } else if (twin == OP_PRINT_TEXT && (instruction->flags & FNB_VALUE_SOURCE_MASK)) {
        data = source_text(ctx, source_of(instruction), first, &length);
    } else if (twin == OP_PRINT_TEXT) {
        data = text_data(ctx, slot_of(ctx, first), &length);
    } else {
        if (twin == OP_PRINT_TEXT_PARTS) {
            made = build_parts(ctx, instruction, 0);
        } else {
            unsigned type = twin == OP_PRINT_INTEGER   ? FNB_INTEGER
                            : twin == OP_PRINT_DECIMAL ? FNB_DECIMAL
                                                       : FNB_BOOLEAN;
            made = temporary_text(ctx);
            append(ctx, made, type, load(ctx, slot_of(ctx, first), type), NULL);
        }
        LLVMValueRef data_at = LLVMBuildStructGEP2(ctx->builder, ctx->text, made, 0, "");
        LLVMValueRef length_at = LLVMBuildStructGEP2(ctx->builder, ctx->text, made, 1, "");
        data = LLVMBuildLoad2(ctx->builder, ctx->ptr, data_at, "");
        length = LLVMBuildLoad2(ctx->builder, ctx->i64, length_at, "");
    }
    CALL(ctx, "festkit_http_respond", nothing(ctx), runtime_of(ctx), data, length);
    if (made != NULL) {
        CALL(ctx, "festrt_text_free", nothing(ctx), made);
    }
}

static void compile_respond_status(CompilerContext *ctx, const FnbInstruction *instruction)
{
    CALL(ctx, "festkit_http_respond_status", nothing(ctx), runtime_of(ctx),
         number_operand(ctx, instruction));
}

/* ---- Databases (specification.md 3.18) ---- */

static void compile_connect_sqlite(CompilerContext *ctx, const FnbInstruction *instruction)
{
    uint64_t operand = fnb_operand(instruction, 0);
    LLVMValueRef length = NULL, path;
    if (instruction->flags & FNB_VALUE_SOURCE_MASK) {
        path = source_text(ctx, source_of(instruction), operand, &length);
    } else if (instruction->flags & FNB_VALUE_CONSTANT) {
        path = constant_text(ctx, operand, &length);
    } else {
        path = text_data(ctx, slot_of(ctx, operand), &length);
    }
    if (instruction->opcode == OP_CONNECT_POSTGRES) {
        /* The connection may be encrypted, which is the tls kit's work. */
        call(ctx, "festkit_tls_use", nothing(ctx), NULL, 0);
        CALL(ctx, "festkit_postgres_connect", nothing(ctx), path, length,
             integer(ctx, fnb_operand(instruction, 1)), location(ctx));
        return;
    }
    CALL(ctx, "festkit_sqlite_connect", nothing(ctx), path, length, location(ctx));
}

static void compile_disconnect(CompilerContext *ctx, const FnbInstruction *instruction)
{
    (void)instruction;
    call(ctx, "festrt_disconnect", nothing(ctx), NULL, 0);
}

/* A query is handed to the kit a piece at a time: its SQL, and each value
 * where it stands. */
static void compile_query(CompilerContext *ctx, const FnbInstruction *instruction)
{
    bool unsafe = instruction->opcode == OP_UNSAFE_QUERY ||
                  instruction->opcode == OP_UNSAFE_QUERY_ROWS;
    bool rows = instruction->opcode == OP_QUERY_ROWS ||
                instruction->opcode == OP_UNSAFE_QUERY_ROWS;
    CALL(ctx, "festrt_query_begin", nothing(ctx), LLVMConstInt(ctx->i1, unsafe, 0));
    for (size_t i = rows ? 1 : 0; i + 1 < instruction->operand_count; i += 2) {
        uint64_t kind = fnb_operand(instruction, i);
        uint64_t value = fnb_operand(instruction, i + 1);
        LLVMValueRef length = NULL, data;
        switch (kind) {
        case FNB_PART_CONSTANT:
            data = constant_text(ctx, value, &length);
            CALL(ctx, "festrt_query_sql", nothing(ctx), data, length);
            break;
        case FNB_TEXT:
            data = text_data(ctx, slot_of(ctx, value), &length);
            CALL(ctx, "festrt_query_text", nothing(ctx), data, length);
            break;
        case FNB_INTEGER:
            CALL(ctx, "festrt_query_integer", nothing(ctx),
                 load(ctx, slot_of(ctx, value), FNB_INTEGER));
            break;
        case FNB_DECIMAL:
            CALL(ctx, "festrt_query_decimal", nothing(ctx),
                 load(ctx, slot_of(ctx, value), FNB_DECIMAL));
            break;
        default:
            CALL(ctx, "festrt_query_boolean", nothing(ctx),
                 load(ctx, slot_of(ctx, value), FNB_BOOLEAN));
            break;
        }
    }
    LLVMValueRef group = rows ? storage_of(ctx, slot_of(ctx, fnb_operand(instruction, 0)),
                                           FNB_GROUP)
                              : LLVMConstNull(ctx->ptr);
    CALL(ctx, "festrt_query_run", nothing(ctx), runtime_of(ctx), group, location(ctx));
}

/* A request to another server (3.21). The http kit is given it a piece
 * at a time and then sends it: where the program stands, or, in a
 * context, by the pool while the context is paused. */
static void compile_request(CompilerContext *ctx, const FnbInstruction *instruction)
{
    size_t at = instruction->opcode == OP_REQUEST_INTO ? 1 : 0;
    uint64_t body = fnb_operand(instruction, at + FNB_REQUEST_BODY);
    uint64_t body_slot = fnb_operand(instruction, at + FNB_REQUEST_BODY + 1);
    uint64_t timeout = fnb_operand(instruction, at + FNB_REQUEST_TIMEOUT);
    uint64_t seconds = fnb_operand(instruction, at + FNB_REQUEST_TIMEOUT + 1);
    uint64_t address = fnb_operand(instruction, at + FNB_REQUEST_ADDRESS);
    uint64_t first = fnb_operand(instruction, at + FNB_REQUEST_ADDRESS + 1);
    LLVMValueRef no = LLVMConstInt(ctx->i1, 0, 0), yes = LLVMConstInt(ctx->i1, 1, 0);
    LLVMValueRef length = NULL, data = NULL;
    if (address == FNB_ADDRESS_ENV) {
        data = source_text(ctx, FNB_SOURCE_ENV, first, &length);
        leave_if_failed(ctx); /* before a request is begun */
    }
    /* Where a request ends up is known only while running, so every one
     * can be encrypted, which is the tls kit's work. */
    call(ctx, "festkit_tls_use", nothing(ctx), NULL, 0);
    CALL(ctx, "festkit_request_begin", nothing(ctx),
         LLVMConstInt(LLVMInt32TypeInContext(ctx->context),
                      fnb_operand(instruction, at + FNB_REQUEST_METHOD), 0));
    if (address == FNB_ADDRESS_ENV) {
        CALL(ctx, "festkit_request_address", nothing(ctx), data, length, no);
    } else if (address == FNB_ADDRESS_SLOT) {
        data = text_data(ctx, slot_of(ctx, first), &length);
        CALL(ctx, "festkit_request_address", nothing(ctx), data, length, no);
    } else {
        for (size_t i = at + FNB_REQUEST_ADDRESS + 1; i + 1 < instruction->operand_count;
             i += 2) {
            uint64_t kind = fnb_operand(instruction, i);
            uint64_t value = fnb_operand(instruction, i + 1);
            if (kind == FNB_PART_CONSTANT) {
                data = constant_text(ctx, value, &length);
                CALL(ctx, "festkit_request_address", nothing(ctx), data, length, no);
            } else if (kind == FNB_TEXT) {
                data = text_data(ctx, slot_of(ctx, value), &length);
                CALL(ctx, "festkit_request_address", nothing(ctx), data, length, yes);
            } else {
                /* A number or a boolean goes in as `print` would show it. */
                LLVMValueRef shown = temporary_text(ctx);
                append(ctx, shown, (unsigned)kind, load(ctx, slot_of(ctx, value), (unsigned)kind),
                       NULL);
                CALL(ctx, "festkit_request_address", nothing(ctx),
                     LLVMBuildLoad2(ctx->builder, ctx->ptr,
                                    LLVMBuildStructGEP2(ctx->builder, ctx->text, shown, 0, ""),
                                    ""),
                     LLVMBuildLoad2(ctx->builder, ctx->i64,
                                    LLVMBuildStructGEP2(ctx->builder, ctx->text, shown, 1, ""),
                                    ""),
                     yes);
                CALL(ctx, "festrt_text_free", nothing(ctx), shown);
            }
        }
    }
    if (body == FNB_TEXT) {
        data = text_data(ctx, slot_of(ctx, body_slot), &length);
        CALL(ctx, "festkit_request_body", nothing(ctx), data, length, no);
    } else if (body != 0) {
        /* A thing or a group goes out as JSON. */
        LLVMValueRef made = temporary_text(ctx);
        if (body == FNB_THING) {
            CALL(ctx, "festkit_json_from_thing", nothing(ctx), thing_of(ctx, body_slot << 32),
                 made);
        } else {
            CALL(ctx, "festkit_json_from_group", nothing(ctx),
                 storage_of(ctx, slot_of(ctx, body_slot), FNB_GROUP), made);
        }
        CALL(ctx, "festkit_request_body", nothing(ctx),
             LLVMBuildLoad2(ctx->builder, ctx->ptr,
                            LLVMBuildStructGEP2(ctx->builder, ctx->text, made, 0, ""), ""),
             LLVMBuildLoad2(ctx->builder, ctx->i64,
                            LLVMBuildStructGEP2(ctx->builder, ctx->text, made, 1, ""), ""),
             yes);
        CALL(ctx, "festrt_text_free", nothing(ctx), made);
    }
    if (fnb_operand(instruction, at + FNB_REQUEST_HEADERS) != 0) {
        CALL(ctx, "festkit_request_headers", nothing(ctx),
             thing_of(ctx, fnb_operand(instruction, at + FNB_REQUEST_HEADERS + 1) << 32));
    }
    if (timeout == FNB_TIMEOUT_CONSTANT) {
        CALL(ctx, "festkit_request_timeout", nothing(ctx), integer(ctx, seconds));
    } else if (timeout == FNB_TIMEOUT_SLOT) {
        CALL(ctx, "festkit_request_timeout", nothing(ctx),
             load(ctx, slot_of(ctx, seconds), FNB_INTEGER));
    }
    LLVMValueRef reply = at == 1 ? storage_of(ctx, slot_of(ctx, fnb_operand(instruction, 0)),
                                              FNB_THING)
                                 : LLVMConstNull(ctx->ptr);
    if (ctx->function_count > 1) {
        LLVMValueRef runtime = current(ctx)->runtime;
        CALL(ctx, "festkit_request_start", nothing(ctx), runtime);
        pause_when(ctx, yes);
        CALL(ctx, "festkit_request_finish", nothing(ctx), runtime, reply, location(ctx));
        return;
    }
    CALL(ctx, "festkit_request_send", nothing(ctx), reply, location(ctx));
}

static void compile_changed_rows(CompilerContext *ctx, const FnbInstruction *instruction)
{
    Slot *slot = slot_of(ctx, fnb_operand(instruction, 0));
    LLVMValueRef rows = CALL(ctx, "festrt_changed_rows", ctx->i64, runtime_of(ctx));
    LLVMBuildStore(ctx->builder, rows, storage_of(ctx, slot, FNB_INTEGER));
}

/* The file is read by libfestrt's pool while the handler is paused. */
static void compile_respond_file(CompilerContext *ctx, const FnbInstruction *instruction)
{
    LLVMValueRef length = NULL;
    LLVMValueRef path = constant_text(ctx, fnb_operand(instruction, 0), &length);
    pause_when(ctx, CALL(ctx, "festkit_http_file_start", ctx->i1, runtime_of(ctx), path, length));
    CALL(ctx, "festkit_http_file_finish", nothing(ctx), runtime_of(ctx), path, length);
}

static Frame *open_frame(CompilerContext *ctx);

/* The block's body is a coroutine, as a non-blocking block's is; where it
 * ends, the http kit is given it, to start once for each request. */
static void compile_on_request(CompilerContext *ctx, const FnbInstruction *instruction)
{
    (void)instruction;
    Frame *frame = open_frame(ctx);
    if (frame != NULL) {
        frame->block = true;
        frame->request = true;
        if (begin_function(ctx, "festina_request", true, true, NULL)) {
            current(ctx)->kind = 2;
        }
    }
}

/* `on error`: its body is a function libfestrt starts for each failure
 * that no attempt catches. A failure inside it stops the program. */
static void compile_on_error(CompilerContext *ctx, const FnbInstruction *instruction)
{
    (void)instruction;
    Frame *frame = open_frame(ctx);
    if (frame != NULL) {
        frame->block = true;
        frame->error = true;
        if (begin_function(ctx, "festina_on_error", true, true, NULL)) {
            current(ctx)->kind = 3;
            catch_as_here(ctx);
        }
    }
}

static Route *route_at(CompilerContext *ctx, size_t index)
{
    for (size_t i = 0; i < ctx->route_count; i++) {
        if (ctx->routes[i].index == index) {
            return &ctx->routes[i];
        }
    }
    return NULL;
}

/* A route's block is a coroutine too: a context the request's own starts
 * and waits for. Its function was declared before anything was compiled,
 * since `use route` may come before the route. */
static void compile_on_route(CompilerContext *ctx, const FnbInstruction *instruction)
{
    (void)instruction;
    Route *route = route_at(ctx, ctx->index);
    Frame *frame = open_frame(ctx);
    if (frame != NULL && route != NULL) {
        frame->block = true;
        frame->route = true;
        if (begin_function(ctx, NULL, true, true, route->function)) {
            ctx->route = route;
            current(ctx)->kind = 2;
        }
    }
}

/* Tells the http kit the request block is ready, once the last of the
 * request and route blocks has ended. */
static void serve_from_here(CompilerContext *ctx, size_t opened)
{
    if (opened == ctx->last_handler && ctx->request_function != NULL) {
        CALL(ctx, "festkit_http_on_request", nothing(ctx), runtime_of(ctx),
             ctx->request_function, ctx->request_outer);
    }
}

/* Writes out the choice among `routes`, which all match the request's
 * path up to piece `depth`: an exact piece is tried before a parameter,
 * and when what follows an exact piece matches nothing, the parameter is
 * tried after all. `fail` is where to go when none of them matches. */
static void choose_route(CompilerContext *ctx, const Route **routes, size_t count, size_t depth,
                         LLVMValueRef pieces, LLVMValueRef piece, LLVMBasicBlockRef fail,
                         LLVMBasicBlockRef done)
{
    LLVMValueRef runtime = current(ctx)->runtime;
    LLVMBasicBlockRef ends = LLVMAppendBasicBlockInContext(ctx->context, ctx->function, "ends");
    LLVMBasicBlockRef more = LLVMAppendBasicBlockInContext(ctx->context, ctx->function, "more");
    LLVMBuildCondBr(ctx->builder,
                    LLVMBuildICmp(ctx->builder, LLVMIntEQ, pieces, integer(ctx, depth), ""), ends,
                    more);

    /* The path ends here: the route that ends here too is the one. */
    LLVMPositionBuilderAtEnd(ctx->builder, ends);
    const Route *whole = NULL;
    size_t longer = 0;
    for (size_t i = 0; i < count; i++) {
        if (routes[i]->piece_count == depth) {
            whole = routes[i];
        } else {
            longer++;
        }
    }
    if (whole != NULL) {
        /* The route's block runs as a context the request started, and the
         * request waits for it, then carries on. */
        LLVMValueRef slot = reach(ctx, ctx->function_count - 1, whole->outer_slot,
                                  ctx->functions[0].serial);
        LLVMValueRef outer = LLVMBuildLoad2(ctx->builder, ctx->ptr, slot, "");
        LLVMTypeRef parameters[2] = {ctx->ptr, ctx->ptr};
        LLVMValueRef arguments[2] = {runtime, outer};
        LLVMBuildCall2(ctx->builder,
                       LLVMFunctionType(LLVMVoidTypeInContext(ctx->context), parameters, 2, 0),
                       whole->function, arguments, 2, "");
        pause_when(ctx, CALL(ctx, "festrt_wait", ctx->i1, runtime, integer(ctx, whole->index)));
        LLVMBuildBr(ctx->builder, done);
    } else {
        LLVMBuildBr(ctx->builder, fail);
    }

    LLVMPositionBuilderAtEnd(ctx->builder, more);
    const Route **group = longer > 0 ? malloc(longer * sizeof *group) : NULL;
    bool *taken = longer > 0 ? calloc(count, sizeof *taken) : NULL;
    if (group == NULL || taken == NULL) {
        ctx->out_of_memory = ctx->out_of_memory || longer > 0;
        free(group);
        free(taken);
        LLVMBuildBr(ctx->builder, fail);
        return;
    }
    size_t parameters_here = 0;
    for (size_t i = 0; i < count; i++) {
        taken[i] = routes[i]->piece_count == depth;
        if (!taken[i] && routes[i]->pieces[depth].parameter) {
            parameters_here++;
        }
    }
    LLVMBasicBlockRef parameter =
        parameters_here > 0 ? LLVMAppendBasicBlockInContext(ctx->context, ctx->function, "any")
                            : NULL;
    LLVMBasicBlockRef otherwise = parameter != NULL ? parameter : fail;
    CALL(ctx, "festkit_http_piece", nothing(ctx), runtime, integer(ctx, depth), piece);
    LLVMValueRef data_at = LLVMBuildStructGEP2(ctx->builder, ctx->text, piece, 0, "");
    LLVMValueRef length_at = LLVMBuildStructGEP2(ctx->builder, ctx->text, piece, 1, "");
    LLVMValueRef data = LLVMBuildLoad2(ctx->builder, ctx->ptr, data_at, "");
    LLVMValueRef length = LLVMBuildLoad2(ctx->builder, ctx->i64, length_at, "");
    /* Each exact piece that some route has here, with the routes that have it. */
    for (size_t i = 0; i < count; i++) {
        if (taken[i] || routes[i]->pieces[depth].parameter) {
            continue;
        }
        const RoutePiece *exact = &routes[i]->pieces[depth];
        size_t members = 0;
        for (size_t k = i; k < count; k++) {
            const RoutePiece *other = taken[k] ? NULL : &routes[k]->pieces[depth];
            if (other != NULL && !other->parameter && other->length == exact->length &&
                memcmp(other->text, exact->text, exact->length) == 0) {
                group[members++] = routes[k];
                taken[k] = true;
            }
        }
        LLVMValueRef constant =
            LLVMConstStringInContext(ctx->context, exact->text, (unsigned)exact->length, 1);
        LLVMValueRef global = LLVMAddGlobal(ctx->module, LLVMTypeOf(constant), "piece");
        LLVMSetInitializer(global, constant);
        LLVMSetGlobalConstant(global, 1);
        LLVMSetLinkage(global, LLVMPrivateLinkage);
        LLVMValueRef order = CALL(ctx, "festrt_text_compare", ctx->i32, data, length, global,
                                  integer(ctx, exact->length));
        LLVMBasicBlockRef same = LLVMAppendBasicBlockInContext(ctx->context, ctx->function, "same");
        LLVMBasicBlockRef next = LLVMAppendBasicBlockInContext(ctx->context, ctx->function, "next");
        LLVMBuildCondBr(ctx->builder,
                        LLVMBuildICmp(ctx->builder, LLVMIntEQ, order, LLVMConstInt(ctx->i32, 0, 0),
                                      ""),
                        same, next);
        LLVMPositionBuilderAtEnd(ctx->builder, same);
        choose_route(ctx, group, members, depth + 1, pieces, piece, otherwise, done);
        LLVMPositionBuilderAtEnd(ctx->builder, next);
    }
    LLVMBuildBr(ctx->builder, otherwise);
    if (parameter != NULL) {
        /* A parameter stands for any one piece that isn't empty. The piece
         * is read again: the tries above may have read further ones. */
        size_t members = 0;
        for (size_t i = 0; i < count; i++) {
            if (routes[i]->piece_count > depth && routes[i]->pieces[depth].parameter) {
                group[members++] = routes[i];
            }
        }
        LLVMPositionBuilderAtEnd(ctx->builder, parameter);
        CALL(ctx, "festkit_http_piece", nothing(ctx), runtime, integer(ctx, depth), piece);
        LLVMValueRef found = LLVMBuildLoad2(ctx->builder, ctx->i64, length_at, "");
        LLVMBasicBlockRef filled = LLVMAppendBasicBlockInContext(ctx->context, ctx->function, "filled");
        LLVMBuildCondBr(ctx->builder,
                        LLVMBuildICmp(ctx->builder, LLVMIntNE, found, integer(ctx, 0), ""), filled,
                        fail);
        LLVMPositionBuilderAtEnd(ctx->builder, filled);
        choose_route(ctx, group, members, depth + 1, pieces, piece, fail, done);
    }
    free(group);
    free(taken);
}

/* `use route`: the route whose path matches the request's is chosen by
 * code written out here from the program's routes, with no table to look
 * anything up in while running (6.6). No match is answered with 404. */
static void compile_use_route(CompilerContext *ctx, const FnbInstruction *instruction)
{
    (void)instruction;
    Function *f = current(ctx);
    if (!f->coroutine || ctx->function_count < 2) {
        return; /* the loader has seen it inside ON_REQUEST */
    }
    const Route **all = ctx->route_count > 0 ? malloc(ctx->route_count * sizeof *all) : NULL;
    if (all == NULL) {
        ctx->out_of_memory = ctx->out_of_memory || ctx->route_count > 0;
        return;
    }
    for (size_t i = 0; i < ctx->route_count; i++) {
        all[i] = &ctx->routes[i];
    }
    LLVMValueRef piece = temporary_text(ctx);
    LLVMValueRef pieces = CALL(ctx, "festkit_http_piece_count", ctx->i64, f->runtime);
    LLVMBasicBlockRef none = LLVMAppendBasicBlockInContext(ctx->context, ctx->function, "none");
    LLVMBasicBlockRef done = LLVMAppendBasicBlockInContext(ctx->context, ctx->function, "routed");
    choose_route(ctx, all, ctx->route_count, 0, pieces, piece, none, done);
    free(all);
    LLVMPositionBuilderAtEnd(ctx->builder, none);
    CALL(ctx, "festkit_http_respond_status", nothing(ctx), f->runtime, integer(ctx, 404));
    LLVMBuildBr(ctx->builder, done);
    LLVMPositionBuilderAtEnd(ctx->builder, done);
    CALL(ctx, "festrt_text_free", nothing(ctx), piece);
}

static void compile_nonblocking(CompilerContext *ctx, const FnbInstruction *instruction)
{
    (void)instruction;
    Frame *frame = open_frame(ctx);
    if (frame != NULL) {
        frame->block = true;
        char name[48];
        snprintf(name, sizeof name, "festina_block_%lu", (unsigned long)ctx->index);
        begin_function(ctx, name, true, true, NULL);
    }
}

/* Where a non-blocking block ends: its function is complete, and the
 * context around it starts it. The block runs until it first has to wait,
 * and then the starter carries on (3.15). */
static void start_block(CompilerContext *ctx, const Frame *frame)
{
    if (ctx->function_count < 2) {
        return;
    }
    const Route *route = frame->route ? ctx->route : NULL;
    ctx->route = frame->route ? NULL : ctx->route;
    Function *block = current(ctx);
    LLVMValueRef function = block->function;
    Capture *captures = block->captures;
    size_t count = block->capture_count;
    end_function(ctx);

    /* The pointers the block asked for, as its starter reaches them. */
    LLVMValueRef outer = LLVMConstNull(ctx->ptr);
    if (count > 0) {
        outer = LLVMBuildAlloca(ctx->allocas, LLVMArrayType2(ctx->ptr, count), "outer");
        for (size_t i = 0; i < count; i++) {
            LLVMValueRef index = LLVMConstInt(ctx->i64, i, 0);
            LLVMValueRef place = LLVMBuildGEP2(ctx->builder, ctx->ptr, outer, &index, 1, "");
            LLVMBuildStore(ctx->builder,
                           reach(ctx, ctx->function_count - 1, captures[i].outer,
                                 captures[i].owner),
                           place);
        }
    }
    free(captures);
    if (frame->error) {
        /* The main program waits for every run of it, as for any block. */
        CALL(ctx, "festrt_on_error", nothing(ctx), runtime_of(ctx), function, outer);
        return;
    }
    if (frame->request) {
        ctx->request_function = function;
        ctx->request_outer = outer;
        serve_from_here(ctx, frame->opened);
        return;
    }
    if (frame->route) {
        /* `use route` finds what to start the route with here. */
        if (route != NULL) {
            LLVMBuildStore(ctx->builder, outer, route->outer_slot);
        }
        serve_from_here(ctx, frame->opened);
        return;
    }
    /* With too many runs going already, the starter waits for one to end
     * (3.15). */
    if (current(ctx)->coroutine) {
        pause_when(ctx, CALL(ctx, "festrt_start_wait", ctx->i1, current(ctx)->runtime));
    }
    LLVMTypeRef parameters[2] = {ctx->ptr, ctx->ptr};
    LLVMValueRef arguments[2] = {current(ctx)->runtime != NULL ? current(ctx)->runtime
                                                               : LLVMConstNull(ctx->ptr),
                                 outer};
    LLVMBuildCall2(ctx->builder,
                   LLVMFunctionType(LLVMVoidTypeInContext(ctx->context), parameters, 2, 0),
                   function, arguments, 2, "");
    catch_as_here(ctx); /* the block ran until it first waited */
}

static void compile_wait(CompilerContext *ctx, const FnbInstruction *instruction)
{
    Function *f = current(ctx);
    if (f->coroutine) {
        pause_when(ctx, CALL(ctx, "festrt_wait", ctx->i1, f->runtime,
                             integer(ctx, fnb_operand(instruction, 0))));
        if (ctx->on_error) {
            /* A block that failed makes the line that waits for it fail. */
            CALL(ctx, "festrt_wait_failed", nothing(ctx), f->runtime,
                 integer(ctx, fnb_operand(instruction, 0)), location(ctx));
        }
    }
}

/* LOCK and UNLOCK: libfestrt knows each slot by where it is kept, which is
 * one place for every context that shares it. */
static void compile_lock(CompilerContext *ctx, const FnbInstruction *instruction)
{
    Function *f = current(ctx);
    size_t count = instruction->operand_count;
    if (!f->coroutine || count == 0) {
        return;
    }
    LLVMValueRef slots = LLVMBuildAlloca(ctx->allocas, LLVMArrayType2(ctx->ptr, count), "locks");
    for (size_t i = 0; i < count; i++) {
        Slot *slot = slot_of(ctx, fnb_operand(instruction, i));
        LLVMValueRef index = LLVMConstInt(ctx->i64, i, 0);
        LLVMValueRef place = LLVMBuildGEP2(ctx->builder, ctx->ptr, slots, &index, 1, "");
        LLVMBuildStore(ctx->builder,
                       storage_of(ctx, slot, slot->type != 0 ? slot->type : FNB_INTEGER), place);
    }
    if (instruction->opcode == OP_LOCK) {
        pause_when(ctx, CALL(ctx, "festrt_lock", ctx->i1, f->runtime, slots,
                             integer(ctx, count)));
    } else {
        CALL(ctx, "festrt_unlock", nothing(ctx), f->runtime, slots, integer(ctx, count));
    }
}

/* ---- Attempts (specification.md 3.22 and 6.5) ---- */

static Attempt *attempt_at(CompilerContext *ctx, uint64_t index)
{
    for (size_t i = 0; i < ctx->attempt_count; i++) {
        if (ctx->attempt_list[i].index == index) {
            return &ctx->attempt_list[i];
        }
    }
    return NULL;
}

static void compile_attempt(CompilerContext *ctx, const FnbInstruction *instruction)
{
    (void)instruction;
    if (ctx->attempt_count == ctx->attempt_capacity) {
        size_t capacity = ctx->attempt_capacity ? ctx->attempt_capacity * 2 : 8;
        Attempt *list = realloc(ctx->attempt_list, capacity * sizeof *list);
        if (list == NULL) {
            ctx->out_of_memory = true;
            return;
        }
        ctx->attempt_list = list;
        ctx->attempt_capacity = capacity;
    }
    Frame *frame = open_frame(ctx);
    if (frame == NULL) {
        return;
    }
    /* What it caught is kept in this function's frame, empty from the
     * function's start, so that a line can read an attempt that was
     * passed over. */
    Attempt *attempt = &ctx->attempt_list[ctx->attempt_count++];
    attempt->index = ctx->index;
    attempt->failed = LLVMBuildAlloca(ctx->allocas, ctx->i1, "failed");
    attempt->line = LLVMBuildAlloca(ctx->allocas, ctx->i64, "line");
    LLVMBuildStore(ctx->allocas, LLVMConstInt(ctx->i1, 0, 0), attempt->failed);
    LLVMBuildStore(ctx->allocas, LLVMConstInt(ctx->i64, 0, 0), attempt->line);
    attempt->message = new_storage(ctx, FNB_TEXT);
    /* Each time round, it starts as one that has not failed. */
    LLVMBuildStore(ctx->builder, LLVMConstInt(ctx->i1, 0, 0), attempt->failed);
    LLVMBuildStore(ctx->builder, LLVMConstInt(ctx->i64, 0, 0), attempt->line);
    CALL(ctx, "festrt_text_free", nothing(ctx), attempt->message);
    frame->attempt = true;
    frame->caught = LLVMAppendBasicBlockInContext(ctx->context, ctx->function, "caught");
    catch_as_here(ctx);
}

/* Where an attempt ends. A failure inside it comes to `caught`: the
 * attempt takes the failure, and lets go of what its statements may have
 * left held, since any of them may not have run: slots assigned inside it,
 * the items of loops inside it, and locks taken inside it. */
static void end_attempt(CompilerContext *ctx, const Frame *frame)
{
    LLVMBasicBlockRef done = LLVMAppendBasicBlockInContext(ctx->context, ctx->function, "done");
    Attempt *attempt = attempt_at(ctx, frame->opened);
    LLVMBuildBr(ctx->builder, done);
    LLVMPositionBuilderAtEnd(ctx->builder, frame->caught);
    catch_as_here(ctx); /* a failure while letting go is not this attempt's */
    if (attempt != NULL) {
        LLVMValueRef failed = CALL(ctx, "festrt_take_failure", ctx->i1, attempt->message,
                                   attempt->line);
        LLVMBuildStore(ctx->builder, failed, attempt->failed);
    }
    Function *f = current(ctx);
    size_t depth = 0; /* how many blocks of other contexts are open */
    size_t opened = 0, lock_count = 0;
    for (size_t i = frame->opened + 1; i < ctx->index; i++) {
        FnbInstruction inner = fnb_instruction(ctx->program, i);
        uint16_t opcode = inner.opcode;
        if (depth > 0) {
            /* Inside another context: only where it ends matters. */
            if (opcode == OP_IF || opcode == OP_WHILE || opcode == OP_FOR_EACH ||
                opcode == OP_ATTEMPT || opcode == OP_NONBLOCKING || opcode == OP_ON_REQUEST ||
                opcode == OP_ON_ROUTE || opcode == OP_ON_ERROR) {
                opened++;
            } else if (opcode == OP_END) {
                if (opened == 0) {
                    depth = 0;
                } else {
                    opened--;
                }
            }
            continue;
        }
        if (opcode == OP_NONBLOCKING || opcode == OP_ON_REQUEST || opcode == OP_ON_ROUTE ||
                opcode == OP_ON_ERROR) {
            depth = 1;
            opened = 0;
        } else if ((opcode & 0xFF00) == OP_MEMORY_ASSIGN || opcode == OP_FOR_EACH) {
            Slot *slot = slot_of(ctx, fnb_operand(&inner, opcode == OP_FOR_EACH ? 1 : 0));
            static const struct {
                unsigned type;
                const char *release;
            } held[4] = {{FNB_TEXT, "festrt_text_free"},
                         {FNB_FILE, "festrt_file_free"},
                         {FNB_GROUP, "festrt_group_free"},
                         {FNB_THING, "festrt_thing_free"}};
            for (size_t k = 0; k < 4 && slot->owner == f->serial; k++) {
                if (slot->storage[held[k].type] != NULL) {
                    CALL(ctx, held[k].release, nothing(ctx), slot->storage[held[k].type]);
                }
            }
        } else if (opcode == OP_LOCK) {
            lock_count += inner.operand_count;
        }
    }
    if (lock_count > 0 && f->coroutine) {
        LLVMValueRef slots =
            LLVMBuildAlloca(ctx->allocas, LLVMArrayType2(ctx->ptr, lock_count), "taken");
        size_t at = 0;
        depth = 0;
        for (size_t i = frame->opened + 1; i < ctx->index; i++) {
            FnbInstruction inner = fnb_instruction(ctx->program, i);
            uint16_t opcode = inner.opcode;
            if (depth > 0) {
                if (opcode == OP_IF || opcode == OP_WHILE || opcode == OP_FOR_EACH ||
                    opcode == OP_ATTEMPT || opcode == OP_NONBLOCKING ||
                    opcode == OP_ON_REQUEST || opcode == OP_ON_ROUTE || opcode == OP_ON_ERROR) {
                    opened++;
                } else if (opcode == OP_END) {
                    if (opened == 0) {
                        depth = 0;
                    } else {
                        opened--;
                    }
                }
                continue;
            }
            if (opcode == OP_NONBLOCKING || opcode == OP_ON_REQUEST || opcode == OP_ON_ROUTE ||
                opcode == OP_ON_ERROR) {
                depth = 1;
                opened = 0;
            }
            for (size_t k = 0; opcode == OP_LOCK && k < inner.operand_count; k++) {
                Slot *slot = slot_of(ctx, fnb_operand(&inner, k));
                LLVMValueRef index = LLVMConstInt(ctx->i64, at++, 0);
                LLVMValueRef place = LLVMBuildGEP2(ctx->builder, ctx->ptr, slots, &index, 1, "");
                LLVMBuildStore(ctx->builder,
                               storage_of(ctx, slot, slot->type != 0 ? slot->type : FNB_INTEGER),
                               place);
            }
        }
        CALL(ctx, "festrt_unlock_own", nothing(ctx), f->runtime, slots,
             integer(ctx, lock_count));
    }
    LLVMBuildBr(ctx->builder, done);
    LLVMPositionBuilderAtEnd(ctx->builder, done);
    catch_as_here(ctx);
}

/* What reads an attempt: whether it failed is a condition (5.4); these
 * are its message and its line. */
static void compile_attempt_read(CompilerContext *ctx, const FnbInstruction *instruction)
{
    bool prints = instruction->opcode == OP_PRINT_ATTEMPT_MESSAGE ||
                  instruction->opcode == OP_PRINT_ATTEMPT_LINE;
    bool line = instruction->opcode == OP_ATTEMPT_LINE ||
                instruction->opcode == OP_PRINT_ATTEMPT_LINE;
    Attempt *attempt = attempt_at(ctx, fnb_operand(instruction, prints ? 0 : 1));
    if (attempt == NULL) {
        return; /* the loader has seen that it names one */
    }
    if (line) {
        LLVMValueRef value = LLVMBuildLoad2(ctx->builder, ctx->i64, attempt->line, "");
        if (prints) {
            CALL(ctx, "festrt_print_integer", nothing(ctx), value);
        } else {
            LLVMBuildStore(ctx->builder, value,
                           storage_of(ctx, slot_of(ctx, fnb_operand(instruction, 0)),
                                      FNB_INTEGER));
        }
        return;
    }
    if (prints) {
        LLVMValueRef data_at =
            LLVMBuildStructGEP2(ctx->builder, ctx->text, attempt->message, 0, "");
        LLVMValueRef length_at =
            LLVMBuildStructGEP2(ctx->builder, ctx->text, attempt->message, 1, "");
        CALL(ctx, "festrt_print_text", nothing(ctx),
             LLVMBuildLoad2(ctx->builder, ctx->ptr, data_at, ""),
             LLVMBuildLoad2(ctx->builder, ctx->i64, length_at, ""));
    } else {
        CALL(ctx, "festrt_text_copy", nothing(ctx),
             storage_of(ctx, slot_of(ctx, fnb_operand(instruction, 0)), FNB_TEXT),
             attempt->message);
    }
}

static void compile_end(CompilerContext *ctx, const FnbInstruction *instruction)
{
    (void)instruction;
    if (ctx->frame_count == 0) {
        return;
    }
    Frame frame = ctx->frames[--ctx->frame_count];
    if (frame.block) {
        start_block(ctx, &frame);
        return;
    }
    if (frame.attempt) {
        end_attempt(ctx, &frame);
        return;
    }
    /* A loop goes back to its test; an IF falls through to what follows. */
    LLVMBasicBlockRef next = frame.loop ? frame.other : frame.has_else ? frame.end : frame.other;
    LLVMBuildBr(ctx->builder, frame.loop ? frame.head : next);
    LLVMPositionBuilderAtEnd(ctx->builder, next);
    if (frame.item_text != NULL) {
        /* The loop's item is gone with the loop. */
        CALL(ctx, frame.item_thing ? "festrt_thing_free" : "festrt_text_free", nothing(ctx),
             frame.item_text);
    }
}

/* The dispatch table: indexed by opcode, as specification.md 6.1 asks. */
#define TABLE_SIZE 0x1103

static const InstructionHandler instruction_table[TABLE_SIZE] = {
    [OP_MEMORY_ASSIGN + FNB_TEXT] = compile_assign,
    [OP_MEMORY_ASSIGN + FNB_INTEGER] = compile_assign,
    [OP_MEMORY_ASSIGN + FNB_DECIMAL] = compile_assign,
    [OP_MEMORY_ASSIGN + FNB_BOOLEAN] = compile_assign,
    [OP_MEMORY_ASSIGN + FNB_FILE] = compile_assign,
    [OP_MEMORY_ASSIGN + FNB_GROUP] = compile_assign,
    [OP_MEMORY_ASSIGN + FNB_THING] = compile_assign,
    [OP_PRINT_THING] = compile_print_thing,
    [OP_SET_PROPERTY + FNB_TEXT] = compile_set_property,
    [OP_SET_PROPERTY + FNB_INTEGER] = compile_set_property,
    [OP_SET_PROPERTY + FNB_DECIMAL] = compile_set_property,
    [OP_SET_PROPERTY + FNB_BOOLEAN] = compile_set_property,
    [OP_SET_PROPERTY + FNB_THING] = compile_set_property,
    [OP_SET_PROPERTY + FNB_GROUP] = compile_set_property,
    [OP_GET_PROPERTY + FNB_THING] = compile_get_property,
    [OP_GET_PROPERTY + FNB_GROUP] = compile_get_property,
    [OP_CONVERT_PAIR(FNB_TEXT, FNB_THING)] = compile_convert,
    [OP_CONVERT_PAIR(FNB_TEXT, FNB_GROUP)] = compile_convert,
    [OP_CONVERT_PAIR(FNB_THING, FNB_TEXT)] = compile_convert,
    [OP_CONVERT_PAIR(FNB_GROUP, FNB_TEXT)] = compile_convert,
    [OP_RESPOND_THING] = compile_respond,
    [OP_RESPOND_GROUP] = compile_respond,
    [OP_FOR_EACH] = compile_for_each,
    [OP_STOP_LOOP] = compile_stop_loop,
    [OP_GROUP_ADD + FNB_TEXT] = compile_group_add,
    [OP_GROUP_ADD + FNB_INTEGER] = compile_group_add,
    [OP_GROUP_ADD + FNB_DECIMAL] = compile_group_add,
    [OP_GROUP_ADD + FNB_BOOLEAN] = compile_group_add,
    [OP_GROUP_ADD + FNB_THING] = compile_group_add,
    [OP_GROUP_INDEX] = compile_group_place,
    [OP_GROUP_EXTRACT] = compile_group_place,
    [OP_GROUP_POSITION] = compile_group_position,
    [OP_GROUP_REMOVE] = compile_group_remove,
    [OP_GROUP_COUNT] = compile_group_count,
    [OP_PRINT_GROUP] = compile_print_group,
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
    [OP_NONBLOCKING] = compile_nonblocking,
    [OP_WAIT] = compile_wait,
    [OP_LOCK] = compile_lock,
    [OP_UNLOCK] = compile_lock,
    [OP_OPEN_PORT] = compile_open_port,
    [OP_OPEN_PORT_SECURE] = compile_open_port_secure,
    [OP_ON_REQUEST] = compile_on_request,
    [OP_ON_ROUTE] = compile_on_route,
    [OP_USE_ROUTE] = compile_use_route,
    [OP_SET_STATUS] = compile_set_status,
    [OP_SET_HEADER] = compile_set_header,
    [OP_RESPOND_TEXT] = compile_respond,
    [OP_RESPOND_TEXT_CONSTANT] = compile_respond,
    [OP_RESPOND_TEXT_PARTS] = compile_respond,
    [OP_RESPOND_INTEGER] = compile_respond,
    [OP_RESPOND_DECIMAL] = compile_respond,
    [OP_RESPOND_BOOLEAN] = compile_respond,
    [OP_RESPOND_FILE] = compile_respond_file,
    [OP_RESPOND_STATUS] = compile_respond_status,
    [OP_CONNECT_SQLITE] = compile_connect_sqlite,
    [OP_CONNECT_POSTGRES] = compile_connect_sqlite,
    [OP_DISCONNECT] = compile_disconnect,
    [OP_REQUEST] = compile_request,
    [OP_REQUEST_INTO] = compile_request,
    [OP_QUERY] = compile_query,
    [OP_QUERY_ROWS] = compile_query,
    [OP_UNSAFE_QUERY] = compile_query,
    [OP_UNSAFE_QUERY_ROWS] = compile_query,
    [OP_CHANGED_ROWS] = compile_changed_rows,
    [OP_ATTEMPT] = compile_attempt,
    [OP_ON_ERROR] = compile_on_error,
    [OP_ATTEMPT_MESSAGE] = compile_attempt_read,
    [OP_ATTEMPT_LINE] = compile_attempt_read,
    [OP_PRINT_ATTEMPT_MESSAGE] = compile_attempt_read,
    [OP_PRINT_ATTEMPT_LINE] = compile_attempt_read,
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
    /* libfestrt's FestGroup: its items, how many, room for how many, and
     * the type code of what it holds. */
    LLVMTypeRef group_fields[5] = {ctx.ptr, ctx.i64, ctx.i64, ctx.i32, ctx.i32};
    ctx.group = LLVMStructTypeInContext(context, group_fields, 5, 0);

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

    /* A program with any concurrency instruction is a coroutine from its
     * first line; one with none is a plain function, as it always was. */
    bool concurrent = false;
    for (size_t i = 0; i < program->instruction_count; i++) {
        uint16_t opcode = fnb_instruction(program, i).opcode;
        unsigned family = opcode >> 8;
        concurrent = concurrent || family == (OP_NONBLOCKING >> 8) ||
                     family == (OP_OPEN_PORT >> 8) || opcode == OP_ON_ERROR;
        ctx.on_error = ctx.on_error || opcode == OP_ON_ERROR;
        ctx.attempts = ctx.attempts || opcode == OP_ATTEMPT || opcode == OP_ON_ERROR;
    }

    ctx.module = LLVMModuleCreateWithNameInContext("festina", context);
    if (!begin_function(&ctx, FESTINA_MAIN, concurrent, false, NULL)) {
        LLVMDisposeModule(ctx.module);
        free(ctx.slots);
        free(ctx.cleared);
        free(ctx.functions);
        return NULL;
    }

    /* Routes are declared before anything is compiled: `use route` may
     * come before the routes it chooses among. */
    for (size_t i = 0; i < program->instruction_count; i++) {
        uint16_t opcode = fnb_instruction(program, i).opcode;
        ctx.route_count += opcode == OP_ON_ROUTE;
        if (opcode == OP_ON_ROUTE || opcode == OP_ON_REQUEST) {
            ctx.last_handler = i;
        }
    }
    ctx.routes = ctx.route_count > 0 ? calloc(ctx.route_count, sizeof *ctx.routes) : NULL;
    size_t declared = 0;
    for (size_t i = 0; ctx.routes != NULL && i < program->instruction_count; i++) {
        FnbInstruction instruction = fnb_instruction(program, i);
        if (instruction.opcode != OP_ON_ROUTE) {
            continue;
        }
        Route *route = &ctx.routes[declared++];
        size_t path_length, at = 0, start, size;
        const char *path = fnb_constant_text(program, fnb_operand(&instruction, 0), &path_length);
        char name[48];
        snprintf(name, sizeof name, "festina_route_%lu", (unsigned long)i);
        LLVMTypeRef parameters[2] = {ctx.ptr, ctx.ptr};
        route->index = i;
        route->function = LLVMAddFunction(
            ctx.module, name, LLVMFunctionType(LLVMVoidTypeInContext(context), parameters, 2, 0));
        route->outer_slot = LLVMBuildAlloca(ctx.allocas, ctx.ptr, "route");
        LLVMBuildStore(ctx.allocas, LLVMConstNull(ctx.ptr), route->outer_slot);
        while (routes_next_piece(path, path_length, &at, &start, &size)) {
            route->piece_count++;
        }
        route->pieces = route->piece_count > 0 ? calloc(route->piece_count, sizeof *route->pieces)
                                               : NULL;
        if (route->piece_count > 0 && route->pieces == NULL) {
            ctx.out_of_memory = true;
            route->piece_count = 0;
        }
        at = 0;
        for (size_t k = 0; k < route->piece_count &&
                           routes_next_piece(path, path_length, &at, &start, &size);
             k++) {
            bool parameter = size > 0 && path[start] == ':';
            route->pieces[k] = (RoutePiece){path + start + parameter, size - parameter, parameter};
        }
    }
    if (ctx.route_count > 0 && ctx.routes == NULL) {
        ctx.out_of_memory = true;
        ctx.route_count = 0;
    }

    for (ctx.index = 0; ctx.index < program->instruction_count; ctx.index++) {
        FnbInstruction instruction = fnb_instruction(program, ctx.index);
        /* The loader accepts only opcodes it knows; a missing handler here
         * would be a fault in this table, and the instruction is skipped. */
        if (instruction.opcode < TABLE_SIZE && instruction_table[instruction.opcode] != NULL) {
            instruction_table[instruction.opcode](&ctx, &instruction);
            release_temporaries(&ctx);
            leave_if_failed(&ctx);
        }
    }
    /* The loader has seen every block closed, so only the main program is
     * left; were one open, it is ended unstarted. */
    while (ctx.function_count > 1) {
        free(current(&ctx)->captures);
        end_function(&ctx);
    }
    end_function(&ctx);
    if (!ctx.attempts) {
        /* Inside an attempt these two come back. */
        mark_noreturn(&ctx, "festrt_fail_overflow");
        mark_noreturn(&ctx, "festrt_fail_divide");
    }
    free(ctx.attempt_list);

    free(ctx.slots);
    free(ctx.cleared);
    free(ctx.frames);
    free(ctx.functions);
    for (size_t i = 0; i < ctx.route_count; i++) {
        free(ctx.routes[i].pieces);
    }
    free(ctx.routes);
    if (ctx.out_of_memory) {
        LLVMDisposeModule(ctx.module);
        return NULL;
    }
    return ctx.module;
}
