/*
 * Command layer: the public API that compiles, decompiles, runs and inspects
 * QVM scripts through the recovered Project I.G.I. (2000) natives.
 */
#include <errno.h>
#include <setjmp.h>
#include <strings.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "igi.h"
#include "igi1vm.h"
#include "igi1vm_internal.h"

static const char *PRODUCT_BANNER =
    "igi1vm " IGI1VM_VERSION_DEFINED_STRING " - Project I.G.I. (2000) QVM tool";

const char *igi1vm_version(void)
{
    return IGI1VM_VERSION_DEFINED_STRING;
}

const char *igi1vm_banner(void)
{
    return PRODUCT_BANNER;
}

const char *igi1vm_description(void)
{
    return
        "Standalone assembler, disassembler and VM for Project I.G.I. (2000) QVM\n"
        "scripts, built from the original game's own recovered source code with\n"
        "native addresses (retail IGI.EXE v1.0, SHA-256\n"
        "dea34892d417715873ea61d7b2ba5556655f1ad65385148104348146f9679915a01):\n"
        "  QvmAsm_Assemble  0x004BB270  QVM assembly text -> .qvm binary\n"
        "  QvmDis_*         0x004C10E0  .qvm binary -> QVM assembly text\n"
        "  Qvm_Load/Run     0x004BD220  QVM loader and bytecode interpreter\n"
        "  Qvm_DumpStack    0x004BC960  VM error stack dump\n"
        "  Script_Load/Compile/Run  0x004B80B0 / 0x004B8410 / 0x004B85B0\n"
        "plus the qtask/script lexer, parser, assembler and VM handlers they call.";
}

jmp_buf igi1vm_fatal_jump;
int igi1vm_fatal_jump_armed;

static int runtime_initialised;
static uint32_t heap_mark_after_init;

/* ---- small helpers ------------------------------------------------------ */

void set_error(char *buffer, size_t size, const char *format, ...)
{
    if (buffer == NULL || size == 0)
        return;
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(buffer, size, format, arguments);
    va_end(arguments);
}

void *read_entire_file(const char *path, size_t *length, char *error,
                       size_t error_size)
{
    FILE *stream = fopen(path, "rb");
    if (stream == NULL) {
        set_error(error, error_size, "cannot open '%s': %s", path,
                  strerror(errno));
        return NULL;
    }
    if (fseek(stream, 0, SEEK_END) != 0) {
        set_error(error, error_size, "cannot seek '%s'", path);
        fclose(stream);
        return NULL;
    }
    long size = ftell(stream);
    if (size < 0) {
        set_error(error, error_size, "cannot measure '%s'", path);
        fclose(stream);
        return NULL;
    }
    rewind(stream);
    uint8_t *bytes = (uint8_t *)malloc((size_t)size + 1u);
    if (bytes == NULL) {
        set_error(error, error_size, "out of memory reading '%s'", path);
        fclose(stream);
        return NULL;
    }
    size_t got = fread(bytes, 1, (size_t)size, stream);
    fclose(stream);
    if (got != (size_t)size) {
        set_error(error, error_size, "short read on '%s'", path);
        free(bytes);
        return NULL;
    }
    bytes[got] = 0;
    if (length != NULL)
        *length = got;
    return bytes;
}

static const char *game_path(const char *host_path, char *buffer,
                             size_t buffer_size)
{
    if (host_path == NULL)
        return NULL;
    if (strncasecmp(host_path, "LOCAL:", 6) == 0 ||
        strncasecmp(host_path, "RESOURCE:", 9) == 0)
        snprintf(buffer, buffer_size, "%s", host_path);
    else
        snprintf(buffer, buffer_size, "LOCAL:%s", host_path);
    return buffer;
}

static void replace_extension(const char *path, const char *extension,
                              char *output, size_t output_size)
{
    const char *slash = strrchr(path, '/');
    const char *backslash = strrchr(path, '\\');
    const char *base = slash > backslash ? slash : backslash;
    const char *dot = strrchr(path, '.');
    if (dot == NULL || (base != NULL && dot < base)) {
        snprintf(output, output_size, "%s%s", path, extension);
        return;
    }
    size_t prefix = (size_t)(dot - path);
    snprintf(output, output_size, "%.*s%s", (int)prefix, path, extension);
}

