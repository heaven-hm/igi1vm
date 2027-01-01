/*
 * The igi1vm command-line modes as functions shared by the GUI and the tests.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <io.h>
#define igi1vm_dup _dup
#define igi1vm_dup2 _dup2
#define igi1vm_close_file _close
#else
#include <unistd.h>
#define igi1vm_dup dup
#define igi1vm_dup2 dup2
#define igi1vm_close_file close
#endif

#include "gui_commands.h"
#include "igi1vm_ini.h"

void igi1vm_gui_with_extension(const char *path, const char *extension,
                               char *buffer, size_t size)
{
    if (buffer == NULL || size == 0)
        return;
    if (path == NULL)
        path = "";
    const char *last_separator = strrchr(path, '/');
#ifdef _WIN32
    const char *backslash = strrchr(path, '\\');
    if (backslash != NULL && (last_separator == NULL || backslash > last_separator))
        last_separator = backslash;
#endif
    const char *last_dot = strrchr(path, '.');
    size_t stem_length = strlen(path);
    if (last_dot != NULL && (last_separator == NULL || last_dot > last_separator))
        stem_length = (size_t)(last_dot - path);
    if (stem_length + strlen(extension) + 1 > size)
        stem_length = size > strlen(extension) + 1 ? size - strlen(extension) - 1 : 0;
    memcpy(buffer, path, stem_length);
    snprintf(buffer + stem_length, size - stem_length, "%s", extension);
}

static void resolve_output(const char *input_path, const char *output_path,
                           const char *default_extension, char *resolved,
                           size_t resolved_size)
{
    if (output_path != NULL && output_path[0] != '\0')
        snprintf(resolved, resolved_size, "%s", output_path);
    else
        igi1vm_gui_with_extension(input_path, default_extension, resolved, resolved_size);
}

igi1vm_status igi1vm_gui_assemble(const char *source_path,
                                  const char *output_path, char *resolved_output,
                                  size_t resolved_output_size, char *message,
                                  size_t message_size)
{
    if (source_path == NULL) {
        if (message != NULL && message_size > 0)
            snprintf(message, message_size, "no source file given");
        return IGI1VM_ERROR_ARGUMENT;
    }
    char resolved[1024];
    resolve_output(source_path, output_path, ".qvm", resolved, sizeof resolved);
    if (resolved_output != NULL && resolved_output_size > 0)
        snprintf(resolved_output, resolved_output_size, "%s", resolved);

    /* A .qsc source is translated to QVM assembly first; a .qas source is
     * assembled directly.  The choice is the file extension, as on the CLI. */
    const char *dot = strrchr(source_path, '.');
    int is_qsc = dot != NULL && strcmp(dot, ".qsc") == 0;
    if (is_qsc)
        return igi1vm_compile_qsc(source_path, resolved, message, message_size);
    return igi1vm_compile(source_path, resolved, message, message_size);
}

igi1vm_status igi1vm_gui_compile_qsc(const char *source_path,
                                     const char *output_path,
                                     char *resolved_output,
                                     size_t resolved_output_size,
                                     char *message, size_t message_size)
{
    if (source_path == NULL) {
        if (message != NULL && message_size > 0)
            snprintf(message, message_size, "no source file given");
        return IGI1VM_ERROR_ARGUMENT;
    }
    char resolved[1024];
    resolve_output(source_path, output_path, ".qvm", resolved, sizeof resolved);
    if (resolved_output != NULL && resolved_output_size > 0)
        snprintf(resolved_output, resolved_output_size, "%s", resolved);
    return igi1vm_compile_qsc(source_path, resolved, message, message_size);
}

igi1vm_status igi1vm_gui_decompile(const char *qvm_path, const char *output_path,
                                   int include_offsets, char *resolved_output,
                                   size_t resolved_output_size, char *message,
                                   size_t message_size)
{
    if (qvm_path == NULL) {
        if (message != NULL && message_size > 0)
            snprintf(message, message_size, "no input file given");
        return IGI1VM_ERROR_ARGUMENT;
    }
    char resolved[1024];
    resolve_output(qvm_path, output_path, ".qas", resolved, sizeof resolved);
    if (resolved_output != NULL && resolved_output_size > 0)
        snprintf(resolved_output, resolved_output_size, "%s", resolved);
    return igi1vm_decompile(qvm_path, resolved, include_offsets, message,
                            message_size);
}

