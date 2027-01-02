/*
 * igi1vm GTK4 editor document implementation.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "igi1vm.h"
#include "gtk_document.h"

#define IGI_GTK_SETTINGS_CHARS (256 * 1024)

static void copy_string(char *destination, size_t size, const char *source)
{
    if (size == 0)
        return;
    snprintf(destination, size, "%s", source != NULL ? source : "");
}

static void set_message(char *message, size_t size, const char *text)
{
    if (message != NULL && size > 0)
        snprintf(message, size, "%s", text);
}

static int read_entire_file(const char *path, char **out_text, size_t *out_length,
                            char *message, size_t message_size)
{
    FILE *stream = fopen(path, "rb");
    if (stream == NULL) {
        set_message(message, message_size, "Cannot open the file for reading");
        return 0;
    }
    if (fseek(stream, 0, SEEK_END) != 0) {
        fclose(stream);
        set_message(message, message_size, "Cannot size the file");
        return 0;
    }
    long length = ftell(stream);
    if (length < 0) {
        fclose(stream);
        set_message(message, message_size, "Cannot size the file");
        return 0;
    }
    rewind(stream);
    char *text = (char *)malloc((size_t)length + 1);
    if (text == NULL) {
        fclose(stream);
        set_message(message, message_size, "Out of memory reading the file");
        return 0;
    }
    size_t got = fread(text, 1, (size_t)length, stream);
    fclose(stream);
    text[got] = '\0';
    *out_text = text;
    if (out_length != NULL)
        *out_length = got;
    return 1;
}

static int write_entire_file(const char *path, const char *text, size_t length,
                             char *message, size_t message_size)
{
    FILE *stream = fopen(path, "wb");
    if (stream == NULL) {
        set_message(message, message_size, "Cannot open the file for writing");
        return 0;
    }
    size_t written = fwrite(text, 1, length, stream);
    int closed = fclose(stream) == 0;
    if (written != length || !closed) {
        set_message(message, message_size, "Cannot write the file");
        return 0;
    }
    return 1;
}

static int make_scratch_path(char *path, size_t size)
{
    const char *temp_dir = getenv("TMPDIR");
    if (temp_dir == NULL || temp_dir[0] == '\0')
        temp_dir = "/tmp";
    int written = snprintf(path, size, "%s/igi1vm-editor-XXXXXX", temp_dir);
    if (written < 0 || (size_t)written >= size) {
        path[0] = '\0';
        return 0;
    }
    int descriptor = mkstemp(path);
    if (descriptor < 0) {
        path[0] = '\0';
        return 0;
    }
    close(descriptor);
    return 1;
}

/* A fresh scratch image path in the temp directory, never beside the source. */
static int make_scratch_image_path(char *path, size_t size)
{
    const char *temp_dir = getenv("TMPDIR");
    if (temp_dir == NULL || temp_dir[0] == '\0')
        temp_dir = "/tmp";
    int written = snprintf(path, size, "%s/igi1vm-editor-XXXXXX.qvm", temp_dir);
    if (written < 0 || (size_t)written >= size) {
        path[0] = '\0';
        return 0;
    }
    int descriptor = mkstemps(path, 4);
    if (descriptor < 0) {
        path[0] = '\0';
        return 0;
    }
    close(descriptor);
    return 1;
}

static int has_extension(const char *path, const char *extension)
{
    size_t path_length = strlen(path);
    size_t extension_length = strlen(extension);
    if (path_length < extension_length)
        return 0;
    const char *tail = path + path_length - extension_length;
    for (size_t index = 0; index < extension_length; index++) {
        char left = tail[index];
        char right = extension[index];
        if (left >= 'A' && left <= 'Z')
            left = (char)(left - 'A' + 'a');
        if (right >= 'A' && right <= 'Z')
            right = (char)(right - 'A' + 'a');
        if (left != right)
            return 0;
    }
    return 1;
}

