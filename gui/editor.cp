/*
 * igi1vm QSC source editor implementation: a flat line table with the
 * open/save/decompile/compile actions of the toolchain.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif

#include "editor.hp"

#define GUI_EDITOR_FILE_LIMIT (4 * 1024 * 1024)

static int editor_read_file(const char *file_path, char *CPLUS_NULLABLE *out_text, int *out_length)
{
    FILE *stream = fopen(file_path, "rb");
    if (stream == NULL)
        return GUI_EDITOR_FAILED;
    CPLUS_NULLABLE char *text = NULL;
    int length = 0;
    int read_ok = GUI_EDITOR_FAILED;
    if (fseek(stream, 0, SEEK_END) == 0) {
        long size = ftell(stream);
        if (size >= 0 && size <= GUI_EDITOR_FILE_LIMIT) {
            rewind(stream);
            text = (char *)malloc((size_t)size + 1);
            if (text != NULL) {
                size_t read_bytes = fread(text, 1, (size_t)size, stream);
                text[read_bytes] = '\0';
                length = (int)read_bytes;
                read_ok = GUI_EDITOR_OK;
            }
        }
    }
    fclose(stream);
    if (read_ok == GUI_EDITOR_OK) {
        *out_text = text;
        *out_length = length;
    } else if (text != NULL) {
        free(text);
    }
    return read_ok;
}

static void editor_temporary_path(char *buffer, int size, const char *suffix)
{
#ifdef _WIN32
    const char *directory = getenv("TEMP");
    if (directory == NULL || directory[0] == '\0')
        directory = getenv("TMP");
    if (directory == NULL || directory[0] == '\0')
        directory = ".";
#else
    const char *directory = getenv("TMPDIR");
    if (directory == NULL || directory[0] == '\0')
        directory = "/tmp";
#endif
    snprintf(buffer, (size_t)size, "%s/igi1vm-editor-%ld%s", directory,
             (long)getpid(), suffix);
}

GuiEditor::GuiEditor(void)
{
    this->init();
}

void GuiEditor::init(void)
{
    this->reset();
    this->show_line_numbers = 1;
    this->show_opcodes = 1;
    this->log_count = 0;
    snprintf(this->message, sizeof(this->message), "Ready.");
}

void GuiEditor::reset(void)
{
    this->source_path[0] = '\0';
    this->lines[0] = '\0';
    this->line_count = 0;
    this->dirty = 0;
    this->message[0] = '\0';
}

int GuiEditor::append_line(const char *text)
{
    if (this->line_count >= GUI_EDITOR_LINES)
        return GUI_EDITOR_FAILED;
    char *slot = this->line(this->line_count);
    snprintf(slot, GUI_EDITOR_LINE_CHARS, "%s", text);
    this->line_count++;
    return GUI_EDITOR_OK;
}

void GuiEditor::record(const char *entry)
{
    snprintf(this->message, sizeof(this->message), "%s", entry);
    if (this->log_count >= GUI_EDITOR_LOG_LINES) {
        for (int index = 1; index < GUI_EDITOR_LOG_LINES; index++)
            snprintf(this->log_entries + (index - 1) * GUI_EDITOR_MESSAGE_CHARS,
                     GUI_EDITOR_MESSAGE_CHARS, "%s", this->log_text(index));
        this->log_count = GUI_EDITOR_LOG_LINES - 1;
    }
    snprintf(this->log_entries + this->log_count * GUI_EDITOR_MESSAGE_CHARS,
             GUI_EDITOR_MESSAGE_CHARS, "%s", entry);
    this->log_count++;
}

/* Split the file text into the line table, one row per line, and keep an
 * empty row when the file ends with a newline so the cursor has a place. */
int GuiEditor::read_document(const char *file_path)
{
    CPLUS_NULLABLE char *text = NULL;
    int length = 0;
    if (editor_read_file(file_path, &text, &length) != GUI_EDITOR_OK)
        return GUI_EDITOR_FAILED;
    if (text == NULL)
        return GUI_EDITOR_FAILED;
    char *content = text;
    this->line_count = 0;
    this->lines[0] = '\0';
    int row_start = 0;
    for (int index = 0; index <= length && this->line_count < GUI_EDITOR_LINES; index++) {
        if (index < length && content[index] != '\n')
            continue;
        int row_end = index;
        if (row_end > row_start && content[row_end - 1] == '\r')
            row_end--;
        int row_length = row_end - row_start;
        if (row_length > GUI_EDITOR_LINE_CHARS - 1)
            row_length = GUI_EDITOR_LINE_CHARS - 1;
        char *slot = this->line(this->line_count);
        memcpy(slot, content + row_start, (size_t)row_length);
        slot[row_length] = '\0';
        this->line_count++;
        row_start = index + 1;
    }
    if (text != NULL)
        free(text);
    if (this->line_count == 0)
        this->line_count = 1;
    return GUI_EDITOR_OK;
}