igi1vm_status igi1vm_gui_decompile_qsc(const char *qvm_path,
                                       const char *output_path,
                                       char *resolved_output,
                                       size_t resolved_output_size,
                                       char *message, size_t message_size)
{
    if (qvm_path == NULL) {
        if (message != NULL && message_size > 0)
            snprintf(message, message_size, "no input file given");
        return IGI1VM_ERROR_ARGUMENT;
    }
    char resolved[1024];
    resolve_output(qvm_path, output_path, ".qsc", resolved, sizeof resolved);
    if (resolved_output != NULL && resolved_output_size > 0)
        snprintf(resolved_output, resolved_output_size, "%s", resolved);
    return igi1vm_decompile_qsc(qvm_path, resolved, message, message_size);
}

igi1vm_status igi1vm_gui_inspect(const char *qvm_path, char *summary,
                                 size_t summary_size, char *message,
                                 size_t message_size)
{
    if (summary != NULL && summary_size > 0)
        summary[0] = '\0';
    if (qvm_path == NULL) {
        if (message != NULL && message_size > 0)
            snprintf(message, message_size, "no input file given");
        return IGI1VM_ERROR_ARGUMENT;
    }

    /* igi1vm_inspect prints its report to stdout; capture it so the GUI's
     * OUTPUT panel shows the identical text the CLI prints. */
    FILE *capture = tmpfile();
    if (capture == NULL)
        return igi1vm_inspect(qvm_path, message, message_size);

    fflush(stdout);
    int saved_stdout = igi1vm_dup(fileno(stdout));
    if (saved_stdout < 0) {
        fclose(capture);
        return igi1vm_inspect(qvm_path, message, message_size);
    }
    igi1vm_dup2(fileno(capture), fileno(stdout));
    igi1vm_status status = igi1vm_inspect(qvm_path, message, message_size);
    fflush(stdout);
    igi1vm_dup2(saved_stdout, fileno(stdout));
    igi1vm_close_file(saved_stdout);

    rewind(capture);
    if (summary != NULL && summary_size > 0) {
        size_t got = fread(summary, 1, summary_size - 1, capture);
        summary[got] = '\0';
    }
    fclose(capture);
    return status;
}

int igi1vm_gui_list_sections(const char *ini_path, char *summary,
                             size_t summary_size, char *message,
                             size_t message_size)
{
    if (summary != NULL && summary_size > 0)
        summary[0] = '\0';
    if (ini_path == NULL)
        ini_path = getenv("IGI1VM_INI");
    if (ini_path == NULL) {
        FILE *probe = fopen("igi1vm.ini", "r");
        if (probe != NULL) {
            fclose(probe);
            ini_path = "igi1vm.ini";
        }
    }
    if (ini_path == NULL) {
        if (message != NULL && message_size > 0)
            snprintf(message, message_size, "no configuration file to list");
        return -1;
    }
    if (!igi1vm_ini_load(ini_path)) {
        if (message != NULL && message_size > 0)
            snprintf(message, message_size, "cannot read INI file '%s'", ini_path);
        return -1;
    }

    size_t used = 0;
    int count = igi1vm_ini_section_count();
    for (int index = 0; index < count; index++) {
        const char *name = igi1vm_ini_section_name(index);
        const char *description = igi1vm_ini_get(name, "description");
        if (summary == NULL || summary_size == 0)
            continue;
        if (used + 1 >= summary_size)
            break;
        int written;
        if (description != NULL && description[0] != '\0')
            written = snprintf(summary + used, summary_size - used, "%s - %s\n",
                               name, description);
        else
            written = snprintf(summary + used, summary_size - used, "%s\n", name);
        if (written < 0)
            break;
        used += (size_t)written;
        if (used >= summary_size)
            used = summary_size - 1;
    }
    return count;
}
