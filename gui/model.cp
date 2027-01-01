/*
 * igi1vm GUI model: drives the public C API and splits the disassembly text
 * into rows the GUI can draw.  This file holds no second copy of the QVM
 * semantics: assembling, disassembling, running and inspecting all go through
 * igi1vm_* entry points from include/igi1vm.h.
 */
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif

#include "model.hp"
#include "opcode_table.hp"

#define GUI_FILE_LIMIT (4 * 1024 * 1024)

static int gui_read_file(const char *path, char **out_text, int *out_length)
{
    FILE *stream = fopen(path, "rb");
    if (stream == NULL)
        return GUI_FAILED;
    CPLUS_NULLABLE char *text = NULL;
    int length = 0;
    int read_ok = GUI_FAILED;
    if (fseek(stream, 0, SEEK_END) == 0) {
        long size = ftell(stream);
        if (size >= 0 && size <= GUI_FILE_LIMIT) {
            rewind(stream);
            text = (char *)malloc((size_t)size + 1);
            if (text != NULL) {
                size_t read_bytes = fread(text, 1, (size_t)size, stream);
                text[read_bytes] = '\0';
                length = (int)read_bytes;
                read_ok = GUI_OK;
            }
        }
    }
    fclose(stream);
    if (read_ok == GUI_OK) {
        *out_text = text;
        *out_length = length;
    } else if (text != NULL) {
        free(text);
    }
    return read_ok;
}

static void gui_temporary_path(char *buffer, int size, const char *suffix)
{
    const char *directory = getenv("TMPDIR");
    if (directory == NULL || directory[0] == '\0')
        directory = "/tmp";
#ifdef _WIN32
    int process = _getpid();
#else
    int process = (int)getpid();
#endif
    snprintf(buffer, (size_t)size, "%s/igi1vm-gui-%d%s", directory, process, suffix);
}

static void gui_model_clear_rows(GuiModel *model)
{
    model->row_count = 0;
    if (model->disassembly_text != NULL) {
        free(model->disassembly_text);
        model->disassembly_text = NULL;
    }
    model->disassembly_length = 0;
}

/* Split the .qas text into rows in place: each newline becomes the string
 * terminator of the row that ends there, so a row is a plain C string. */
static void gui_model_split_rows(GuiModel *model)
{
    char *text = model->disassembly_text;
    if (text == NULL)
        return;
    int length = model->disassembly_length;
    int row_start = 0;
    for (int index = 0; index < length && model->row_count < GUI_MAX_ROWS; index++) {
        if (text[index] != '\n')
            continue;
        int row_end = index;
        if (row_end > row_start && text[row_end - 1] == '\r')
            row_end--;
        text[row_end] = '\0';
        if (row_end > row_start) {
            GuiDisassemblyRow *row = &model->rows[model->row_count];
            row->number = model->row_count;
            row->start = row_start;
            row->length = row_end - row_start;
            model->row_count++;
        }
        row_start = index + 1;
    }
    if (row_start < length && model->row_count < GUI_MAX_ROWS) {
        int row_end = length;
        if (row_end > row_start && text[row_end - 1] == '\r')
            row_end--;
        text[row_end] = '\0';
        if (row_end > row_start) {
            GuiDisassemblyRow *row = &model->rows[model->row_count];
            row->number = model->row_count;
            row->start = row_start;
            row->length = row_end - row_start;
            model->row_count++;
        }
    }
}

static void gui_trim(char *text)
{
    int start = 0;
    while (text[start] != '\0' && isspace((unsigned char)text[start]))
        start++;
    int length = (int)strlen(text);
    while (length > start && isspace((unsigned char)text[length - 1]))
        length--;
    int out = 0;
    for (int index = start; index < length; index++)
        text[out++] = text[index];
    text[out] = '\0';
}

static void gui_settings_path(char *path, int size)
{
    const char *configured = getenv("IGI1VM_INI");
    if (configured != NULL && configured[0] != '\0')
        snprintf(path, (size_t)size, "%s", configured);
    else
        snprintf(path, (size_t)size, "igi1vm.ini");
}

