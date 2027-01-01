/*
 * The igi1vm command-line surface as plain C functions.
 *
 * Every igi1vm command line mode has one function here, so the GUI's menu
 * actions and the tests run the same code the CLI runs:
 *
 *   igi1vm_gui_assemble       igi1vm compile / assemble (.qas and .qsc)
 *   igi1vm_gui_decompile      igi1vm -d [--listing]
 *   igi1vm_gui_decompile_qsc  igi1vm --qsc
 *   igi1vm_gui_inspect        igi1vm -i
 *   igi1vm_gui_list_sections  igi1vm --list-sections
 *
 * Nothing here includes a GUI toolkit.
 */
#ifndef IGI1VM_GUI_COMMANDS_H
#define IGI1VM_GUI_COMMANDS_H

#include <stddef.h>

#include "igi1vm.h"

/* Replace the file name's extension with `extension` (".qvm", ".qas", ".qsc"),
 * or append it when the name has none.  `buffer` always ends up terminated. */
void igi1vm_gui_with_extension(const char *path, const char *extension,
                               char *buffer, size_t size);

/* Compile `source_path` the way the CLI does: a `.qsc` source through the QSC
 * compiler, any other source through the assembler.  `output_path` NULL
 * derives the source name with a `.qvm` extension.  `resolved_output` (may be
 * NULL) receives the output path actually written. */
igi1vm_status igi1vm_gui_assemble(const char *source_path,
                                  const char *output_path, char *resolved_output,
                                  size_t resolved_output_size, char *message,
                                  size_t message_size);

/* Compile a QSC script with the QSC compiler regardless of its extension
 * (the GUI's explicit Compile action). */
igi1vm_status igi1vm_gui_compile_qsc(const char *source_path,
                                     const char *output_path,
                                     char *resolved_output,
                                     size_t resolved_output_size,
                                     char *message, size_t message_size);

/* Disassemble a .qvm to QVM assembly text; `include_offsets` is the CLI's
 * `--listing`, prefixing each line with its byte offset. */
igi1vm_status igi1vm_gui_decompile(const char *qvm_path, const char *output_path,
                                   int include_offsets, char *resolved_output,
                                   size_t resolved_output_size, char *message,
                                   size_t message_size);

/* Decompile a .qvm into QSC script text. */
igi1vm_status igi1vm_gui_decompile_qsc(const char *qvm_path,
                                       const char *output_path,
                                       char *resolved_output,
                                       size_t resolved_output_size,
                                       char *message, size_t message_size);

/* Capture exactly what `igi1vm -i` prints (header, string and name tables,
 * code summary) into `summary`. */
igi1vm_status igi1vm_gui_inspect(const char *qvm_path, char *summary,
                                 size_t summary_size, char *message,
                                 size_t message_size);

/* List the configuration sections the way `igi1vm --list-sections` does, one
 * "name - description" line per section.  `ini_path` NULL follows the CLI's
 * default: IGI1VM_INI, then `igi1vm.ini` when it exists.  Returns the number
 * of sections, or -1 when no configuration file could be read. */
int igi1vm_gui_list_sections(const char *ini_path, char *summary,
                             size_t summary_size, char *message,
                             size_t message_size);

#endif