int GuiEditor::open_source(const char *file_path)
{
    if (this->read_document(file_path) != GUI_EDITOR_OK) {
        this->record("Could not open the source file.");
        return GUI_EDITOR_FAILED;
    }
    snprintf(this->source_path, sizeof(this->source_path), "%s", file_path);
    this->dirty = 0;
    snprintf(this->message, sizeof(this->message), "Opened %s (%d lines).",
             file_path, this->line_count);
    this->record(this->message);
    return GUI_EDITOR_OK;
}

int GuiEditor::open_image(const char *qvm_path)
{
    char scratch[GUI_EDITOR_PATH_CHARS];
    editor_temporary_path(scratch, sizeof(scratch), ".qas");
    char api_message[512] = { 0 };
    igi1vm_status result = igi1vm_decompile(qvm_path, scratch, 0, api_message,
                                            sizeof(api_message));
    if (result != IGI1VM_OK) {
        remove(scratch);
        snprintf(this->message, sizeof(this->message), "%s",
                 api_message[0] != '\0' ? api_message : "Decompilation failed.");
        this->record(this->message);
        return GUI_EDITOR_FAILED;
    }
    int read_ok = this->read_document(scratch);
    remove(scratch);
    if (read_ok != GUI_EDITOR_OK) {
        this->record("The decompiled source could not be read back.");
        return GUI_EDITOR_FAILED;
    }
    snprintf(this->source_path, sizeof(this->source_path), "%s", qvm_path);
    int length = (int)strlen(this->source_path);
    if (length > 5 && strcmp(this->source_path + length - 4, ".qvm") == 0)
        snprintf(this->source_path + length - 4, 5, ".qsc");
    this->dirty = 0;
    snprintf(this->message, sizeof(this->message),
             "Decompiled %s (%d lines of QSC).", qvm_path, this->line_count);
    this->record(this->message);
    return GUI_EDITOR_OK;
}

int GuiEditor::write_document(const char *file_path) 
{
    FILE *stream = fopen(file_path, "wb");
    if (stream == NULL)
        return GUI_EDITOR_FAILED;
    for (int index = 0; index < this->line_count; index++)
        fprintf(stream, "%s\n", this->line_text(index));
    fclose(stream);
    return GUI_EDITOR_OK;
}

int GuiEditor::save_source_as(const char *file_path)
{
    if (this->write_document(file_path) != GUI_EDITOR_OK) {
        this->record("Could not write the source file.");
        return GUI_EDITOR_FAILED;
    }
    snprintf(this->source_path, sizeof(this->source_path), "%s", file_path);
    this->dirty = 0;
    snprintf(this->message, sizeof(this->message), "Saved %s (%d lines).",
             file_path, this->line_count);
    this->record(this->message);
    return GUI_EDITOR_OK;
}

int GuiEditor::save_source(void)
{
    if (this->source_path[0] == '\0') {
        this->record("No source path: choose a file with Save as.");
        return GUI_EDITOR_FAILED;
    }
    return this->save_source_as(this->source_path);
}

int GuiEditor::compile_to(const char *qvm_path)
{
    char scratch[GUI_EDITOR_PATH_CHARS];
    editor_temporary_path(scratch, sizeof(scratch), ".qas");
    int write_ok = this->write_document(scratch) == GUI_EDITOR_OK;
    if (write_ok) {
        char api_message[512] = { 0 };
        igi1vm_status result = igi1vm_compile(scratch, qvm_path, api_message,
                                              sizeof(api_message));
        if (result != IGI1VM_OK) {
            snprintf(this->message, sizeof(this->message), "%s",
                     api_message[0] != '\0' ? api_message : "Compilation failed.");
            this->record(this->message);
            write_ok = GUI_EDITOR_FAILED;
        } else {
            snprintf(this->message, sizeof(this->message),
                     "Compiled %s to %s.", this->source_path[0] != '\0'
                         ? this->source_path : "editor", qvm_path);
            this->record(this->message);
        }
    }
    remove(scratch);
    return write_ok;
}

/* Assemble the current text to a scratch image and throw it away: the
 * Validate button's check that the source encodes as written. */
int GuiEditor::validate(void)
{
    char scratch[GUI_EDITOR_PATH_CHARS];
    editor_temporary_path(scratch, sizeof(scratch), ".qvm");
    int ok = this->compile_to(scratch) == GUI_EDITOR_OK;
    remove(scratch);
    if (ok) {
        snprintf(this->message, sizeof(this->message),
                 "Validation passed: the QSC source assembles cleanly.");
        this->record(this->message);
    }
    return ok;
}

