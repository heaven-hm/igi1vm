/*
 * QVM disassembly: walk an image with the recovered QvmDis handlers and write
 * the assembler text form.
 */
#include <setjmp.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "igi.h"
#include "igi1vm.h"
#include "igi1vm_internal.h"

/* ---- decompile ---------------------------------------------------------- */

typedef struct decompile_request {
    const char *input_qvm_path;
    const char *output_text_path;
    int include_offsets;
    char *error_message;
    size_t error_message_size;
    igi1vm_status status;
} decompile_request;

/* The recovered QvmDis handlers write their operand through File_Write.  A
 * disassembly line is "<pc>  <mnemonic>[ <operand>]\r\n"; only the operand
 * handlers append the newline, so plain opcodes are not padded. */
static int opcode_has_operand(int opcode)
{
    switch (opcode) {
    case 2: case 3: case 4: case 5:
    case 8: case 9: case 10: case 11: case 12: case 13: case 14:
    case 0x14: case 0x15: case 0x16: case 0x18:
        return 1;
    default:
        return 0;
    }
}

static int decompile_on_guest_stack(void *argument)
{
    decompile_request *request = (decompile_request *)argument;
    prepare_command();

    char output_path[1024];
    if (request->output_text_path != NULL)
        snprintf(output_path, sizeof output_path, "%s", request->output_text_path);
    else
        replace_extension(request->input_qvm_path, ".qas", output_path,
                          sizeof output_path);

    char input_game_path[1024];
    char output_game_path[1024];
    game_path(request->input_qvm_path, input_game_path, sizeof input_game_path);
    game_path(output_path, output_game_path, sizeof output_game_path);

    const char *input_guest = (const char *)guest_text(input_game_path);
    const char *output_guest = (const char *)guest_text(output_game_path);
    const char *write_mode = (const char *)guest_text("wb");

    {
        size_t probe_length = 0;
        void *probe_bytes = read_entire_file(request->input_qvm_path, &probe_length,
                                             request->error_message,
                                             request->error_message_size);
        if (probe_bytes == NULL) {
            request->status = IGI1VM_ERROR_IO;
            return 0;
        }
        char layout_error[512] = "";
        if (!igi1vm_check_image_layout((const uint8_t *)probe_bytes, probe_length,
                                       layout_error, sizeof layout_error)) {
            free(probe_bytes);
            set_error(request->error_message, request->error_message_size,
                      "'%s': %s", request->input_qvm_path, layout_error);
            request->status = IGI1VM_ERROR_DECOMPILE;
            return 0;
        }
        free(probe_bytes);
    }

    if (setjmp(igi1vm_fatal_jump) != 0) {
        set_error(request->error_message, request->error_message_size, "%s",
                  igi1vm_last_recovered_error());
        request->status = IGI1VM_ERROR_DECOMPILE;
        igi1vm_fatal_jump_armed = 0;
        return 0;
    }

    Qvm *image = Qvm_Load(input_guest, 0, 0);
    if (image == NULL) {
        igi1vm_fatal_jump_armed = 0;
        set_error(request->error_message, request->error_message_size,
                  "'%s' is not a loadable QVM image", request->input_qvm_path);
        request->status = IGI1VM_ERROR_DECOMPILE;
        return 0;
    }

    QvmDis_RegisterOps();

    /* Qvm structs keep 32-bit guest pointers; work on the guest words
       directly and copy the leading code/table words into an image record
       laid out the way the qasm disassembler reads it. */
    uint32_t qvm_address = (uint32_t)(uintptr_t)image;
    uint32_t code_address = *(uint32_t *)(g_mem + qvm_address);
    int32_t code_size = *(int32_t *)(g_mem + qvm_address + 4u);
    uint32_t image_address = guest_alloc(0x60u, 4);
    memcpy(g_mem + image_address, g_mem + qvm_address, 0x60u);

    int32_t *output_file = File_Open_004B1510((char *)output_guest,
                                              (uint32_t)(uintptr_t)write_mode);
    if (output_file == NULL) {
        igi1vm_fatal_jump_armed = 0;
        set_error(request->error_message, request->error_message_size,
                  "cannot open '%s' for writing", output_path);
        request->status = IGI1VM_ERROR_IO;
        return 0;
    }

    uint32_t disassembler[3] = { (uint32_t)(uintptr_t)output_file, 0u, 0u };
    char *name_buffer = (char *)(g_mem + guest_alloc(64u, 4));
    int32_t errors = 0;
    while ((int32_t)disassembler[2] < code_size) {
        uint32_t pc = disassembler[2];
        int opcode = g_mem[code_address + pc];
        if (opcode > 0x30) {
            set_error(request->error_message, request->error_message_size,
                      "invalid opcode 0x%02X at 0x%08X", opcode, pc);
            errors = 1;
            break;
        }
        if (request->include_offsets) {
            char prefix[32];
            int prefix_length = snprintf(prefix, sizeof prefix, "%08X  ", pc);
            File_Write(output_file, prefix, prefix_length);
        }
        Qvm_OpName(name_buffer, image, (unsigned)opcode);
        size_t name_length = strlen(name_buffer);
        if (opcode_has_operand(opcode)) {
            char padded[64];
            int padded_length = snprintf(padded, sizeof padded, "%-11s", name_buffer);
            if (padded_length < 0)
                padded_length = 0;
            File_Write(output_file, padded, padded_length);
        } else {
            File_Write(output_file, name_buffer, (int)name_length);
        }
        uint32_t previous_pc = disassembler[2];
        Qvm_CallHandler(opcode, 3, disassembler, (void *)(uintptr_t)image_address);
        if (disassembler[2] == previous_pc) {
            set_error(request->error_message, request->error_message_size,
                      "no handler advanced the program counter at 0x%08X", pc);
            errors = 1;
            break;
        }
    }
    File_Close(output_file);
    igi1vm_close_host_files();
    igi1vm_fatal_jump_armed = 0;
    if (errors != 0) {
        request->status = IGI1VM_ERROR_DECOMPILE;
        return 0;
    }
    request->status = IGI1VM_OK;
    return 0;
}

igi1vm_status igi1vm_decompile(const char *input_qvm_path,
                               const char *output_text_path,
                               int include_offsets,
                               char *error_message, size_t error_message_size)
{
    if (input_qvm_path == NULL) {
        set_error(error_message, error_message_size, "no input file given");
        return IGI1VM_ERROR_ARGUMENT;
    }
    if (igi1vm_init() != IGI1VM_OK)
        return IGI1VM_ERROR_INTERNAL;
    decompile_request request = {
        input_qvm_path, output_text_path, include_offsets, error_message,
        error_message_size, IGI1VM_ERROR_INTERNAL,
    };
    run_on_guest_stack(decompile_on_guest_stack, &request);
    return request.status;
}
