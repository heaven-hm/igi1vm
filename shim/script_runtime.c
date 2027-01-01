/*
 * Sandbox host for script-native calls in the standalone QVM VM.
 *
 * A script `CALL <name>` resolves `<name>` in the script symbol table and
 * invokes the native registered under it.  Outside the game those natives do
 * not exist, so this host answers them for the sandbox:
 *
 *   mode = stub    every identifier in the loaded image is registered as a
 *                  script native whose handler is a generated C TEST STUB.
 *                  The stub is not a game native: it evaluates the argument
 *                  records the script passed, logs the call (name, arguments
 *                  and return value) and answers with zero.
 *   mode = hybrid  script natives are resolved from the retail IGI.EXE via
 *                  libunicorn when IGI_GAME_PATH/IGI_EXE is available, with
 *                  recovered native addresses as the fallback.
 *
 * Every stub call is logged as one complete stderr line:
 *   stub-test: <name> argc=<n> arg0=<value> arg1=<value> ... -> ret=<value>
 */
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "igi.h"
#include "error.h"
#include "qtask.h"
#include "igi1vm_internal.h"

#define IGI1VM_STUB_HANDLER_BASE 0x5a000000u
#define IGI1VM_MAX_SCRIPT_NATIVES 4096
#define IGI1VM_UNRESOLVED_CHARS 4096

typedef struct igi1vm_script_native {
    char name[192];
    uint32_t handler;
} igi1vm_script_native;

static igi1vm_script_native script_natives[IGI1VM_MAX_SCRIPT_NATIVES];
static int script_native_count;
static int stub_mode = 1;
static int stub_call_count;
static char unresolved_names[IGI1VM_UNRESOLVED_CHARS];
static char mode_name[16] = "stub";
static uint32_t stub_result[6];

/* ---- small dynamic text buffer for one complete log line ---------------- */

typedef struct log_line {
    char *data;
    size_t length;
    size_t capacity;
} log_line;

static void log_line_append(log_line *line, const char *text)
{
    size_t extra = strlen(text);
    if (line->length + extra + 1 > line->capacity) {
        size_t capacity = line->capacity ? line->capacity : 256;
        while (capacity < line->length + extra + 1)
            capacity *= 2;
        char *grown = (char *)realloc(line->data, capacity);
        if (grown == NULL)
            return;
        line->data = grown;
        line->capacity = capacity;
    }
    memcpy(line->data + line->length, text, extra);
    line->length += extra;
    line->data[line->length] = '\0';
}

static void log_line_format(log_line *line, const char *format, ...)
{
    char chunk[512];
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(chunk, sizeof chunk, format, arguments);
    va_end(arguments);
    log_line_append(line, chunk);
}

/* ---- runtime state ------------------------------------------------------ */

void igi1vm_script_runtime_reset(void)
{
    script_native_count = 0;
    stub_call_count = 0;
    unresolved_names[0] = '\0';
    /* The recovered Script symbol table lives in the guest heap; the command
       prologue restores the heap arena, which frees any symbols added by the
       previous image.  Recreate the table so its buckets never point at the
       freed nodes of an earlier VM session. */
    Script_InitSymbols();
}

void igi1vm_script_runtime_configure(const char *mode)
{
    if (mode == NULL || mode[0] == '\0')
        return;
    snprintf(mode_name, sizeof mode_name, "%s", mode);
    stub_mode = strcmp(mode, "stub") == 0;
}

const char *igi1vm_script_runtime_mode(void)
{
    return mode_name;
}

int igi1vm_script_runtime_is_stub(void)
{
    return stub_mode;
}

int igi1vm_script_native_call_count(void)
{
    return stub_call_count;
}

const char *igi1vm_script_runtime_unresolved(void)
{
    return unresolved_names;
}


/* ---- image identifiers -> script symbol table --------------------------- */

static uint32_t read_u32_bounded(const uint8_t *bytes, size_t length,
                                 size_t offset)
{
    if (offset + 4 > length)
        return 0;
    return read_u32(bytes, offset);
}

static void register_script_symbol(const char *name, uint32_t handler,
                                   int is_function)
{
    uint32_t table_address = globalData_00a43e88;
    if (table_address == 0)
        return;
    uint32_t name_address = guest_strdup(name);
    ScriptSymbol *existing = NULL;
    Script_FindSymbol((const char *)(uintptr_t)name_address, &existing);
    if (existing != NULL)
        return;
    /* The recovered ScriptSymbol is a 0x1c-byte guest record with 32-bit
       fields: kind, type, dynamic, size, handler, name, data.  Kind 1 is a
       function the CALL instruction invokes; kind 0 is a value whose handler
       supplies the number. */
    uint32_t symbol_address = guest_alloc(0x1cu, 4);
    uint32_t *symbol = (uint32_t *)(g_mem + symbol_address);
    symbol[0] = is_function ? 1u : 0u;
    symbol[1] = is_function ? 0u : 1u; /* integer result */
    symbol[2] = 0; /* dynamic */
    symbol[3] = is_function ? 0u : 4u; /* declared size */
    symbol[4] = handler;
    symbol[6] = is_function ? 0u : guest_alloc(4u, 4u); /* storage for ASSIGN */
    char *resolved_name = SymbolTable_Add(
        (SymbolTable *)(uintptr_t)table_address,
        (const char *)(uintptr_t)name_address,
        (void *)(uintptr_t)symbol_address);
    symbol[5] = (uint32_t)igi_guest_addr(resolved_name);
}

