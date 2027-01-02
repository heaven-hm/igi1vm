/*
 * Semantic comparison of two QVM images.
 *
 * Two images are equivalent when their instruction streams agree once the
 * encodings that name the same value are folded: PUSH/PUSHB/PUSHW/PUSH0/
 * PUSH1/PUSHM are one integer push, PUSHSI/PUSHSIB/PUSHSIW one string push
 * compared by text, PUSHI/PUSHII/PUSHIIB/PUSHIIW one identifier push, NOP
 * and a zero-distance BRA disappear, and every branch and CALL edge must
 * land on the same instruction of the folded stream.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "igi1vm_qsc.h"

typedef struct normalized_entry {
    uint32_t opcode;
    uint32_t value;      /* folded literal or raw operand */
    const char *text;    /* string or identifier name, NULL otherwise */
    uint32_t *edges;     /* folded instruction indices of branch/CALL edges */
    uint32_t edge_count;
} normalized_entry;

typedef struct normalized_stream {
    normalized_entry *entries;
    uint32_t count;
    uint32_t capacity;
    uint32_t *ordinal_by_instruction;
} normalized_stream;

static void stream_free(normalized_stream *stream)
{
    for (uint32_t index = 0; index < stream->count; index++)
        free(stream->entries[index].edges);
    free(stream->entries);
    free(stream->ordinal_by_instruction);
    memset(stream, 0, sizeof *stream);
}

/* The canonical opcode and literal of one instruction; returns 1 when the
 * instruction is dropped before comparison. */
static int fold_instruction(const qvm_image *image,
                            const qvm_instruction *instruction,
                            normalized_entry *entry)
{
    switch (instruction->opcode) {
    case QVM_OP_NOP:
        return 1;
    case QVM_OP_BRA:
        return (int32_t)instruction->operand == 0;
    case QVM_OP_PUSH:
        entry->opcode = QVM_OP_PUSH;
        entry->value = instruction->operand;
        return 0;
    case QVM_OP_PUSHB: {
        entry->opcode = QVM_OP_PUSH;
        entry->value = (uint32_t)(int32_t)(int8_t)(instruction->operand & 0xFFu);
        return 0;
    }
    case QVM_OP_PUSHW: {
        entry->opcode = QVM_OP_PUSH;
        entry->value = (uint32_t)(int32_t)(int16_t)(instruction->operand & 0xFFFFu);
        return 0;
    }
    case QVM_OP_PUSH0:
        entry->opcode = QVM_OP_PUSH;
        entry->value = 0;
        return 0;
    case QVM_OP_PUSH1:
        entry->opcode = QVM_OP_PUSH;
        entry->value = 1;
        return 0;
    case QVM_OP_PUSHM:
        entry->opcode = QVM_OP_PUSH;
        entry->value = 0xFFFFFFFFu;
        return 0;
    case QVM_OP_PUSHSI:
    case QVM_OP_PUSHSIB:
    case QVM_OP_PUSHSIW:
        entry->opcode = QVM_OP_PUSHSI;
        entry->text = instruction->operand < image->string_count
                          ? image->strings[instruction->operand]
                          : "";
        return 0;
    case QVM_OP_PUSHI:
    case QVM_OP_PUSHII:
    case QVM_OP_PUSHIIB:
    case QVM_OP_PUSHIIW:
        entry->opcode = QVM_OP_PUSHI;
        entry->text = instruction->operand < image->identifier_count
                          ? image->identifiers[instruction->operand]
                          : "";
        return 0;
    default:
        entry->opcode = (uint32_t)instruction->opcode;
        entry->value = instruction->operand;
        return 0;
    }
}

static uint32_t folded_index(const normalized_stream *stream,
                             const qvm_image *image, uint32_t address)
{
    uint32_t index;
    if (address == image->code_size)
        return stream->count;
    if (!qvm_find_instruction(image, address, &index))
        return 0xFFFFFFFFu;
    return stream->ordinal_by_instruction[index];
}

