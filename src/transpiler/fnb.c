#include "fnb.h"

#include <stdlib.h>
#include <string.h>

void fnb_writer_init(FnbWriter *writer)
{
    memset(writer, 0, sizeof *writer);
}

void fnb_writer_free(FnbWriter *writer)
{
    free(writer->instructions);
    free(writer->operands);
    free(writer->constants);
    free(writer->lines);
    fnb_writer_init(writer);
}

void fnb_use_slot(FnbWriter *writer, uint32_t slot)
{
    if (slot > writer->highest_id) {
        writer->highest_id = slot;
    }
}

/* Makes room for `extra` more bytes. */
static bool reserve(FnbWriter *writer, uint8_t **data, size_t used, size_t *capacity,
                    size_t extra)
{
    if (used + extra > UINT32_MAX) {
        writer->too_large = true;
        return false;
    }
    if (used + extra <= *capacity) {
        return true;
    }
    size_t wanted = *capacity ? *capacity * 2 : 256;
    while (wanted < used + extra) {
        wanted *= 2;
    }
    uint8_t *bigger = realloc(*data, wanted);
    if (bigger == NULL) {
        writer->out_of_memory = true;
        return false;
    }
    *data = bigger;
    *capacity = wanted;
    return true;
}

static void store(uint8_t *at, uint64_t value, size_t bytes)
{
    for (size_t i = 0; i < bytes; i++) {
        at[i] = (uint8_t)(value >> (8 * i));
    }
}

uint64_t fnb_text(FnbWriter *writer, const char *text, size_t length)
{
    if (!reserve(writer, &writer->constants, writer->constant_bytes,
                 &writer->constant_capacity, length)) {
        return 0;
    }
    uint64_t packed = ((uint64_t)length << 32) | (uint64_t)writer->constant_bytes;
    if (length > 0) {
        memcpy(writer->constants + writer->constant_bytes, text, length);
    }
    writer->constant_bytes += length;
    return packed;
}

static const char *const method_words[] = {"",      "get",    "post", "put",
                                           "patch", "delete", "head", "options"};

size_t fnb_address_scheme(const char *text, size_t length)
{
    static const char *const schemes[] = {"http://", "https://"};
    for (size_t s = 0; s < 2; s++) {
        size_t i = 0, size = strlen(schemes[s]);
        while (i < size && i < length &&
               (text[i] == schemes[s][i] || text[i] == schemes[s][i] - 'a' + 'A')) {
            i++;
        }
        if (i == size) {
            return size;
        }
    }
    return 0;
}

unsigned fnb_method(const char *word, size_t length)
{
    for (unsigned method = FNB_METHOD_GET; method <= FNB_METHOD_OPTIONS; method++) {
        const char *name = method_words[method];
        size_t i = 0;
        while (i < length && name[i] != '\0' &&
               (word[i] == name[i] || word[i] == name[i] - 'a' + 'A')) {
            i++;
        }
        if (i == length && name[i] == '\0') {
            return method;
        }
    }
    return 0;
}

const char *fnb_method_word(unsigned method)
{
    return method >= FNB_METHOD_GET && method <= FNB_METHOD_OPTIONS ? method_words[method] : "";
}

uint64_t fnb_number(FnbWriter *writer, uint64_t bits)
{
    uint8_t bytes[8];
    for (size_t i = 0; i < 8; i++) {
        bytes[i] = (uint8_t)(bits >> (8 * i));
    }
    uint64_t at = fnb_text(writer, (const char *)bytes, sizeof bytes) & 0xFFFFFFFFu;
    if (at > FNB_RANDOM_BOUND_MASK) {
        writer->too_large = true;
    }
    return at & FNB_RANDOM_BOUND_MASK;
}

uint64_t fnb_property(FnbWriter *writer, uint32_t slot, const char *name, size_t length)
{
    if (length == 0 || length > 255 ||
        !reserve(writer, &writer->constants, writer->constant_bytes, &writer->constant_capacity,
                 length + 1)) {
        return 0;
    }
    uint64_t offset = writer->constant_bytes;
    writer->constants[offset] = (uint8_t)length;
    memcpy(writer->constants + offset + 1, name, length);
    writer->constant_bytes += length + 1;
    return ((uint64_t)slot << 32) | offset;
}

