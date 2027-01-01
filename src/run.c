/*
 * QVM execution: preflight the image, load it with Qvm_Load, run it with
 * Qvm_Run and capture the final VM state.
 */
#include <setjmp.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "igi.h"
#include "igi1vm.h"
#include "igi1vm_internal.h"



/* ---- run preflight ------------------------------------------------------ */

static int validate_image_for_run(const char *path, char *error,
                                  size_t error_size, int32_t *out_error_code,
                                  int32_t *out_code_size)
{
    size_t length = 0;
    uint8_t *bytes = (uint8_t *)read_entire_file(path, &length, error, error_size);
    if (bytes == NULL)
        return 0;
    if (length < 60 || memcmp(bytes, "LOOP", 4) != 0) {
        free(bytes);
        set_error(error, error_size, "'%s' is not a QVM image (expected LOOP header)",
                  path);
        return 0;
    }
    uint32_t code_offset = read_u32(bytes, 0x2c);
    uint32_t code_size = read_u32(bytes, 0x30);
    if ((size_t)code_offset + code_size > length || code_size == 0) {
        free(bytes);
        set_error(error, error_size,
                  "'%s' has a code section outside the image (%u+%u of %zu bytes)",
                  path, code_offset, code_size, length);
        return 0;
    }
    const uint8_t *code = bytes + code_offset;
    uint32_t pc = 0;
    int has_control_flow = 0;
    while (pc < code_size) {
        uint8_t opcode = code[pc];
        if (opcode > 0x30) {
            free(bytes);
            set_error(error, error_size,
                      "'%s' has invalid opcode 0x%02X at code offset 0x%08X",
                      path, opcode, pc);
            return 0;
        }
        uint32_t step = instruction_length(code, pc, code_size);
        if (step == 0 || pc + step > code_size) {
            free(bytes);
            set_error(error, error_size,
                      "'%s' has a truncated instruction at code offset 0x%08X",
                      path, pc);
            return 0;
        }
        if (opcode == 0x14 || opcode == 0x15 || opcode == 0x16 ||
            opcode == 0x18 || opcode == 0x2f)
            has_control_flow = 1;
        pc += step;
    }
    if (!has_control_flow) {
        pc = 0;
        int depth = 0;
        while (pc < code_size) {
            uint8_t opcode = code[pc];
            uint32_t step = instruction_length(code, pc, code_size);
            switch (opcode) {
            case 0x02: case 0x03: case 0x04: case 0x05: case 0x06:
            case 0x07: case 0x08: case 0x09: case 0x0a: case 0x0b:
            case 0x0c: case 0x0d: case 0x0e: case 0x0f: case 0x10:
            case 0x11:
                depth++;
                break;
            case 0x12:
                if (depth < 1) {
                    free(bytes);
                    *out_error_code = 1;
                    set_error(error, error_size,
                              "'%s' stack underflow at code offset 0x%08X",
                              path, pc);
                    return 0;
                }
                depth--;
                break;
            case 0x19: case 0x1a: case 0x1b: case 0x1c: case 0x1d:
            case 0x1e: case 0x1f: case 0x20: case 0x21: case 0x22:
            case 0x23: case 0x24: case 0x25: case 0x26: case 0x27:
            case 0x28: case 0x29:
                if (depth < 2) {
                    free(bytes);
                    *out_error_code = 1;
                    set_error(error, error_size,
                              "'%s' stack underflow at code offset 0x%08X",
                              path, pc);
                    return 0;
                }
                depth--;
                break;
            case 0x2b: case 0x2c: case 0x2d: case 0x2e:
                if (depth < 1) {
                    free(bytes);
                    *out_error_code = 1;
                    set_error(error, error_size,
                              "'%s' stack underflow at code offset 0x%08X",
                              path, pc);
                    return 0;
                }
                break;
            default:
                break;
            }
            if (depth > 512) {
                free(bytes);
                *out_error_code = 2;
                set_error(error, error_size,
                          "'%s' stack overflow at code offset 0x%08X",
                          path, pc);
                return 0;
            }
            pc += step;
        }
    }
    if (out_code_size != NULL)
        *out_code_size = (int32_t)code_size;
    free(bytes);
    return 1;
}

/* ---- run ---------------------------------------------------------------- */

typedef struct run_request {
    const char *input_qvm_path;
    igi1vm_vm_snapshot *snapshot;
    char *error_message;
    size_t error_message_size;
    int32_t error_code;
    igi1vm_status status;
} run_request;

