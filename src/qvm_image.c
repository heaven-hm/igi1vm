/*
 * QVM image parser for the QSC decompiler.
 *
 * Reads the LOOP header, identifier and string tables and the bytecode
 * stream, rejecting truncated, overlapping or out-of-range images before
 * the decompiler walks them.  The format and every bound check follow the
 * QVM 8.5/8.7 reader used by the web QSC/QVM editor.
 * Ported from heaven-hm/project-igi-qvm-editor-web (Heaven-HM; MIT at the
 * time of porting) by the same copyright holder.
 */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "igi1vm_qsc.h"

typedef struct qvm_section {
    uint32_t offset;
    uint32_t size;
} qvm_section;

static uint32_t read_u32le(const uint8_t *bytes)
{
    return (uint32_t)bytes[0] | ((uint32_t)bytes[1] << 8) |
           ((uint32_t)bytes[2] << 16) | ((uint32_t)bytes[3] << 24);
}

static uint16_t read_u16le(const uint8_t *bytes)
{
    return (uint16_t)((uint16_t)bytes[0] | ((uint16_t)bytes[1] << 8));
}

static char *duplicate_string(const char *text)
{
    size_t length = strlen(text);
    char *copy = (char *)malloc(length + 1);
    if (copy != NULL)
        memcpy(copy, text, length + 1);
    return copy;
}

const char *qvm_opcode_name(qvm_opcode opcode)
{
    static const char *const names[] = {
        "BRK", "NOP", "PUSH", "PUSHB", "PUSHW", "PUSHF", "PUSHA", "PUSHS",
        "PUSHSI", "PUSHSIB", "PUSHSIW", "PUSHI", "PUSHII", "PUSHIIB",
        "PUSHIIW", "PUSH0", "PUSH1", "PUSHM", "POP", "RET", "BRA", "BF",
        "BT", "JSR", "CALL", "ADD", "SUB", "MUL", "DIV", "SHL", "SHR",
        "AND", "OR", "XOR", "LAND", "LOR", "EQ", "NE", "LT", "LE", "GT",
        "GE", "ASSIGN", "PLUS", "MINUS", "INV", "NOT", "BLK", "ILLEGAL"
    };
    if ((int)opcode < 0 || (int)opcode >= (int)QVM_OP_COUNT)
        return "UNKNOWN";
    return names[opcode];
}

uint8_t qvm_opcode_encode(qvm_opcode opcode, uint32_t minor)
{
    uint8_t value = (uint8_t)opcode;
    if (minor == 7) {
        if (value >= 2 && value <= 18)
            return (uint8_t)(value + 6);
        if (value >= 19 && value <= 24)
            return (uint8_t)(value - 17);
    }
    return value;
}

qvm_opcode qvm_opcode_decode(uint8_t byte, uint32_t minor)
{
    if (minor == 7) {
        if (byte >= 2 && byte <= 7)
            byte = (uint8_t)(byte + 17);
        else if (byte >= 8 && byte <= 24)
            byte = (uint8_t)(byte - 6);
    }
    return (qvm_opcode)byte;
}

int qvm_find_instruction(const qvm_image *image, uint32_t address,
                         uint32_t *index)
{
    uint32_t low = 0;
    uint32_t high = image->instruction_count;
    while (low < high) {
        uint32_t middle = low + (high - low) / 2;
        uint32_t candidate = image->instructions[middle].address;
        if (candidate == address) {
            if (index != NULL)
                *index = middle;
            return 1;
        }
        if (candidate < address)
            low = middle + 1;
        else
            high = middle;
    }
    return 0;
}

static int operand_size(qvm_opcode opcode)
{
    switch (opcode) {
    case QVM_OP_PUSH:
    case QVM_OP_PUSHF:
    case QVM_OP_PUSHA:
    case QVM_OP_PUSHS:
    case QVM_OP_PUSHSI:
    case QVM_OP_PUSHI:
    case QVM_OP_PUSHII:
    case QVM_OP_BRA:
    case QVM_OP_BF:
    case QVM_OP_BT:
    case QVM_OP_JSR:
        return 4;
    case QVM_OP_PUSHW:
    case QVM_OP_PUSHSIW:
    case QVM_OP_PUSHIIW:
        return 2;
    case QVM_OP_PUSHB:
    case QVM_OP_PUSHSIB:
    case QVM_OP_PUSHIIB:
        return 1;
    case QVM_OP_CALL:
        return -1;
    default:
        return 0;
    }
}

