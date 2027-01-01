/*
 * igi1vm QSC source editor implementation: a flat line table with the
 * open/save/decompile/compile actions of the toolchain.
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

#include "editor.hp"
#include "model.hp"
#include "opcode_table.hp"
#include "syntax.hp"

/* A decompiled image reads as QVM assembly when its first word is an opcode
 * mnemonic from the generated table; anything else is QSC script source. */
static int editor_text_is_assembly(const char *text)
{
    const char *cursor = text;
    while (*cursor == ' ' || *cursor == '\t' || *cursor == '\r' || *cursor == '\n')
        cursor++;
    int length = 0;
    while (cursor[length] != '\0' && cursor[length] != ' ' && cursor[length] != '\t' &&
           cursor[length] != '\r' && cursor[length] != '\n' && length < 31)
        length++;
    if (length == 0)
        return 0;
    char word[32];
    for (int index = 0; index < length; index++)
        word[index] = cursor[index];
    word[length] = '\0';
    for (int index = 0; index < GUI_OPCODE_ROWS; index++) {
        if (strcmp(gui_opcode_rows[index].mnemonic, word) == 0)
            return 1;
    }
    return 0;
}

static void editor_free_snapshot(char *CPLUS_NULLABLE *slot)
{
    char *held = *slot;
    if (held == NULL)
        return;
    *slot = NULL;
    free(held);
}

static void editor_push_snapshot(char *CPLUS_NULLABLE *slots, int *lengths, int *carets,
                                 int *count, const char *text, int length, int caret)
{
    if (*count >= GUI_UNDO_LEVELS) {
        editor_free_snapshot(&slots[0]);
        for (int index = 1; index < GUI_UNDO_LEVELS; index++) {
            slots[index - 1] = slots[index];
            lengths[index - 1] = lengths[index];
            carets[index - 1] = carets[index];
        }
        *count = GUI_UNDO_LEVELS - 1;
    }
    char *copy = (char *)malloc((size_t)length + 1);
    if (copy == NULL)
        return;
    memcpy(copy, text, (size_t)length + 1);
    slots[*count] = copy;
    lengths[*count] = length;
    carets[*count] = caret;
    *count = *count + 1;
}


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
    this->source_is_assembly = 0;
    this->log_count = 0;
    snprintf(this->message, sizeof(this->message), "Ready.");
}

void GuiEditor::reset(void)
{
    for (int index = 0; index < GUI_UNDO_LEVELS; index++) {
        editor_free_snapshot(&this->undo_text[index]);
        editor_free_snapshot(&this->redo_text[index]);
    }
    this->undo_count = 0;
    this->redo_count = 0;
    this->caret = 0;
    this->source_path[0] = '\0';
    this->text[0] = '\0';
    this->text_length = 0;
    this->lines[0] = '\0';
    this->line_count = 0;
    this->dirty = 0;
    this->source_is_assembly = 0;
    this->message[0] = '\0';
}

/* The whole document as one string, for the multiline edit widget. */
char *GuiEditor::text_buffer(void)
{
    return this->text;
}

int GuiEditor::text_chars(void)
{
    return (int)sizeof(this->text);
}

int *GuiEditor::text_length_ptr(void)
{
    return &this->text_length;
}

/* After the multiline widget has edited the text buffer: clamp the length,
 * rebuild the line table and flag the document modified. */
void GuiEditor::sync_after_edit(void)
{
    int length = this->text_length;
    if (length < 0)
        length = 0;
    if (length > (int)sizeof(this->text) - 1)
        length = (int)sizeof(this->text) - 1;
    this->text[length] = '\0';
    this->text_length = length;
    this->sync_lines();
}

unsigned int GuiEditor::text_hash(void)
{
    unsigned int hash = 2166136261u;
    for (int index = 0; index < this->text_length; index++) {
        hash ^= (unsigned char)this->text[index];
        hash *= 16777619u;
    }
    return hash;
}

void GuiEditor::set_text_length(int length)
{
    if (length < 0)
        length = 0;
    if (length > (int)sizeof(this->text) - 1)
        length = (int)sizeof(this->text) - 1;
    this->text[length] = '\0';
    this->text_length = length;
}