/* Mark the identifier indices a CALL instruction invokes.  The bytecode
 * pushes a symbol and then executes CALL, so the instruction before the CALL
 * opcode (0x18) is the PUSHII* that names the callee. */
static void mark_call_targets(const uint8_t *bytes, size_t length,
                              uint8_t *is_function, uint32_t identifier_count)
{
    uint32_t code_offset = read_u32_bounded(bytes, length, 0x2c);
    uint32_t code_size = read_u32_bounded(bytes, length, 0x30);
    if (code_offset + code_size > length || code_size == 0)
        return;
    const uint8_t *code = bytes + code_offset;
    for (uint32_t position = 1; position < code_size; position++) {
        if (code[position] != 0x18)
            continue;
        uint32_t index = 0;
        int found = 0;
        if (position >= 2 &&
            (code[position - 2] == 0x09 || code[position - 2] == 0x0d)) {
            index = code[position - 1];
            found = 1;
        } else if (position >= 3 &&
                   (code[position - 3] == 0x0a || code[position - 3] == 0x0e)) {
            index = (uint32_t)code[position - 2] |
                    ((uint32_t)code[position - 1] << 8);
            found = 1;
        } else if (position >= 5 &&
                   (code[position - 5] == 0x08 || code[position - 5] == 0x0c)) {
            index = (uint32_t)code[position - 4] |
                    ((uint32_t)code[position - 3] << 8) |
                    ((uint32_t)code[position - 2] << 16) |
                    ((uint32_t)code[position - 1] << 24);
            found = 1;
        }
        if (found && index < identifier_count)
            is_function[index] = 1;
    }
}

static int already_registered(const char *name)
{
    for (int index = 0; index < script_native_count; index++)
        if (strcmp(script_natives[index].name, name) == 0)
            return 1;
    return 0;
}

static int script_symbol_exists(const char *name)
{
    static uint32_t name_address;
    if (name_address == 0u)
        name_address = guest_alloc(256u, 1u);
    uint32_t length = (uint32_t)strlen(name) + 1u;
    if (length > 256u)
        length = 256u;
    memcpy(g_mem + name_address, name, length);
    g_mem[name_address + length - 1u] = '\0';
    ScriptSymbol *symbol = NULL;
    const char *resolved =
        Script_FindSymbol((const char *)(uintptr_t)name_address, &symbol);
    if (getenv("IGI1VM_HYBRID_TRACE") != NULL && strncmp(name, "TASKTYPE", 8) == 0)
        fprintf(stderr, "symbol-exists %s: resolved=%p symbol=%p\n", name,
                (const void *)resolved, (const void *)symbol);
    return resolved != NULL && symbol != NULL;
}

void igi1vm_script_runtime_register_image(const char *qvm_path)
{
    size_t length = 0;
    char error[256] = "";
    uint8_t *bytes = (uint8_t *)read_entire_file(qvm_path, &length, error,
                                                 sizeof error);
    if (bytes == NULL)
        return;
    if (length < 0x3c || memcmp(bytes, "LOOP", 4) != 0) {
        free(bytes);
        return;
    }
    int hybrid_mode = !stub_mode;
    if (hybrid_mode)
        (void)igi1vm_hybrid_ensure_started();
    uint32_t offsets_offset = read_u32_bounded(bytes, length, 0x0c);
    uint32_t text_offset = read_u32_bounded(bytes, length, 0x10);
    uint32_t table_size = read_u32_bounded(bytes, length, 0x14);
    uint32_t count = table_size / 4u;
    if (count > IGI1VM_MAX_SCRIPT_NATIVES)
        count = IGI1VM_MAX_SCRIPT_NATIVES;
    uint8_t *is_function_map = (uint8_t *)calloc(count + 1u, 1);
    if (is_function_map != NULL)
        mark_call_targets(bytes, length, is_function_map, count);
    for (uint32_t index = 0; index < count; index++) {
        size_t entry = (size_t)offsets_offset + (size_t)index * 4u;
        if (entry + 4 > length)
            break;
        uint32_t string_offset = read_u32_bounded(bytes, length, entry);
        size_t name_position = (size_t)text_offset + string_offset;
        if (name_position >= length)
            continue;
        const char *name = (const char *)(bytes + name_position);
        size_t name_length = strnlen(name, length - name_position);
        if (name_length == 0 || name_length >= 190)
            continue;
        if (already_registered(name))
            continue;
        if (script_native_count >= IGI1VM_MAX_SCRIPT_NATIVES)
            break;
        uint32_t handler = 0;
        if (stub_mode) {
            handler = IGI1VM_STUB_HANDLER_BASE + (uint32_t)script_native_count;
        } else if (hybrid_mode && script_symbol_exists(name)) {
            continue;
        } else {
            handler = igi1vm_lookup_symbol(name);
            if (handler == 0u) {
                size_t used = strlen(unresolved_names);
                snprintf(unresolved_names + used,
                         sizeof unresolved_names - used, "%s%s",
                         used ? ", " : "", name);
                continue;
            }
        }
        snprintf(script_natives[script_native_count].name,
                 sizeof script_natives[script_native_count].name, "%s", name);
        script_natives[script_native_count].handler = handler;
        int is_function = is_function_map != NULL && is_function_map[index];
        register_script_symbol(script_natives[script_native_count].name, handler,
                               is_function);
        script_native_count++;
    }
    free(is_function_map);
    free(bytes);
}

