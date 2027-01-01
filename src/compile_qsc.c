/*
 * QSC -> QVM compilation.
 *
 * The QSC source is parsed on the host and compiled into QVM assembly text
 * (qsc_compile_to_assembly); the recovered QvmAsm_Assemble pass then turns
 * that text into a .qvm image.  This is the inverse of
 * igi1vm_decompile_qsc and the path the round-trip tests use.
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

typedef struct compile_qsc_request {
    const char *input_qsc_path;
    const char *output_qvm_path;
    char *error_message;
    size_t error_message_size;
    igi1vm_status status;
} compile_qsc_request;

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

    char compile_error[512] = "";
    char *assembly = qsc_compile_to_assembly(source, source_length,
                                             compile_error, sizeof compile_error);
    free(source);
    if (assembly == NULL) {
        set_error(request->error_message, request->error_message_size, "%s",
                  compile_error);
        request->status = IGI1VM_ERROR_COMPILE;
        return 0;
    }

    char output_path[1024];
    if (request->output_qvm_path != NULL)
        snprintf(output_path, sizeof output_path, "%s", request->output_qvm_path);
    else
        replace_extension(request->input_qsc_path, ".qvm", output_path,
                          sizeof output_path);

    char assembly_path[1024];
    snprintf(assembly_path, sizeof assembly_path, "%s.qas", output_path);
    FILE *assembly_stream = fopen(assembly_path, "wb");
    if (assembly_stream == NULL) {
        set_error(request->error_message, request->error_message_size,
                  "cannot open '%s' for writing", assembly_path);
        free(assembly);
        request->status = IGI1VM_ERROR_IO;
        return 0;
    }
    size_t assembly_length = strlen(assembly);
    int written = fwrite(assembly, 1, assembly_length, assembly_stream) ==
                  assembly_length;
    fclose(assembly_stream);
    free(assembly);
    if (!written) {
        set_error(request->error_message, request->error_message_size,
                  "cannot write '%s'", assembly_path);
        remove(assembly_path);
        request->status = IGI1VM_ERROR_IO;
        return 0;
    }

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
        return 0;
    }

    int32_t *reader_line_size = (int32_t *)(g_mem + 0x00A969C4u);
    if (*reader_line_size < (1 << 20))
        *reader_line_size = 1 << 20;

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