void gui_model_settings_path(char *buffer, int size)
{
    if (buffer == NULL || size <= 0)
        return;
    gui_settings_path(buffer, size);
}

void gui_model_load_settings(GuiModel *model)
{
    model->theme = GUI_THEME_DARK;
    char path[GUI_PATH_CHARS];
    gui_settings_path(path, sizeof(path));
    FILE *stream = fopen(path, "rb");
    if (stream == NULL)
        return;
    char line[1024];
    char section[64] = "";
    while (fgets(line, sizeof(line), stream) != NULL) {
        gui_trim(line);
        if (line[0] == '\0' || line[0] == ';' || line[0] == '#')
            continue;
        if (line[0] == '[') {
            char *close = strchr(line, ']');
            if (close != NULL) {
                close[0] = '\0';
                gui_trim(line + 1);
                snprintf(section, sizeof(section), "%s", line + 1);
            }
            continue;
        }
        if (strcmp(section, "gui") != 0)
            continue;
        char *equals = strchr(line, '=');
        if (equals == NULL)
            continue;
        equals[0] = '\0';
        gui_trim(line);
        gui_trim(equals + 1);
        if (strcmp(line, "theme") != 0)
            continue;
        if (strcmp(equals + 1, "light") == 0)
            model->theme = GUI_THEME_LIGHT;
        else if (strcmp(equals + 1, "dark") == 0)
            model->theme = GUI_THEME_DARK;
    }
    fclose(stream);
}

typedef struct GuiTextBuffer {
    CPLUS_NULLABLE char *text;
    int length;
    int capacity;
} GuiTextBuffer;

static void gui_buffer_append(GuiTextBuffer *buffer, const char *text)
{
    int add = (int)strlen(text);
    if (buffer->text == NULL || buffer->length + add >= buffer->capacity)
        return;
    for (int index = 0; index < add; index++)
        buffer->text[buffer->length + index] = text[index];
    buffer->length += add;
    buffer->text[buffer->length] = '\0';
}

static void gui_buffer_append_range(GuiTextBuffer *buffer, const char *text,
                                    int start, int length)
{
    if (buffer->text == NULL || buffer->length + length >= buffer->capacity)
        return;
    for (int index = 0; index < length; index++)
        buffer->text[buffer->length + index] = text[start + index];
    buffer->length += length;
    buffer->text[buffer->length] = '\0';
}

static void gui_buffer_append_theme(GuiTextBuffer *buffer, const char *value)
{
    char *text = buffer->text;
    if (text != NULL && buffer->length > 0 && text[buffer->length - 1] != '\n')
        gui_buffer_append(buffer, "\n");
    gui_buffer_append(buffer, "theme = ");
    gui_buffer_append(buffer, value);
    gui_buffer_append(buffer, "\n");
}

