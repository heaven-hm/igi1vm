/*
 * QVM image reader and QSC decompiler internals.
 *
 * The decompiler is a host-side analysis of a .qvm image against the image
 * layout and instruction set documented in docs/vm-spec.md: the LOOP header,
 * the identifier and string tables, and the bytecode stream the recovered
 * Qvm_Load (0x004BD220) and the Qvm_Op* handlers execute.  The reconstructed
 * QSC text is the source form the recovered QscGen_Compile (0x004BBCB0)
 * accepts.  The public entry points live in include/igi1vm.h.
 */
#ifndef IGI1VM_QSC_H
#define IGI1VM_QSC_H

#include <stddef.h>
#include <stdint.h>

#define QSC_MAX_SOURCE_BYTES (4u * 1024u * 1024u)

/* Opcode numbers of an IGI-1 (version 8.5) image, in the order of the
 * recovered Qvm_OpName mnemonic table. */
typedef enum qvm_opcode {
    QVM_OP_BRK = 0x00,
    QVM_OP_NOP = 0x01,
    QVM_OP_PUSH = 0x02,
    QVM_OP_PUSHB = 0x03,
    QVM_OP_PUSHW = 0x04,
    QVM_OP_PUSHF = 0x05,
    QVM_OP_PUSHA = 0x06,
    QVM_OP_PUSHS = 0x07,
    QVM_OP_PUSHSI = 0x08,
    QVM_OP_PUSHSIB = 0x09,
    QVM_OP_PUSHSIW = 0x0a,
    QVM_OP_PUSHI = 0x0b,
    QVM_OP_PUSHII = 0x0c,
    QVM_OP_PUSHIIB = 0x0d,
    QVM_OP_PUSHIIW = 0x0e,
    QVM_OP_PUSH0 = 0x0f,
    QVM_OP_PUSH1 = 0x10,
    QVM_OP_PUSHM = 0x11,
    QVM_OP_POP = 0x12,
    QVM_OP_RET = 0x13,
    QVM_OP_BRA = 0x14,
    QVM_OP_BF = 0x15,
    QVM_OP_BT = 0x16,
    QVM_OP_JSR = 0x17,
    QVM_OP_CALL = 0x18,
    QVM_OP_ADD = 0x19,
    QVM_OP_SUB = 0x1a,
    QVM_OP_MUL = 0x1b,
    QVM_OP_DIV = 0x1c,
    QVM_OP_SHL = 0x1d,
    QVM_OP_SHR = 0x1e,
    QVM_OP_AND = 0x1f,
    QVM_OP_OR = 0x20,
    QVM_OP_XOR = 0x21,
    QVM_OP_LAND = 0x22,
    QVM_OP_LOR = 0x23,
    QVM_OP_EQ = 0x24,
    QVM_OP_NE = 0x25,
    QVM_OP_LT = 0x26,
    QVM_OP_LE = 0x27,
    QVM_OP_GT = 0x28,
    QVM_OP_GE = 0x29,
    QVM_OP_ASSIGN = 0x2a,
    QVM_OP_PLUS = 0x2b,
    QVM_OP_MINUS = 0x2c,
    QVM_OP_INV = 0x2d,
    QVM_OP_NOT = 0x2e,
    QVM_OP_BLK = 0x2f,
    QVM_OP_ILLEGAL = 0x30,
    QVM_OP_COUNT
} qvm_opcode;

typedef struct qvm_instruction {
    qvm_opcode opcode;
    uint32_t operand;        /* immediate, table index or branch distance */
    float float_operand;     /* PUSHF payload */
    uint32_t *call_targets;  /* CALL: entry address of each argument */
    uint32_t call_target_count;
    uint32_t address;
    uint32_t size;
} qvm_instruction;

typedef struct qvm_image {
    uint32_t version_minor;
    uint32_t code_size;
    char **identifiers;
    uint32_t identifier_count;
    char **strings;
    uint32_t string_count;
    qvm_instruction *instructions;
    uint32_t instruction_count;
} qvm_image;

const char *qvm_opcode_name(qvm_opcode opcode);

/* Parse and validate a complete .qvm image.  Returns 1 on success and fills
 * `image` (release with qvm_image_free); on failure returns 0 and stores the
 * reason in `error`. */
int qvm_image_parse(const uint8_t *bytes, size_t size, qvm_image *image,
                    char *error, size_t error_size);
void qvm_image_free(qvm_image *image);

/* Find the instruction whose bytecode offset is `address`; returns 1 and
 * stores its index when found (instruction addresses are strictly ordered). */
int qvm_find_instruction(const qvm_image *image, uint32_t address,
                         uint32_t *index);

/* Decode a .qvm image into QSC source text.  Returns a malloc'd,
 * NUL-terminated string (release with free), or NULL with `error` set. */
char *qvm_decompile_qsc(const qvm_image *image, char *error, size_t error_size);

/* Compare two images instruction by instruction: compact PUSH encodings and
 * zero-distance guard branches are folded, identifier and string operands
 * are compared by text, and every branch and CALL edge must land on the
 * same instruction.  Returns 1 when equivalent. */
int qvm_images_equivalent(const qvm_image *original, const qvm_image *rebuilt,
                          char *error, size_t error_size);

/* Run the recovered QSC compiler over a source buffer.  This is the syntax
 * gate the decompiler tests use to prove the emitted text is valid QSC;
 * returns 1 when the source compiles without an error report. */
int qsc_source_parses(const char *source, size_t length,
                      char *error, size_t error_size);

#endif
