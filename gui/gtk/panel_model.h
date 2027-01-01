/*
 * igi1vm GTK4 panels: the data model behind the explorer, output, inspector
 * and opcode reference panels.  Pure C with no GTK dependency so the panels
 * can be unit-tested headlessly; the GtkWidgets in panel_*.c render this
 * model and forward the user's actions to the public C API (include/igi1vm.h).
 */
#ifndef IGI1VM_GTK_PANEL_MODEL_H
#define IGI1VM_GTK_PANEL_MODEL_H

#include <stddef.h>
#include <stdint.h>

#include "igi1vm.h"

/* ---- Opcode reference ------------------------------------------------- */

#define IGI_OPCODE_ROW_COUNT 49

typedef struct IgiOpcodeRow {
    int code;
    const char *mnemonic;
    const char *encoding;
    const char *operand;
    const char *stack;
    const char *handler;
    const char *quake;
    const char *notes;
} IgiOpcodeRow;

/* The generated table (gui/gtk/opcode_table.h) holds the 49 specification
 * rows. */
const IgiOpcodeRow *igi_opcode_table(size_t *row_count);

/* Case-insensitive substring match over every column, including the 0xNN
 * opcode and the engine handler address.  An empty filter matches every row. */
int igi_opcode_row_matches(const IgiOpcodeRow *row, const char *filter);
int igi_text_contains_ignore_case(const char *text, const char *needle);

/* ---- Output panel ----------------------------------------------------- */

typedef enum IgiOutputLevel {
    IGI_OUTPUT_INFO = 0,
    IGI_OUTPUT_SUCCESS,
    IGI_OUTPUT_WARN,
    IGI_OUTPUT_ERROR
} IgiOutputLevel;

#define IGI_OUTPUT_MAX_ENTRIES 1024
#define IGI_OUTPUT_TEXT_CHARS 512

typedef struct IgiOutputEntry {
    IgiOutputLevel level;
    uint64_t sequence;
    char text[IGI_OUTPUT_TEXT_CHARS];
} IgiOutputEntry;

typedef struct IgiOutputLog {
    IgiOutputEntry entries[IGI_OUTPUT_MAX_ENTRIES];
    size_t count;
    uint64_t next_sequence;
} IgiOutputLog;

void igi_output_log_init(IgiOutputLog *output_log);
void igi_output_log_append(IgiOutputLog *output_log, IgiOutputLevel level,
                           const char *text);
void igi_output_log_clear(IgiOutputLog *output_log);
const char *igi_output_level_name(IgiOutputLevel level);

/* ---- Inspector panel -------------------------------------------------- */

/* The run outcome values the old C-Plus model already used. */
#define IGI_OUTCOME_NONE 0
#define IGI_OUTCOME_LOADED 1
#define IGI_OUTCOME_STEPPED 2
#define IGI_OUTCOME_STOPPED 3
#define IGI_OUTCOME_ERROR 4
#define IGI_OUTCOME_BUDGET 5

#define IGI_STACK_TYPE_INT 1
#define IGI_STACK_TYPE_REAL 2
#define IGI_STACK_TYPE_STRING 3
#define IGI_STACK_TYPE_NAME 4
#define IGI_STACK_TYPE_ADDRESS 5
#define IGI_STACK_TYPE_SYMBOL 6
#define IGI_STACK_TYPE_DATA 7

const char *igi_stack_type_name(int32_t type_tag);
const char *igi_vm_error_name(int32_t error);
const char *igi_outcome_name(int outcome);

/* Format one operand stack cell for display: a REAL cell prints the float its
 * bits encode, every other cell prints its signed integer value. */
void igi_stack_cell_format(int32_t type_tag, int32_t value, char *out_text,
                           size_t out_size);

/* ---- File explorer panel ---------------------------------------------- */

#define IGI_EXPLORER_MAX_ENTRIES 2000
#define IGI_EXPLORER_MAX_EXPANDED 128
#define IGI_EXPLORER_MAX_DEPTH 16
#define IGI_EXPLORER_NAME_CHARS 128
#define IGI_EXPLORER_PATH_CHARS 512

typedef struct IgiExplorerEntry {
    char name[IGI_EXPLORER_NAME_CHARS];
    char path[IGI_EXPLORER_PATH_CHARS];
    int is_directory;
    int expanded;
    int depth;
} IgiExplorerEntry;

typedef struct IgiExplorerModel {
    char root_path[IGI_EXPLORER_PATH_CHARS];
    IgiExplorerEntry entries[IGI_EXPLORER_MAX_ENTRIES];
    size_t entry_count;
    char expanded_paths[IGI_EXPLORER_MAX_EXPANDED][IGI_EXPLORER_PATH_CHARS];
    size_t expanded_count;
} IgiExplorerModel;

void igi_explorer_model_init(IgiExplorerModel *model);
void igi_explorer_model_set_root(IgiExplorerModel *model, const char *root_path);
void igi_explorer_model_refresh(IgiExplorerModel *model);
int igi_explorer_model_toggle(IgiExplorerModel *model, size_t entry_index);
int igi_explorer_model_is_expanded(const IgiExplorerModel *model,
                                   const char *directory_path);

#endif