/* ---- stub argument evaluation ------------------------------------------- */

/* Each CALL argument record is a code offset; running the VM from that offset
 * evaluates the expression and leaves its value on top of the operand stack. */
static int evaluate_argument(uint32_t vm_guest, uint32_t table_guest, int index,
                             char *text, size_t text_size)
{
    uint32_t *vm = (uint32_t *)igi_ptr((uintptr_t)vm_guest);
    const uint32_t *argument_table =
        (const uint32_t *)igi_ptr((uintptr_t)table_guest);
    if (vm == NULL || argument_table == NULL)
        return 0;
    uint32_t saved_pc = vm[5];
    uint32_t saved_sp = vm[6];
    uint32_t saved_tsp = vm[7];
    uint32_t saved_error = vm[8];
    uint32_t saved_stop = vm[11];
    vm[5] = argument_table[index];
    Qvm_Execute((Qvm *)(uintptr_t)vm);
    int ok = 0;
    if (vm[8] == 0 && vm[7] < saved_tsp) {
        uint32_t *types = (uint32_t *)igi_ptr((uintptr_t)vm[10]);
        uint32_t *stack = (uint32_t *)igi_ptr((uintptr_t)vm[9]);
        uint32_t tag = types[vm[7]];
        uint32_t value = stack[vm[6]];
        if (tag == 3) {
            snprintf(text, text_size, "\"%.200s\"",
                     (const char *)(stack + vm[6] + 1u));
        } else if (tag == 2) {
            float real = 0.0f;
            memcpy(&real, &value, sizeof real);
            snprintf(text, text_size, "%.9g", (double)real);
        } else {
            snprintf(text, text_size, "%d", (int)value);
        }
        ok = 1;
    }
    vm[5] = saved_pc;
    vm[6] = saved_sp;
    vm[7] = saved_tsp;
    vm[8] = saved_error;
    vm[11] = saved_stop;
    return ok;
}

/* ---- stub dispatch ------------------------------------------------------ */

static uint32_t *dispatch_stub(uint32_t handler, uint32_t *result_words,
                               int argument_count, uint32_t vm_guest,
                               uint32_t table_guest)
{
    memset(stub_result, 0, sizeof stub_result);
    memset(result_words, 0, 6 * sizeof(uint32_t));
    const char *name = "?";
    uint32_t index = handler - IGI1VM_STUB_HANDLER_BASE;
    if (index < (uint32_t)script_native_count)
        name = script_natives[index].name;

    /* Evaluate the arguments before building the line so nested stub calls
       cannot interleave with this one on stderr. */
    log_line line = { NULL, 0, 0 };
    log_line_format(&line, "stub-test: %s argc=%d", name, argument_count);
    for (int arg = 0; arg < argument_count && arg < 256; arg++) {
        char text[256];
        if (evaluate_argument(vm_guest, table_guest, arg, text, sizeof text))
            log_line_format(&line, " arg%d=%s", arg, text);
    }
    log_line_format(&line, " -> ret=%d\n", (int)stub_result[0]);
    if (line.data != NULL) {
        fputs(line.data, stderr);
        free(line.data);
    }
    stub_call_count++;
    return stub_result;
}

uint32_t *igi1vm_script_native_dispatch(uint32_t handler, uint32_t *result_words,
                                        uint32_t stack_pointer,
                                        const int32_t *call_arguments,
                                        uint32_t vm_guest,
                                        uint32_t argument_table_guest)
{
    if (handler >= IGI1VM_STUB_HANDLER_BASE) {
        int argument_count = call_arguments != NULL ? call_arguments[0] : 0;
        return dispatch_stub(handler, result_words, argument_count, vm_guest,
                             argument_table_guest);
    }
    if (igi1vm_hybrid_is_game_address(handler)) {
        if (igi1vm_hybrid_call_script_native(handler, result_words,
                                             stack_pointer,
                                             (void *)call_arguments))
            return result_words;
        Error_Show("hybrid script native 0x%08X failed", handler);
    }
    /* Fallback to a recovered C implementation for the same retail address. */
    uintptr_t native_arguments[3] = {
        (uintptr_t)result_words,
        (uintptr_t)stack_pointer,
        (uintptr_t)call_arguments,
    };
    uint32_t returned = igi1vm_call_recovered(handler, 3u, native_arguments);
    if (returned != 0u)
        return (uint32_t *)igi_ptr((uintptr_t)returned);
    memset(stub_result, 0, sizeof stub_result);
    return stub_result;
}
