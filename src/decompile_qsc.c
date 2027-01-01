/*
 * QVM -> QSC decompilation command.
 *
 * Parses a .qvm image on the host, reconstructs its script source with the
 * decompiler and writes it out.  No recovered runtime state is involved.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "igi1vm.h"
#include "igi1vm_internal.h"
#include "igi1vm_qsc.h"

igi1vm_status igi1vm_decompile_qsc(const char *input_qvm_path,
                                   const char *output_qsc_path,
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

    qvm_image image;
    char parse_error[512] = "";
    if (!qvm_image_parse(bytes, length, &image, parse_error, sizeof parse_error)) {
        set_error(error_message, error_message_size, "%s", parse_error);
        free(bytes);
        return IGI1VM_ERROR_DECOMPILE;
    }
    free(bytes);

    char decompile_error[512] = "";
    char *source = qvm_decompile_qsc(&image, decompile_error, sizeof decompile_error);
    qvm_image_free(&image);
    if (source == NULL) {
        set_error(error_message, error_message_size, "%s", decompile_error);
        return IGI1VM_ERROR_DECOMPILE;
    }

    char path_buffer[1024];
    const char *output_path = output_qsc_path;
    if (output_path == NULL) {
        replace_extension(input_qvm_path, ".qsc", path_buffer, sizeof path_buffer);
        output_path = path_buffer;
    }
    FILE *stream = fopen(output_path, "wb");
    if (stream == NULL) {
        set_error(error_message, error_message_size,
                  "cannot open '%s' for writing", output_path);
        free(source);
        return IGI1VM_ERROR_IO;
    }
    size_t source_length = strlen(source);
    int written = fwrite(source, 1, source_length, stream) == source_length;
    fclose(stream);
    free(source);
    if (!written) {
        set_error(error_message, error_message_size,
                  "cannot write '%s'", output_path);
        return IGI1VM_ERROR_IO;
    }
    return IGI1VM_OK;
}