/* Rebuild the line table from the text after an edit in the multiline widget. */
void GuiEditor::sync_lines(void)
{
    this->line_count = 0;
    this->lines[0] = '\0';
    int length = (int)strlen(this->text);
    int row_start = 0;
    char previous = '\0';
    for (int index = 0; index <= length && this->line_count < GUI_EDITOR_LINES; index++) {
        char current = index < length ? this->text[index] : '\n';
        if (index < length && current != '\n') {
            previous = current;
            continue;
        }
        int row_end = index;
        if (row_end > row_start && previous == '\r')
            row_end--;
        previous = current;
        int row_length = row_end - row_start;
        if (row_length > GUI_EDITOR_LINE_CHARS - 1)
            row_length = GUI_EDITOR_LINE_CHARS - 1;
        char *slot = this->line(this->line_count);
        memcpy(slot, this->text + row_start, (size_t)row_length);
        slot[row_length] = '\0';
        this->line_count++;
        row_start = index + 1;
    }
    if (this->line_count == 0)
        this->line_count = 1;
    this->text_length = length;
}

/* Rebuild the text from the line table after a line-level edit. */
void GuiEditor::sync_text(void)
{
    int used = 0;
    for (int index = 0; index < this->line_count; index++) {
        const char *line_text_value = this->line_text(index);
        int length = (int)strlen(line_text_value);
        if (used + length + 2 >= (int)sizeof(this->text))
            break;
        memcpy(this->text + used, line_text_value, (size_t)length);
        used += length;
        this->text[used] = '\n';
        used++;
    }
    this->text[used] = '\0';
    this->text_length = used;
}

/* Search from a line onwards, case-insensitive, returning the line and the
 * column of the first match. */
int GuiEditor::find_next(const char *needle, int from_line, int *out_line, int *out_column)
{
    if (needle == NULL || needle[0] == '\0' || this->line_count == 0)
        return 0;
    if (from_line < 0)
        from_line = 0;
    for (int index = from_line; index < this->line_count; index++) {
        const char *haystack = this->line_text(index);
        size_t haystack_length = strlen(haystack);
        size_t needle_length = strlen(needle);
        for (size_t start = 0; start + needle_length <= haystack_length; start++) {
            size_t matched = 0;
            while (matched < needle_length &&
                   tolower((unsigned char)haystack[start + matched]) ==
                       tolower((unsigned char)needle[matched]))
                matched++;
            if (matched == needle_length) {
                if (out_line != NULL)
                    *out_line = index;
                if (out_column != NULL)
                    *out_column = (int)start;
                return 1;
            }
        }
    }
    return 0;
}

/* Replace the first match on or after a line; returns the line it was on and
 * leaves the document sync'd, or -1 when there is nothing to replace. */
int GuiEditor::replace_next(const char *needle, const char *replacement, int from_line)
{
    int found_line = -1;
    int found_column = 0;
    if (!this->find_next(needle, from_line, &found_line, &found_column))
        return -1;
    char updated[GUI_EDITOR_LINE_CHARS];
    const char *line_value = this->line_text(found_line);
    int needle_length = (int)strlen(needle);
    snprintf(updated, sizeof(updated), "%.*s%s%s", found_column, line_value,
             replacement, line_value + found_column + needle_length);
    snprintf(this->line(found_line), GUI_EDITOR_LINE_CHARS, "%s", updated);
    this->sync_text();
    this->dirty = 1;
    return found_line;
}

int GuiEditor::replace_all(const char *needle, const char *replacement)
{
    int replaced = 0;
    int from_line = 0;
    while (from_line < this->line_count) {
        int line_index = this->replace_next(needle, replacement, from_line);
        if (line_index < 0)
            break;
        replaced++;
        from_line = line_index;
    }
    return replaced;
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
    int copy = length;
    if (copy > (int)sizeof(this->text) - 1)
        copy = (int)sizeof(this->text) - 1;
    memcpy(this->text, content, (size_t)copy);
    this->text[copy] = '\0';
    this->text_length = copy;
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
    this->source_is_assembly = editor_text_is_assembly(this->text);
    this->dirty = 0;
    snprintf(this->message, sizeof(this->message), "Opened %s (%d lines).",
             file_path, this->line_count);
    this->record(this->message);
    return GUI_EDITOR_OK;
}

int GuiEditor::open_image(const char *qvm_path)
{
    return this->open_image_qsc(qvm_path);
}