static void replace_extension(const char *path, const char *extension,
                              char *output, size_t output_size)
{
    const char *dot = strrchr(path, '.');
    const char *slash = strrchr(path, '/');
    if (dot != NULL && (slash == NULL || dot > slash)) {
        size_t base_length = (size_t)(dot - path);
        if (base_length + strlen(extension) + 1 > output_size)
            base_length = output_size - strlen(extension) - 1;
        memcpy(output, path, base_length);
        snprintf(output + base_length, output_size - base_length, "%s", extension);
        return;
    }
    snprintf(output, output_size, "%s%s", path, extension);
}

int igi_gtk_file_is_qvm_image(const char *path)
{
    FILE *stream = fopen(path, "rb");
    if (stream == NULL)
        return 0;
    char magic[4] = { 0, 0, 0, 0 };
    size_t got = fread(magic, 1, sizeof(magic), stream);
    fclose(stream);
    return got == 4 && memcmp(magic, "LOOP", 4) == 0;
}

#define IGI_GTK_BINARY_SAMPLE_CHARS 4096

static int is_control_byte(unsigned char value)
{
    return value < 0x20 && value != '\t' && value != '\n' && value != '\r' &&
           value != '\f';
}

int igi_gtk_file_is_binary(const char *path)
{
    if (path == NULL || path[0] == '\0')
        return 0;
    FILE *stream = fopen(path, "rb");
    if (stream == NULL)
        return 0;
    unsigned char sample[IGI_GTK_BINARY_SAMPLE_CHARS];
    size_t got = fread(sample, 1, sizeof(sample), stream);
    fclose(stream);
    if (got == 0)
        return 0;
    /* The IGI resource container header (LEVEL1.RES and friends). */
    if (got >= 4 && memcmp(sample, "ILFF", 4) == 0)
        return 1;
    size_t control_count = 0;
    for (size_t index = 0; index < got; index++) {
        if (sample[index] == 0)
            return 1;
        if (is_control_byte(sample[index]))
            control_count++;
    }
    /* A single NUL always means binary; other control bytes only when more
       than a tenth of the sample is control, so a stray byte in a script
       does not refuse a text file. */
    return control_count * 10 > got;
}

int igi_gtk_document_refuse_binary(const char *path, char *message,
                                   size_t message_size)
{
    if (path == NULL || path[0] == '\0')
        return 0;
    if (igi_gtk_file_is_qvm_image(path))
        return 0;
    if (!igi_gtk_file_is_binary(path))
        return 0;
    if (message != NULL && message_size > 0)
        snprintf(message, message_size,
                 "Refused %s: binary resource, not a QSC script or QVM image",
                 path);
    return 1;
}

void igi_gtk_document_init(IgiGtkDocument *document)
{
    memset(document, 0, sizeof(*document));
    document->is_qsc = 1;
}

void igi_gtk_document_release(IgiGtkDocument *document)
{
    if (document == NULL)
        return;
    free(document->text);
    memset(document, 0, sizeof(*document));
}

int igi_gtk_document_update_text(IgiGtkDocument *document, const char *text,
                                 size_t text_length)
{
    if (document == NULL)
        return 0;
    char *copy = (char *)malloc(text_length + 1);
    if (copy == NULL)
        return 0;
    if (text_length > 0)
        memcpy(copy, text, text_length);
    copy[text_length] = '\0';
    free(document->text);
    document->text = copy;
    document->text_length = text_length;
    document->dirty = 1;
    return 1;
}