char *GuiEditor::line(int index)
{
    return this->lines + index * GUI_EDITOR_LINE_CHARS;
}

const char *GuiEditor::line_text(int index) 
{
    if (index < 0 || index >= this->line_count)
        return "";
    return this->lines + index * GUI_EDITOR_LINE_CHARS;
}

void GuiEditor::line_opcode(int index, char *out, int size) 
{
    out[0] = '\0';
    const char *text = this->line_text(index);
    while (*text == ' ' || *text == '\t')
        text++;
    int length = 0;
    while (text[length] != '\0' && text[length] != ' ' && text[length] != '\t' &&
           length < size - 1) {
        out[length] = text[length];
        length++;
    }
    out[length] = '\0';
}

static int editor_is_word_char(char value)
{
    return (value >= 'a' && value <= 'z') || (value >= 'A' && value <= 'Z') ||
           (value >= '0' && value <= '9') || value == '_';
}

static int editor_is_number_start(const char *text, int index)
{
    char value = text[index];
    if (value >= '0' && value <= '9')
        return 1;
    if (value == '-' && text[index + 1] >= '0' && text[index + 1] <= '9')
        return 1;
    return 0;
}

/* Split one line into the coloured spans the editor draws.  The first word is
 * the instruction mnemonic; a '//' or ';' starts a comment, '"' a string,
 * '@'/'$' an address, a digit a number and any other word an identifier. */
int GuiEditor::tokenize(int index, GuiToken *tokens, int max_tokens)
{
    if (index < 0 || index >= this->line_count)
        return 0;
    char *text = this->line(index);
    int length = (int)strlen(text);
    int count = 0;
    int cursor = 0;
    while (cursor < length && count < max_tokens) {
        char value = text[cursor];
        if (value == ' ' || value == '\t') {
            cursor++;
            continue;
        }
        int start = cursor;
        int kind = GUI_TOKEN_PLAIN;
        if (value == '/' && text[cursor + 1] == '/' || value == ';') {
            cursor = length;
            kind = GUI_TOKEN_COMMENT;
        } else if (value == '"') {
            cursor++;
            while (cursor < length && text[cursor] != '"' && text[cursor] != '\0')
                cursor++;
            if (cursor < length)
                cursor++;
            kind = GUI_TOKEN_STRING;
        } else if (value == '@' || value == '$') {
            cursor++;
            while (cursor < length && (editor_is_word_char(text[cursor]) ||
                                       text[cursor] == '-'))
                cursor++;
            kind = GUI_TOKEN_ADDRESS;
        } else if (editor_is_number_start(text, cursor)) {
            cursor++;
            while (cursor < length && (editor_is_word_char(text[cursor]) ||
                                       text[cursor] == '.'))
                cursor++;
            kind = GUI_TOKEN_NUMBER;
        } else if (editor_is_word_char(value)) {
            while (cursor < length && editor_is_word_char(text[cursor]))
                cursor++;
            kind = count == 0 ? GUI_TOKEN_OPCODE : GUI_TOKEN_IDENTIFIER;
        } else {
            cursor++;
        }
        tokens[count].start = start;
        tokens[count].length = cursor - start;
        tokens[count].kind = kind;
        count++;
    }
    return count;
}

int GuiEditor::is_dirty(void) 
{
    return this->dirty;
}

int GuiEditor::is_empty(void) 
{
    return this->line_count == 0 || (this->line_count == 1 && this->line_text(0)[0] == '\0');
}

int GuiEditor::line_total(void) 
{
    return this->line_count;
}

const char *GuiEditor::path(void) 
{
    return this->source_path;
}

const char *GuiEditor::last_message(void) 
{
    return this->message;
}

const char *GuiEditor::log_text(int index) 
{
    if (index < 0 || index >= this->log_count)
        return "";
    return this->log_entries + index * GUI_EDITOR_MESSAGE_CHARS;
}

int GuiEditor::log_total(void) 
{
    return this->log_count;
}

int GuiEditor::line_numbers_visible(void) 
{
    return this->show_line_numbers;
}

int GuiEditor::opcodes_visible(void) 
{
    return this->show_opcodes;
}

void GuiEditor::toggle_line_numbers(void)
{
    this->show_line_numbers = !this->show_line_numbers;
}

void GuiEditor::toggle_opcodes(void)
{
    this->show_opcodes = !this->show_opcodes;
}

void GuiEditor::mark_dirty(void)
{
    this->dirty = 1;
}
