/*
 * QVM -> QSC decompiler internals.
 *
 * The conversion is pure host code and does not touch the recovered guest
 * runtime: a .qvm image is parsed and reconstructed into QSC script text,
 * the source form the game's own QscGen compiler accepts.  The public
 * entry points live in include/igi1vm.h.
 */
#ifndef IGI1VM_QSC_H
#define IGI1VM_QSC_H

#include <stddef.h>
#include <stdint.h>

#define QVM_MAX_IMAGE_BYTES (8u * 1024u * 1024u)
#define QSC_MAX_SOURCE_BYTES (4u * 1024u * 1024u)

/* Instruction encoding.  The numeric values are the on-disk opcode bytes
 * for IGI 1 (version 8.5); IGI 2 (8.7) re-orders the PUSH and control-flow
 * ranges and is mapped by qvm_decode_opcode(). */
typedef enum qvm_opcode {
    QVM_OP_BRK = 0,
    QVM_OP_NOP,
    QVM_OP_PUSH,
    QVM_OP_PUSHB,
    QVM_OP_PUSHW,
    QVM_OP_PUSHF,
    QVM_OP_PUSHA,
    QVM_OP_PUSHS,
    QVM_OP_PUSHSI,
    QVM_OP_PUSHSIB,
    QVM_OP_PUSHSIW,
    QVM_OP_PUSHI,
    QVM_OP_PUSHII,
    QVM_OP_PUSHIIB,
    QVM_OP_PUSHIIW,
    QVM_OP_PUSH0,
    QVM_OP_PUSH1,
    QVM_OP_PUSHM,
    QVM_OP_POP,
    QVM_OP_RET,
    QVM_OP_BRA,
    QVM_OP_BF,
    QVM_OP_BT,
    QVM_OP_JSR,
    QVM_OP_CALL,
    QVM_OP_ADD,
    QVM_OP_SUB,
    QVM_OP_MUL,
    QVM_OP_DIV,
    QVM_OP_SHL,
    QVM_OP_SHR,
    QVM_OP_AND,
    QVM_OP_OR,
    QVM_OP_XOR,
    QVM_OP_LAND,
    QVM_OP_LOR,
    QVM_OP_EQ,
    QVM_OP_NE,
    QVM_OP_LT,
    QVM_OP_LE,
    QVM_OP_GT,
    QVM_OP_GE,
    QVM_OP_ASSIGN,
    QVM_OP_PLUS,
    QVM_OP_MINUS,
    QVM_OP_INV,
    QVM_OP_NOT,
    QVM_OP_BLK,
    QVM_OP_ILLEGAL,
    QVM_OP_COUNT
} qvm_opcode;

typedef struct qvm_instruction {
    qvm_opcode opcode;
    uint32_t operand;
    float float_operand;
    int32_t *call_targets;
    uint32_t call_target_count;
    uint32_t address;
    uint32_t size;
} qvm_instruction;

typedef struct qvm_image {
    uint32_t version_major;
    uint32_t version_minor;
    uint32_t code_size;
    uint32_t stack_size;
    uint32_t type_stack_size;
    char **identifiers;
    uint32_t identifier_count;
    char **strings;
    uint32_t string_count;
    qvm_instruction *instructions;
    uint32_t instruction_count;
} qvm_image;

const char *qvm_opcode_name(qvm_opcode opcode);
uint8_t qvm_opcode_encode(qvm_opcode opcode, uint32_t minor);
qvm_opcode qvm_opcode_decode(uint8_t byte, uint32_t minor);

/* Find the instruction whose bytecode offset is `address`; returns 1 and
 * stores its index when found (instruction addresses are strictly ordered). */
int qvm_find_instruction(const qvm_image *image, uint32_t address,
                         uint32_t *index);

/* Parse and validate a complete .qvm image.  Returns 1 on success and fills
 * `image` (release with qvm_image_free); on failure returns 0 and stores the
 * reason in `error`. */
int qvm_image_parse(const uint8_t *bytes, size_t size, qvm_image *image,
                    char *error, size_t error_size);
void qvm_image_free(qvm_image *image);

/* Decode a .qvm image into QSC source text.  Returns a malloc'd,
 * NUL-terminated string (release with free), or NULL with `error` set. */
char *qvm_decompile_qsc(const qvm_image *image, char *error, size_t error_size);

/* Compare two images by normalised instruction semantics: compact PUSH
 * encodings and zero-distance guard branches are folded, identifiers and
 * strings are compared by value, and every control-flow and CALL edge must
 * land on the same instruction.  Returns 1 when equivalent. */
int qvm_images_equivalent(const qvm_image *original, const qvm_image *rebuilt,
                          char *error, size_t error_size);

/* Run the ported QSC lexer and parser over a source buffer.  This is the
 * syntax gate the decompiler tests use to prove the emitted text is valid
 * QSC; returns 1 when the source parses. */
int qsc_source_parses(const char *source, size_t length,
                      char *error, size_t error_size);

/* Compile QSC source into QVM assembly text for the recovered QVM
 * assembler (QvmAsm_Assemble).  Returns a malloc'd string or NULL with
 * `error` set. */
char *qsc_compile_to_assembly(const char *source, size_t length,
                              char *error, size_t error_size);

#endif