int igi_gtk_document_open(IgiGtkDocument *document, const char *path,
                          char *message, size_t message_size)
{
    if (document == NULL || path == NULL || path[0] == '\0') {
        set_message(message, message_size, "No file name was given");
        return 0;
    }

    char *text = NULL;
    size_t text_length = 0;
    char open_message[IGI_GTK_MESSAGE_CHARS] = "";

    /* A .qvm that does not carry the LOOP header is a broken image, not a
     * source file: report it instead of opening the binary as text. */
    if (has_extension(path, ".qvm") && !igi_gtk_file_is_qvm_image(path)) {
        char detail[IGI_GTK_MESSAGE_CHARS];
        FILE *probe = fopen(path, "rb");
        if (probe == NULL) {
            snprintf(detail, sizeof(detail), "cannot open '%s'", path);
        } else {
            fclose(probe);
            snprintf(detail, sizeof(detail),
                     "%s is not a QVM image (expected a LOOP header)", path);
        }
        set_message(message, message_size, detail);
        return 0;
    }
    if (igi_gtk_document_refuse_binary(path, message, message_size))
        return 0;

    if (igi_gtk_file_is_qvm_image(path)) {
        char scratch[IGI_GTK_PATH_CHARS];
        if (!make_scratch_path(scratch, sizeof(scratch))) {
            set_message(message, message_size, "Cannot create a scratch file for decompilation");
            return 0;
        }
        char api_message[IGI_GTK_MESSAGE_CHARS] = "";
        igi1vm_status status = igi1vm_decompile_qsc(path, scratch, api_message,
                                                    sizeof(api_message));
        if (status != IGI1VM_OK) {
            remove(scratch);
            set_message(message, message_size,
                        api_message[0] != '\0' ? api_message : "Decompilation failed");
            return 0;
        }
        char read_message[IGI_GTK_MESSAGE_CHARS] = "";
        int read_ok = read_entire_file(scratch, &text, &text_length, read_message,
                                       sizeof(read_message));
        remove(scratch);
        if (!read_ok) {
            set_message(message, message_size, "The decompiled source could not be read back");
            return 0;
        }
        copy_string(document->image_path, sizeof(document->image_path), path);
        copy_string(document->origin_path, sizeof(document->origin_path), path);
        replace_extension(path, ".qsc", document->source_path,
                          sizeof(document->source_path));
        document->has_image = 1;
        document->is_qsc = 1;
        snprintf(open_message, sizeof(open_message),
                 "Decompiled %s to QSC (%zu bytes)", path, text_length);
    } else {
        char read_message[IGI_GTK_MESSAGE_CHARS] = "";
        if (!read_entire_file(path, &text, &text_length, read_message,
                              sizeof(read_message))) {
            set_message(message, message_size, read_message);
            return 0;
        }
        copy_string(document->source_path, sizeof(document->source_path), path);
        copy_string(document->origin_path, sizeof(document->origin_path), path);
        document->image_path[0] = '\0';
        document->has_image = 0;
        document->is_qsc = !has_extension(path, ".qas");
        snprintf(open_message, sizeof(open_message), "Opened %s (%zu bytes)", path,
                 text_length);
    }

    free(document->text);
    document->text = text;
    document->text_length = text_length;
    document->dirty = 0;
    set_message(message, message_size, open_message);
    return 1;
}

int igi_gtk_document_save(IgiGtkDocument *document, const char *path,
                          char *message, size_t message_size)
{
    if (document == NULL) {
        set_message(message, message_size, "No document is open");
        return 0;
    }
    const char *target = path != NULL && path[0] != '\0' ? path : document->source_path;
    if (target[0] == '\0') {
        set_message(message, message_size, "Save the source under a file name first");
        return 0;
    }
    char save_message[IGI_GTK_MESSAGE_CHARS] = "";
    if (!write_entire_file(target, document->text != NULL ? document->text : "",
                           document->text_length, save_message,
                           sizeof(save_message))) {
        set_message(message, message_size, save_message);
        return 0;
    }
    copy_string(document->source_path, sizeof(document->source_path), target);
    document->dirty = 0;
    snprintf(message, message_size, "Saved %s", target);
    return 1;
}

