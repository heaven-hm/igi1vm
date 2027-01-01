/*
 * QVM image reader for the QSC decompiler.
 *
 * Decodes a LOOP image into its identifier and string tables and a linear
 * instruction list.  The layout is the one documented in docs/vm-spec.md and
 * read by the recovered Qvm_Load (0x004BD220): a 60-byte header, an offset
 * table plus text blob per name table, and the bytecode stream.  The opcode
 * numbers and operand widths are those of the recovered Qvm_Op* handlers.
 *
 * Only IGI-1 images (version 8.5) are accepted; the 8.7 layout re-orders the
 * opcode range.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "igi1vm_qsc.h"

static uint32_t read_u32(const uint8_t *bytes)
{
    return (uint32_t)bytes[0] | ((uint32_t)bytes[1] << 8) |
           ((uint32_t)bytes[2] << 16) | ((uint32_t)bytes[3] << 24);
}

static uint16_t read_u16(const uint8_t *bytes)
{
    return (uint16_t)((uint16_t)bytes[0] | ((uint16_t)bytes[1] << 8));
}

static void write_error(char *buffer, size_t size, const char *message)
{
    if (buffer != NULL && size > 0)
        snprintf(buffer, size, "%s", message);
}

static const char *const OPCODE_NAMES[] = {
    "BRK", "NOP", "PUSH", "PUSHB", "PUSHW", "PUSHF", "PUSHA", "PUSHS",
    "PUSHSI", "PUSHSIB", "PUSHSIW", "PUSHI", "PUSHII", "PUSHIIB", "PUSHIIW",
    "PUSH0", "PUSH1", "PUSHM", "POP", "RET", "BRA", "BF", "BT", "JSR",
    "CALL", "ADD", "SUB", "MUL", "DIV", "SHL", "SHR", "AND", "OR", "XOR",
    "LAND", "LOR", "EQ", "NE", "LT", "LE", "GT", "GE", "ASSIGN", "PLUS",
    "MINUS", "INV", "NOT", "BLK", "ILLEGAL"
};

const char *qvm_opcode_name(qvm_opcode opcode)
{
    if ((uint32_t)opcode < sizeof OPCODE_NAMES / sizeof OPCODE_NAMES[0])
        return OPCODE_NAMES[(uint32_t)opcode];
    return "ILLEGAL";
}

/* Bytes the instruction at `code` occupies, or 0 when it runs past the
 * stream or carries an opcode the recovered handlers do not define. */
static uint32_t instruction_size(const uint8_t *code, uint32_t pc,
                                 uint32_t code_size)
{
    uint8_t opcode = code[pc];
    uint32_t remaining = code_size - pc;
    switch (opcode) {
    case 0x02: case 0x05: case 0x06: case 0x08: case 0x0b: case 0x0c:
    case 0x14: case 0x15: case 0x16: case 0x2f:
        return remaining >= 5 ? 5u : 0u;
    case 0x03: case 0x09: case 0x0d:
        return remaining >= 2 ? 2u : 0u;
    case 0x04: case 0x0a: case 0x0e:
        return remaining >= 3 ? 3u : 0u;
    case 0x07: {
        const uint8_t *terminator =
            (const uint8_t *)memchr(code + pc + 1, '\0', remaining - 1);
        if (terminator == NULL)
            return 0;
        return (uint32_t)(terminator - (code + pc)) + 1u;
    }
    case 0x18: {
        if (remaining < 5)
            return 0;
        uint32_t count = read_u32(code + pc + 1);
        if (count > (remaining - 5) / 4)
            return 0;
        return 5u + 4u * count;
    }
    case 0x00: case 0x01: case 0x0f: case 0x10: case 0x11: case 0x12:
    case 0x13: case 0x17: case 0x19: case 0x1a: case 0x1b: case 0x1c:
    case 0x1d: case 0x1e: case 0x1f: case 0x20: case 0x21: case 0x22:
    case 0x23: case 0x24: case 0x25: case 0x26: case 0x27: case 0x28:
    case 0x29: case 0x2a: case 0x2b: case 0x2c: case 0x2d: case 0x2e:
    case 0x30:
        return 1u;
    default:
        return 0;
    }
}

