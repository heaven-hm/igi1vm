/*
 * QVM image decoding: header fields, instruction lengths and table printing
 * for igi1vm_inspect and igi1vm_read_image_info.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "igi1vm.h"
#include "igi1vm_internal.h"

/* ---- inspect ------------------------------------------------------------ */

uint32_t read_u32(const uint8_t *bytes, size_t offset)
{
    return (uint32_t)bytes[offset] | ((uint32_t)bytes[offset + 1] << 8) |
           ((uint32_t)bytes[offset + 2] << 16) |
           ((uint32_t)bytes[offset + 3] << 24);
}

static void print_table(FILE *stream, const uint8_t *bytes, size_t length,
                        const char *label, uint32_t offsets_at, uint32_t size_at,
                        uint32_t text_at, uint32_t text_size_at)
{
    if ((size_t)offsets_at + 4 > length || (size_t)size_at + 4 > length)
        return;
    uint32_t offsets = read_u32(bytes, offsets_at);
    uint32_t size = read_u32(bytes, size_at);
    uint32_t text = read_u32(bytes, text_at);
    uint32_t text_size = read_u32(bytes, text_size_at);
    uint32_t count = size / 4;
    fprintf(stream, "  %s table: offsets=%u (%u bytes, %u entries), text=%u (%u bytes)\n",
            label, offsets, size, count, text, text_size);
    if ((size_t)offsets + size <= length && (size_t)text + text_size <= length) {
        for (uint32_t index = 0; index < count; index++) {
            uint32_t string_offset = read_u32(bytes, offsets + index * 4);
            if (string_offset >= text_size)
                continue;
            const uint8_t *start = bytes + text + string_offset;
            size_t max_length = text_size - string_offset;
            size_t printable = 0;
            while (printable < max_length && start[printable] != '\0')
                printable++;
            fprintf(stream, "    [%2u] %.*s\n", index, (int)printable, start);
        }
    }
}

uint32_t instruction_length(const uint8_t *code, uint32_t pc,
                            uint32_t code_size)
{
    if (pc >= code_size)
        return 0;
    uint8_t opcode = code[pc];
    switch (opcode) {
    case 0x02: case 0x05: case 0x06: case 0x08: case 0x0b: case 0x0c:
    case 0x14: case 0x15: case 0x16: case 0x2f:
        return pc + 5 <= code_size ? 5 : 0;
    case 0x03: case 0x09: case 0x0d:
        return pc + 2 <= code_size ? 2 : 0;
    case 0x04: case 0x0a: case 0x0e:
        return pc + 3 <= code_size ? 3 : 0;
    case 0x07: {
        uint32_t cursor = pc + 1;
        while (cursor < code_size && code[cursor] != '\0')
            cursor++;
        return cursor < code_size ? cursor - pc + 1 : 0;
    }
    case 0x18: {
        if (pc + 5 > code_size)
            return 0;
        uint32_t count = read_u32(code, (size_t)pc + 1);
        if (count > (code_size - pc - 5) / 4)
            return 0;
        return 5 + 4 * count;
    }
    default:
        return 1;
    }
}

static uint32_t decoded_instruction_count(const uint8_t *bytes, size_t length,
                                          uint32_t code_offset, uint32_t code_size)
{
    if ((size_t)code_offset + code_size > length)
        return 0;
    const uint8_t *code = bytes + code_offset;
    uint32_t count = 0;
    uint32_t pc = 0;
    while (pc < code_size) {
        uint32_t step = instruction_length(code, pc, code_size);
        if (step == 0 || pc + step > code_size)
            break;
        count++;
        pc += step;
    }
    return count;
}

igi1vm_status igi1vm_read_image_info(const char *input_qvm_path,
                                       igi1vm_image_info *info,
                                       char *error_message,
                                       size_t error_message_size)
{
    if (input_qvm_path == NULL || info == NULL) {
        set_error(error_message, error_message_size, "no image or info buffer given");
        return IGI1VM_ERROR_ARGUMENT;
    }
    memset(info, 0, sizeof *info);
    size_t length = 0;
    uint8_t *bytes = (uint8_t *)read_entire_file(input_qvm_path, &length,
                                                 error_message, error_message_size);
    if (bytes == NULL)
        return IGI1VM_ERROR_IO;
    if (length < 60 || memcmp(bytes, "LOOP", 4) != 0) {
        free(bytes);
        set_error(error_message, error_message_size,
                  "'%s' is not a QVM image (expected LOOP header)",
                  input_qvm_path);
        return IGI1VM_ERROR_ARGUMENT;
    }
    info->file_size = (uint32_t)length;
    info->version_major = read_u32(bytes, 4);
    info->version_minor = read_u32(bytes, 8);
    info->identifier_count = read_u32(bytes, 0x14) / 4;
    info->string_count = read_u32(bytes, 0x24) / 4;
    info->code_offset = read_u32(bytes, 0x2c);
    info->code_size = read_u32(bytes, 0x30);
    info->instruction_count =
        decoded_instruction_count(bytes, length, info->code_offset, info->code_size);
    free(bytes);
    return IGI1VM_OK;
}

