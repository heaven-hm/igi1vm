/*
 * igi1vm GTK4 panel model implementation (no GTK dependency).
 */
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <direct.h>
#include <sys/stat.h>
#else
#include <dirent.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#endif

#include "panel_model.h"
#include "opcode_table.h"

/* ---- Opcode reference ------------------------------------------------- */

const IgiOpcodeRow *igi_opcode_table(size_t *row_count)
{
    if (row_count != NULL)
        *row_count = IGI_OPCODE_ROW_COUNT;
    return igi_opcode_rows;
}

int igi_text_contains_ignore_case(const char *text, const char *needle)
{
    if (needle == NULL || needle[0] == '\0')
        return 1;
    if (text == NULL)
        return 0;
    size_t needle_length = strlen(needle);
    for (size_t index = 0; text[index] != '\0'; index++) {
        size_t matched = 0;
        while (matched < needle_length && text[index + matched] != '\0' &&
               tolower((unsigned char)text[index + matched]) ==
                   tolower((unsigned char)needle[matched]))
            matched++;
        if (matched == needle_length)
            return 1;
    }
    return 0;
}

int igi_opcode_row_matches(const IgiOpcodeRow *row, const char *filter)
{
    if (row == NULL)
        return 0;
    if (filter == NULL || filter[0] == '\0')
        return 1;
    char code[8];
    char haystack[512];
    snprintf(code, sizeof(code), "0x%02X", (unsigned)row->code);
    snprintf(haystack, sizeof(haystack), "%s %s %s %s %s %s %s %s",
             code, row->mnemonic, row->encoding, row->operand, row->stack,
             row->handler, row->quake, row->notes);
    return igi_text_contains_ignore_case(haystack, filter);
}

/* ---- Output panel ----------------------------------------------------- */

void igi_output_log_init(IgiOutputLog *output_log)
{
    if (output_log == NULL)
        return;
    memset(output_log, 0, sizeof(*output_log));
    output_log->next_sequence = 1;
}

void igi_output_log_append(IgiOutputLog *output_log, IgiOutputLevel level,
                           const char *text)
{
    if (output_log == NULL || text == NULL)
        return;
    if (output_log->next_sequence == 0)
        output_log->next_sequence = 1;
    if (output_log->count == IGI_OUTPUT_MAX_ENTRIES) {
        /* Drop the oldest line so the fixed buffer keeps the newest messages. */
        memmove(&output_log->entries[0], &output_log->entries[1],
                (IGI_OUTPUT_MAX_ENTRIES - 1) * sizeof(output_log->entries[0]));
        output_log->count--;
    }
    IgiOutputEntry *entry = &output_log->entries[output_log->count++];
    entry->level = level;
    entry->sequence = output_log->next_sequence++;
    snprintf(entry->text, sizeof(entry->text), "%s", text);
}

void igi_output_log_clear(IgiOutputLog *output_log)
{
    if (output_log == NULL)
        return;
    output_log->count = 0;
}

const char *igi_output_level_name(IgiOutputLevel level)
{
    switch (level) {
    case IGI_OUTPUT_SUCCESS: return "ok";
    case IGI_OUTPUT_WARN: return "warn";
    case IGI_OUTPUT_ERROR: return "error";
    default: return "info";
    }
}

/* ---- Inspector panel -------------------------------------------------- */

const char *igi_stack_type_name(int32_t type_tag)
{
    switch (type_tag) {
    case IGI_STACK_TYPE_INT: return "INT";
    case IGI_STACK_TYPE_REAL: return "REAL";
    case IGI_STACK_TYPE_STRING: return "STRING";
    case IGI_STACK_TYPE_NAME: return "NAME";
    case IGI_STACK_TYPE_ADDRESS: return "ADDRESS";
    case IGI_STACK_TYPE_SYMBOL: return "SYMBOL";
    case IGI_STACK_TYPE_DATA: return "DATA";
    default: return "UNKNOWN";
    }
}

const char *igi_vm_error_name(int32_t error)
{
    switch (error) {
    case 0: return "no error";
    case 1: return "stack underflow";
    case 2: return "stack overflow";
    case 3: return "internal error";
    case 5: return "illegal instruction";
    case 6: return "illegal operand";
    case 7: return "unknown identifier";
    case 8: return "identifier not a variable";
    case 9: return "identifier not a function";
    case 10: return "no function on stack";
    case 11: return "syntax error";
    case 13: return "function argument overflow";
    case 14: return "datablock not present";
    case 15: return "index out of range";
    default: return "unknown error";
    }
}