int igi_gtk_document_compile(IgiGtkDocument *document, const char *output_path,
                             char *message, size_t message_size)
{
    if (document == NULL || document->text == NULL) {
        set_message(message, message_size, "Nothing to compile");
        return 0;
    }

    char scratch[IGI_GTK_PATH_CHARS];
    if (!make_scratch_path(scratch, sizeof(scratch))) {
        set_message(message, message_size, "Cannot create a scratch file for compilation");
        return 0;
    }
    char write_message[IGI_GTK_MESSAGE_CHARS] = "";
    if (!write_entire_file(scratch, document->text, document->text_length,
                           write_message, sizeof(write_message))) {
        remove(scratch);
        set_message(message, message_size, write_message);
        return 0;
    }

    char target[IGI_GTK_PATH_CHARS];
    if (output_path != NULL && output_path[0] != '\0')
        copy_string(target, sizeof(target), output_path);
    else if (document->image_path[0] != '\0')
        copy_string(target, sizeof(target), document->image_path);
    else if (!make_scratch_image_path(target, sizeof(target))) {
        remove(scratch);
        set_message(message, message_size, "Cannot create a scratch file for the image");
        return 0;
    }

    char api_message[IGI_GTK_MESSAGE_CHARS] = "";
    igi1vm_status status = document->is_qsc
        ? igi1vm_compile_qsc(scratch, target, api_message, sizeof(api_message))
        : igi1vm_compile(scratch, target, api_message, sizeof(api_message));
    remove(scratch);
    if (status != IGI1VM_OK) {
        char failed[IGI_GTK_MESSAGE_CHARS];
        snprintf(failed, sizeof(failed), "Compilation failed: %s",
                 api_message[0] != '\0' ? api_message : "unknown error");
        set_message(message, message_size, failed);
        return 0;
    }

    copy_string(document->image_path, sizeof(document->image_path), target);
    document->has_image = 1;

    igi1vm_image_info info;
    char info_message[IGI_GTK_MESSAGE_CHARS] = "";
    if (igi1vm_read_image_info(target, &info, info_message, sizeof(info_message)) == IGI1VM_OK) {
        snprintf(message, message_size,
                 "Compiled %s: QVM %u.%u, %u instructions, %u identifiers, %u strings, %u bytes",
                 target, (unsigned)info.version_major, (unsigned)info.version_minor,
                 (unsigned)info.instruction_count, (unsigned)info.identifier_count,
                 (unsigned)info.string_count, (unsigned)info.file_size);
    } else {
        snprintf(message, message_size, "Compiled %s", target);
    }
    return 1;
}

const char *igi_gtk_document_language_name(const IgiGtkDocument *document)
{
    if (document != NULL && !document->is_qsc)
        return "QVM assembly";
    return "QSC";
}

void igi_gtk_status_text(char *buffer, size_t size, int line, int column,
                         const char *language, int lines)
{
    if (buffer == NULL || size == 0)
        return;
    snprintf(buffer, size, "Ln %d, Col %d   UTF-8 - %s - %d lines", line, column,
             language != NULL ? language : "QSC", lines);
}

void igi_gtk_settings_path(char *path, size_t size)
{
    const char *configured = getenv("IGI1VM_INI");
    if (configured != NULL && configured[0] != '\0')
        snprintf(path, size, "%s", configured);
    else
        snprintf(path, size, "igi1vm.ini");
}

static void trim_line(char *text)
{
    size_t length = strlen(text);
    while (length > 0 && (text[length - 1] == ' ' || text[length - 1] == '\t' ||
                          text[length - 1] == '\r' || text[length - 1] == '\n'))
        text[--length] = '\0';
    size_t start = 0;
    while (text[start] == ' ' || text[start] == '\t')
        start++;
    if (start > 0)
        memmove(text, text + start, length - start + 1);
}

