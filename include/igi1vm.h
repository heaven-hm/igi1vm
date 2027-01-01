/*
 * Project I.G.I. (2000) QVM tool - public C interface.
 *
 * The tool is built from the game's own recovered QVM natives:
 *   QvmAsm_Assemble   0x004BB270  assembler (QVM text -> .qvm)
 *   QvmDis_*          0x004C10E0  disassembler handlers (.qvm -> QVM text)
 *   Qvm_Load/Run      0x004BD220  QVM loader and interpreter
 *   Script_Load/Compile/Run  0x004B80B0 / 0x004B8410 / 0x004B85B0
 * plus the qtask/script support routines those call.
 */
#ifndef IGI1VM_H
#define IGI1VM_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum igi1vm_status {
    IGI1VM_OK = 0,
    IGI1VM_ERROR_ARGUMENT = 1,
    IGI1VM_ERROR_IO = 2,
    IGI1VM_ERROR_COMPILE = 3,
    IGI1VM_ERROR_DECOMPILE = 4,
    IGI1VM_ERROR_RUN = 5,
    IGI1VM_ERROR_INTERNAL = 6
} igi1vm_status;


#define IGI1VM_SNAPSHOT_STACK_CELLS 32

/* QVM image metadata read from the LOOP header, for GUIs and tooling. */
typedef struct igi1vm_image_info {
    uint32_t file_size;
    uint32_t version_major;
    uint32_t version_minor;
    uint32_t code_offset;
    uint32_t code_size;
    uint32_t identifier_count;
    uint32_t string_count;
    uint32_t instruction_count;
} igi1vm_image_info;

/* Last observable VM state captured when a program finishes (successfully or
 * with an error).  `stack_values[i]` is the i-th active cell from the top of
 * the operand stack and `stack_types[i]` its QVM type tag. */
typedef struct igi1vm_vm_snapshot {
    int32_t pc;
    int32_t sp;
    int32_t tsp;
    int32_t error;
    int32_t error_pc;
    int32_t stop;
    int32_t code_size;
    int32_t stack_size;
    int32_t type_stack_size;
    int32_t stack_depth;
    int32_t stack_values[IGI1VM_SNAPSHOT_STACK_CELLS];
    int32_t stack_types[IGI1VM_SNAPSHOT_STACK_CELLS];
    char message[512];
} igi1vm_vm_snapshot;

/* Version string, e.g. "0.1.0". */
const char *igi1vm_version(void);

/* One-line product banner and a multi-line description of the recovered
 * natives the tool is built from. */
const char *igi1vm_banner(void);
const char *igi1vm_description(void);

/* Allocate the guest image and run the recovered initialisers.  Safe to call
 * more than once; must be called before any other function. */
igi1vm_status igi1vm_init(void);

/* Assemble a .qas / .qsc script into a .qvm binary with QvmAsm_Assemble.
 * `output_qvm_path` may be NULL, in which case the input's extension is
 * replaced with ".qvm". */
igi1vm_status igi1vm_compile(const char *input_text_path,
                               const char *output_qvm_path,
                               char *error_message, size_t error_message_size);

/* Disassemble a .qvm with the recovered QvmDis handlers and write the QVM
 * text form accepted by igi1vm_compile.  `output_text_path` may be NULL, in
 * which case the input's extension is replaced with ".qas".  When
 * `include_offsets` is non-zero each line is prefixed with its byte offset. */
igi1vm_status igi1vm_decompile(const char *input_qvm_path,
                               const char *output_text_path,
                               int include_offsets,
                               char *error_message, size_t error_message_size);

/* Load a .qvm with Qvm_Load and run its top-level statements with Qvm_Run. */
igi1vm_status igi1vm_run(const char *input_qvm_path,
                           char *error_message, size_t error_message_size);

/* Print the .qvm header fields, string table, name table and code summary. */
igi1vm_status igi1vm_inspect(const char *input_qvm_path,
                               char *error_message, size_t error_message_size);

/* Read image header/table metadata without printing. */
igi1vm_status igi1vm_read_image_info(const char *input_qvm_path,
                                       igi1vm_image_info *info,
                                       char *error_message,
                                       size_t error_message_size);

/* Load and run a .qvm, then capture the final VM state and operand stack into
 * `snapshot`.  `snapshot` is filled even when execution returns an error. */
igi1vm_status igi1vm_run_snapshot(const char *input_qvm_path,
                                    igi1vm_vm_snapshot *snapshot,
                                    char *error_message,
                                    size_t error_message_size);

#ifdef __cplusplus
}
#endif

#endif