const char *igi_outcome_name(int outcome)
{
    switch (outcome) {
    case IGI_OUTCOME_LOADED: return "LOADED";
    case IGI_OUTCOME_STEPPED: return "STEPPED";
    case IGI_OUTCOME_STOPPED: return "STOPPED AT BRK";
    case IGI_OUTCOME_ERROR: return "ERROR";
    case IGI_OUTCOME_BUDGET: return "PAUSED AT BUDGET";
    default: return "NOT RUN";
    }
}

void igi_stack_cell_format(int32_t type_tag, int32_t value, char *out_text,
                           size_t out_size)
{
    if (out_text == NULL || out_size == 0)
        return;
    if (type_tag == IGI_STACK_TYPE_REAL) {
        float real_value = 0.0f;
        memcpy(&real_value, &value, sizeof(real_value));
        snprintf(out_text, out_size, "%.9g", (double)real_value);
    } else {
        snprintf(out_text, out_size, "%d", (int)value);
    }
}

/* ---- File explorer panel ---------------------------------------------- */

typedef struct IgiExplorerChild {
    char name[IGI_EXPLORER_NAME_CHARS];
    int is_directory;
} IgiExplorerChild;

static int explorer_path_is_directory(const char *target_path)
{
#ifdef _WIN32
    struct _stat info;
    if (_stat(target_path, &info) != 0)
        return 0;
    return (info.st_mode & _S_IFDIR) != 0;
#else
    struct stat info;
    if (lstat(target_path, &info) != 0)
        return 0;
    return S_ISDIR(info.st_mode);
#endif
}

static void explorer_join(const char *directory_path, const char *child_name,
                          char *out_path, size_t out_size)
{
    size_t length = strlen(directory_path);
    if (length > 0 && (directory_path[length - 1] == '/' ||
                       directory_path[length - 1] == '\\'))
        snprintf(out_path, out_size, "%s%s", directory_path, child_name);
    else
        snprintf(out_path, out_size, "%s/%s", directory_path, child_name);
}

static int explorer_compare_children(const void *left, const void *right)
{
    const IgiExplorerChild *first = (const IgiExplorerChild *)left;
    const IgiExplorerChild *second = (const IgiExplorerChild *)right;
    if (first->is_directory != second->is_directory)
        return first->is_directory ? -1 : 1;
    return strcmp(first->name, second->name);
}

int igi_explorer_model_is_expanded(const IgiExplorerModel *model,
                                   const char *directory_path)
{
    if (model == NULL || directory_path == NULL)
        return 0;
    for (size_t index = 0; index < model->expanded_count; index++) {
        if (strcmp(model->expanded_paths[index], directory_path) == 0)
            return 1;
    }
    return 0;
}

static int explorer_expanded_add(IgiExplorerModel *model, const char *path)
{
    if (igi_explorer_model_is_expanded(model, path))
        return 1;
    if (model->expanded_count >= IGI_EXPLORER_MAX_EXPANDED)
        return 0;
    snprintf(model->expanded_paths[model->expanded_count],
             IGI_EXPLORER_PATH_CHARS, "%s", path);
    model->expanded_count++;
    return 1;
}

static void explorer_expanded_remove_prefix(IgiExplorerModel *model,
                                            const char *path)
{
    size_t path_length = strlen(path);
    size_t target = 0;
    for (size_t index = 0; index < model->expanded_count; index++) {
        const char *candidate = model->expanded_paths[index];
        int same = strcmp(candidate, path) == 0;
        int child = strncmp(candidate, path, path_length) == 0 &&
                    (candidate[path_length] == '/' ||
                     candidate[path_length] == '\\');
        if (same || child)
            continue;
        if (target != index)
            memcpy(model->expanded_paths[target], candidate,
                   IGI_EXPLORER_PATH_CHARS);
        target++;
    }
    model->expanded_count = target;
}

