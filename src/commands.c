/*
 * Command layer: the public API that compiles, decompiles, runs and inspects
 * QVM scripts through the recovered Project I.G.I. (2000) natives.
 */
#include <errno.h>
#include <fcntl.h>
#ifndef _WIN32
#include <unistd.h>
#endif
#include <setjmp.h>
#include <strings.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "igi.h"
#include "us_guest_types.h"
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

static uint32_t read_u32(const uint8_t *bytes, size_t offset);
static uint32_t instruction_length(const uint8_t *code, uint32_t pc, uint32_t code_size);
static void vm_session_detach(void);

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
#ifdef _WIN32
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
#else
    int handle = open(path, O_RDONLY);
    if (handle < 0) {
        set_error(error, error_size, "cannot open '%s': %s", path,
                  strerror(errno));
        return NULL;
    }
    off_t size = lseek(handle, 0, SEEK_END);
    if (size < 0) {
        set_error(error, error_size, "cannot measure '%s'", path);
        close(handle);
        return NULL;
    }
    lseek(handle, 0, SEEK_SET);
    uint8_t *bytes = (uint8_t *)malloc((size_t)size + 1u);
    if (bytes == NULL) {
        set_error(error, error_size, "out of memory reading '%s'", path);
        close(handle);
        return NULL;
    }
    size_t got = 0;
    while (got < (size_t)size) {
        ssize_t chunk = read(handle, bytes + got, (size_t)size - got);
        if (chunk <= 0) {
            set_error(error, error_size, "short read on '%s'", path);
            close(handle);
            free(bytes);
            return NULL;
        }
        got += (size_t)chunk;
    }
    close(handle);
    bytes[got] = 0;
    if (length != NULL)
        *length = got;
    return bytes;
#endif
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
    vm_session_detach();
    igi1vm_clear_recovered_error();
    igi1vm_fatal_jump_armed = 1;
}

/* Lightweight host-side preflight for the QVM assembly dialect.  The recovered
 * assembler expects well-formed tokens; rejecting malformed text here keeps
 * invalid scripts as clean compile errors instead of faults in the recovered
 * error-recovery path. */
static const char *const qvm_mnemonics[] = {
    "BRK", "NOP", "PUSH", "PUSHB", "PUSHW", "PUSHF", "PUSHA", "PUSHS",
    "PUSHSI", "PUSHSIB", "PUSHSIW", "PUSHI", "PUSHII", "PUSHIIB", "PUSHIIW",
    "PUSH0", "PUSH1", "PUSHM", "POP", "RET", "BRA", "BF", "BT", "JSR",
    "CALL", "ADD", "SUB", "MUL", "DIV", "SHL", "SHR", "AND", "OR", "XOR",
    "LAND", "LOR", "EQ", "NE", "LT", "LE", "GT", "GE", "ASSIGN", "PLUS",
    "MINUS", "INV", "NOT", "BLK", "ILLEGAL"
};

static int mnemonic_takes_operand(const char *mnemonic)
{
    static const char *const with_operand[] = {
        "PUSH", "PUSHB", "PUSHW", "PUSHF", "PUSHA", "PUSHS", "PUSHSI",
        "PUSHSIB", "PUSHSIW", "PUSHI", "PUSHII", "PUSHIIB", "PUSHIIW",
        "BRA", "BF", "BT", "CALL", "BLK"
    };
    for (size_t index = 0; index < sizeof with_operand / sizeof with_operand[0]; index++)
        if (strcasecmp(mnemonic, with_operand[index]) == 0)
            return 1;
    return 0;
}

static int valid_hex_address(const char *text)
{
    if (*text != '@')
        return 0;
    text++;
    if (*text == '\0')
        return 0;
    while (*text != '\0' && *text != ',' && *text != ' ' && *text != '\t' &&
           *text != '\r' && *text != '\n')
        text++;
    return 1;
}

