/*
 * Resolving the model a compiled model script references.
 *
 * A model script names its models by the game's VirModel keys (the
 * `NNN_NN_N` form its Task_New records carry, such as 108_04_1).  The first
 * key the image references is the asset the Game Runtime model view loads
 * when the run starts from that compiled file.
 */
#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "igi1vm.h"
#include "igi1vm_internal.h"
#include "igi1vm_qsc.h"

/* A VirModel key: three digits, an underscore, two digits, an underscore and
 * an index (e.g. 108_04_1). */
static int model_key_like(const char *text)
{
    const char *cursor = text;
    int digits = 0;
    while (isdigit((unsigned char)*cursor)) {
        cursor++;
        digits++;
    }
    if (digits != 3 || *cursor != '_')
        return 0;
    cursor++;
    digits = 0;
    while (isdigit((unsigned char)*cursor)) {
        cursor++;
        digits++;
    }
    if (digits != 2 || *cursor != '_')
        return 0;
    cursor++;
    digits = 0;
    while (isdigit((unsigned char)*cursor)) {
        cursor++;
        digits++;
    }
    return digits > 0 && *cursor == '\0';
}

igi1vm_status igi1vm_resolve_model_asset(const char *input_qvm_path,
                                         char *model_asset,
                                         size_t model_asset_size,
                                         char *error_message,
                                         size_t error_message_size)
{
    if (model_asset != NULL && model_asset_size > 0)
        model_asset[0] = '\0';
    if (input_qvm_path == NULL || model_asset == NULL || model_asset_size == 0) {
        set_error(error_message, error_message_size,
                  "no image path or model buffer given");
        return IGI1VM_ERROR_ARGUMENT;
    }
    size_t length = 0;
    uint8_t *bytes = (uint8_t *)read_entire_file(input_qvm_path, &length,
                                                 error_message, error_message_size);
    if (bytes == NULL)
        return IGI1VM_ERROR_IO;
    qvm_image image;
    char parse_error[256] = "";
    if (!qvm_image_parse(bytes, length, &image, parse_error, sizeof parse_error)) {
        free(bytes);
        set_error(error_message, error_message_size, "'%s': %s", input_qvm_path,
                  parse_error);
        return IGI1VM_ERROR_ARGUMENT;
    }
    free(bytes);
    igi1vm_status status = IGI1VM_ERROR_ARGUMENT;
    for (uint32_t index = 0; index < image.string_count; index++) {
        if (!model_key_like(image.strings[index]))
            continue;
        snprintf(model_asset, model_asset_size, "%s", image.strings[index]);
        status = IGI1VM_OK;
        break;
    }
    qvm_image_free(&image);
    if (status != IGI1VM_OK)
        set_error(error_message, error_message_size,
                  "'%s' does not reference a model key", input_qvm_path);
    return status;
}