int gui_model_set_theme(GuiModel *model, int theme)
{
    if (model == NULL)
        return GUI_FAILED;
    model->theme = theme == GUI_THEME_LIGHT ? GUI_THEME_LIGHT : GUI_THEME_DARK;
    const char *value = model->theme == GUI_THEME_LIGHT ? "light" : "dark";

    char path[GUI_PATH_CHARS];
    gui_settings_path(path, sizeof(path));
    CPLUS_NULLABLE char *existing = NULL;
    int existing_length = 0;
    if (gui_read_file(path, &existing, &existing_length) != GUI_OK)
        existing_length = 0;

    int capacity = GUI_FILE_LIMIT + 4096;
    GuiTextBuffer output;
    output.text = (char *)malloc((size_t)capacity);
    output.length = 0;
    output.capacity = capacity;
    if (output.text == NULL) {
        if (existing != NULL)
            free(existing);
        return GUI_FAILED;
    }
    output.text[0] = '\0';

    const char *source = existing != NULL ? existing : "";
    int source_length = existing != NULL ? existing_length : 0;
    char section[64] = "";
    int in_gui = 0;
    int saw_gui = 0;
    int wrote_theme = 0;
    int position = 0;
    while (position < source_length) {
        int line_start = position;
        while (position < source_length && source[position] != '\n')
            position++;
        int line_end = position;
        if (position < source_length && source[position] == '\n')
            position++;
        int raw_length = position - line_start;
        int text_length = line_end - line_start;
        if (text_length > 0 && source[line_start + text_length - 1] == '\r')
            text_length--;
        char line[1024];
        int copy = text_length < (int)sizeof(line) - 1 ? text_length : (int)sizeof(line) - 1;
        for (int index = 0; index < copy; index++)
            line[index] = source[line_start + index];
        line[copy] = '\0';
        gui_trim(line);

        if (line[0] == '[') {
            char *close = strchr(line, ']');
            if (close != NULL) {
                close[0] = '\0';
                gui_trim(line + 1);
                snprintf(section, sizeof(section), "%s", line + 1);
                in_gui = strcmp(section, "gui") == 0;
                if (in_gui)
                    saw_gui = 1;
            }
            gui_buffer_append_range(&output, source, line_start, raw_length);
            if (in_gui && !wrote_theme) {
                gui_buffer_append_theme(&output, value);
                wrote_theme = 1;
            }
        } else if (in_gui) {
            int theme_key = 0;
            char key_line[1024];
            snprintf(key_line, sizeof(key_line), "%s", line);
            char *equals = strchr(key_line, '=');
            if (line[0] != '\0' && line[0] != ';' && line[0] != '#' && equals != NULL) {
                equals[0] = '\0';
                gui_trim(key_line);
                if (strcmp(key_line, "theme") == 0)
                    theme_key = 1;
            }
            if (!theme_key) {
                gui_buffer_append_range(&output, source, line_start, raw_length);
            } else if (!wrote_theme) {
                gui_buffer_append_theme(&output, value);
                wrote_theme = 1;
            }
        } else {
            gui_buffer_append_range(&output, source, line_start, raw_length);
        }
    }
    if (!saw_gui) {
        char *text = output.text;
        if (text != NULL && output.length > 0 && text[output.length - 1] != '\n')
            gui_buffer_append(&output, "\n");
        gui_buffer_append(&output, "[gui]\n");
        gui_buffer_append_theme(&output, value);
    }

    FILE *stream = fopen(path, "wb");
    int saved = GUI_FAILED;
    if (stream != NULL) {
        size_t written = fwrite(output.text, 1, (size_t)output.length, stream);
        saved = written == (size_t)output.length ? GUI_OK : GUI_FAILED;
        fclose(stream);
    }
    free(output.text);
    if (existing != NULL)
        free(existing);
    return saved;
}

void gui_model_init(GuiModel *model)
{
    memset(model, 0, sizeof(*model));
    igi1vm_init();
    gui_model_load_settings(model);
    snprintf(model->status, sizeof(model->status),
             "Open a .qvm image or assemble a .qas script to begin.");
}

void gui_model_set_paths(GuiModel *model, const char *CPLUS_NULLABLE qvm_path,
                          const char *CPLUS_NULLABLE qas_path)
{
    if (qvm_path != NULL)
        snprintf(model->qvm_path, sizeof(model->qvm_path), "%s", qvm_path);
    if (qas_path != NULL)
        snprintf(model->qas_path, sizeof(model->qas_path), "%s", qas_path);
}

int gui_model_open_qvm(GuiModel *model, const char *qvm_path)
{
    gui_model_set_paths(model, qvm_path, NULL);
    model->error[0] = '\0';
    char message[512] = { 0 };
    igi1vm_status result = igi1vm_read_image_info(model->qvm_path, &model->image_info,
                                                  message, sizeof(message));
    if (result != IGI1VM_OK) {
        model->has_image = 0;
        snprintf(model->error, sizeof(model->error), "%s",
                 message[0] != '\0' ? message : "Could not read QVM image.");
        snprintf(model->status, sizeof(model->status), "Open failed.");
        return GUI_FAILED;
    }
    model->has_image = 1;
    model->has_snapshot = 0;
    model->roundtrip_ok = 0;
    if (gui_model_disassemble(model) != GUI_OK)
        return GUI_FAILED;
    snprintf(model->status, sizeof(model->status),
             "Loaded %s (%u instructions).", model->qvm_path,
             (unsigned)model->image_info.instruction_count);
    return GUI_OK;
}