static void capture_vm_snapshot(Qvm *image, igi1vm_vm_snapshot *snapshot)
{
    if (snapshot == NULL || image == NULL)
        return;
    /* The recovered Qvm layout uses 32-bit guest pointers, so read fields by
     * documented offset instead of through a 64-bit host struct. */
    uintptr_t base = (uintptr_t)image;
    const uint8_t *state = g_mem + (uint32_t)base;
    memset(snapshot, 0, sizeof *snapshot);
    snapshot->code_size = (int32_t)read_u32(state, 0x04);
    snapshot->stack_size = (int32_t)read_u32(state, 0x08);
    snapshot->type_stack_size = (int32_t)read_u32(state, 0x0c);
    snapshot->error_pc = (int32_t)read_u32(state, 0x10);
    snapshot->pc = (int32_t)read_u32(state, 0x14);
    snapshot->sp = (int32_t)read_u32(state, 0x18);
    snapshot->tsp = (int32_t)read_u32(state, 0x1c);
    snapshot->error = (int32_t)read_u32(state, 0x20);
    uint32_t stack_address = read_u32(state, 0x24);
    uint32_t types_address = read_u32(state, 0x28);
    snapshot->stop = (int32_t)read_u32(state, 0x2c);

    int32_t depth = snapshot->stack_size - snapshot->sp;
    if (depth < 0)
        depth = 0;
    if (depth > snapshot->stack_size)
        depth = snapshot->stack_size;
    snapshot->stack_depth = depth;
    int32_t copy = depth < IGI1VM_SNAPSHOT_STACK_CELLS ? depth
                                                       : IGI1VM_SNAPSHOT_STACK_CELLS;
    if (stack_address != 0 && types_address != 0 && copy > 0) {
        for (int32_t index = 0; index < copy; index++) {
            uint32_t slot = (uint32_t)(snapshot->sp + index);
            snapshot->stack_values[index] =
                (int32_t)read_u32(g_mem + stack_address, (size_t)slot * 4u);
            int32_t type_slot = snapshot->tsp + index;
            snapshot->stack_types[index] =
                type_slot >= 0 && type_slot < snapshot->type_stack_size
                    ? (int32_t)read_u32(g_mem + types_address,
                                        (size_t)type_slot * 4u)
                    : 0;
        }
    }
    const char *message = (const char *)(g_mem + (uint32_t)base + 0x268u);
    if (message[0] != '\0')
        snprintf(snapshot->message, sizeof snapshot->message, "%.*s",
                 (int)sizeof snapshot->message - 1, message);
}

static int execute_on_guest_stack(void *argument)
{
    run_request *request = (run_request *)argument;
    prepare_command();

    char input_game_path[1024];
    game_path(request->input_qvm_path, input_game_path, sizeof input_game_path);
    const char *input_guest = (const char *)guest_text(input_game_path);

    int32_t preflight_error = 0;
    int32_t preflight_code_size = 0;
    if (!validate_image_for_run(request->input_qvm_path, request->error_message,
                                request->error_message_size, &preflight_error,
                                &preflight_code_size)) {
        if (request->snapshot != NULL)
            request->snapshot->error = preflight_error;
        request->status = IGI1VM_ERROR_RUN;
        return 0;
    }

    if (setjmp(igi1vm_fatal_jump) != 0) {
        set_error(request->error_message, request->error_message_size, "%s",
                  igi1vm_last_recovered_error());
        request->status = IGI1VM_ERROR_RUN;
        igi1vm_fatal_jump_armed = 0;
        return 0;
    }
    Qvm *image = Qvm_Load(input_guest, 0, 0);
    if (image == NULL) {
        igi1vm_fatal_jump_armed = 0;
        set_error(request->error_message, request->error_message_size,
                  "'%s' is not a loadable QVM image", request->input_qvm_path);
        request->status = IGI1VM_ERROR_RUN;
        return 0;
    }
    int32_t outcome = Qvm_Run(image);
    capture_vm_snapshot(image, request->snapshot);
    igi1vm_fatal_jump_armed = 0;
    request->error_code = outcome;
    if (outcome != 0) {
        const char *detail = igi1vm_last_recovered_error();
        set_error(request->error_message, request->error_message_size,
                  "QVM execution stopped with error %d%s%s", outcome,
                  detail[0] ? ": " : "", detail);
        request->status = IGI1VM_ERROR_RUN;
        return 0;
    }
    request->status = IGI1VM_OK;
    return 0;
}

static igi1vm_status run_with_snapshot(const char *input_qvm_path,
                                       igi1vm_vm_snapshot *snapshot,
                                       char *error_message,
                                       size_t error_message_size)
{
    if (input_qvm_path == NULL) {
        set_error(error_message, error_message_size, "no input file given");
        return IGI1VM_ERROR_ARGUMENT;
    }
    if (snapshot != NULL)
        memset(snapshot, 0, sizeof *snapshot);
    if (igi1vm_init() != IGI1VM_OK)
        return IGI1VM_ERROR_INTERNAL;
    run_request request = {
        input_qvm_path, snapshot, error_message, error_message_size, 0,
        IGI1VM_ERROR_INTERNAL,
    };
    run_on_guest_stack(execute_on_guest_stack, &request);
    return request.status;
}

igi1vm_status igi1vm_run(const char *input_qvm_path,
                           char *error_message, size_t error_message_size)
{
    return run_with_snapshot(input_qvm_path, NULL, error_message,
                             error_message_size);
}

igi1vm_status igi1vm_run_snapshot(const char *input_qvm_path,
                                    igi1vm_vm_snapshot *snapshot,
                                    char *error_message,
                                    size_t error_message_size)
{
    if (snapshot == NULL) {
        set_error(error_message, error_message_size, "no snapshot buffer given");
        return IGI1VM_ERROR_ARGUMENT;
    }
    return run_with_snapshot(input_qvm_path, snapshot, error_message,
                             error_message_size);
}