static int build_stream(const qvm_image *image, normalized_stream *stream,
                        char *error, size_t error_size)
{
    memset(stream, 0, sizeof *stream);
    stream->capacity = image->instruction_count;
    if (stream->capacity != 0) {
        stream->entries = (normalized_entry *)calloc(stream->capacity,
                                                     sizeof(normalized_entry));
        stream->ordinal_by_instruction =
            (uint32_t *)calloc(image->instruction_count, sizeof(uint32_t));
        if (stream->entries == NULL || stream->ordinal_by_instruction == NULL) {
            stream_free(stream);
            snprintf(error, error_size, "Out of memory comparing images");
            return 0;
        }
    }
    for (uint32_t index = 0; index < image->instruction_count; index++) {
        const qvm_instruction *instruction = &image->instructions[index];
        normalized_entry entry;
        memset(&entry, 0, sizeof entry);
        if (fold_instruction(image, instruction, &entry)) {
            stream->ordinal_by_instruction[index] = 0xFFFFFFFFu;
            continue;
        }
        stream->ordinal_by_instruction[index] = stream->count;
        uint32_t edge_count = 0;
        if (instruction->opcode == QVM_OP_BRA || instruction->opcode == QVM_OP_BF ||
            instruction->opcode == QVM_OP_BT || instruction->opcode == QVM_OP_BLK)
            edge_count = 1;
        if (instruction->opcode == QVM_OP_CALL)
            edge_count = instruction->call_target_count;
        if (edge_count != 0) {
            entry.edges = (uint32_t *)calloc(edge_count, sizeof(uint32_t));
            if (entry.edges == NULL) {
                stream_free(stream);
                snprintf(error, error_size, "Out of memory comparing images");
                return 0;
            }
            entry.edge_count = edge_count;
        }
        stream->entries[stream->count++] = entry;
    }
    /* Edges are resolved once every instruction has an ordinal. */
    for (uint32_t index = 0; index < image->instruction_count; index++) {
        uint32_t ordinal = stream->ordinal_by_instruction[index];
        if (ordinal == 0xFFFFFFFFu)
            continue;
        const qvm_instruction *instruction = &image->instructions[index];
        normalized_entry *entry = &stream->entries[ordinal];
        if (entry->edge_count == 1 &&
            (instruction->opcode == QVM_OP_BRA || instruction->opcode == QVM_OP_BF ||
             instruction->opcode == QVM_OP_BT || instruction->opcode == QVM_OP_BLK)) {
            uint32_t target = instruction->address + instruction->size +
                              (uint32_t)(int32_t)instruction->operand;
            entry->edges[0] = folded_index(stream, image, target);
        } else if (instruction->opcode == QVM_OP_CALL) {
            for (uint32_t edge = 0; edge < entry->edge_count; edge++)
                entry->edges[edge] =
                    folded_index(stream, image, instruction->call_targets[edge]);
        }
    }
    return 1;
}

static int entries_match(const normalized_entry *left,
                         const normalized_entry *right)
{
    if (left->opcode != right->opcode)
        return 0;
    if (left->edge_count != right->edge_count)
        return 0;
    if (left->text != NULL || right->text != NULL) {
        if (left->text == NULL || right->text == NULL ||
            strcmp(left->text, right->text) != 0)
            return 0;
    } else if (left->value != right->value) {
        return 0;
    }
    for (uint32_t edge = 0; edge < left->edge_count; edge++)
        if (left->edges[edge] != right->edges[edge])
            return 0;
    return 1;
}

int qvm_images_equivalent(const qvm_image *original, const qvm_image *rebuilt,
                          char *error, size_t error_size)
{
    if (original == NULL || rebuilt == NULL) {
        snprintf(error, error_size, "no images to compare");
        return 0;
    }
    normalized_stream left;
    normalized_stream right;
    memset(&left, 0, sizeof left);
    memset(&right, 0, sizeof right);
    if (!build_stream(original, &left, error, error_size))
        return 0;
    if (!build_stream(rebuilt, &right, error, error_size)) {
        stream_free(&left);
        return 0;
    }
    int equivalent = 1;
    if (left.count != right.count) {
        snprintf(error, error_size, "Images differ in length (%u vs %u instructions)",
                 left.count, right.count);
        equivalent = 0;
    }
    for (uint32_t index = 0; equivalent && index < left.count; index++) {
        if (!entries_match(&left.entries[index], &right.entries[index])) {
            snprintf(error, error_size,
                     "Images differ at instruction %u (%s vs %s)", index,
                     qvm_opcode_name((qvm_opcode)left.entries[index].opcode),
                     qvm_opcode_name((qvm_opcode)right.entries[index].opcode));
            equivalent = 0;
        }
    }
    stream_free(&left);
    stream_free(&right);
    return equivalent;
}
