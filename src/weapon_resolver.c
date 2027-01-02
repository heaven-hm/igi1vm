/*
 * Resolving the weapon a compiled weapon script defines.
 *
 * A weapon image's top-level call is DefineWeaponType.  The game reads two of
 * its arguments as the weapon's identity:
 *   argument 0      the weapon id, which WeaponType_Find compares with
 *                   WeaponType.id;
 *   argument 0x1D   the model key, which DefineWeaponType stores in
 *                   WeaponType.key (+0x61C) and WeaponType_FindByKey matches.
 * Both values sit in the CALL's inline argument blocks as constants, so the
 * resolver reads them directly from the image without running the VM.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "igi1vm.h"
#include "igi1vm_internal.h"
#include "igi1vm_qsc.h"

#define WEAPON_CALLEE_NAME "DefineWeaponType"
#define WEAPON_ID_ARGUMENT 0u
#define WEAPON_KEY_ARGUMENT 0x1Du

static int is_identifier_push(qvm_opcode opcode)
{
    return opcode == QVM_OP_PUSHI || opcode == QVM_OP_PUSHII ||
           opcode == QVM_OP_PUSHIIB || opcode == QVM_OP_PUSHIIW;
}

static int is_string_push(qvm_opcode opcode)
{
    return opcode == QVM_OP_PUSHS || opcode == QVM_OP_PUSHSI ||
           opcode == QVM_OP_PUSHSIB || opcode == QVM_OP_PUSHSIW;
}

/* The single constant push of an argument block, or NULL when the block is
 * not one constant expression ending with BRK or RET. */
static const qvm_instruction *constant_argument_instruction(
    const qvm_image *image, uint32_t entry, uint32_t region_start,
    uint32_t region_end, const char *argument_name, char *error,
    size_t error_size)
{
    if (entry < region_start || entry >= region_end) {
        set_error(error, error_size,
                  "DefineWeaponType %s argument lies outside its argument block",
                  argument_name);
        return NULL;
    }
    uint32_t index;
    if (!qvm_find_instruction(image, entry, &index)) {
        set_error(error, error_size,
                  "DefineWeaponType %s argument does not start an instruction",
                  argument_name);
        return NULL;
    }
    const qvm_instruction *instruction = &image->instructions[index];
    uint32_t next_address = instruction->address + instruction->size;
    uint32_t next_index;
    if (next_address >= region_end ||
        !qvm_find_instruction(image, next_address, &next_index) ||
        (image->instructions[next_index].opcode != QVM_OP_BRK &&
         image->instructions[next_index].opcode != QVM_OP_RET)) {
        set_error(error, error_size,
                  "DefineWeaponType %s argument is not a single constant expression",
                  argument_name);
        return NULL;
    }
    return instruction;
}

static int evaluate_integer_argument(const qvm_image *image, uint32_t entry,
                                     uint32_t region_start, uint32_t region_end,
                                     int32_t *value, char *error,
                                     size_t error_size)
{
    const qvm_instruction *instruction = constant_argument_instruction(
        image, entry, region_start, region_end, "id", error, error_size);
    if (instruction == NULL)
        return 0;
    switch (instruction->opcode) {
    case QVM_OP_PUSH:
        *value = (int32_t)instruction->operand;
        return 1;
    case QVM_OP_PUSHB:
        *value = (int32_t)(int8_t)(instruction->operand & 0xFFu);
        return 1;
    case QVM_OP_PUSHW:
        *value = (int32_t)(int16_t)(instruction->operand & 0xFFFFu);
        return 1;
    case QVM_OP_PUSH0:
        *value = 0;
        return 1;
    case QVM_OP_PUSH1:
        *value = 1;
        return 1;
    case QVM_OP_PUSHM:
        *value = -1;
        return 1;
    default:
        set_error(error, error_size,
                  "DefineWeaponType id argument is not an integer constant");
        return 0;
    }
}

static int evaluate_string_argument(const qvm_image *image, uint32_t entry,
                                    uint32_t region_start, uint32_t region_end,
                                    const char **value, char *error,
                                    size_t error_size)
{
    const qvm_instruction *instruction = constant_argument_instruction(
        image, entry, region_start, region_end, "model key", error, error_size);
    if (instruction == NULL)
        return 0;
    if (!is_string_push(instruction->opcode) ||
        instruction->operand >= image->string_count) {
        set_error(error, error_size,
                  "DefineWeaponType model key argument is not a string constant");
        return 0;
    }
    *value = image->strings[instruction->operand];
    return 1;
}