int gui_model_disassemble(GuiModel *model)
{
    if (model->qvm_path[0] == '\0') {
        snprintf(model->error, sizeof(model->error), "Enter a .qvm path first.");
        snprintf(model->status, sizeof(model->status), "Disassembly failed.");
        return GUI_FAILED;
    }
    if (model->qas_path[0] == '\0') {
        snprintf(model->qas_path, sizeof(model->qas_path), "%s", model->qvm_path);
        int length = (int)strlen(model->qas_path);
        if (length > 5 && strcmp(model->qas_path + length - 4, ".qvm") == 0)
            snprintf(model->qas_path + length - 4, 5, ".qas");
    }
    model->error[0] = '\0';
    char message[512] = { 0 };
    igi1vm_status result = igi1vm_decompile(model->qvm_path, model->qas_path, 0,
                                            message, sizeof(message));
    if (result != IGI1VM_OK) {
        snprintf(model->error, sizeof(model->error), "%s",
                 message[0] != '\0' ? message : "Disassembly failed.");
        snprintf(model->status, sizeof(model->status), "Disassembly failed.");
        return GUI_FAILED;
    }
    gui_model_clear_rows(model);
    if (gui_read_file(model->qas_path, &model->disassembly_text,
                      &model->disassembly_length) != GUI_OK) {
        snprintf(model->error, sizeof(model->error),
                 "Disassembly was written but could not be read back.");
        snprintf(model->status, sizeof(model->status), "Disassembly failed.");
        return GUI_FAILED;
    }
    gui_model_split_rows(model);
    snprintf(model->status, sizeof(model->status), "Disassembled %d lines to %s.",
             model->row_count, model->qas_path);
    return GUI_OK;
}

int gui_model_assemble(GuiModel *model)
{
    if (model->qas_path[0] == '\0') {
        snprintf(model->error, sizeof(model->error), "Enter a .qas path first.");
        snprintf(model->status, sizeof(model->status), "Assembly failed.");
        return GUI_FAILED;
    }
    if (model->qvm_path[0] == '\0') {
        snprintf(model->qvm_path, sizeof(model->qvm_path), "%s", model->qas_path);
        int length = (int)strlen(model->qvm_path);
        if (length > 5 && strcmp(model->qvm_path + length - 4, ".qas") == 0)
            snprintf(model->qvm_path + length - 4, 5, ".qvm");
    }
    model->error[0] = '\0';
    char message[512] = { 0 };
    igi1vm_status result = igi1vm_compile(model->qas_path, model->qvm_path,
                                          message, sizeof(message));
    if (result != IGI1VM_OK) {
        snprintf(model->error, sizeof(model->error), "%s",
                 message[0] != '\0' ? message : "Assembly failed.");
        snprintf(model->status, sizeof(model->status), "Assembly failed.");
        return GUI_FAILED;
    }
    model->has_image = 1;
    model->has_snapshot = 0;
    model->roundtrip_ok = 0;
    igi1vm_read_image_info(model->qvm_path, &model->image_info, message, sizeof(message));
    snprintf(model->status, sizeof(model->status),
             "Assembled %s (%u instructions).", model->qvm_path,
             (unsigned)model->image_info.instruction_count);
    return GUI_OK;
}

int gui_model_run(GuiModel *model)
{
    if (model->qvm_path[0] == '\0') {
        snprintf(model->error, sizeof(model->error), "Enter a .qvm path first.");
        snprintf(model->status, sizeof(model->status), "Run failed.");
        return GUI_FAILED;
    }
    model->error[0] = '\0';
    char message[512] = { 0 };
    igi1vm_status result = igi1vm_run_snapshot(model->qvm_path, &model->snapshot,
                                               message, sizeof(message));
    model->has_snapshot = 1;
    if (result != IGI1VM_OK) {
        snprintf(model->error, sizeof(model->error), "%s",
                 message[0] != '\0' ? message : "VM execution failed.");
        snprintf(model->status, sizeof(model->status), "VM stopped with error %d.",
                 (int)model->snapshot.error);
        return GUI_FAILED;
    }
    snprintf(model->status, sizeof(model->status),
             "VM executed to BRK: pc=%d, sp=%d, stack depth=%d.",
             (int)model->snapshot.pc, (int)model->snapshot.sp,
             (int)model->snapshot.stack_depth);
    return GUI_OK;
}