static int decode_instruction(const uint8_t *code, uint32_t code_size,
                              uint32_t pc, qvm_instruction *out,
                              char *error, size_t error_size)
{
    uint8_t opcode = code[pc];
    if (opcode == 0x2f) {
        snprintf(error, error_size, "Unsupported opcode: BLK at %u", pc);
        return 0;
    }
    uint32_t size = instruction_size(code, pc, code_size);
    if (size == 0) {
        if (opcode > 0x30)
            snprintf(error, error_size, "Unsupported opcode 0x%02X at %u",
                     opcode, pc);
        else
            snprintf(error, error_size,
                     "Truncated or malformed %s instruction at %u",
                     qvm_opcode_name((qvm_opcode)opcode), pc);
        return 0;
    }
    memset(out, 0, sizeof *out);
    out->opcode = (qvm_opcode)opcode;
    out->address = pc;
    out->size = size;
    const uint8_t *operand = code + pc + 1;
    switch (opcode) {
    case 0x02: case 0x08: case 0x0b: case 0x0c:
    case 0x14: case 0x15: case 0x16: case 0x2f:
        out->operand = read_u32(operand);
        break;
    case 0x03: case 0x09: case 0x0d:
        out->operand = operand[0];
        break;
    case 0x04: case 0x0a: case 0x0e:
        out->operand = read_u16(operand);
        break;
    case 0x05: {
        uint32_t bits = read_u32(operand);
        memcpy(&out->float_operand, &bits, sizeof bits);
        out->operand = bits;
        break;
    }
    case 0x06:
        out->operand = read_u32(operand);
        break;
    case 0x18: {
        uint32_t count = read_u32(operand);
        out->call_target_count = count;
        if (count > 0) {
            out->call_targets = (uint32_t *)malloc(count * sizeof(uint32_t));
            if (out->call_targets == NULL) {
                write_error(error, error_size, "Out of memory reading CALL targets");
                return 0;
            }
            for (uint32_t index = 0; index < count; index++)
                out->call_targets[index] = read_u32(operand + 4 + index * 4);
        }
        break;
    }
    default:
        break;
    }
    return 1;
}

void qvm_image_free(qvm_image *image)
{
    if (image == NULL)
        return;
    for (uint32_t index = 0; index < image->identifier_count; index++)
        free(image->identifiers[index]);
    free(image->identifiers);
    for (uint32_t index = 0; index < image->string_count; index++)
        free(image->strings[index]);
    free(image->strings);
    for (uint32_t index = 0; index < image->instruction_count; index++)
        free(image->instructions[index].call_targets);
    free(image->instructions);
    memset(image, 0, sizeof *image);
}

/* Copy a NUL-terminated entry out of a table text blob. */
static char *copy_table_text(const uint8_t *bytes, size_t file_size,
                             uint32_t offset, char *error, size_t error_size)
{
    if (offset >= file_size) {
        write_error(error, error_size, "Name table entry lies past the image");
        return NULL;
    }
    const char *start = (const char *)bytes + offset;
    size_t limit = file_size - offset;
    size_t length = 0;
    while (length < limit && start[length] != '\0')
        length++;
    char *copy = (char *)malloc(length + 1);
    if (copy == NULL) {
        write_error(error, error_size, "Out of memory reading a name table");
        return NULL;
    }
    memcpy(copy, start, length);
    copy[length] = '\0';
    return copy;
}

typedef struct qvm_table {
    uint32_t offsets_at;
    uint32_t count;
    uint32_t text_at;
    uint32_t text_size;
} qvm_table;

static int read_table(const uint8_t *bytes, size_t file_size,
                      const qvm_table *table, char ***entries_out,
                      uint32_t *count_out, char *error, size_t error_size)
{
    if ((size_t)table->offsets_at + (size_t)table->count * 4 > file_size ||
        (size_t)table->text_at + table->text_size > file_size) {
        write_error(error, error_size, "Name table lies outside the image");
        return 0;
    }
    char **entries = NULL;
    if (table->count > 0) {
        entries = (char **)calloc(table->count, sizeof(char *));
        if (entries == NULL) {
            write_error(error, error_size, "Out of memory reading a name table");
            return 0;
        }
    }
    for (uint32_t index = 0; index < table->count; index++) {
        uint32_t relative = read_u32(bytes + table->offsets_at + index * 4);
        if (relative >= table->text_size) {
            write_error(error, error_size, "Name table entry is out of range");
            for (uint32_t previous = 0; previous < index; previous++)
                free(entries[previous]);
            free(entries);
            return 0;
        }
        entries[index] = copy_table_text(bytes, (size_t)table->text_at +
                                                   table->text_size,
                                         table->text_at + relative, error,
                                         error_size);
        if (entries[index] == NULL) {
            for (uint32_t previous = 0; previous < index; previous++)
                free(entries[previous]);
            free(entries);
            return 0;
        }
    }
    *entries_out = entries;
    *count_out = table->count;
    return 1;
}