const char *igi_gtk_settings_load_theme(void)
{
    char path[IGI_GTK_PATH_CHARS];
    igi_gtk_settings_path(path, sizeof(path));
    FILE *stream = fopen(path, "rb");
    if (stream == NULL)
        return "dark";
    char line[1024];
    char section[64] = "";
    const char *theme = "dark";
    while (fgets(line, sizeof(line), stream) != NULL) {
        trim_line(line);
        if (line[0] == '\0' || line[0] == ';' || line[0] == '#')
            continue;
        if (line[0] == '[') {
            char *close = strchr(line, ']');
            if (close != NULL) {
                close[0] = '\0';
                trim_line(line + 1);
                copy_string(section, sizeof(section), line + 1);
            }
            continue;
        }
        if (strcmp(section, "gui") != 0)
            continue;
        char *equals = strchr(line, '=');
        if (equals == NULL)
            continue;
        equals[0] = '\0';
        trim_line(line);
        trim_line(equals + 1);
        if (strcmp(line, "theme") == 0 && strcmp(equals + 1, "light") == 0)
            theme = "light";
    }
    fclose(stream);
    return theme;
}

typedef struct SettingsBuffer {
    char *text;
    size_t length;
    size_t capacity;
} SettingsBuffer;

static int settings_append(SettingsBuffer *buffer, const char *text, size_t length)
{
    if (buffer->length + length + 1 > buffer->capacity) {
        size_t capacity = buffer->capacity == 0 ? 4096 : buffer->capacity * 2;
        while (capacity < buffer->length + length + 1)
            capacity *= 2;
        char *grown = (char *)realloc(buffer->text, capacity);
        if (grown == NULL)
            return 0;
        buffer->text = grown;
        buffer->capacity = capacity;
    }
    memcpy(buffer->text + buffer->length, text, length);
    buffer->length += length;
    buffer->text[buffer->length] = '\0';
    return 1;
}

static int settings_append_string(SettingsBuffer *buffer, const char *text)
{
    return settings_append(buffer, text, strlen(text));
}

int igi_gtk_settings_save_theme(const char *theme)
{
    const char *value = theme != NULL && strcmp(theme, "light") == 0 ? "light" : "dark";
    char path[IGI_GTK_PATH_CHARS];
    igi_gtk_settings_path(path, sizeof(path));

    char *existing = NULL;
    size_t existing_length = 0;
    char read_message[IGI_GTK_MESSAGE_CHARS] = "";
    if (!read_entire_file(path, &existing, &existing_length, read_message,
                          sizeof(read_message))) {
        existing = NULL;
        existing_length = 0;
    }

    SettingsBuffer output = { NULL, 0, 0 };
    int in_gui = 0;
    int saw_gui = 0;
    int wrote_theme = 0;
    size_t position = 0;
    while (position < existing_length) {
        size_t line_start = position;
        while (position < existing_length && existing[position] != '\n')
            position++;
        size_t line_end = position;
        if (position < existing_length && existing[position] == '\n')
            position++;
        size_t raw_length = position - line_start;
        size_t text_length = line_end - line_start;
        if (text_length > 0 && existing[line_start + text_length - 1] == '\r')
            text_length--;

        char line[1024];
        size_t copy_length = text_length < sizeof(line) - 1 ? text_length : sizeof(line) - 1;
        memcpy(line, existing + line_start, copy_length);
        line[copy_length] = '\0';
        trim_line(line);

        if (line[0] == '[') {
            char *close = strchr(line, ']');
            if (close != NULL) {
                close[0] = '\0';
                trim_line(line + 1);
                in_gui = strcmp(line + 1, "gui") == 0;
                if (in_gui)
                    saw_gui = 1;
            }
            if (!settings_append(&output, existing + line_start, raw_length)) {
                free(existing);
                free(output.text);
                return 0;
            }
            if (in_gui && !wrote_theme) {
                char entry[64];
                snprintf(entry, sizeof(entry), "theme = %s\n", value);
                if (!settings_append_string(&output, entry)) {
                    free(existing);
                    free(output.text);
                    return 0;
                }
                wrote_theme = 1;
            }
        } else if (in_gui) {
            int is_theme = 0;
            if (line[0] != '\0' && line[0] != ';' && line[0] != '#') {
                char key_line[1024];
                snprintf(key_line, sizeof(key_line), "%s", line);
                char *equals = strchr(key_line, '=');
                if (equals != NULL) {
                    equals[0] = '\0';
                    trim_line(key_line);
                    is_theme = strcmp(key_line, "theme") == 0;
                }
            }
            if (!is_theme) {
                if (!settings_append(&output, existing + line_start, raw_length)) {
                    free(existing);
                    free(output.text);
                    return 0;
                }
            } else if (!wrote_theme) {
                char entry[64];
                snprintf(entry, sizeof(entry), "theme = %s\n", value);
                if (!settings_append_string(&output, entry)) {
                    free(existing);
                    free(output.text);
                    return 0;
                }
                wrote_theme = 1;
            }
        } else {
            if (!settings_append(&output, existing + line_start, raw_length)) {
                free(existing);
                free(output.text);
                return 0;
            }
        }
    }
    free(existing);

    if (!saw_gui) {
        if (output.length > 0 && output.text[output.length - 1] != '\n')
            settings_append_string(&output, "\n");
        char entry[64];
        snprintf(entry, sizeof(entry), "[gui]\ntheme = %s\n", value);
        settings_append_string(&output, entry);
    }

    FILE *stream = fopen(path, "wb");
    int saved = 0;
    if (stream != NULL) {
        size_t written = fwrite(output.text != NULL ? output.text : "", 1,
                                output.length, stream);
        saved = written == output.length;
        fclose(stream);
    }
    free(output.text);
    return saved;
}