int GuiEditor::open_image_qsc(const char *qvm_path)
{
    char scratch[GUI_EDITOR_PATH_CHARS];
    editor_temporary_path(scratch, sizeof(scratch), ".qsc");
    char api_message[512] = { 0 };
    igi1vm_status result = igi1vm_decompile_qsc(qvm_path, scratch, api_message,
                                                sizeof(api_message));
    if (result != IGI1VM_OK) {
        remove(scratch);
        snprintf(this->message, sizeof(this->message), "%s",
                 api_message[0] != '\0' ? api_message : "QSC decompilation failed.");
        this->record(this->message);
        return GUI_EDITOR_FAILED;
    }
    int read_ok = this->read_document(scratch);
    remove(scratch);
    if (read_ok != GUI_EDITOR_OK) {
        this->record("The decompiled QSC source could not be read back.");
        return GUI_EDITOR_FAILED;
    }
    snprintf(this->source_path, sizeof(this->source_path), "%s", qvm_path);
    int length = (int)strlen(this->source_path);
    if (length > 5 && strcmp(this->source_path + length - 4, ".qvm") == 0)
        snprintf(this->source_path + length - 4, 5, ".qsc");
    this->source_is_assembly = 0;
    this->dirty = 0;
    snprintf(this->message, sizeof(this->message),
             "Decompiled %s (%d lines of QSC).", qvm_path, this->line_count);
    this->record(this->message);
    return GUI_EDITOR_OK;
}