int qvm_image_parse(const uint8_t *bytes, size_t size, qvm_image *image,
                    char *error, size_t error_size)
{
    if (image == NULL)
        return 0;
    memset(image, 0, sizeof *image);
    if (bytes == NULL || size < 0x34) {
        write_error(error, error_size,
                    "File too small to hold a QVM header");
        return 0;
    }
    if (memcmp(bytes, "LOOP", 4) != 0) {
        write_error(error, error_size,
                    "Invalid QVM signature (expected 'LOOP')");
        return 0;
    }
    uint32_t version_major = read_u32(bytes + 4);
    uint32_t version_minor = read_u32(bytes + 8);
    if (version_major != 8 || version_minor != 5) {
        if (error != NULL && error_size > 0)
            snprintf(error, error_size,
                     "Unsupported QVM version %u.%u (only 8.5 is readable)",
                     version_major, version_minor);
        return 0;
    }
    image->version_minor = version_minor;

    qvm_table identifiers = {
        read_u32(bytes + 0x0c), read_u32(bytes + 0x14) / 4u,
        read_u32(bytes + 0x10), read_u32(bytes + 0x18)
    };
    qvm_table strings = {
        read_u32(bytes + 0x1c), read_u32(bytes + 0x24) / 4u,
        read_u32(bytes + 0x20), read_u32(bytes + 0x28)
    };
    if (read_u32(bytes + 0x14) % 4 != 0 || read_u32(bytes + 0x24) % 4 != 0) {
        write_error(error, error_size, "Name table size is not a word multiple");
        return 0;
    }
    if (!read_table(bytes, size, &identifiers, &image->identifiers,
                    &image->identifier_count, error, error_size))
        goto failed;
    if (!read_table(bytes, size, &strings, &image->strings,
                    &image->string_count, error, error_size))
        goto failed;

    uint32_t code_at = read_u32(bytes + 0x2c);
    uint32_t code_size = read_u32(bytes + 0x30);
    if ((size_t)code_at + code_size > size) {
        write_error(error, error_size, "Bytecode region lies outside the image");
        goto failed;
    }
    image->code_size = code_size;
    const uint8_t *code = bytes + code_at;

    uint32_t capacity = 64;
    image->instructions =
        (qvm_instruction *)calloc(capacity, sizeof(qvm_instruction));
    if (image->instructions == NULL) {
        write_error(error, error_size, "Out of memory decoding the bytecode");
        goto failed;
    }
    for (uint32_t pc = 0; pc < code_size;) {
        if (image->instruction_count == capacity) {
            capacity *= 2;
            qvm_instruction *grown = (qvm_instruction *)realloc(
                image->instructions, capacity * sizeof(qvm_instruction));
            if (grown == NULL) {
                write_error(error, error_size,
                            "Out of memory decoding the bytecode");
                goto failed;
            }
            image->instructions = grown;
            memset(grown + image->instruction_count, 0,
                   (capacity - image->instruction_count) * sizeof *grown);
        }
        qvm_instruction *instruction =
            &image->instructions[image->instruction_count];
        if (!decode_instruction(code, code_size, pc, instruction, error,
                                error_size))
            goto failed;
        image->instruction_count++;
        pc += instruction->size;
    }
    return 1;

failed:
    qvm_image_free(image);
    return 0;
}

int qvm_find_instruction(const qvm_image *image, uint32_t address,
                         uint32_t *index)
{
    uint32_t low = 0;
    uint32_t high = image->instruction_count;
    while (low < high) {
        uint32_t middle = low + (high - low) / 2;
        if (image->instructions[middle].address == address) {
            if (index != NULL)
                *index = middle;
            return 1;
        }
        if (image->instructions[middle].address < address)
            low = middle + 1;
        else
            high = middle;
    }
    return 0;
}