/* Index of the CALL instruction whose callee identifier is DefineWeaponType.
 * The callee is pushed immediately before the CALL instruction. */
static int find_define_weapon_call(const qvm_image *image, uint32_t *call_index,
                                   char *error, size_t error_size)
{
    uint32_t callee_identifier = 0xFFFFFFFFu;
    for (uint32_t index = 0; index < image->identifier_count; index++) {
        if (strcmp(image->identifiers[index], WEAPON_CALLEE_NAME) == 0) {
            callee_identifier = index;
            break;
        }
    }
    if (callee_identifier == 0xFFFFFFFFu) {
        set_error(error, error_size,
                  "image does not name DefineWeaponType (not a weapon script)");
        return 0;
    }
    for (uint32_t index = 1; index < image->instruction_count; index++) {
        const qvm_instruction *instruction = &image->instructions[index];
        if (instruction->opcode != QVM_OP_CALL)
            continue;
        const qvm_instruction *callee = &image->instructions[index - 1];
        if (is_identifier_push(callee->opcode) &&
            callee->operand == callee_identifier) {
            *call_index = index;
            return 1;
        }
    }
    set_error(error, error_size, "image has no DefineWeaponType call");
    return 0;
}

igi1vm_status igi1vm_resolve_weapon_id(const char *input_qvm_path,
                                       igi1vm_weapon_info *weapon,
                                       char *error_message,
                                       size_t error_message_size)
{
    if (input_qvm_path == NULL || weapon == NULL) {
        set_error(error_message, error_message_size, "no image or result buffer given");
        return IGI1VM_ERROR_ARGUMENT;
    }
    memset(weapon, 0, sizeof *weapon);

    size_t length = 0;
    uint8_t *bytes = (uint8_t *)read_entire_file(input_qvm_path, &length,
                                                 error_message, error_message_size);
    if (bytes == NULL)
        return IGI1VM_ERROR_IO;

    qvm_image image;
    char parse_error[512] = "";
    if (!qvm_image_parse(bytes, length, &image, parse_error, sizeof parse_error)) {
        set_error(error_message, error_message_size, "%s", parse_error);
        free(bytes);
        return IGI1VM_ERROR_ARGUMENT;
    }
    free(bytes);

    igi1vm_status status = IGI1VM_ERROR_ARGUMENT;
    uint32_t call_index = 0;
    if (find_define_weapon_call(&image, &call_index, error_message,
                                error_message_size)) {
        const qvm_instruction *call = &image.instructions[call_index];
        if (call->call_target_count <= WEAPON_KEY_ARGUMENT) {
            set_error(error_message, error_message_size,
                      "DefineWeaponType call has %u arguments; the model key is argument 0x1D",
                      call->call_target_count);
        } else {
            uint32_t skip_index;
            uint32_t skip_address = call->address + call->size;
            const qvm_instruction *skip = NULL;
            if (qvm_find_instruction(&image, skip_address, &skip_index) &&
                image.instructions[skip_index].opcode == QVM_OP_BRA &&
                (int32_t)image.instructions[skip_index].operand >= 0)
                skip = &image.instructions[skip_index];
            if (skip == NULL) {
                set_error(error_message, error_message_size,
                          "DefineWeaponType call is not followed by its argument skip BRA");
            } else {
                uint32_t region_start = skip->address + skip->size;
                uint32_t region_end =
                    region_start + (uint32_t)(int32_t)skip->operand;
                int32_t weapon_id = 0;
                const char *model_key = NULL;
                if (evaluate_integer_argument(&image,
                                              call->call_targets[WEAPON_ID_ARGUMENT],
                                              region_start, region_end,
                                              &weapon_id, error_message,
                                              error_message_size) &&
                    evaluate_string_argument(&image,
                                             call->call_targets[WEAPON_KEY_ARGUMENT],
                                             region_start, region_end,
                                             &model_key, error_message,
                                             error_message_size)) {
                    if (strlen(model_key) >= sizeof weapon->key) {
                        set_error(error_message, error_message_size,
                                  "DefineWeaponType model key '%s' is too long",
                                  model_key);
                    } else {
                        weapon->id = weapon_id;
                        snprintf(weapon->key, sizeof weapon->key, "%s", model_key);
                        status = IGI1VM_OK;
                    }
                }
            }
        }
    }

    qvm_image_free(&image);
    return status;
}
