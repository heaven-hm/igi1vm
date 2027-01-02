/*
 * QSC -> QVM compilation.
 *
 * The recovered QSC compiler QscGen_Compile (0x004BBCB0) lexes and parses the
 * script source with the game's own lexer and parser and writes the QVM
 * assembly text for it; the recovered QvmAsm_Assemble (0x004BB270) then turns
 * that text into a .qvm image.  This is the inverse of igi1vm_decompile_qsc
 * and the path the round-trip tests use.
 */
#include <setjmp.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "igi.h"
#include "igi1vm.h"
#include "igi1vm_internal.h"
#include "igi1vm_qsc.h"

/* The recovered QscScript block Script_Compile hands to QscGen_Compile: a
 * 0x94-byte record whose script text pointer sits at 0x80 and its length at
 * 0x84, ahead of the compiler's own state. */
typedef struct qsc_script_block {
    uint32_t compiler_state[32];
    uint32_t text_address;
    uint32_t text_length;
    uint32_t compiler_state_tail[3];
} qsc_script_block;

typedef struct compile_qsc_request {
    const char *input_qsc_path;
    const char *output_qvm_path;
    char *error_message;
    size_t error_message_size;
    igi1vm_status status;
} compile_qsc_request;

/* Copy the source into the guest heap and wrap it in the QscScript block the
 * recovered compiler reads. */
static qsc_script_block *guest_script_block(const char *source,
                                            size_t source_length)
{
    qsc_script_block *block =
        (qsc_script_block *)igi_ptr(guest_alloc(sizeof *block, 4u));
    block->text_address = guest_strdup(source);
    block->text_length = (uint32_t)source_length;
    return block;
}

/* Run the recovered QSC compiler over `source` and write the QVM assembly
 * text to `assembly_guest_path`.  Returns the recovered error count. */
static int compile_source(const char *source, size_t source_length,
                          const char *assembly_guest_path, char *error,
                          size_t error_size)
{
    qsc_script_block *script = guest_script_block(source, source_length);
    int errors = QscGen_Compile(assembly_guest_path, (QscScript *)script);
    if (errors != 0) {
        const char *detail = igi1vm_last_recovered_error();
        set_error(error, error_size, "QSC compile failed (%d error%s)%s%s",
                  errors, errors == 1 ? "" : "s", detail[0] ? ": " : "",
                  detail);
    }
    return errors;
}

static int compile_qsc_on_guest_stack(void *argument)
{
    compile_qsc_request *request = (compile_qsc_request *)argument;
    prepare_command();

    size_t source_length = 0;
    char *source = (char *)read_entire_file(request->input_qsc_path,
                                            &source_length,
                                            request->error_message,
                                            request->error_message_size);
    if (source == NULL) {
        request->status = IGI1VM_ERROR_IO;
        return 0;
    }

    char output_path[1024];
    if (request->output_qvm_path != NULL)
        snprintf(output_path, sizeof output_path, "%s", request->output_qvm_path);
    else
        replace_extension(request->input_qsc_path, ".qvm", output_path,
                          sizeof output_path);

    if (!output_file_is_writable(output_path, request->error_message,
                                 request->error_message_size)) {
        free(source);
        request->status = IGI1VM_ERROR_IO;
        return 0;
    }

    char assembly_path[1024];
    snprintf(assembly_path, sizeof assembly_path, "%s.qas", output_path);

    char output_game_path[1024];
    char assembly_game_path[1024];
    game_path(output_path, output_game_path, sizeof output_game_path);
    game_path(assembly_path, assembly_game_path, sizeof assembly_game_path);

    const char *output_guest = (const char *)guest_text(output_game_path);
    const char *assembly_guest = (const char *)guest_text(assembly_game_path);

    /* The recovered writers pass the address of the engine's "wb" mode
     * string at 0x00538354; seed it so the assembler opens its output. */
    memcpy(g_mem + 0x00538354u, "wb", 3);

    if (setjmp(igi1vm_fatal_jump) != 0) {
        set_error(request->error_message, request->error_message_size, "%s",
                  igi1vm_last_recovered_error());
        request->status = IGI1VM_ERROR_COMPILE;
        igi1vm_fatal_jump_armed = 0;
        igi1vm_close_host_files();
        remove(assembly_path);
        free(source);
        return 0;
    }

    int32_t *reader_line_size = (int32_t *)(g_mem + 0x00A969C4u);
    if (*reader_line_size < (1 << 20))
        *reader_line_size = 1 << 20;

    int compile_errors = compile_source(source, source_length, assembly_guest,
                                        request->error_message,
                                        request->error_message_size);
    free(source);
    if (compile_errors != 0) {
        igi1vm_close_host_files();
        igi1vm_fatal_jump_armed = 0;
        remove(assembly_path);
        request->status = IGI1VM_ERROR_COMPILE;
        return 0;
    }

    int errors = QvmAsm_Assemble(output_guest, assembly_guest);
    igi1vm_close_host_files();
    igi1vm_fatal_jump_armed = 0;
    remove(assembly_path);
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

igi1vm_status igi1vm_compile_qsc(const char *input_qsc_path,
                                 const char *output_qvm_path,
                                 char *error_message, size_t error_message_size)
{
    if (input_qsc_path == NULL) {
        set_error(error_message, error_message_size, "no input file given");
        return IGI1VM_ERROR_ARGUMENT;
    }
    if (igi1vm_init() != IGI1VM_OK)
        return IGI1VM_ERROR_INTERNAL;
    compile_qsc_request request = {
        input_qsc_path, output_qvm_path, error_message, error_message_size,
        IGI1VM_ERROR_INTERNAL,
    };
    run_on_guest_stack(compile_qsc_on_guest_stack, &request);
    return request.status;
}

/* ---- QSC syntax gate ---------------------------------------------------- */

typedef struct parse_qsc_request {
    const char *source;
    size_t source_length;
    char *error;
    size_t error_size;
    int parsed;
} parse_qsc_request;

static const char *temporary_directory(void)
{
    const char *directory = getenv("TMPDIR");
    return directory != NULL && directory[0] != '\0' ? directory : "/tmp";
}

/* The recovered compiler is the syntax gate: a source parses when it compiles
 * without an error report.  The assembly it would emit is discarded. */
static int parse_qsc_on_guest_stack(void *argument)
{
    parse_qsc_request *request = (parse_qsc_request *)argument;
    prepare_command();

    char assembly_path[1024];
    snprintf(assembly_path, sizeof assembly_path, "%sigi1vm_qsc_parse.qas",
             temporary_directory());
    char assembly_game_path[1024];
    game_path(assembly_path, assembly_game_path, sizeof assembly_game_path);
    const char *assembly_guest = (const char *)guest_text(assembly_game_path);

    if (setjmp(igi1vm_fatal_jump) != 0) {
        set_error(request->error, request->error_size, "%s",
                  igi1vm_last_recovered_error());
        igi1vm_fatal_jump_armed = 0;
        igi1vm_close_host_files();
        remove(assembly_path);
        return 0;
    }

    request->parsed =
        compile_source(request->source, request->source_length, assembly_guest,
                       request->error, request->error_size) == 0;
    igi1vm_close_host_files();
    igi1vm_fatal_jump_armed = 0;
    remove(assembly_path);
    return 0;
}

int qsc_source_parses(const char *source, size_t length, char *error,
                      size_t error_size)
{
    if (source == NULL)
        return 0;
    if (igi1vm_init() != IGI1VM_OK)
        return 0;
    parse_qsc_request request = { source, length, error, error_size, 0 };
    run_on_guest_stack(parse_qsc_on_guest_stack, &request);
    return request.parsed;
}
