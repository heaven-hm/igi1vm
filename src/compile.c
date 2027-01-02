/*
 * QVM assembly: host-side preflight of the QVM assembly dialect, then the
 * recovered QvmAsm_Assemble pass.
 */
#include <setjmp.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "igi.h"
#include "igi1vm.h"
#include "igi1vm_internal.h"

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
        size_t mnemonic_length = strlen(mnemonic);
        if (mnemonic_length >= 2 && mnemonic[mnemonic_length - 1] == ':') {
            /* A label definition (`name:`): the lexer's label token, which the
               assembler records before it reads any mnemonic. */
            continue;
        }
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

    if (!output_file_is_writable(output_path, request->error_message,
                                 request->error_message_size)) {
        request->status = IGI1VM_ERROR_IO;
        return 0;
    }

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
