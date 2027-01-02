/*
 * Internal interface shared by the host shim, the generated dispatch table and
 * the command layer.  Not part of the public API in igi1vm.h.
 */
#ifndef IGI1VM_INTERNAL_H
#define IGI1VM_INTERNAL_H

#include <setjmp.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

/* One recovered C function reachable through the guest opcode/handler tables. */
typedef uint32_t (*qvm_symbol_call)(const uintptr_t *arguments);

typedef struct qvm_recovered_symbol {
    const char *name;
    uint32_t address;
    qvm_symbol_call call;
} qvm_recovered_symbol;

extern const qvm_recovered_symbol QVM_RECOVERED_SYMBOLS[];
extern const size_t QVM_RECOVERED_SYMBOL_COUNT;

uint32_t igi1vm_lookup_symbol(const char *name);
const qvm_recovered_symbol *igi1vm_find_symbol_by_address(uint32_t address);

/* Call a recovered function by its retail address.  Arguments are full host
 * pointer-width values: a guest address below 4 GiB is translated through
 * igi_ptr by the generated wrapper, and a host pointer into the guest image
 * (from a stack frame that lives in g_mem) passes through unchanged. */
uint32_t igi1vm_call_recovered(uint32_t address, size_t argument_count,
                                const uintptr_t *arguments);

/* Guest allocator used by the command layer. */
uint32_t guest_alloc(uint32_t size, uint32_t align);
uint32_t guest_strdup(const char *text);
void guest_heap_reset(void);
void guest_heap_save(uint32_t *mark);
void guest_heap_restore(uint32_t mark);
void igi1vm_heap_arena_mark(uint32_t *mark);
void igi1vm_heap_arena_restore(uint32_t mark);
void igi1vm_enable_logging(int enabled);
int igi1vm_logging_enabled(void);

/* Copy a printf-style message into the caller's error buffer. */
void set_error(char *buffer, size_t size, const char *format, ...);

/* Validate a LOOP header and table layout (version 8.5/8.7, sections within
 * the file, non-empty code).  Returns 1 when usable, 0 with error set. */
int igi1vm_check_image_layout(const uint8_t *bytes, size_t length,
                              char *error, size_t error_size);

/* Load a whole file into a host malloc'd buffer.  A trailing NUL is added for
 * text files; the caller frees the returned block. */
void *read_entire_file(const char *path, size_t *length, char *error,
                       size_t error_size);

/* Confirm the directory holding an output file exists and is writable before
 * a recovered writer opens the path.  A recovered fopen that fails returns
 * NULL and the writer then faults on it, so the directory has to be reported
 * as an I/O error here.  Returns 0 with a message when it cannot. */
int output_file_is_writable(const char *path, char *error, size_t error_size);

/* Map the 4 GiB-aligned guest image; call before anything touches g_mem. */
void igi1vm_guest_mapping_init(void);
uintptr_t igi1vm_guest_stack_top(void);
uint32_t igi1vm_guest_stack_base(void);
void *igi1vm_host_pointer(const void *pointer);

/* Switch the C stack into the image's stack region and call entry(argc, argv). */
void igi1vm_switch_stack(uintptr_t stack_top, int (*entry)(int, char **),
                          int argc, char **argv);

/* Guest image side of the static recovered data. */
void igi1vm_guest_data_init(void);

/* Recovered initialisers, called once by igi1vm_init(). */
void igi1vm_start_recovered_runtime(void);

/* The last error text produced by a recovered log/error routine. */
const char *igi1vm_last_recovered_error(void);
void igi1vm_clear_recovered_error(void);

/* Fatal path out of a recovered body (Error_Show), used by the command layer. */
extern jmp_buf igi1vm_fatal_jump;
extern int igi1vm_fatal_jump_armed;

/* Host-side file helpers used by the command layer and the host shims. */
const char *igi1vm_path_translate(const char *game_path, char *buffer,
                                   size_t buffer_size);

/* Translate a guest path pointer through igi1vm_host_pointer and
 * igi1vm_path_translate. */
const char *igi1vm_resolve_host_path(const void *pointer, char *buffer,
                                      size_t buffer_size);

/* Tool-layer helpers shared by the command implementations. */
int run_on_guest_stack(int (*body)(void *), void *context);
void prepare_command(void);
const char *game_path(const char *host_path, char *buffer, size_t buffer_size);
void replace_extension(const char *path, const char *extension, char *output,
                       size_t output_size);
void *guest_text(const char *host_path);
uint32_t read_u32(const uint8_t *bytes, size_t offset);
uint32_t instruction_length(const uint8_t *code, uint32_t pc, uint32_t code_size);

/* Detach the live VM session, if any, before a command resets the guest heap. */
void vm_session_detach(void);

/* Flush and close any host file handles left open by a recovered command. */
void igi1vm_close_host_files(void);

/* Sandbox host for script-native calls (shim/script_runtime.c).  In stub mode
 * every identifier in the loaded image is answered by a labelled C test stub
 * that logs the call name, arguments and return value; in hybrid mode only
 * names with a recovered native address are registered. */
void igi1vm_script_runtime_reset(void);
void igi1vm_script_runtime_configure(const char *mode);
const char *igi1vm_script_runtime_mode(void);
int igi1vm_script_runtime_is_stub(void);
void igi1vm_script_runtime_register_image(const char *qvm_path);
uint32_t *igi1vm_script_native_dispatch(uint32_t handler, uint32_t *result_words,
                                        uint32_t stack_pointer,
                                        const int32_t *call_arguments,
                                        uint32_t vm_guest,
                                        uint32_t argument_table_guest);

/* Hybrid dispatch to the original US retail IGI.EXE script natives. */
int igi1vm_hybrid_ensure_started(void);
int igi1vm_hybrid_is_game_address(uint32_t address);
int igi1vm_hybrid_call_script_native(uint32_t handler, uint32_t *out_words,
                                     uint32_t data, void *args);
int igi1vm_script_native_call_count(void);
const char *igi1vm_script_runtime_unresolved(void);

#include "igi1vm_ini.h"

#endif
