/*
 * Semantic comparison of two QVM images.
 *
 * Ported from the web QSC/QVM editor's semantics checker: compact PUSH
 * encodings are normalised to their value, zero-distance guard branches
 * disappear, identifier and string operands are compared by text, and every
 * branch and CALL edge must point at the same normalised instruction.
 * Ported from heaven-hm/project-igi-qvm-editor-web (Heaven-HM; MIT at the
 * time of porting) by the same copyright holder.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "igi1vm_qsc.h"

typedef struct normalized_entry {
    qvm_opcode opcode;
    uint32_t value;
    const char *symbol;
    uint32_t *edges;
    uint32_t edge_count;
} normalized_entry;

typedef struct normalized_program {
    normalized_entry *entries;
    uint32_t count;
    uint32_t capacity;
} normalized_program;

static int is_noop(const qvm_instruction *instruction)
{
    return instruction->opcode == QVM_OP_NOP ||
           (instruction->opcode == QVM_OP_BRA && instruction->operand == 0);
}

static int find_ordinal(const qvm_image *image, const uint32_t *ordinals,
                        uint32_t address, uint32_t *ordinal_out)
{
    uint32_t index;
    if (address == image->code_size) {
        uint32_t ordinal = 0;
        if (image->instruction_count > 0)
            ordinal = ordinals[image->instruction_count - 1] +
                      (is_noop(&image->instructions[image->instruction_count - 1]) ? 0u : 1u);
        *ordinal_out = ordinal;
        return 1;
    }
    if (!qvm_find_instruction(image, address, &index))
        return 0;
    *ordinal_out = ordinals[index];
    return 1;
}

static int append_edge(normalized_entry *entry, uint32_t *capacity,
                       uint32_t ordinal)
{
    if (entry->edge_count == *capacity) {
        uint32_t next_capacity = *capacity ? *capacity * 2 : 4;
        uint32_t *grown = (uint32_t *)realloc(
            entry->edges, next_capacity * sizeof(uint32_t));
        if (grown == NULL)
            return 0;
        entry->edges = grown;
        *capacity = next_capacity;
    }
    entry->edges[entry->edge_count++] = ordinal;
    return 1;
}

static void free_program(normalized_program *program)
{
    for (uint32_t index = 0; index < program->count; index++)
        free(program->entries[index].edges);
    free(program->entries);
    memset(program, 0, sizeof *program);
}

static int normalize(const qvm_image *image, normalized_program *program,
                     char *error, size_t error_size)
{
    memset(program, 0, sizeof *program);
    if (image->instruction_count == 0)
        return 1;
    uint32_t *ordinals =
        (uint32_t *)malloc(image->instruction_count * sizeof(uint32_t));
    if (ordinals == NULL) {
        snprintf(error, error_size, "Out of memory normalising QVM image");
        return 0;
    }
    uint32_t ordinal = 0;
    for (uint32_t index = 0; index < image->instruction_count; index++) {
        ordinals[index] = ordinal;
        if (!is_noop(&image->instructions[index]))
            ordinal++;
    }
    for (uint32_t index = 0; index < image->instruction_count; index++) {
        const qvm_instruction *instruction = &image->instructions[index];
        if (is_noop(instruction))
            continue;
        if (program->count == program->capacity) {
            uint32_t next_capacity = program->capacity ? program->capacity * 2 : 32;
            normalized_entry *grown = (normalized_entry *)realloc(
                program->entries, next_capacity * sizeof(normalized_entry));
            if (grown == NULL) {
                free(ordinals);
                snprintf(error, error_size, "Out of memory normalising QVM image");
                return 0;
            }
            program->entries = grown;
            program->capacity = next_capacity;
        }
        normalized_entry entry;
        memset(&entry, 0, sizeof entry);
        entry.opcode = instruction->opcode;
        entry.value = instruction->operand;
        uint32_t edge_capacity = 0;
        switch (instruction->opcode) {
        case QVM_OP_PUSHB:
            entry.value = (uint32_t)(int32_t)(int8_t)(entry.value & 0xFFu);
            entry.opcode = QVM_OP_PUSH;
            break;
        case QVM_OP_PUSHW:
            entry.value = (uint32_t)(int32_t)(int16_t)(entry.value & 0xFFFFu);
            entry.opcode = QVM_OP_PUSH;
            break;
        case QVM_OP_PUSH0:
            entry.value = 0;
            entry.opcode = QVM_OP_PUSH;
            break;
        case QVM_OP_PUSH1:
            entry.value = 1;
            entry.opcode = QVM_OP_PUSH;
            break;
        case QVM_OP_PUSHM:
            entry.value = 0xFFFFFFFFu;
            entry.opcode = QVM_OP_PUSH;
            break;
        case QVM_OP_PUSHII:
        case QVM_OP_PUSHIIB:
        case QVM_OP_PUSHIIW:
            entry.symbol = image->identifiers[entry.value];
            entry.value = 0;
            entry.opcode = QVM_OP_PUSHII;
            break;
        case QVM_OP_PUSHSI:
        case QVM_OP_PUSHSIB:
        case QVM_OP_PUSHSIW:
            entry.symbol = image->strings[entry.value];
            entry.value = 0;
            entry.opcode = QVM_OP_PUSHSI;
            break;
        case QVM_OP_BRA:
        case QVM_OP_BF:
        case QVM_OP_BT: {
            int64_t target = (int64_t)instruction->address +
                             instruction->size + (int32_t)instruction->operand;
            uint32_t target_ordinal = 0;
            if (target < 0 || !find_ordinal(image, ordinals, (uint32_t)target,
                                            &target_ordinal) ||
                !append_edge(&entry, &edge_capacity, target_ordinal)) {
                free(entry.edges);
                free(ordinals);
                free_program(program);
                snprintf(error, error_size,
                         "Invalid semantic control-flow edge");
                return 0;
            }
            entry.value = 0;
            break;
        }
        case QVM_OP_CALL:
            for (uint32_t target_index = 0;
                 target_index < instruction->call_target_count; target_index++) {
                int32_t target = instruction->call_targets[target_index];
                uint32_t target_ordinal = 0;
                if (target < 0 ||
                    !find_ordinal(image, ordinals, (uint32_t)target,
                                  &target_ordinal) ||
                    !append_edge(&entry, &edge_capacity, target_ordinal)) {
                    free(entry.edges);
                    free(ordinals);
                    free_program(program);
                    snprintf(error, error_size,
                             "Invalid semantic control-flow edge");
                    return 0;
                }
            }
            break;
        default:
            break;
        }
        program->entries[program->count++] = entry;
    }
    free(ordinals);
    return 1;
}

static int symbols_equal(const char *left, const char *right)
{
    if (left == NULL || right == NULL)
        return left == right;
    return strcmp(left, right) == 0;
}

int qvm_images_equivalent(const qvm_image *original, const qvm_image *rebuilt,
                          char *error, size_t error_size)
{
    normalized_program left;
    normalized_program right;
    if (!normalize(original, &left, error, error_size))
        return 0;
    if (!normalize(rebuilt, &right, error, error_size)) {
        free_program(&left);
        return 0;
    }
    int equivalent = 1;
    if (left.count != right.count) {
        equivalent = 0;
    } else {
        for (uint32_t index = 0; index < left.count && equivalent; index++) {
            const normalized_entry *a = &left.entries[index];
            const normalized_entry *b = &right.entries[index];
            if (a->opcode != b->opcode || a->value != b->value ||
                !symbols_equal(a->symbol, b->symbol) ||
                a->edge_count != b->edge_count) {
                equivalent = 0;
                break;
            }
            for (uint32_t edge = 0; edge < a->edge_count; edge++) {
                if (a->edges[edge] != b->edges[edge]) {
                    equivalent = 0;
                    break;
                }
            }
        }
    }
    free_program(&left);
    free_program(&right);
    if (!equivalent && error != NULL && error_size > 0)
        snprintf(error, error_size, "semantic mismatch");
    return equivalent;
}