static void explorer_scan_directory(IgiExplorerModel *model,
                                    const char *directory_path, int depth)
{
    if (depth > IGI_EXPLORER_MAX_DEPTH ||
        model->entry_count >= IGI_EXPLORER_MAX_ENTRIES)
        return;

    IgiExplorerChild *children = NULL;
    size_t child_count = 0;
    size_t child_capacity = 0;

#ifdef _WIN32
    char pattern[IGI_EXPLORER_PATH_CHARS];
    explorer_join(directory_path, "*", pattern, sizeof(pattern));
    struct _finddata_t found;
    intptr_t handle = _findfirst(pattern, &found);
    if (handle != -1) {
        do {
            const char *child_name = found.name;
            if (child_name[0] == '.')
                continue;
            if (child_count == child_capacity) {
                size_t next_capacity = child_capacity == 0 ? 32 : child_capacity * 2;
                IgiExplorerChild *grown = realloc(children, next_capacity * sizeof(*children));
                if (grown == NULL)
                    break;
                children = grown;
                child_capacity = next_capacity;
            }
            IgiExplorerChild *child = &children[child_count++];
            snprintf(child->name, IGI_EXPLORER_NAME_CHARS, "%s", child_name);
            child->is_directory = (found.attrib & _A_SUBDIR) != 0;
        } while (_findnext(handle, &found) == 0);
        _findclose(handle);
    }
#else
    DIR *folder = opendir(directory_path);
    if (folder != NULL) {
        struct dirent *item = NULL;
        while ((item = readdir(folder)) != NULL) {
            const char *child_name = item->d_name;
            if (child_name[0] == '.')
                continue;
            char child_path[IGI_EXPLORER_PATH_CHARS];
            explorer_join(directory_path, child_name, child_path,
                          sizeof(child_path));
            if (child_count == child_capacity) {
                size_t next_capacity = child_capacity == 0 ? 32 : child_capacity * 2;
                IgiExplorerChild *grown = realloc(children, next_capacity * sizeof(*children));
                if (grown == NULL)
                    break;
                children = grown;
                child_capacity = next_capacity;
            }
            IgiExplorerChild *child = &children[child_count++];
            snprintf(child->name, IGI_EXPLORER_NAME_CHARS, "%s", child_name);
            child->is_directory = explorer_path_is_directory(child_path);
        }
        closedir(folder);
    }
#endif

    if (child_count > 1)
        qsort(children, child_count, sizeof(*children),
              explorer_compare_children);

    for (size_t index = 0; index < child_count; index++) {
        if (model->entry_count >= IGI_EXPLORER_MAX_ENTRIES)
            break;
        const IgiExplorerChild *child = &children[index];
        IgiExplorerEntry *entry = &model->entries[model->entry_count++];
        snprintf(entry->name, sizeof(entry->name), "%s", child->name);
        explorer_join(directory_path, child->name, entry->path,
                      sizeof(entry->path));
        entry->is_directory = child->is_directory;
        entry->depth = depth;
        entry->expanded = child->is_directory &&
                          igi_explorer_model_is_expanded(model, entry->path);
        if (entry->expanded)
            explorer_scan_directory(model, entry->path, depth + 1);
    }
    free(children);
}

void igi_explorer_model_init(IgiExplorerModel *model)
{
    if (model == NULL)
        return;
    memset(model, 0, sizeof(*model));
}

void igi_explorer_model_refresh(IgiExplorerModel *model)
{
    if (model == NULL)
        return;
    model->entry_count = 0;
    if (model->root_path[0] == '\0')
        return;
    explorer_scan_directory(model, model->root_path, 0);
}

void igi_explorer_model_set_root(IgiExplorerModel *model, const char *root_path)
{
    if (model == NULL)
        return;
    if (root_path == NULL)
        root_path = "";
    size_t length = strlen(root_path);
    while (length > 1 && (root_path[length - 1] == '/' ||
                          root_path[length - 1] == '\\'))
        length--;
    snprintf(model->root_path, sizeof(model->root_path), "%.*s",
             (int)length, root_path);
    model->expanded_count = 0;
    igi_explorer_model_refresh(model);
}

int igi_explorer_model_toggle(IgiExplorerModel *model, size_t entry_index)
{
    if (model == NULL || entry_index >= model->entry_count)
        return 0;
    IgiExplorerEntry snapshot = model->entries[entry_index];
    if (!snapshot.is_directory)
        return 0;
    if (igi_explorer_model_is_expanded(model, snapshot.path))
        explorer_expanded_remove_prefix(model, snapshot.path);
    else if (!explorer_expanded_add(model, snapshot.path))
        return 0;
    igi_explorer_model_refresh(model);
    return 1;
}