static int validate_qas_text(const char *path, char *error, size_t error_size)
{
    size_t length = 0;
    char *text = (char *)read_entire_file(path, &length, error, error_size);
    if (text == NULL)
        return 0;
    char *cursor = text;
    int line_number = 0;
    while (*cursor != '\0') {
        line_number++;
        char *line = cursor;
        char *newline = strchr(cursor, '\n');
        if (newline != NULL) {
            *newline = '\0';
            cursor = newline + 1;
        } else {
            cursor += strlen(cursor);
        }
        while (*line == ' ' || *line == '\t' || *line == '\r')
            line++;
        char *end = line + strlen(line);
        while (end > line && (end[-1] == '\r' || end[-1] == ' ' || end[-1] == '\t'))
            *--end = '\0';
        if (*line == '\0' || *line == ';' || *line == '#')
            continue;
        char *mnemonic_start = line;
        while (*line != '\0' && *line != ' ' && *line != '\t')
            line++;
        char saved = *line;
        *line = '\0';
        char mnemonic[64];
        snprintf(mnemonic, sizeof mnemonic, "%s", mnemonic_start);
        *line = saved;
        int known = 0;
        for (size_t index = 0; index < sizeof qvm_mnemonics / sizeof qvm_mnemonics[0]; index++)
            if (strcasecmp(mnemonic, qvm_mnemonics[index]) == 0) {
                known = 1;
                break;
            }
        if (!known) {
            set_error(error, error_size, "line %d: unknown mnemonic '%s'",
                      line_number, mnemonic);
            free(text);
            return 0;
        }
        while (*line == ' ' || *line == '\t')
            line++;
        if (mnemonic_takes_operand(mnemonic) && *line == '\0') {
            set_error(error, error_size, "line %d: %s requires an operand",
                      line_number, mnemonic);
            free(text);
            return 0;
        }
        if (strcasecmp(mnemonic, "PUSHS") == 0) {
            if (*line != '"' || strchr(line + 1, '"') == NULL) {
                set_error(error, error_size,
                          "line %d: PUSHS requires a closed quoted string",
                          line_number);
                free(text);
                return 0;
            }
        }
        int in_string = 0;
        for (char *scan = line; *scan != '\0'; scan++) {
            if (*scan == '"') {
                in_string = !in_string;
                continue;
            }
            if (!in_string && *scan == '@' &&
                (scan == line || scan[-1] == ' ' || scan[-1] == '(' ||
                 scan[-1] == ',')) {
                char *token = scan;
                char *token_end = token;
                while (*token_end != '\0' && *token_end != ' ' &&
                       *token_end != ',' && *token_end != ')')
                    token_end++;
                char hold = *token_end;
                *token_end = '\0';
                int looks_hex = strlen(token) > 1;
                for (const char *digit = token + 1; *digit && looks_hex; digit++)
                    if (!((*digit >= '0' && *digit <= '9') ||
                          (*digit >= 'a' && *digit <= 'f') ||
                          (*digit >= 'A' && *digit <= 'F')))
                        looks_hex = 0;
                *token_end = hold;
                if (!looks_hex) {
                    set_error(error, error_size,
                              "line %d: unresolved or invalid label address '%s'",
                              line_number, token);
                    free(text);
                    return 0;
                }
            }
        }
    }
    free(text);
    return 1;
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

    if (!validate_qas_text(request->input_text_path, request->error_message,
                           request->error_message_size)) {
        request->status = IGI1VM_ERROR_COMPILE;
        return 0;
    }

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

    /* The assembler reader allocates its line buffer from the global line
     * size; large game scripts contain CALL records longer than the default. */
    int32_t *reader_line_size = (int32_t *)(g_mem + 0x00A969C4u);
    if (*reader_line_size < (1 << 20))
        *reader_line_size = 1 << 20;
    int errors = QvmAsm_Assemble(output_guest, input_guest);
    igi1vm_close_host_files();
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
    igi1vm_close_host_files();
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

/* ---- run preflight ------------------------------------------------------ */

static int validate_image_for_run(const char *path, char *error,
                                  size_t error_size, int32_t *out_error_code,
                                  int32_t *out_code_size)
{
    size_t length = 0;
    uint8_t *bytes = (uint8_t *)read_entire_file(path, &length, error, error_size);
    if (bytes == NULL)
        return 0;
    if (length < 60 || memcmp(bytes, "LOOP", 4) != 0) {
        free(bytes);
        set_error(error, error_size, "'%s' is not a QVM image (expected LOOP header)",
                  path);
        return 0;
    }
    uint32_t code_offset = read_u32(bytes, 0x2c);
    uint32_t code_size = read_u32(bytes, 0x30);
    if ((size_t)code_offset + code_size > length || code_size == 0) {
        free(bytes);
        set_error(error, error_size,
                  "'%s' has a code section outside the image (%u+%u of %zu bytes)",
                  path, code_offset, code_size, length);
        return 0;
    }
    const uint8_t *code = bytes + code_offset;
    uint32_t pc = 0;
    int has_control_flow = 0;
    while (pc < code_size) {
        uint8_t opcode = code[pc];
        if (opcode > 0x30) {
            free(bytes);
            set_error(error, error_size,
                      "'%s' has invalid opcode 0x%02X at code offset 0x%08X",
                      path, opcode, pc);
            return 0;
        }
        uint32_t step = instruction_length(code, pc, code_size);
        if (step == 0 || pc + step > code_size) {
            free(bytes);
            set_error(error, error_size,
                      "'%s' has a truncated instruction at code offset 0x%08X",
                      path, pc);
            return 0;
        }
        if (opcode == 0x14 || opcode == 0x15 || opcode == 0x16 ||
            opcode == 0x18 || opcode == 0x2f)
            has_control_flow = 1;
        pc += step;
    }
    if (!has_control_flow) {
        pc = 0;
        int depth = 0;
        while (pc < code_size) {
            uint8_t opcode = code[pc];
            uint32_t step = instruction_length(code, pc, code_size);
            switch (opcode) {
            case 0x02: case 0x03: case 0x04: case 0x05: case 0x06:
            case 0x07: case 0x08: case 0x09: case 0x0a: case 0x0b:
            case 0x0c: case 0x0d: case 0x0e: case 0x0f: case 0x10:
            case 0x11:
                depth++;
                break;
            case 0x12:
                if (depth < 1) {
                    free(bytes);
                    *out_error_code = 1;
                    set_error(error, error_size,
                              "'%s' stack underflow at code offset 0x%08X",
                              path, pc);
                    return 0;
                }
                depth--;
                break;
            case 0x19: case 0x1a: case 0x1b: case 0x1c: case 0x1d:
            case 0x1e: case 0x1f: case 0x20: case 0x21: case 0x22:
            case 0x23: case 0x24: case 0x25: case 0x26: case 0x27:
            case 0x28: case 0x29:
                if (depth < 2) {
                    free(bytes);
                    *out_error_code = 1;
                    set_error(error, error_size,
                              "'%s' stack underflow at code offset 0x%08X",
                              path, pc);
                    return 0;
                }
                depth--;
                break;
            case 0x2b: case 0x2c: case 0x2d: case 0x2e:
                if (depth < 1) {
                    free(bytes);
                    *out_error_code = 1;
                    set_error(error, error_size,
                              "'%s' stack underflow at code offset 0x%08X",
                              path, pc);
                    return 0;
                }
                break;
            default:
                break;
            }
            if (depth > 512) {
                free(bytes);
                *out_error_code = 2;
                set_error(error, error_size,
                          "'%s' stack overflow at code offset 0x%08X",
                          path, pc);
                return 0;
            }
            pc += step;
        }
    }
    if (out_code_size != NULL)
        *out_code_size = (int32_t)code_size;
    free(bytes);
    return 1;
}

/* ---- run ---------------------------------------------------------------- */

typedef struct run_request {
    const char *input_qvm_path;
    igi1vm_vm_snapshot *snapshot;
    char *error_message;
    size_t error_message_size;
    int32_t error_code;
    igi1vm_status status;
} run_request;

static void capture_vm_snapshot(Qvm *image, igi1vm_vm_snapshot *snapshot)
{
    if (snapshot == NULL || image == NULL)
        return;
    /* The recovered Qvm layout uses 32-bit guest pointers, so read fields by
     * documented offset instead of through a 64-bit host struct. */
    uintptr_t base = (uintptr_t)image;
    const uint8_t *state = g_mem + (uint32_t)base;
    memset(snapshot, 0, sizeof *snapshot);
    snapshot->code_size = (int32_t)read_u32(state, 0x04);
    snapshot->stack_size = (int32_t)read_u32(state, 0x08);
    snapshot->type_stack_size = (int32_t)read_u32(state, 0x0c);
    snapshot->error_pc = (int32_t)read_u32(state, 0x10);
    snapshot->pc = (int32_t)read_u32(state, 0x14);
    snapshot->sp = (int32_t)read_u32(state, 0x18);
    snapshot->tsp = (int32_t)read_u32(state, 0x1c);
    snapshot->error = (int32_t)read_u32(state, 0x20);
    uint32_t stack_address = read_u32(state, 0x24);
    uint32_t types_address = read_u32(state, 0x28);
    snapshot->stop = (int32_t)read_u32(state, 0x2c);

    int32_t depth = snapshot->stack_size - snapshot->sp;
    if (depth < 0)
        depth = 0;
    if (depth > snapshot->stack_size)
        depth = snapshot->stack_size;
    snapshot->stack_depth = depth;
    int32_t copy = depth < IGI1VM_SNAPSHOT_STACK_CELLS ? depth
                                                       : IGI1VM_SNAPSHOT_STACK_CELLS;
    if (stack_address != 0 && types_address != 0 && copy > 0) {
        for (int32_t index = 0; index < copy; index++) {
            uint32_t slot = (uint32_t)(snapshot->sp + index);
            snapshot->stack_values[index] =
                (int32_t)read_u32(g_mem + stack_address, (size_t)slot * 4u);
            int32_t type_slot = snapshot->tsp + index;
            snapshot->stack_types[index] =
                type_slot >= 0 && type_slot < snapshot->type_stack_size
                    ? (int32_t)read_u32(g_mem + types_address,
                                        (size_t)type_slot * 4u)
                    : 0;
        }
    }
    const char *message = (const char *)(g_mem + (uint32_t)base + 0x268u);
    if (message[0] != '\0')
        snprintf(snapshot->message, sizeof snapshot->message, "%.*s",
                 (int)sizeof snapshot->message - 1, message);
}

static int execute_on_guest_stack(void *argument)
{
    run_request *request = (run_request *)argument;
    prepare_command();

    char input_game_path[1024];
    game_path(request->input_qvm_path, input_game_path, sizeof input_game_path);
    const char *input_guest = (const char *)guest_text(input_game_path);

    int32_t preflight_error = 0;
    int32_t preflight_code_size = 0;
    if (!validate_image_for_run(request->input_qvm_path, request->error_message,
                                request->error_message_size, &preflight_error,
                                &preflight_code_size)) {
        if (request->snapshot != NULL)
            request->snapshot->error = preflight_error;
        request->status = IGI1VM_ERROR_RUN;
        return 0;
    }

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
    capture_vm_snapshot(image, request->snapshot);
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

static igi1vm_status run_with_snapshot(const char *input_qvm_path,
                                       igi1vm_vm_snapshot *snapshot,
                                       char *error_message,
                                       size_t error_message_size)
{
    if (input_qvm_path == NULL) {
        set_error(error_message, error_message_size, "no input file given");
        return IGI1VM_ERROR_ARGUMENT;
    }
    if (snapshot != NULL)
        memset(snapshot, 0, sizeof *snapshot);
    if (igi1vm_init() != IGI1VM_OK)
        return IGI1VM_ERROR_INTERNAL;
    run_request request = {
        input_qvm_path, snapshot, error_message, error_message_size, 0,
        IGI1VM_ERROR_INTERNAL,
    };
    run_on_guest_stack(execute_on_guest_stack, &request);
    return request.status;
}

igi1vm_status igi1vm_run(const char *input_qvm_path,
                           char *error_message, size_t error_message_size)
{
    return run_with_snapshot(input_qvm_path, NULL, error_message,
                             error_message_size);
}

igi1vm_status igi1vm_run_snapshot(const char *input_qvm_path,
                                    igi1vm_vm_snapshot *snapshot,
                                    char *error_message,
                                    size_t error_message_size)
{
    if (snapshot == NULL) {
        set_error(error_message, error_message_size, "no snapshot buffer given");
        return IGI1VM_ERROR_ARGUMENT;
    }
    return run_with_snapshot(input_qvm_path, snapshot, error_message,
                             error_message_size);
}

/* ---- live VM session ---------------------------------------------------- */

/* Qvm_Init (0x004BD430) fills a table of 0x31 opcode handlers at guest
 * 0x00A96108.  Each entry is six words: slot 0 is the runtime handler
 * Qvm_Execute dispatches to, slots 1-3 hold the disassembler's handlers. */
#define QVM_HANDLER_TABLE 0x00A96108u
#define QVM_HANDLER_STRIDE 0x18u
#define QVM_OPCODE_LIMIT 0x31u
/* Error codes the recovered VM reports (Qvm_Run's switch at 0x004BD080). */
#define QVM_ERROR_INTERNAL 3
#define QVM_ERROR_ILLEGAL 5

struct igi1vm_vm {
    uint32_t image_address;     /* guest address of the loaded Qvm */
    int32_t instruction_count;  /* instructions executed in this session */
    int live;                   /* clears when another command resets the heap */
};

static struct igi1vm_vm *live_session;

/* Every other command resets the guest heap that holds a session's Qvm, so a
 * live session is marked stale instead of left pointing at recycled memory. */
static void vm_session_detach(void)
{
    if (live_session != NULL) {
        live_session->live = 0;
        live_session = NULL;
    }
}

typedef struct vm_request {
    struct igi1vm_vm *session;
    const char *input_qvm_path;
    igi1vm_vm_snapshot *snapshot;
    int32_t max_steps;
    char *error_message;
    size_t error_message_size;
    igi1vm_status status;
} vm_request;

/* One iteration of the recovered Qvm_Execute (0x004BCFD0) loop: read the
 * opcode at pc, take its slot-0 handler from the table Qvm_Init filled and
 * call it with (qvm, 0, opcode, 0).  The handler advances pc, pushes or pops
 * the operand stack and sets stop (BRK) or error.  Unlike Qvm_Execute this
 * returns after one instruction, so a session can pause between them. */
static void qvm_execute_instruction(GuestQvm *machine)
{
    /* Qvm_Execute does not check pc; a jump past the code section would read
     * outside the image, so a session stops the machine instead. */
    if (machine->pc < 0 || machine->pc >= machine->codeSize) {
        machine->error = QVM_ERROR_INTERNAL;
        machine->errorPc = machine->pc;
        return;
    }
    uint32_t opcode = g_mem[machine->code + (uint32_t)machine->pc];
    uint32_t handler = opcode < QVM_OPCODE_LIMIT
                           ? read_u32(g_mem, QVM_HANDLER_TABLE +
                                                 (size_t)opcode * QVM_HANDLER_STRIDE)
                           : 0u;
    if (handler == 0u) {
        machine->error = QVM_ERROR_ILLEGAL;
        machine->errorPc = machine->pc;
        return;
    }
    uintptr_t arguments[4] = { (uintptr_t)machine, 0u, (uintptr_t)opcode, 0u };
    igi1vm_call_recovered(handler, 4u, arguments);
}

static void vm_report_stopped(GuestQvm *machine, vm_request *request)
{
    capture_vm_snapshot((Qvm *)machine, request->snapshot);
    const char *detail = igi1vm_last_recovered_error();
    set_error(request->error_message, request->error_message_size,
              "QVM execution stopped with error %d%s%s", (int)machine->error,
              detail[0] != '\0' ? ": " : "", detail);
    request->status = IGI1VM_ERROR_RUN;
}

static int vm_open_on_guest_stack(void *argument)
{
    vm_request *request = (vm_request *)argument;
    prepare_command();

    int32_t preflight_error = 0;
    if (!validate_image_for_run(request->input_qvm_path, request->error_message,
                                request->error_message_size, &preflight_error,
                                NULL)) {
        request->status = IGI1VM_ERROR_RUN;
        return 0;
    }
    if (setjmp(igi1vm_fatal_jump) != 0) {
        set_error(request->error_message, request->error_message_size, "%s",
                  igi1vm_last_recovered_error());
        request->status = IGI1VM_ERROR_RUN;
        igi1vm_fatal_jump_armed = 0;
        return 0;
    }

    char input_game_path[1024];
    game_path(request->input_qvm_path, input_game_path, sizeof input_game_path);
    const char *input_guest = (const char *)guest_text(input_game_path);
    Qvm *image = Qvm_Load(input_guest, 0, 0);
    igi1vm_fatal_jump_armed = 0;
    if (image == NULL) {
        set_error(request->error_message, request->error_message_size,
                  "'%s' is not a loadable QVM image", request->input_qvm_path);
        request->status = IGI1VM_ERROR_RUN;
        return 0;
    }

    /* Qvm_Run's prologue (0x004BD080): run from pc 0 with an empty operand
     * stack and no stop or error, then leave the machine to the caller's
     * steps instead of Qvm_Execute's loop. */
    GuestQvm *machine = (GuestQvm *)image;
    machine->pc = 0;
    machine->sp = machine->stackSize;
    machine->tsp = machine->typeStackSize;
    machine->errorPc = 0;
    machine->error = 0;
    machine->stop = 0;

    request->session->image_address = (uint32_t)(uintptr_t)image;
    request->session->instruction_count = 0;
    request->session->live = 1;
    live_session = request->session;
    request->status = IGI1VM_OK;
    return 0;
}

static int vm_advance_on_guest_stack(void *argument)
{
    vm_request *request = (vm_request *)argument;
    struct igi1vm_vm *session = request->session;
    if (!session->live) {
        set_error(request->error_message, request->error_message_size,
                  "the VM session is stale: another command reset the guest heap");
        request->status = IGI1VM_ERROR_ARGUMENT;
        return 0;
    }

    GuestQvm *machine = (GuestQvm *)(g_mem + session->image_address);
    if (request->max_steps == 1 && (machine->stop != 0 || machine->error != 0)) {
        /* A single step on a finished machine changes nothing; the snapshot
         * still carries the state it stopped in. */
        if (machine->error != 0) {
            vm_report_stopped(machine, request);
        } else {
            capture_vm_snapshot((Qvm *)machine, request->snapshot);
            set_error(request->error_message, request->error_message_size,
                      "the VM has stopped at BRK (pc %d)", (int)machine->pc);
            request->status = IGI1VM_ERROR_ARGUMENT;
        }
        return 0;
    }

    igi1vm_clear_recovered_error();
    igi1vm_fatal_jump_armed = 1;
    if (setjmp(igi1vm_fatal_jump) != 0) {
        /* A recovered handler faulted: the machine keeps the state it reached
         * and the inspector reports it as an internal error. */
        if (machine->error == 0) {
            machine->error = QVM_ERROR_INTERNAL;
            machine->errorPc = machine->pc;
        }
        igi1vm_fatal_jump_armed = 0;
        vm_report_stopped(machine, request);
        return 0;
    }

    int32_t executed = 0;
    int32_t budget = request->max_steps > 0 ? request->max_steps : INT32_MAX;
    while (executed < budget && machine->stop == 0 && machine->error == 0) {
        qvm_execute_instruction(machine);
        executed++;
    }
    session->instruction_count += executed;
    igi1vm_fatal_jump_armed = 0;

    if (machine->error != 0) {
        vm_report_stopped(machine, request);
        return 0;
    }
    capture_vm_snapshot((Qvm *)machine, request->snapshot);
    request->status = IGI1VM_OK;
    return 0;
}

igi1vm_status igi1vm_vm_open(const char *input_qvm_path, igi1vm_vm **session,
                             char *error_message, size_t error_message_size)
{
    if (input_qvm_path == NULL || session == NULL) {
        set_error(error_message, error_message_size,
                  "no input file or session buffer given");
        return IGI1VM_ERROR_ARGUMENT;
    }
    *session = NULL;
    if (igi1vm_init() != IGI1VM_OK)
        return IGI1VM_ERROR_INTERNAL;
    struct igi1vm_vm *created = (struct igi1vm_vm *)calloc(1, sizeof *created);
    if (created == NULL) {
        set_error(error_message, error_message_size,
                  "out of memory opening a VM session");
        return IGI1VM_ERROR_INTERNAL;
    }
    vm_request request = { 0 };
    request.session = created;
    request.input_qvm_path = input_qvm_path;
    request.error_message = error_message;
    request.error_message_size = error_message_size;
    request.status = IGI1VM_ERROR_INTERNAL;
    run_on_guest_stack(vm_open_on_guest_stack, &request);
    if (request.status != IGI1VM_OK) {
        free(created);
        return request.status;
    }
    *session = created;
    return IGI1VM_OK;
}

static igi1vm_status vm_advance(igi1vm_vm *session,
                                igi1vm_vm_snapshot *snapshot,
                                int32_t max_steps,
                                char *error_message,
                                size_t error_message_size)
{
    if (session == NULL || snapshot == NULL) {
        set_error(error_message, error_message_size,
                  "no VM session or snapshot buffer given");
        return IGI1VM_ERROR_ARGUMENT;
    }
    if (igi1vm_init() != IGI1VM_OK)
        return IGI1VM_ERROR_INTERNAL;
    memset(snapshot, 0, sizeof *snapshot);
    vm_request request = { 0 };
    request.session = session;
    request.snapshot = snapshot;
    request.max_steps = max_steps;
    request.error_message = error_message;
    request.error_message_size = error_message_size;
    request.status = IGI1VM_ERROR_INTERNAL;
    run_on_guest_stack(vm_advance_on_guest_stack, &request);
    return request.status;
}

igi1vm_status igi1vm_vm_step(igi1vm_vm *session, igi1vm_vm_snapshot *snapshot,
                             char *error_message, size_t error_message_size)
{
    return vm_advance(session, snapshot, 1, error_message, error_message_size);
}

igi1vm_status igi1vm_vm_run(igi1vm_vm *session, igi1vm_vm_snapshot *snapshot,
                            int32_t max_steps,
                            char *error_message, size_t error_message_size)
{
    return vm_advance(session, snapshot, max_steps > 0 ? max_steps : 0,
                      error_message, error_message_size);
}

igi1vm_status igi1vm_vm_read_snapshot(igi1vm_vm *session,
                                      igi1vm_vm_snapshot *snapshot,
                                      char *error_message,
                                      size_t error_message_size)
{
    if (session == NULL || snapshot == NULL) {
        set_error(error_message, error_message_size,
                  "no VM session or snapshot buffer given");
        return IGI1VM_ERROR_ARGUMENT;
    }
    memset(snapshot, 0, sizeof *snapshot);
    if (!session->live) {
        set_error(error_message, error_message_size,
                  "the VM session is stale: another command reset the guest heap");
        return IGI1VM_ERROR_ARGUMENT;
    }
    capture_vm_snapshot((Qvm *)(g_mem + session->image_address), snapshot);
    return IGI1VM_OK;
}

int32_t igi1vm_vm_instruction_count(const igi1vm_vm *session)
{
    return session != NULL ? session->instruction_count : 0;
}

void igi1vm_vm_close(igi1vm_vm *session)
{
    if (session == NULL)
        return;
    if (live_session == session)
        live_session = NULL;
    free(session);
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

static uint32_t instruction_length(const uint8_t *code, uint32_t pc,
                                   uint32_t code_size)
{
    if (pc >= code_size)
        return 0;
    uint8_t opcode = code[pc];
    switch (opcode) {
    case 0x02: case 0x05: case 0x06: case 0x08: case 0x0b: case 0x0c:
    case 0x14: case 0x15: case 0x16: case 0x2f:
        return pc + 5 <= code_size ? 5 : 0;
    case 0x03: case 0x09: case 0x0d:
        return pc + 2 <= code_size ? 2 : 0;
    case 0x04: case 0x0a: case 0x0e:
        return pc + 3 <= code_size ? 3 : 0;
    case 0x07: {
        uint32_t cursor = pc + 1;
        while (cursor < code_size && code[cursor] != '\0')
            cursor++;
        return cursor < code_size ? cursor - pc + 1 : 0;
    }
    case 0x18: {
        if (pc + 5 > code_size)
            return 0;
        uint32_t count = read_u32(code, (size_t)pc + 1);
        if (count > (code_size - pc - 5) / 4)
            return 0;
        return 5 + 4 * count;
    }
    default:
        return 1;
    }
}

static uint32_t decoded_instruction_count(const uint8_t *bytes, size_t length,
                                          uint32_t code_offset, uint32_t code_size)
{
    if ((size_t)code_offset + code_size > length)
        return 0;
    const uint8_t *code = bytes + code_offset;
    uint32_t count = 0;
    uint32_t pc = 0;
    while (pc < code_size) {
        uint32_t step = instruction_length(code, pc, code_size);
        if (step == 0 || pc + step > code_size)
            break;
        count++;
        pc += step;
    }
    return count;
}

igi1vm_status igi1vm_read_image_info(const char *input_qvm_path,
                                       igi1vm_image_info *info,
                                       char *error_message,
                                       size_t error_message_size)
{
    if (input_qvm_path == NULL || info == NULL) {
        set_error(error_message, error_message_size, "no image or info buffer given");
        return IGI1VM_ERROR_ARGUMENT;
    }
    memset(info, 0, sizeof *info);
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
    info->file_size = (uint32_t)length;
    info->version_major = read_u32(bytes, 4);
    info->version_minor = read_u32(bytes, 8);
    info->identifier_count = read_u32(bytes, 0x14) / 4;
    info->string_count = read_u32(bytes, 0x24) / 4;
    info->code_offset = read_u32(bytes, 0x2c);
    info->code_size = read_u32(bytes, 0x30);
    info->instruction_count =
        decoded_instruction_count(bytes, length, info->code_offset, info->code_size);
    free(bytes);
    return IGI1VM_OK;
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
        while (pc < sz_ctable) {
            uint32_t step = instruction_length(code, pc, sz_ctable);
            if (step == 0 || pc + step > sz_ctable)
                break;
            instruction_count++;
            pc += step;
        }
        printf("  instructions: %u (decoded %u of %u bytes)\n",
               instruction_count, pc, sz_ctable);
    }
    free(bytes);
    return IGI1VM_OK;
}