/* Guest image pointers handed to the recovered natives. */
static void *guest_text(const char *host_path)
{
    return igi_ptr(guest_strdup(host_path));
}

/* ---- stack-switch wrapper ---------------------------------------------- */

extern int igi1vm_call_on_guest_stack(uintptr_t stack_top,
                                       int (*body)(void *), void *context);

static int run_on_guest_stack(int (*body)(void *), void *context)
{
    igi1vm_guest_mapping_init();
    if (getenv("IGI1VM_HOST_STACK") != NULL)
        return body(context);
    return igi1vm_call_on_guest_stack(igi1vm_guest_stack_top(), body, context);
}

/* ---- initialisation ----------------------------------------------------- */

static int initialise_recovered_runtime(void *ignored)
{
    (void)ignored;
    igi1vm_guest_data_init();
    igi1vm_clear_recovered_error();
    igi1vm_start_recovered_runtime();
    igi1vm_heap_arena_mark(&heap_mark_after_init);
    return 0;
}

igi1vm_status igi1vm_init(void)
{
    if (runtime_initialised)
        return IGI1VM_OK;
    if (run_on_guest_stack(initialise_recovered_runtime, NULL) != 0)
        return IGI1VM_ERROR_INTERNAL;
    runtime_initialised = 1;
    return IGI1VM_OK;
}

static void prepare_command(void)
{
    if (runtime_initialised)
        igi1vm_heap_arena_restore(heap_mark_after_init);
    igi1vm_clear_recovered_error();
    igi1vm_fatal_jump_armed = 1;
}

/* ---- compile ------------------------------------------------------------ */

typedef struct compile_request {
    const char *input_text_path;
    const char *output_qvm_path;
    char *error_message;
    size_t error_message_size;
    igi1vm_status status;
} compile_request;

static int compile_on_guest_stack(void *argument)
{
    compile_request *request = (compile_request *)argument;
    prepare_command();

    char output_path[1024];
    if (request->output_qvm_path != NULL)
        snprintf(output_path, sizeof output_path, "%s", request->output_qvm_path);
    else
        replace_extension(request->input_text_path, ".qvm", output_path,
                          sizeof output_path);

    char input_game_path[1024];
    char output_game_path[1024];
    game_path(request->input_text_path, input_game_path, sizeof input_game_path);
    game_path(output_path, output_game_path, sizeof output_game_path);

    const char *input_guest = (const char *)guest_text(input_game_path);
    const char *output_guest = (const char *)guest_text(output_game_path);

    if (setjmp(igi1vm_fatal_jump) != 0) {
        set_error(request->error_message, request->error_message_size, "%s",
                  igi1vm_last_recovered_error());
        request->status = IGI1VM_ERROR_COMPILE;
        igi1vm_fatal_jump_armed = 0;
        return 0;
    }

    int errors = QvmAsm_Assemble(output_guest, input_guest);
    igi1vm_fatal_jump_armed = 0;
    if (errors != 0) {
        const char *detail = igi1vm_last_recovered_error();
        set_error(request->error_message, request->error_message_size,
                  "assembler failed (%d error%s)%s%s", errors,
                  errors == 1 ? "" : "s", detail[0] ? ": " : "", detail);
        request->status = IGI1VM_ERROR_COMPILE;
        return 0;
    }
    request->status = IGI1VM_OK;
    return 0;
}

igi1vm_status igi1vm_compile(const char *input_text_path,
                               const char *output_qvm_path,
                               char *error_message, size_t error_message_size)
{
    if (input_text_path == NULL) {
        set_error(error_message, error_message_size, "no input file given");
        return IGI1VM_ERROR_ARGUMENT;
    }
    if (igi1vm_init() != IGI1VM_OK)
        return IGI1VM_ERROR_INTERNAL;
    compile_request request = {
        input_text_path, output_qvm_path, error_message, error_message_size,
        IGI1VM_ERROR_INTERNAL,
    };
    run_on_guest_stack(compile_on_guest_stack, &request);
    return request.status;
}

