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

/* Decompile a .qvm image into QSC script text (the Task_New(2001,
 * "HumanSoldier", ...) form).  `output_qsc_path` may be NULL, in which case
 * the input's extension is replaced with ".qsc".  The conversion walks the
 * bytecode on the host and needs no recovered runtime state. */
igi1vm_status igi1vm_decompile_qsc(const char *input_qvm_path,
                                   const char *output_qsc_path,
                                   char *error_message, size_t error_message_size);

/* Compile a .qsc script into a .qvm image: the source is parsed on the host
 * and emitted as QVM assembly text, which the recovered QvmAsm_Assemble pass
 * assembles.  This is the inverse of igi1vm_decompile_qsc used to verify
 * QVM -> QSC round trips. */
igi1vm_status igi1vm_compile_qsc(const char *input_qsc_path,
                                 const char *output_qvm_path,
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

/* The weapon identity a compiled weapon script defines: `id` is the id
 * WeaponType_Find matches against the WeaponType table and `key` is the model
 * key WeaponType_FindByKey compares (WeaponType.key, +0x61C).  Both come from
 * the arguments of the image's DefineWeaponType call. */
#define IGI1VM_WEAPON_KEY_CHARS 32

typedef struct igi1vm_weapon_info {
    int32_t id;
    char key[IGI1VM_WEAPON_KEY_CHARS];
} igi1vm_weapon_info;

/* Resolve the model key a compiled model script references (the game's
 * `NNN_NN_N` VirModel name).  Returns IGI1VM_ERROR_ARGUMENT when the image
 * references no model key. */
igi1vm_status igi1vm_resolve_model_asset(const char *input_qvm_path,
                                         char *model_asset,
                                         size_t model_asset_size,
                                         char *error_message,
                                         size_t error_message_size);

/* Resolve the weapon id and model key a compiled weapon QVM image defines.
 * Returns IGI1VM_ERROR_ARGUMENT when the image has no DefineWeaponType call
 * or its id/key arguments are not constants. */
igi1vm_status igi1vm_resolve_weapon_id(const char *input_qvm_path,
                                       igi1vm_weapon_info *weapon,
                                       char *error_message,
                                       size_t error_message_size);

/* Load and run a .qvm, then capture the final VM state and operand stack into
 * `snapshot`.  `snapshot` is filled even when execution returns an error. */
igi1vm_status igi1vm_run_snapshot(const char *input_qvm_path,
                                    igi1vm_vm_snapshot *snapshot,
                                    char *error_message,
                                    size_t error_message_size);

/* A live VM session: one loaded .qvm whose state (pc, sp, tsp, error and the
 * operand stack) persists between single steps, so an inspector can show the
 * machine after every instruction.  igi1vm_run_snapshot runs a program to its
 * end and cannot pause; a session can.
 *
 * A session lives in the guest heap, which every other igi1vm_* command
 * resets, so a session is valid only until the next command runs (or until
 * igi1vm_vm_close).  Calls on a session that another command invalidated
 * return IGI1VM_ERROR_ARGUMENT instead of reading stale memory. */
typedef struct igi1vm_vm igi1vm_vm;

/* Load a .qvm into a fresh session positioned at pc 0 with an empty stack,
 * exactly where Qvm_Run's prologue leaves the machine.  `*session` is set on
 * success and must be released with igi1vm_vm_close. */
igi1vm_status igi1vm_vm_open(const char *input_qvm_path, igi1vm_vm **session,
                             char *error_message, size_t error_message_size);

/* Execute one instruction and capture the state after it.  A machine that
 * already stopped at BRK returns IGI1VM_ERROR_ARGUMENT, and one stopped by a
 * VM error returns IGI1VM_ERROR_RUN; either way `snapshot` holds the current
 * state. */
igi1vm_status igi1vm_vm_step(igi1vm_vm *session, igi1vm_vm_snapshot *snapshot,
                             char *error_message, size_t error_message_size);

/* Execute until BRK, a VM error, or `max_steps` instructions (0 = no limit).
 * Reaching the limit is IGI1VM_OK with `snapshot->stop` still 0, so the
 * caller can keep stepping. */
igi1vm_status igi1vm_vm_run(igi1vm_vm *session, igi1vm_vm_snapshot *snapshot,
                            int32_t max_steps,
                            char *error_message, size_t error_message_size);

/* Read the current state without executing anything. */
igi1vm_status igi1vm_vm_read_snapshot(igi1vm_vm *session,
                                      igi1vm_vm_snapshot *snapshot,
                                      char *error_message,
                                      size_t error_message_size);

/* Instructions this session has executed so far. */
int32_t igi1vm_vm_instruction_count(const igi1vm_vm *session);

/* Release a session.  Safe to call with NULL. */
void igi1vm_vm_close(igi1vm_vm *session);

#ifdef __cplusplus
}
#endif

#endif