void fnb_emit(FnbWriter *writer, uint16_t opcode, uint16_t flags, const uint64_t *operands,
              size_t count)
{
    if (count > UINT16_MAX) {
        writer->too_large = true;
        return;
    }
    if (!reserve(writer, &writer->instructions, writer->instruction_bytes,
                 &writer->instruction_capacity, FNB_INSTRUCTION_SIZE) ||
        !reserve(writer, &writer->operands, writer->operand_bytes, &writer->operand_capacity,
                 count * FNB_OPERAND_SIZE)) {
        return;
    }
    if (writer->line_count == writer->line_capacity) {
        size_t capacity = writer->line_capacity ? writer->line_capacity * 2 : 64;
        size_t *lines = realloc(writer->lines, capacity * sizeof *lines);
        if (lines == NULL) {
            writer->out_of_memory = true;
            return;
        }
        writer->lines = lines;
        writer->line_capacity = capacity;
    }
    writer->lines[writer->line_count++] = writer->current_line;
    uint8_t *at = writer->instructions + writer->instruction_bytes;
    store(at, opcode, 2);
    store(at + 2, flags, 2);
    store(at + 4, writer->operand_bytes / FNB_OPERAND_SIZE, 4);
    store(at + 8, count, 2);
    store(at + 10, 0, 2);
    writer->instruction_bytes += FNB_INSTRUCTION_SIZE;
    for (size_t i = 0; i < count; i++) {
        store(writer->operands + writer->operand_bytes, operands[i], FNB_OPERAND_SIZE);
        writer->operand_bytes += FNB_OPERAND_SIZE;
    }
}

static size_t aligned(size_t offset)
{
    return (offset + 7) & ~(size_t)7;
}

size_t fnb_instruction_count(const FnbWriter *writer)
{
    return writer->instruction_bytes / FNB_INSTRUCTION_SIZE;
}

void fnb_set_flags(FnbWriter *writer, size_t instruction, uint16_t flags)
{
    if (instruction < fnb_instruction_count(writer)) {
        store(writer->instructions + instruction * FNB_INSTRUCTION_SIZE + 2, flags, 2);
    }
}

bool fnb_finish(FnbWriter *writer, uint8_t **bytes, size_t *length)
{
    *bytes = NULL;
    *length = 0;
    size_t instructions = FNB_HEADER_SIZE;
    size_t operands = aligned(instructions + writer->instruction_bytes);
    size_t constants = aligned(operands + writer->operand_bytes);
    size_t total = constants + writer->constant_bytes;
    if (total > UINT32_MAX) {
        writer->too_large = true;
    }
    if (writer->out_of_memory || writer->too_large) {
        return false;
    }
    uint8_t *file = calloc(total, 1);
    if (file == NULL) {
        writer->out_of_memory = true;
        return false;
    }
    memcpy(file, "FNB", 4);
    store(file + 4, FNB_VERSION_MAJOR, 2);
    store(file + 6, FNB_VERSION_MINOR, 2);
    store(file + 12, writer->highest_id, 4);
    store(file + 16, instructions, 4);
    store(file + 20, writer->instruction_bytes, 4);
    store(file + 24, operands, 4);
    store(file + 28, writer->operand_bytes, 4);
    store(file + 32, constants, 4);
    store(file + 36, writer->constant_bytes, 4);
    if (writer->instruction_bytes > 0) {
        memcpy(file + instructions, writer->instructions, writer->instruction_bytes);
    }
    if (writer->operand_bytes > 0) {
        memcpy(file + operands, writer->operands, writer->operand_bytes);
    }
    if (writer->constant_bytes > 0) {
        memcpy(file + constants, writer->constants, writer->constant_bytes);
    }
    *bytes = file;
    *length = total;
    return true;
}