igi1vm_status igi1vm_inspect(const char *input_qvm_path,
                               char *error_message, size_t error_message_size)
{
    if (input_qvm_path == NULL) {
        set_error(error_message, error_message_size, "no input file given");
        return IGI1VM_ERROR_ARGUMENT;
    }
    size_t length = 0;
    uint8_t *bytes = (uint8_t *)read_entire_file(input_qvm_path, &length,
                                                 error_message, error_message_size);
    if (bytes == NULL)
        return IGI1VM_ERROR_IO;
    if (length < 60 || memcmp(bytes, "LOOP", 4) != 0) {
        free(bytes);
        set_error(error_message, error_message_size,
                  "'%s' is not a QVM image (expected LOOP header)",
                  input_qvm_path);
        return IGI1VM_ERROR_ARGUMENT;
    }
    uint32_t major = read_u32(bytes, 4);
    uint32_t minor = read_u32(bytes, 8);
    uint32_t sz_itable = read_u32(bytes, 0x14);
    uint32_t sz_ivalue = read_u32(bytes, 0x18);
    uint32_t sz_stable = read_u32(bytes, 0x24);
    uint32_t sz_svalue = read_u32(bytes, 0x28);
    uint32_t of_ctable = read_u32(bytes, 0x2c);
    uint32_t sz_ctable = read_u32(bytes, 0x30);

    printf("QVM image: %s\n", input_qvm_path);
    printf("  file size: %zu bytes\n", length);
    printf("  header: %.*s version %u.%u\n", 4, (const char *)bytes, major, minor);
    printf("  code: offset=%u size=%u\n", of_ctable, sz_ctable);
    printf("  identifier data: offsets=%u bytes, text=%u bytes\n",
           sz_itable, sz_ivalue);
    printf("  string data: offsets=%u bytes, text=%u bytes\n",
           sz_stable, sz_svalue);
    print_table(stdout, bytes, length, "identifier", 0x0c, 0x14, 0x10, 0x18);
    print_table(stdout, bytes, length, "string", 0x18, 0x24, 0x20, 0x28);

    if ((size_t)of_ctable + sz_ctable <= length) {
        uint32_t instruction_count = 0;
        const uint8_t *code = bytes + of_ctable;
        uint32_t pc = 0;
        while (pc < sz_ctable) {
            uint32_t step = instruction_length(code, pc, sz_ctable);
            if (step == 0 || pc + step > sz_ctable)
                break;
            instruction_count++;
            pc += step;
        }
        printf("  instructions: %u (decoded %u of %u bytes)\n",
               instruction_count, pc, sz_ctable);
    }
    free(bytes);
    return IGI1VM_OK;
}

/* ---- image layout validation -------------------------------------------- */

static int section_within_image(const uint8_t *bytes, size_t length,
                                uint32_t offset_field, uint32_t size_field,
                                const char *label, char *error,
                                size_t error_size)
{
    uint32_t offset = read_u32(bytes, offset_field);
    uint32_t size = read_u32(bytes, size_field);
    if (size == 0)
        return 1;
    if ((uint64_t)offset + size > (uint64_t)length) {
        set_error(error, error_size,
                  "%s section outside the image (%u+%u of %zu bytes)",
                  label, offset, size, length);
        return 0;
    }
    return 1;
}

int igi1vm_check_image_layout(const uint8_t *bytes, size_t length,
                              char *error, size_t error_size)
{
    if (length < 60 || memcmp(bytes, "LOOP", 4) != 0) {
        set_error(error, error_size, "not a QVM image (expected LOOP header)");
        return 0;
    }
    uint32_t version_major = read_u32(bytes, 0x04);
    uint32_t version_minor = read_u32(bytes, 0x08);
    if (version_major != 8 || (version_minor != 5 && version_minor != 7)) {
        set_error(error, error_size, "unsupported QVM version %u.%u (expected 8.5 or 8.7)",
                  version_major, version_minor);
        return 0;
    }
    if (version_minor == 7 && length < 64) {
        set_error(error, error_size, "truncated 8.7 QVM header (need 64 bytes)");
        return 0;
    }
    if (!section_within_image(bytes, length, 0x0C, 0x14, "identifier offset", error, error_size))
        return 0;
    if (!section_within_image(bytes, length, 0x10, 0x18, "identifier text", error, error_size))
        return 0;
    if (!section_within_image(bytes, length, 0x1C, 0x24, "string offset", error, error_size))
        return 0;
    if (!section_within_image(bytes, length, 0x20, 0x28, "string text", error, error_size))
        return 0;
    if (!section_within_image(bytes, length, 0x2C, 0x30, "code", error, error_size))
        return 0;
    if (read_u32(bytes, 0x30) == 0) {
        set_error(error, error_size, "empty code section");
        return 0;
    }
    return 1;
}