int GuiEditor::open_image_listing(const char *qvm_path, int include_offsets)
{
    char scratch[GUI_EDITOR_PATH_CHARS];
    editor_temporary_path(scratch, sizeof(scratch), ".qas");
    char api_message[512] = { 0 };
    igi1vm_status result = igi1vm_decompile(qvm_path, scratch, include_offsets, api_message,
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
        snprintf(this->source_path + length - 4, 5, ".qas");
    this->source_is_assembly = 1;
    this->dirty = 0;
    snprintf(this->message, sizeof(this->message),
             "Disassembled %s (%d lines of QVM assembly).", qvm_path, this->line_count);
    this->record(this->message);
    return GUI_EDITOR_OK;
}

int GuiEditor::write_document(const char *file_path) 
{
    FILE *stream = fopen(file_path, "wb");
    if (stream == NULL)
        return GUI_EDITOR_FAILED;
    if (this->text_length > 0)
        fwrite(this->text, 1, (size_t)this->text_length, stream);
    else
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
    int assembly = this->source_is_assembly || editor_text_is_assembly(this->text);
    char scratch[GUI_EDITOR_PATH_CHARS];
    editor_temporary_path(scratch, sizeof(scratch), assembly ? ".qas" : ".qsc");
    int write_ok = this->write_document(scratch) == GUI_EDITOR_OK;
    if (write_ok) {
        char api_message[512] = { 0 };
        igi1vm_status result;
        if (assembly)
            result = igi1vm_compile(scratch, qvm_path, api_message, sizeof(api_message));
        else
            result = igi1vm_compile_qsc(scratch, qvm_path, api_message, sizeof(api_message));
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
                 "Validation passed: the source compiles cleanly.");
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

/* Split one line into the coloured spans the editor draws: the QSC tokenizer
 * in gui/syntax.cp colours the instruction mnemonic, identifiers, numbers,
 * strings, comments and addresses. */
int GuiEditor::tokenize(int index, GuiToken *tokens, int max_tokens)
{
    if (index < 0 || index >= this->line_count)
        return 0;
    GuiSyntax syntax;
    return syntax.tokenize_qsc(this->line(index), tokens, max_tokens);
}

/* ---- caret and editing ------------------------------------------------ */

int GuiEditor::caret_position(void)
{
    if (this->caret < 0)
        this->caret = 0;
    if (this->caret > this->text_length)
        this->caret = this->text_length;
    return this->caret;
}

void GuiEditor::caret_set(int position)
{
    if (position < 0)
        position = 0;
    if (position > this->text_length)
        position = this->text_length;
    this->caret = position;
}

int GuiEditor::line_start_offset(int index)
{
    int offset = 0;
    for (int line_index = 0; line_index < index && offset < this->text_length; line_index++) {
        while (offset < this->text_length && this->text[offset] != '\n')
            offset++;
        if (offset < this->text_length)
            offset++;
    }
    return offset;
}

int GuiEditor::caret_line_index(void)
{
    int position = this->caret_position();
    int line_index = 0;
    for (int offset = 0; offset < position; offset++) {
        if (this->text[offset] == '\n')
            line_index++;
    }
    return line_index;
}

int GuiEditor::caret_column(void)
{
    int position = this->caret_position();
    int column = 0;
    for (int offset = position - 1; offset >= 0 && this->text[offset] != '\n'; offset--)
        column++;
    return column;
}

void GuiEditor::caret_at(int line_index, int column)
{
    if (line_index < 0)
        line_index = 0;
    if (line_index >= this->line_count)
        line_index = this->line_count - 1;
    int offset = this->line_start_offset(line_index);
    int length = (int)strlen(this->line_text(line_index));
    if (column < 0)
        column = 0;
    if (column > length)
        column = length;
    this->caret = offset + column;
    this->caret_set(this->caret);
}

/* Undo and redo keep whole-buffer snapshots: the undo stack holds the states
 * before every edit, the redo stack the states undone since the last edit. */
void GuiEditor::push_undo(void)
{
    editor_push_snapshot(this->undo_text, this->undo_length, this->undo_caret,
                         &this->undo_count, this->text, this->text_length,
                         this->caret_position());
    for (int index = 0; index < this->redo_count; index++)
        editor_free_snapshot(&this->redo_text[index]);
    this->redo_count = 0;
}

int GuiEditor::can_undo(void)
{
    return this->undo_count > 0;
}

int GuiEditor::can_redo(void)
{
    return this->redo_count > 0;
}

int GuiEditor::undo(void)
{
    if (this->undo_count <= 0)
        return 0;
    editor_push_snapshot(this->redo_text, this->redo_length, this->redo_caret,
                         &this->redo_count, this->text, this->text_length,
                         this->caret_position());
    this->undo_count--;
    char *slot = this->undo_text[this->undo_count];
    if (slot == NULL)
        return 0;
    int length = this->undo_length[this->undo_count];
    int caret = this->undo_caret[this->undo_count];
    this->undo_text[this->undo_count] = NULL;
    this->restore_snapshot(slot, length, caret);
    free(slot);
    this->dirty = 1;
    return 1;
}

int GuiEditor::redo(void)
{
    if (this->redo_count <= 0)
        return 0;
    editor_push_snapshot(this->undo_text, this->undo_length, this->undo_caret,
                         &this->undo_count, this->text, this->text_length,
                         this->caret_position());
    this->redo_count--;
    char *slot = this->redo_text[this->redo_count];
    if (slot == NULL)
        return 0;
    int length = this->redo_length[this->redo_count];
    int caret = this->redo_caret[this->redo_count];
    this->redo_text[this->redo_count] = NULL;
    this->restore_snapshot(slot, length, caret);
    free(slot);
    this->dirty = 1;
    return 1;
}

void GuiEditor::restore_snapshot(const char *value, int length, int caret)
{
    if (length < 0)
        length = 0;
    if (length > (int)sizeof(this->text) - 1)
        length = (int)sizeof(this->text) - 1;
    memcpy(this->text, value, (size_t)length);
    this->text[length] = '\0';
    this->text_length = length;
    this->caret = caret;
    this->sync_lines();
}

void GuiEditor::insert_text(const char *value)
{
    if (value == NULL || value[0] == '\0')
        return;
    int position = this->caret_position();
    int add = (int)strlen(value);
    if (this->text_length + add >= (int)sizeof(this->text))
        return;
    this->push_undo();
    for (int offset = this->text_length; offset >= position; offset--)
        this->text[offset + add] = this->text[offset];
    memcpy(this->text + position, value, (size_t)add);
    this->text_length += add;
    this->caret = position + add;
    this->sync_lines();
    this->dirty = 1;
}

void GuiEditor::delete_backward(void)
{
    int position = this->caret_position();
    if (position == 0)
        return;
    this->push_undo();
    for (int offset = position - 1; offset < this->text_length; offset++)
        this->text[offset] = this->text[offset + 1];
    this->text_length--;
    this->caret = position - 1;
    this->sync_lines();
    this->dirty = 1;
}

void GuiEditor::delete_forward(void)
{
    int position = this->caret_position();
    if (position >= this->text_length)
        return;
    this->push_undo();
    for (int offset = position; offset < this->text_length; offset++)
        this->text[offset] = this->text[offset + 1];
    this->text_length--;
    this->sync_lines();
    this->dirty = 1;
}

void GuiEditor::caret_left(void)
{
    this->caret_set(this->caret_position() - 1);
}

void GuiEditor::caret_right(void)
{
    this->caret_set(this->caret_position() + 1);
}

void GuiEditor::caret_home(void)
{
    this->caret_at(this->caret_line_index(), 0);
}

void GuiEditor::caret_end(void)
{
    this->caret_at(this->caret_line_index(), 100000);
}

void GuiEditor::caret_up(void)
{
    int line_index = this->caret_line_index();
    int column = this->caret_column();
    if (line_index > 0)
        this->caret_at(line_index - 1, column);
}

void GuiEditor::caret_down(void)
{
    int line_index = this->caret_line_index();
    int column = this->caret_column();
    if (line_index + 1 < this->line_count)
        this->caret_at(line_index + 1, column);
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