int igi_gtk_settings_read_rows(const char *path, IgiGtkIniRow *rows, int max_rows)
{
    if (path == NULL || rows == NULL || max_rows <= 0)
        return 0;
    FILE *stream = fopen(path, "rb");
    if (stream == NULL)
        return 0;
    char line[2048];
    char section[IGI_GTK_INI_SECTION_CHARS] = "";
    int count = 0;
    while (count < max_rows && fgets(line, sizeof(line), stream) != NULL) {
        trim_line(line);
        if (line[0] == '\0' || line[0] == ';' || line[0] == '#')
            continue;
        if (line[0] == '[') {
            char *close = strchr(line, ']');
            if (close != NULL) {
                close[0] = '\0';
                trim_line(line + 1);
                copy_string(section, sizeof(section), line + 1);
            }
            continue;
        }
        char *equals = strchr(line, '=');
        if (equals == NULL)
            continue;
        equals[0] = '\0';
        trim_line(line);
        trim_line(equals + 1);
        if (section[0] == '\0' || line[0] == '\0')
            continue;
        copy_string(rows[count].section, sizeof(rows[count].section), section);
        copy_string(rows[count].key, sizeof(rows[count].key), line);
        copy_string(rows[count].value, sizeof(rows[count].value), equals + 1);
        count++;
    }
    fclose(stream);
    return count;
}

int igi_gtk_settings_read_value(const char *path, const char *section,
                                const char *key, char *value, size_t size)
{
    if (path == NULL || section == NULL || key == NULL)
        return 0;
    FILE *stream = fopen(path, "rb");
    if (stream == NULL)
        return 0;
    char line[2048];
    char current[IGI_GTK_INI_SECTION_CHARS] = "";
    int found = 0;
    while (!found && fgets(line, sizeof(line), stream) != NULL) {
        trim_line(line);
        if (line[0] == '\0' || line[0] == ';' || line[0] == '#')
            continue;
        if (line[0] == '[') {
            char *close = strchr(line, ']');
            if (close != NULL) {
                close[0] = '\0';
                trim_line(line + 1);
                copy_string(current, sizeof(current), line + 1);
            }
            continue;
        }
        if (strcmp(current, section) != 0)
            continue;
        char *equals = strchr(line, '=');
        if (equals == NULL)
            continue;
        equals[0] = '\0';
        trim_line(line);
        trim_line(equals + 1);
        if (strcmp(line, key) == 0) {
            if (value != NULL && size > 0)
                copy_string(value, size, equals + 1);
            found = 1;
        }
    }
    fclose(stream);
    return found;
}