/* Every offset table entry must point at the first byte of a NUL-terminated
 * string inside the pool, and the expanded table must fit in the input cap.
 * This rejects offset aliases that would expand past the pool. */
static int validate_table(const uint8_t *bytes, uint32_t table,
                          uint32_t table_size, uint32_t pool,
                          uint32_t pool_size)
{
    if (table_size % 4 != 0 || table_size / 4 > 65536)
        return 0;
    uint32_t starts = 0;
    for (uint32_t position = 0; position < pool_size; position++) {
        if (position == 0 || bytes[pool + position - 1] == 0) {
            starts++;
            if (starts > 65536)
                return 0;
        }
    }
    if (pool_size > 0 && bytes[pool + pool_size - 1] != 0)
        return 0;
    size_t expanded = 0;
    for (uint32_t position = 0; position < table_size; position += 4) {
        uint32_t offset = read_u32le(bytes + table + position);
        if (offset >= pool_size)
            return 0;
        if (offset != 0 && bytes[pool + offset - 1] != 0)
            return 0;
        size_t length = strlen((const char *)bytes + pool + offset) + 1;
        if (length > QVM_MAX_IMAGE_BYTES - expanded)
            return 0;
        expanded += length;
    }
    return 1;
}

static int read_table(const uint8_t *bytes, uint32_t table, uint32_t table_size,
                      uint32_t pool, char ***entries_out, uint32_t *count_out)
{
    uint32_t count = table_size / 4;
    char **entries = NULL;
    if (count > 0) {
        entries = (char **)calloc(count, sizeof(char *));
        if (entries == NULL)
            return 0;
        for (uint32_t index = 0; index < count; index++) {
            uint32_t offset = read_u32le(bytes + table + index * 4);
            entries[index] = duplicate_string((const char *)bytes + pool + offset);
            if (entries[index] == NULL) {
                for (uint32_t previous = 0; previous < index; previous++)
                    free(entries[previous]);
                free(entries);
                return 0;
            }
        }
    }
    *entries_out = entries;
    *count_out = count;
    return 1;
}