/* ---- decompile ---------------------------------------------------------- */

typedef struct decompile_request {
    const char *input_qvm_path;
    const char *output_text_path;
    int include_offsets;
    char *error_message;
    size_t error_message_size;
    igi1vm_status status;
} decompile_request;

/* The recovered QvmDis handlers write their operand through File_Write.  A
 * disassembly line is "<pc>  <mnemonic>[ <operand>]\r\n"; only the operand
 * handlers append the newline, so plain opcodes are not padded. */
static int opcode_has_operand(int opcode)
{
    switch (opcode) {
    case 2: case 3: case 4: case 5:
    case 8: case 9: case 10: case 11: case 12: case 13: case 14:
    case 0x14: case 0x15: case 0x16: case 0x18:
        return 1;
    default:
        return 0;
    }
}

static int decompile_on_guest_stack(void *argument)
{
    decompile_request *request = (decompile_request *)argument;
    prepare_command();

    char output_path[1024];
    if (request->output_text_path != NULL)
        snprintf(output_path, sizeof output_path, "%s", request->output_text_path);
    else
        replace_extension(request->input_qvm_path, ".qas", output_path,
                          sizeof output_path);

    char input_game_path[1024];
    char output_game_path[1024];
    game_path(request->input_qvm_path, input_game_path, sizeof input_game_path);
    game_path(output_path, output_game_path, sizeof output_game_path);

    const char *input_guest = (const char *)guest_text(input_game_path);
    const char *output_guest = (const char *)guest_text(output_game_path);
    const char *write_mode = (const char *)guest_text("wb");

    if (setjmp(igi1vm_fatal_jump) != 0) {
        set_error(request->error_message, request->error_message_size, "%s",
                  igi1vm_last_recovered_error());
        request->status = IGI1VM_ERROR_DECOMPILE;
        igi1vm_fatal_jump_armed = 0;
        return 0;
    }

    Qvm *image = Qvm_Load(input_guest, 0, 0);
    if (image == NULL) {
        igi1vm_fatal_jump_armed = 0;
        set_error(request->error_message, request->error_message_size,
                  "'%s' is not a loadable QVM image", request->input_qvm_path);
        request->status = IGI1VM_ERROR_DECOMPILE;
        return 0;
    }

    QvmDis_RegisterOps();
    /* The retail disassembler formats floats with "%f" (six decimals), which
       loses the low bits of a float on the assemble round trip.  Use the
       shortest representation that still round-trips: nine significant digits. */
    memcpy(g_mem + 0x00547EB0u, "%#.9g\n", 7);

    /* Qvm structs keep 32-bit guest pointers; work on the guest words
       directly and copy the leading code/table words into an image record
       laid out the way the qasm disassembler reads it. */
    uint32_t qvm_address = (uint32_t)(uintptr_t)image;
    uint32_t code_address = *(uint32_t *)(g_mem + qvm_address);
    int32_t code_size = *(int32_t *)(g_mem + qvm_address + 4u);
    uint32_t image_address = guest_alloc(0x60u, 4);
    memcpy(g_mem + image_address, g_mem + qvm_address, 0x60u);

    int32_t *output_file = File_Open_004B1510((char *)output_guest,
                                              (uint32_t)(uintptr_t)write_mode);
    if (output_file == NULL) {
        igi1vm_fatal_jump_armed = 0;
        set_error(request->error_message, request->error_message_size,
                  "cannot open '%s' for writing", output_path);
        request->status = IGI1VM_ERROR_IO;
        return 0;
    }

    uint32_t disassembler[3] = { (uint32_t)(uintptr_t)output_file, 0u, 0u };
    char *name_buffer = (char *)(g_mem + guest_alloc(64u, 4));
    int32_t errors = 0;
    while ((int32_t)disassembler[2] < code_size) {
        uint32_t pc = disassembler[2];
        int opcode = g_mem[code_address + pc];
        if (opcode > 0x30) {
            set_error(request->error_message, request->error_message_size,
                      "invalid opcode 0x%02X at 0x%08X", opcode, pc);
            errors = 1;
            break;
        }
        if (request->include_offsets) {
            char prefix[32];
            int prefix_length = snprintf(prefix, sizeof prefix, "%08X  ", pc);
            File_Write(output_file, prefix, prefix_length);
        }
        Qvm_OpName(name_buffer, image, (unsigned)opcode);
        size_t name_length = strlen(name_buffer);
        if (opcode_has_operand(opcode)) {
            char padded[64];
            int padded_length = snprintf(padded, sizeof padded, "%-11s", name_buffer);
            if (padded_length < 0)
                padded_length = 0;
            File_Write(output_file, padded, padded_length);
        } else {
            File_Write(output_file, name_buffer, (int)name_length);
        }
        uint32_t previous_pc = disassembler[2];
        Qvm_CallHandler(opcode, 3, disassembler, (void *)(uintptr_t)image_address);
        if (disassembler[2] == previous_pc) {
            set_error(request->error_message, request->error_message_size,
                      "no handler advanced the program counter at 0x%08X", pc);
            errors = 1;
            break;
        }
    }
    File_Close(output_file);
    igi1vm_fatal_jump_armed = 0;
    if (errors != 0) {
        request->status = IGI1VM_ERROR_DECOMPILE;
        return 0;
    }
    request->status = IGI1VM_OK;
    return 0;
}

