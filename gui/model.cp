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

void GuiModel::clear_rows(void)
{
    this->row_count = 0;
    if (this->disassembly_text != NULL) {
        free(this->disassembly_text);
        this->disassembly_text = NULL;
    }
    this->disassembly_length = 0;
}

/* Split the .qas text into rows in place: each newline becomes the string
 * terminator of the row that ends there, so a row is a plain C string. */
void GuiModel::split_rows(void)
{
    char *text = this->disassembly_text;
    if (text == NULL)
        return;
    int length = this->disassembly_length;
    int row_start = 0;
    for (int index = 0; index < length && this->row_count < GUI_MAX_ROWS; index++) {
        if (text[index] != '\n')
            continue;
        int row_end = index;
        if (row_end > row_start && text[row_end - 1] == '\r')
            row_end--;
        text[row_end] = '\0';
        if (row_end > row_start) {
            GuiDisassemblyRow *row = &this->rows[this->row_count];
            row->number = this->row_count;
            row->start = row_start;
            row->length = row_end - row_start;
            this->row_count++;
        }
        row_start = index + 1;
    }
    if (row_start < length && this->row_count < GUI_MAX_ROWS) {
        int row_end = length;
        if (row_end > row_start && text[row_end - 1] == '\r')
            row_end--;
        text[row_end] = '\0';
        if (row_end > row_start) {
            GuiDisassemblyRow *row = &this->rows[this->row_count];
            row->number = this->row_count;
            row->start = row_start;
            row->length = row_end - row_start;
            this->row_count++;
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

void GuiModel::settings_path(char *buffer, int size)
{
    if (buffer == NULL || size <= 0)
        return;
    gui_settings_path(buffer, size);
}

void GuiModel::load_settings(void)
{
    try {
        this->theme = GUI_THEME_DARK;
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
                this->theme = GUI_THEME_LIGHT;
            else if (strcmp(equals + 1, "dark") == 0)
                this->theme = GUI_THEME_DARK;
        }
        fclose(stream);

    } catch (Exception err) {
        this->theme = GUI_THEME_DARK;
    }}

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

int GuiModel::set_theme(int theme)
{
    try {
        this->theme = theme == GUI_THEME_LIGHT ? GUI_THEME_LIGHT : GUI_THEME_DARK;
        const char *value = this->theme == GUI_THEME_LIGHT ? "light" : "dark";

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

    } catch (Exception err) {
        snprintf(this->error, sizeof(this->error), "%s",
                 err.message[0] != '\0' ? err.message
                                         : "Unexpected GUI runtime error.");
        snprintf(this->status, sizeof(this->status), "Operation failed.");
        return GUI_FAILED;
    }}

void GuiModel::init(void)
{
    memset(this, 0, sizeof(GuiModel));
    igi1vm_init();
    this->load_settings();
    snprintf(this->status, sizeof(this->status),
             "Open a .qvm image or assemble a .qas script to begin.");
}

void GuiModel::set_paths(const char *CPLUS_NULLABLE qvm_path,
                         const char *CPLUS_NULLABLE qas_path)
{
    if (qvm_path != NULL)
        snprintf(this->qvm_path, sizeof(this->qvm_path), "%s", qvm_path);
    if (qas_path != NULL)
        snprintf(this->qas_path, sizeof(this->qas_path), "%s", qas_path);
}

int GuiModel::open_qvm(const char *qvm_path)
{
    try {
        this->set_paths(qvm_path, NULL);
        this->error[0] = '\0';
        char message[512] = { 0 };
        igi1vm_status result = igi1vm_read_image_info(this->qvm_path, &this->image_info,
                                                      message, sizeof(message));
        if (result != IGI1VM_OK) {
            this->has_image = 0;
            snprintf(this->error, sizeof(this->error), "%s",
                     message[0] != '\0' ? message : "Could not read QVM image.");
            snprintf(this->status, sizeof(this->status), "Open failed.");
            return GUI_FAILED;
        }
        this->has_image = 1;
        this->has_snapshot = 0;
        this->roundtrip_ok = 0;
        this->close_vm();
        this->outcome = GUI_OUTCOME_NONE;
        this->instructions_executed = 0;
        if (this->disassemble() != GUI_OK)
            return GUI_FAILED;
        snprintf(this->status, sizeof(this->status),
                 "Loaded %s (%u instructions).", this->qvm_path,
                 (unsigned)this->image_info.instruction_count);
        return GUI_OK;

    } catch (Exception err) {
        snprintf(this->error, sizeof(this->error), "%s",
                 err.message[0] != '\0' ? err.message
                                         : "Unexpected GUI runtime error.");
        snprintf(this->status, sizeof(this->status), "Operation failed.");
        return GUI_FAILED;
    }}

int GuiModel::disassemble(void)
{
    try {
        if (this->qvm_path[0] == '\0') {
            snprintf(this->error, sizeof(this->error), "Enter a .qvm path first.");
            snprintf(this->status, sizeof(this->status), "Disassembly failed.");
            return GUI_FAILED;
        }
        if (this->qas_path[0] == '\0') {
            snprintf(this->qas_path, sizeof(this->qas_path), "%s", this->qvm_path);
            int length = (int)strlen(this->qas_path);
            if (length > 5 && strcmp(this->qas_path + length - 4, ".qvm") == 0)
                snprintf(this->qas_path + length - 4, 5, ".qas");
        }
        this->error[0] = '\0';
        this->close_vm();
        this->outcome = GUI_OUTCOME_NONE;
        char message[512] = { 0 };
        igi1vm_status result = igi1vm_decompile(this->qvm_path, this->qas_path, 0,
                                                message, sizeof(message));
        if (result != IGI1VM_OK) {
            snprintf(this->error, sizeof(this->error), "%s",
                     message[0] != '\0' ? message : "Disassembly failed.");
            snprintf(this->status, sizeof(this->status), "Disassembly failed.");
            return GUI_FAILED;
        }
        this->clear_rows();
        if (gui_read_file(this->qas_path, &this->disassembly_text,
                          &this->disassembly_length) != GUI_OK) {
            snprintf(this->error, sizeof(this->error),
                     "Disassembly was written but could not be read back.");
            snprintf(this->status, sizeof(this->status), "Disassembly failed.");
            return GUI_FAILED;
        }
        this->split_rows();
        snprintf(this->status, sizeof(this->status), "Disassembled %d lines to %s.",
                 this->row_count, this->qas_path);
        return GUI_OK;

    } catch (Exception err) {
        snprintf(this->error, sizeof(this->error), "%s",
                 err.message[0] != '\0' ? err.message
                                         : "Unexpected GUI runtime error.");
        snprintf(this->status, sizeof(this->status), "Operation failed.");
        return GUI_FAILED;
    }}

int GuiModel::assemble(void)
{
    try {
        if (this->qas_path[0] == '\0') {
            snprintf(this->error, sizeof(this->error), "Enter a .qas path first.");
            snprintf(this->status, sizeof(this->status), "Assembly failed.");
            return GUI_FAILED;
        }
        if (this->qvm_path[0] == '\0') {
            snprintf(this->qvm_path, sizeof(this->qvm_path), "%s", this->qas_path);
            int length = (int)strlen(this->qvm_path);
            if (length > 5 && strcmp(this->qvm_path + length - 4, ".qas") == 0)
                snprintf(this->qvm_path + length - 4, 5, ".qvm");
        }
        this->error[0] = '\0';
        this->close_vm();
        this->outcome = GUI_OUTCOME_NONE;
        char message[512] = { 0 };
        igi1vm_status result = igi1vm_compile(this->qas_path, this->qvm_path,
                                              message, sizeof(message));
        if (result != IGI1VM_OK) {
            snprintf(this->error, sizeof(this->error), "%s",
                     message[0] != '\0' ? message : "Assembly failed.");
            snprintf(this->status, sizeof(this->status), "Assembly failed.");
            return GUI_FAILED;
        }
        this->has_image = 1;
        this->has_snapshot = 0;
        this->roundtrip_ok = 0;
        igi1vm_read_image_info(this->qvm_path, &this->image_info, message, sizeof(message));
        snprintf(this->status, sizeof(this->status),
                 "Assembled %s (%u instructions).", this->qvm_path,
                 (unsigned)this->image_info.instruction_count);
        return GUI_OK;

    } catch (Exception err) {
        snprintf(this->error, sizeof(this->error), "%s",
                 err.message[0] != '\0' ? err.message
                                         : "Unexpected GUI runtime error.");
        snprintf(this->status, sizeof(this->status), "Operation failed.");
        return GUI_FAILED;
    }}

void GuiModel::close_vm(void)
{
    if (this->vm_session != NULL) {
        igi1vm_vm_close(this->vm_session);
        this->vm_session = NULL;
    }
    this->has_vm = 0;
}

int GuiModel::vm_is_runnable(void)
{
    return this->has_vm && this->vm_session != NULL &&
           this->outcome != GUI_OUTCOME_NONE &&
           this->outcome != GUI_OUTCOME_STOPPED &&
           this->outcome != GUI_OUTCOME_ERROR;
}

void GuiModel::describe_outcome(void)
{
    switch (this->outcome) {
    case GUI_OUTCOME_LOADED:
        snprintf(this->status, sizeof(this->status),
                 "Loaded at pc %d: sp %d, tsp %d, stack depth %d.",
                 (int)this->snapshot.pc, (int)this->snapshot.sp,
                 (int)this->snapshot.tsp, (int)this->snapshot.stack_depth);
        break;
    case GUI_OUTCOME_STEPPED:
        snprintf(this->status, sizeof(this->status),
                 "Stepped to pc %d after %d instruction%s: stack depth %d.",
                 (int)this->snapshot.pc, (int)this->instructions_executed,
                 this->instructions_executed == 1 ? "" : "s",
                 (int)this->snapshot.stack_depth);
        break;
    case GUI_OUTCOME_STOPPED:
        snprintf(this->status, sizeof(this->status),
                 "Ran to BRK at pc %d after %d instruction%s: stack depth %d.",
                 (int)this->snapshot.pc, (int)this->instructions_executed,
                 this->instructions_executed == 1 ? "" : "s",
                 (int)this->snapshot.stack_depth);
        break;
    case GUI_OUTCOME_BUDGET:
        snprintf(this->status, sizeof(this->status),
                 "Paused after %d instructions at pc %d (step budget reached).",
                 (int)this->instructions_executed, (int)this->snapshot.pc);
        break;
    default:
        snprintf(this->status, sizeof(this->status), "No VM state.");
        break;
    }
}

int GuiModel::load_vm(void)
{
    try {
        this->close_vm();
        this->error[0] = '\0';
        this->outcome = GUI_OUTCOME_NONE;
        if (this->qvm_path[0] == '\0') {
            snprintf(this->error, sizeof(this->error), "Enter a .qvm path first.");
            snprintf(this->status, sizeof(this->status), "Load failed.");
            return GUI_FAILED;
        }
        char message[512] = { 0 };
        CPLUS_NULLABLE igi1vm_vm *session = NULL;
        igi1vm_status result = igi1vm_vm_open(this->qvm_path, &session, message,
                                              sizeof(message));
        if (result != IGI1VM_OK) {
            this->has_vm = 0;
            this->has_snapshot = 0;
            snprintf(this->error, sizeof(this->error), "%s",
                     message[0] != '\0' ? message
                                         : "Could not load the QVM image for execution.");
            snprintf(this->status, sizeof(this->status), "Load failed.");
            return GUI_FAILED;
        }
        this->vm_session = session;
        this->has_vm = 1;
        this->instructions_executed = 0;
        igi1vm_image_info info;
        if (igi1vm_read_image_info(this->qvm_path, &info, message, sizeof(message)) == IGI1VM_OK) {
            this->image_info = info;
            this->has_image = 1;
        }
        igi1vm_vm_read_snapshot(session, &this->snapshot, message, sizeof(message));
        this->has_snapshot = 1;
        this->outcome = GUI_OUTCOME_LOADED;
        this->describe_outcome();
        return GUI_OK;

    } catch (Exception err) {
        snprintf(this->error, sizeof(this->error), "%s",
                 err.message[0] != '\0' ? err.message
                                         : "Unexpected GUI runtime error.");
        snprintf(this->status, sizeof(this->status), "Operation failed.");
        return GUI_FAILED;
    }}

int GuiModel::step(void)
{
    try {
        if (!this->vm_is_runnable() && this->load_vm() != GUI_OK)
            return GUI_FAILED;
        this->error[0] = '\0';
        char message[512] = { 0 };
        igi1vm_status result = igi1vm_vm_step(this->vm_session, &this->snapshot,
                                              message, sizeof(message));
        this->instructions_executed = igi1vm_vm_instruction_count(this->vm_session);
        this->has_snapshot = 1;
        if (result != IGI1VM_OK) {
            this->outcome = GUI_OUTCOME_ERROR;
            snprintf(this->error, sizeof(this->error), "%s",
                     message[0] != '\0' ? message : "VM execution failed.");
            snprintf(this->status, sizeof(this->status),
                     "VM stopped with error %d (%s).", (int)this->snapshot.error,
                     this->vm_error_name(this->snapshot.error));
            return GUI_FAILED;
        }
        this->outcome = this->snapshot.stop ? GUI_OUTCOME_STOPPED : GUI_OUTCOME_STEPPED;
        this->describe_outcome();
        return GUI_OK;

    } catch (Exception err) {
        snprintf(this->error, sizeof(this->error), "%s",
                 err.message[0] != '\0' ? err.message
                                         : "Unexpected GUI runtime error.");
        snprintf(this->status, sizeof(this->status), "Operation failed.");
        return GUI_FAILED;
    }}

int GuiModel::run(void)
{
    try {
        if (!this->vm_is_runnable() && this->load_vm() != GUI_OK)
            return GUI_FAILED;
        this->error[0] = '\0';
        char message[512] = { 0 };
        igi1vm_status result = igi1vm_vm_run(this->vm_session, &this->snapshot,
                                             GUI_STEP_BUDGET, message, sizeof(message));
        this->instructions_executed = igi1vm_vm_instruction_count(this->vm_session);
        this->has_snapshot = 1;
        if (result != IGI1VM_OK) {
            this->outcome = GUI_OUTCOME_ERROR;
            snprintf(this->error, sizeof(this->error), "%s",
                     message[0] != '\0' ? message : "VM execution failed.");
            snprintf(this->status, sizeof(this->status),
                     "VM stopped with error %d (%s).", (int)this->snapshot.error,
                     this->vm_error_name(this->snapshot.error));
            return GUI_FAILED;
        }
        this->outcome = this->snapshot.stop ? GUI_OUTCOME_STOPPED : GUI_OUTCOME_BUDGET;
        this->describe_outcome();
        return GUI_OK;

    } catch (Exception err) {
        snprintf(this->error, sizeof(this->error), "%s",
                 err.message[0] != '\0' ? err.message
                                         : "Unexpected GUI runtime error.");
        snprintf(this->status, sizeof(this->status), "Operation failed.");
        return GUI_FAILED;
    }}

int GuiModel::reset_vm(void)
{
    return this->load_vm();
}

int GuiModel::verify_roundtrip(void)
{
    try {
        if (this->qvm_path[0] == '\0') {
            snprintf(this->error, sizeof(this->error), "Enter a .qvm path first.");
            snprintf(this->status, sizeof(this->status), "Round-trip failed.");
            return GUI_FAILED;
        }
        this->error[0] = '\0';
        this->close_vm();
        this->outcome = GUI_OUTCOME_NONE;
        char round_text[GUI_PATH_CHARS];
        char round_image[GUI_PATH_CHARS];
        gui_temporary_path(round_text, sizeof(round_text), ".qas");
        gui_temporary_path(round_image, sizeof(round_image), ".qvm");

        char message[512] = { 0 };
        igi1vm_status decompiled = igi1vm_decompile(this->qvm_path, round_text, 0,
                                                    message, sizeof(message));
        if (decompiled != IGI1VM_OK) {
            remove(round_text);
            remove(round_image);
            snprintf(this->error, sizeof(this->error), "%s",
                     message[0] != '\0' ? message : "Disassembly failed.");
            snprintf(this->status, sizeof(this->status), "Round-trip failed.");
            this->roundtrip_ok = 0;
            return GUI_FAILED;
        }
        igi1vm_status assembled = igi1vm_compile(round_text, round_image, message,
                                                 sizeof(message));
        remove(round_text);
        if (assembled != IGI1VM_OK) {
            remove(round_image);
            snprintf(this->error, sizeof(this->error), "%s",
                     message[0] != '\0' ? message : "Round-trip assembly failed.");
            snprintf(this->status, sizeof(this->status), "Round-trip failed.");
            this->roundtrip_ok = 0;
            return GUI_FAILED;
        }
        CPLUS_NULLABLE char *original = NULL;
        CPLUS_NULLABLE char *rebuilt = NULL;
        int original_length = 0;
        int rebuilt_length = 0;
        int read_ok = gui_read_file(this->qvm_path, &original, &original_length) == GUI_OK &&
                      gui_read_file(round_image, &rebuilt, &rebuilt_length) == GUI_OK;
        remove(round_image);
        int identical = read_ok && original_length == rebuilt_length &&
                        memcmp(original, rebuilt, (size_t)original_length) == 0;
        if (original != NULL)
            free(original);
        if (rebuilt != NULL)
            free(rebuilt);
        this->roundtrip_ok = identical;
        if (!identical) {
            snprintf(this->error, sizeof(this->error),
                     "Reassembled image differs from the input.");
            snprintf(this->status, sizeof(this->status), "Round-trip failed.");
            return GUI_FAILED;
        }
        snprintf(this->status, sizeof(this->status),
                 "Round-trip verified: disassembly reassembled byte-identically.");
        return GUI_OK;

    } catch (Exception err) {
        snprintf(this->error, sizeof(this->error), "%s",
                 err.message[0] != '\0' ? err.message
                                         : "Unexpected GUI runtime error.");
        snprintf(this->status, sizeof(this->status), "Operation failed.");
        return GUI_FAILED;
    }}

const char *GuiModel::row_text(int row_index)
{
    if (this->disassembly_text == NULL || row_index < 0 || row_index >= this->row_count)
        return "";
    return this->disassembly_text + this->rows[row_index].start;
}

const char *GuiModel::stack_type_name(int32_t type_tag)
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

const char *GuiModel::vm_error_name(int32_t error)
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

const char *GuiModel::outcome_name(int outcome)
{
    switch (outcome) {
    case GUI_OUTCOME_LOADED: return "LOADED";
    case GUI_OUTCOME_STEPPED: return "STEPPED";
    case GUI_OUTCOME_STOPPED: return "STOPPED AT BRK";
    case GUI_OUTCOME_ERROR: return "ERROR";
    case GUI_OUTCOME_BUDGET: return "PAUSED AT BUDGET";
    default: return "NOT RUN";
    }
}

const GuiOpcodeRow *GuiModel::opcode_table(void)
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

int GuiModel::opcode_matches(const GuiOpcodeRow *row, const char *filter)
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