int qvm_image_parse(const uint8_t *bytes, size_t size, qvm_image *image,
                    char *error, size_t error_size)
{
    memset(image, 0, sizeof *image);
    if (bytes == NULL || size < 60) {
        snprintf(error, error_size,
                 "File too small to contain QVM header (need 60 bytes)");
        return 0;
    }
    if (size > QVM_MAX_IMAGE_BYTES) {
        snprintf(error, error_size, "QVM file exceeds the 8 MiB limit");
        return 0;
    }
    if (memcmp(bytes, "LOOP", 4) != 0) {
        snprintf(error, error_size, "Invalid QVM signature (expected 'LOOP')");
        return 0;
    }
    uint32_t version_major = read_u32le(bytes + 0x04);
    uint32_t version_minor = read_u32le(bytes + 0x08);
    if (version_major != 8 || (version_minor != 5 && version_minor != 7)) {
        snprintf(error, error_size,
                 "Unsupported QVM version (expected 8.5 or 8.7, got %u.%u)",
                 version_major, version_minor);
        return 0;
    }
    uint32_t header_size = version_minor == 7 ? 64 : 60;
    if (size < header_size) {
        snprintf(error, error_size, "File too small for QVM 8.7 header");
        return 0;
    }

    uint32_t of_itable = read_u32le(bytes + 0x0c);
    uint32_t of_ivalue = read_u32le(bytes + 0x10);
    uint32_t sz_itable = read_u32le(bytes + 0x14);
    uint32_t sz_ivalue = read_u32le(bytes + 0x18);
    uint32_t of_stable = read_u32le(bytes + 0x1c);
    uint32_t of_svalue = read_u32le(bytes + 0x20);
    uint32_t sz_stable = read_u32le(bytes + 0x24);
    uint32_t sz_svalue = read_u32le(bytes + 0x28);
    uint32_t of_ctable = read_u32le(bytes + 0x2c);
    uint32_t sz_ctable = read_u32le(bytes + 0x30);
    uint32_t stack_size = read_u32le(bytes + 0x34);
    uint32_t type_stack_size = read_u32le(bytes + 0x38);
    uint32_t of_tvalue = version_minor == 7 ? read_u32le(bytes + 60) : 0;

    const qvm_section sections[] = {
        { of_itable, sz_itable },
        { of_ivalue, sz_ivalue },
        { of_stable, sz_stable },
        { of_svalue, sz_svalue },
        { of_ctable, sz_ctable }
    };
    for (size_t index = 0; index < sizeof sections / sizeof sections[0]; index++) {
        if (sections[index].offset > size ||
            sections[index].size > size - sections[index].offset ||
            (sections[index].size && sections[index].offset < header_size)) {
            snprintf(error, error_size, "Invalid section offset or bounds");
            return 0;
        }
    }
    if (of_tvalue &&
        ((uint64_t)of_tvalue < (uint64_t)of_ctable + sz_ctable ||
         of_tvalue > size)) {
        snprintf(error, error_size, "Invalid trailing metadata offset");
        return 0;
    }
    for (size_t first = 0; first < 5; first++) {
        for (size_t second = first + 1; second < 5; second++) {
            const qvm_section *a = &sections[first];
            const qvm_section *b = &sections[second];
            if (a->size && b->size &&
                a->offset < (uint64_t)b->offset + b->size &&
                b->offset < (uint64_t)a->offset + a->size) {
                snprintf(error, error_size, "Overlapping QVM sections");
                return 0;
            }
        }
    }
    if (!validate_table(bytes, of_itable, sz_itable, of_ivalue, sz_ivalue) ||
        !validate_table(bytes, of_stable, sz_stable, of_svalue, sz_svalue)) {
        snprintf(error, error_size,
                 "Invalid identifier/string table bounds or unterminated pool");
        return 0;
    }

    if (sz_ivalue > 0 &&
        !read_table(bytes, of_itable, sz_itable, of_ivalue,
                    &image->identifiers, &image->identifier_count)) {
        snprintf(error, error_size, "Out of memory reading identifier table");
        return 0;
    }
    if (sz_svalue > 0 &&
        !read_table(bytes, of_stable, sz_stable, of_svalue,
                    &image->strings, &image->string_count)) {
        snprintf(error, error_size, "Out of memory reading string table");
        qvm_image_free(image);
        return 0;
    }

    const uint8_t *code = bytes + of_ctable;
    uint32_t code_size = sz_ctable;
    uint32_t position = 0;
    uint32_t capacity = 0;

    while (position < code_size) {
        if (image->instruction_count >= 500000) {
            snprintf(error, error_size,
                     "Instruction count exceeds safety limit (500000)");
            qvm_image_free(image);
            return 0;
        }
        qvm_instruction instruction;
        memset(&instruction, 0, sizeof instruction);
        instruction.address = position;

        uint8_t opcode_byte = code[position];
        if (opcode_byte > (uint8_t)QVM_OP_ILLEGAL) {
            snprintf(error, error_size, "Unknown opcode 0x%X at offset %u",
                     opcode_byte, position);
            qvm_image_free(image);
            return 0;
        }
        instruction.opcode = qvm_opcode_decode(opcode_byte, version_minor);
        position += 1;

        int size_of_operand = operand_size(instruction.opcode);
        if (size_of_operand == -1) {
            if (code_size - position < 4) {
                snprintf(error, error_size,
                         "Unexpected end of code in CALL operand count");
                qvm_image_free(image);
                return 0;
            }
            uint32_t count = read_u32le(code + position);
            instruction.operand = count;
            position += 4;
            if (count > (code_size - position) / 4 || count > 65536) {
                snprintf(error, error_size,
                         "Unexpected end of code in CALL arguments");
                qvm_image_free(image);
                return 0;
            }
            if (count > 0) {
                instruction.call_targets = (int32_t *)malloc(count * sizeof(int32_t));
                if (instruction.call_targets == NULL) {
                    snprintf(error, error_size, "Out of memory reading CALL operands");
                    qvm_image_free(image);
                    return 0;
                }
                for (uint32_t index = 0; index < count; index++) {
                    uint32_t raw = read_u32le(code + position);
                    instruction.call_targets[index] = (int32_t)raw;
                    position += 4;
                }
                instruction.call_target_count = count;
            }
            instruction.size = 1 + 4 + count * 4;
        } else if (size_of_operand > 0) {
            if ((uint32_t)size_of_operand > code_size - position) {
                snprintf(error, error_size,
                         "Unexpected end of code reading operand at offset %u",
                         instruction.address);
                qvm_image_free(image);
                return 0;
            }
            if (size_of_operand == 4) {
                uint32_t value = read_u32le(code + position);
                instruction.operand = value;
                if (instruction.opcode == QVM_OP_PUSHF)
                    memcpy(&instruction.float_operand, &value, sizeof(float));
            } else if (size_of_operand == 2) {
                instruction.operand = read_u16le(code + position);
            } else {
                instruction.operand = code[position];
            }
            position += (uint32_t)size_of_operand;
            instruction.size = 1 + (uint32_t)size_of_operand;
        } else {
            instruction.size = 1;
        }

        if (image->instruction_count == capacity) {
            uint32_t next_capacity = capacity ? capacity * 2 : 64;
            qvm_instruction *grown = (qvm_instruction *)realloc(
                image->instructions, next_capacity * sizeof(qvm_instruction));
            if (grown == NULL) {
                free(instruction.call_targets);
                snprintf(error, error_size, "Out of memory reading instructions");
                qvm_image_free(image);
                return 0;
            }
            image->instructions = grown;
            capacity = next_capacity;
        }
        image->instructions[image->instruction_count++] = instruction;
    }

    image->version_major = version_major;
    image->version_minor = version_minor;
    image->code_size = code_size;
    image->stack_size = stack_size;
    image->type_stack_size = type_stack_size;

    for (uint32_t index = 0; index < image->instruction_count; index++) {
        const qvm_instruction *instruction = &image->instructions[index];
        int invalid = 0;
        switch (instruction->opcode) {
        case QVM_OP_PUSHSI:
        case QVM_OP_PUSHSIB:
        case QVM_OP_PUSHSIW:
            invalid = instruction->operand >= image->string_count;
            break;
        case QVM_OP_PUSHII:
        case QVM_OP_PUSHIIB:
        case QVM_OP_PUSHIIW:
            invalid = instruction->operand >= image->identifier_count;
            break;
        case QVM_OP_PUSHF:
            invalid = !isfinite(instruction->float_operand);
            break;
        case QVM_OP_BRA:
        case QVM_OP_BF:
        case QVM_OP_BT: {
            int64_t target = (int64_t)instruction->address +
                             instruction->size + (int32_t)instruction->operand;
            invalid = target < 0 ||
                      (target != image->code_size &&
                       !qvm_find_instruction(image, (uint32_t)target, NULL));
            break;
        }
        case QVM_OP_CALL:
            for (uint32_t target_index = 0;
                 target_index < instruction->call_target_count; target_index++) {
                int32_t target = instruction->call_targets[target_index];
                if (target < 0 ||
                    !qvm_find_instruction(image, (uint32_t)target, NULL))
                    invalid = 1;
            }
            break;
        case QVM_OP_ILLEGAL:
            invalid = 1;
            break;
        default:
            break;
        }
        if (invalid) {
            snprintf(error, error_size,
                     "Invalid instruction operand at code offset %u",
                     instruction->address);
            qvm_image_free(image);
            return 0;
        }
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