/* Rewrite `key = value` under `section` in the ini file at `path`, keeping
 * every other line, comment and section untouched.  Missing keys are added
 * to their section (and missing sections appended). */
int igi_gtk_settings_write_value(const char *path, const char *section,
                                 const char *key, const char *value)
{
    if (path == NULL || section == NULL || key == NULL || value == NULL)
        return 0;
    char *existing = NULL;
    size_t existing_length = 0;
    char read_message[IGI_GTK_MESSAGE_CHARS] = "";
    if (!read_entire_file(path, &existing, &existing_length, read_message,
                          sizeof(read_message))) {
        existing = NULL;
        existing_length = 0;
    }

    SettingsBuffer output = { NULL, 0, 0 };
    char current[IGI_GTK_INI_SECTION_CHARS] = "";
    int seen_section = 0;
    int wrote_value = 0;
    int in_target = 0;
    char entry[IGI_GTK_INI_KEY_CHARS + IGI_GTK_INI_VALUE_CHARS + 8];
    snprintf(entry, sizeof(entry), "%s = %s\n", key, value);

    size_t position = 0;
    while (position < existing_length) {
        size_t line_start = position;
        while (position < existing_length && existing[position] != '\n')
            position++;
        size_t line_end = position;
        if (position < existing_length && existing[position] == '\n')
            position++;
        size_t raw_length = position - line_start;
        size_t text_length = line_end - line_start;
        if (text_length > 0 && existing[line_start + text_length - 1] == '\r')
            text_length--;

        char line[1024];
        size_t copy_length = text_length < sizeof(line) - 1 ? text_length : sizeof(line) - 1;
        memcpy(line, existing + line_start, copy_length);
        line[copy_length] = '\0';
        trim_line(line);

        if (line[0] == '[') {
            if (in_target && !wrote_value) {
                if (!settings_append_string(&output, entry)) {
                    free(existing);
                    free(output.text);
                    return 0;
                }
                wrote_value = 1;
            }
            char *close = strchr(line, ']');
            if (close != NULL) {
                close[0] = '\0';
                trim_line(line + 1);
                copy_string(current, sizeof(current), line + 1);
                in_target = strcmp(current, section) == 0;
                if (in_target) {
                    seen_section = 1;
                    wrote_value = 0;
                }
            }
            if (!settings_append(&output, existing + line_start, raw_length)) {
                free(existing);
                free(output.text);
                return 0;
            }
            continue;
        }

        int is_target_key = 0;
        if (in_target && line[0] != '\0' && line[0] != ';' && line[0] != '#') {
            char key_line[1024];
            snprintf(key_line, sizeof(key_line), "%s", line);
            char *equals = strchr(key_line, '=');
            if (equals != NULL) {
                equals[0] = '\0';
                trim_line(key_line);
                is_target_key = strcmp(key_line, key) == 0;
            }
        }
        if (is_target_key) {
            if (!wrote_value) {
                if (!settings_append_string(&output, entry)) {
                    free(existing);
                    free(output.text);
                    return 0;
                }
                wrote_value = 1;
            }
        } else if (!settings_append(&output, existing + line_start, raw_length)) {
            free(existing);
            free(output.text);
            return 0;
        }
    }
    free(existing);

    if (in_target && !wrote_value)
        settings_append_string(&output, entry);
    if (!seen_section) {
        if (output.length > 0 && output.text[output.length - 1] != '\n')
            settings_append_string(&output, "\n");
        char header[128];
        snprintf(header, sizeof(header), "[%s]\n", section);
        settings_append_string(&output, output.length > 0 ? "\n" : "");
        settings_append_string(&output, header);
        settings_append_string(&output, entry);
    }

    FILE *stream = fopen(path, "wb");
    int saved = 0;
    if (stream != NULL) {
        size_t written = fwrite(output.text != NULL ? output.text : "", 1,
                                output.length, stream);
        saved = written == output.length;
        fclose(stream);
    }
    free(output.text);
    return saved;
}