igi1vm_status igi1vm_decompile(const char *input_qvm_path,
                               const char *output_text_path,
                               int include_offsets,
                               char *error_message, size_t error_message_size)
{
    if (input_qvm_path == NULL) {
        set_error(error_message, error_message_size, "no input file given");
        return IGI1VM_ERROR_ARGUMENT;
    }
    if (igi1vm_init() != IGI1VM_OK)
        return IGI1VM_ERROR_INTERNAL;
    decompile_request request = {
        input_qvm_path, output_text_path, include_offsets, error_message,
        error_message_size, IGI1VM_ERROR_INTERNAL,
    };
    run_on_guest_stack(decompile_on_guest_stack, &request);
    return request.status;
}

/* ---- run ---------------------------------------------------------------- */

typedef struct run_request {
    const char *input_qvm_path;
    char *error_message;
    size_t error_message_size;
    int32_t error_code;
    igi1vm_status status;
} run_request;

static int execute_on_guest_stack(void *argument)
{
    run_request *request = (run_request *)argument;
    prepare_command();

    char input_game_path[1024];
    game_path(request->input_qvm_path, input_game_path, sizeof input_game_path);
    const char *input_guest = (const char *)guest_text(input_game_path);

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

igi1vm_status igi1vm_run(const char *input_qvm_path,
                           char *error_message, size_t error_message_size)
{
    if (input_qvm_path == NULL) {
        set_error(error_message, error_message_size, "no input file given");
        return IGI1VM_ERROR_ARGUMENT;
    }
    if (igi1vm_init() != IGI1VM_OK)
        return IGI1VM_ERROR_INTERNAL;
    run_request request = {
        input_qvm_path, error_message, error_message_size, 0,
        IGI1VM_ERROR_INTERNAL,
    };
    run_on_guest_stack(execute_on_guest_stack, &request);
    return request.status;
}

/* ---- inspect ------------------------------------------------------------ */

static uint32_t read_u32(const uint8_t *bytes, size_t offset)
{
    return (uint32_t)bytes[offset] | ((uint32_t)bytes[offset + 1] << 8) |
           ((uint32_t)bytes[offset + 2] << 16) |
           ((uint32_t)bytes[offset + 3] << 24);
}

static void print_table(FILE *stream, const uint8_t *bytes, size_t length,
                        const char *label, uint32_t offsets_at, uint32_t size_at,
                        uint32_t text_at, uint32_t text_size_at)
{
    if ((size_t)offsets_at + 4 > length || (size_t)size_at + 4 > length)
        return;
    uint32_t offsets = read_u32(bytes, offsets_at);
    uint32_t size = read_u32(bytes, size_at);
    uint32_t text = read_u32(bytes, text_at);
    uint32_t text_size = read_u32(bytes, text_size_at);
    uint32_t count = size / 4;
    fprintf(stream, "  %s table: offsets=%u (%u bytes, %u entries), text=%u (%u bytes)\n",
            label, offsets, size, count, text, text_size);
    if ((size_t)offsets + size <= length && (size_t)text + text_size <= length) {
        for (uint32_t index = 0; index < count; index++) {
            uint32_t string_offset = read_u32(bytes, offsets + index * 4);
            if (string_offset >= text_size)
                continue;
            const uint8_t *start = bytes + text + string_offset;
            size_t max_length = text_size - string_offset;
            size_t printable = 0;
            while (printable < max_length && start[printable] != '\0')
                printable++;
            fprintf(stream, "    [%2u] %.*s\n", index, (int)printable, start);
        }
    }
}

igi1vm_status igi1vm_inspect(const char *input_qvm_path,
                               char *error_message, size_t error_message_size)
{
    if (input_qvm_path == NULL) {
        set_error(error_message, error_message_size, "no input file given");
        return IGI1VM_ERROR_ARGUMENT;
    }
    size_t length = 0;
    uint8_t *bytes = (uint8_t *)read_entire_file(input_qvm_path, &length,
                                                 error_message, error_message_size);
    if (bytes == NULL)
        return IGI1VM_ERROR_IO;
    if (length < 60 || memcmp(bytes, "LOOP", 4) != 0) {
        free(bytes);
        set_error(error_message, error_message_size,
                  "'%s' is not a QVM image (expected LOOP header)",
                  input_qvm_path);
        return IGI1VM_ERROR_ARGUMENT;
    }
    uint32_t major = read_u32(bytes, 4);
    uint32_t minor = read_u32(bytes, 8);
    uint32_t sz_itable = read_u32(bytes, 0x14);
    uint32_t sz_ivalue = read_u32(bytes, 0x18);
    uint32_t sz_stable = read_u32(bytes, 0x24);
    uint32_t sz_svalue = read_u32(bytes, 0x28);
    uint32_t of_ctable = read_u32(bytes, 0x2c);
    uint32_t sz_ctable = read_u32(bytes, 0x30);

    printf("QVM image: %s\n", input_qvm_path);
    printf("  file size: %zu bytes\n", length);
    printf("  header: %.*s version %u.%u\n", 4, (const char *)bytes, major, minor);
    printf("  code: offset=%u size=%u\n", of_ctable, sz_ctable);
    printf("  identifier data: offsets=%u bytes, text=%u bytes\n",
           sz_itable, sz_ivalue);
    printf("  string data: offsets=%u bytes, text=%u bytes\n",
           sz_stable, sz_svalue);
    print_table(stdout, bytes, length, "identifier", 0x0c, 0x14, 0x10, 0x18);
    print_table(stdout, bytes, length, "string", 0x18, 0x24, 0x20, 0x28);

    if ((size_t)of_ctable + sz_ctable <= length) {
        uint32_t instruction_count = 0;
        const uint8_t *code = bytes + of_ctable;
        uint32_t pc = 0;
        while (pc < sz_ctable && code[pc] <= 0x30) {
            instruction_count++;
            uint8_t opcode = code[pc];
            uint32_t step = 1;
            switch (opcode) {
            case 2: case 5: case 0xb: case 0xc: case 0xd: case 0xe:
            case 0x14: case 0x15: case 0x16:
                step = 5; break;
            case 3: case 9: step = 2; break;
            case 4: case 0xa: step = 3; break;
            case 8: step = 5; break;
            case 0x18:
                if (pc + 5 > sz_ctable) { step = sz_ctable - pc; break; }
                step = 5 + 4 * read_u32(code, (size_t)pc + 1);
                break;
            default: step = 1; break;
            }
            if (step == 0 || pc + step > sz_ctable)
                break;
            pc += step;
        }
        printf("  instructions: %u (decoded %u of %u bytes)\n",
               instruction_count, pc, sz_ctable);
    }
    free(bytes);
    return IGI1VM_OK;
}