int gui_model_verify_roundtrip(GuiModel *model)
{
    if (model->qvm_path[0] == '\0') {
        snprintf(model->error, sizeof(model->error), "Enter a .qvm path first.");
        snprintf(model->status, sizeof(model->status), "Round-trip failed.");
        return GUI_FAILED;
    }
    model->error[0] = '\0';
    char round_text[GUI_PATH_CHARS];
    char round_image[GUI_PATH_CHARS];
    gui_temporary_path(round_text, sizeof(round_text), ".qas");
    gui_temporary_path(round_image, sizeof(round_image), ".qvm");

    char message[512] = { 0 };
    igi1vm_status decompiled = igi1vm_decompile(model->qvm_path, round_text, 0,
                                                message, sizeof(message));
    if (decompiled != IGI1VM_OK) {
        remove(round_text);
        remove(round_image);
        snprintf(model->error, sizeof(model->error), "%s",
                 message[0] != '\0' ? message : "Disassembly failed.");
        snprintf(model->status, sizeof(model->status), "Round-trip failed.");
        model->roundtrip_ok = 0;
        return GUI_FAILED;
    }
    igi1vm_status assembled = igi1vm_compile(round_text, round_image, message,
                                             sizeof(message));
    remove(round_text);
    if (assembled != IGI1VM_OK) {
        remove(round_image);
        snprintf(model->error, sizeof(model->error), "%s",
                 message[0] != '\0' ? message : "Round-trip assembly failed.");
        snprintf(model->status, sizeof(model->status), "Round-trip failed.");
        model->roundtrip_ok = 0;
        return GUI_FAILED;
    }
    CPLUS_NULLABLE char *original = NULL;
    CPLUS_NULLABLE char *rebuilt = NULL;
    int original_length = 0;
    int rebuilt_length = 0;
    int read_ok = gui_read_file(model->qvm_path, &original, &original_length) == GUI_OK &&
                  gui_read_file(round_image, &rebuilt, &rebuilt_length) == GUI_OK;
    remove(round_image);
    int identical = read_ok && original_length == rebuilt_length &&
                    memcmp(original, rebuilt, (size_t)original_length) == 0;
    if (original != NULL)
        free(original);
    if (rebuilt != NULL)
        free(rebuilt);
    model->roundtrip_ok = identical;
    if (!identical) {
        snprintf(model->error, sizeof(model->error),
                 "Reassembled image differs from the input.");
        snprintf(model->status, sizeof(model->status), "Round-trip failed.");
        return GUI_FAILED;
    }
    snprintf(model->status, sizeof(model->status),
             "Round-trip verified: disassembly reassembled byte-identically.");
    return GUI_OK;
}

const char *gui_model_row_text(const GuiModel *model, int row_index)
{
    if (model->disassembly_text == NULL || row_index < 0 || row_index >= model->row_count)
        return "";
    return model->disassembly_text + model->rows[row_index].start;
}

const char *gui_stack_type_name(int32_t type_tag)
{
    switch (type_tag) {
    case 1: return "INT";
    case 2: return "REAL";
    case 3: return "STRING";
    case 4: return "NAME";
    case 5: return "ADDRESS";
    case 6: return "SYMBOL";
    case 7: return "DATA";
    default: return "UNKNOWN";
    }
}

const GuiOpcodeRow *gui_opcode_table(void)
{
    return gui_opcode_rows;
}

static int gui_text_contains_ignore_case(const char *text, const char *needle)
{
    if (needle == NULL || needle[0] == '\0')
        return 1;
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

int gui_opcode_row_matches(const GuiOpcodeRow *row, const char *filter)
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
    return gui_text_contains_ignore_case(haystack, filter);
}

