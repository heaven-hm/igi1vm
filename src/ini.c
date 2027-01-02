/*
 * Minimal single-file INI reader for igi1vm runtime profiles.
 *
 * Supports [section], "key = value" and ';' or '#' comments.  Values may
 * reference environment variables as ${NAME}; ${IGI_GAME_PATH} falls back to
 * the [runtime] game_path key when the environment has no value.
 */
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "igi1vm_ini.h"

#define IGI1VM_INI_ENTRIES 1024
#define IGI1VM_INI_SECTIONS 64

typedef struct igi1vm_ini_entry {
    char section[80];
    char key[80];
    char value[768];
} igi1vm_ini_entry;

static igi1vm_ini_entry ini_entries[IGI1VM_INI_ENTRIES];
static int ini_entry_count;
static char ini_sections[IGI1VM_INI_SECTIONS][80];
static int ini_section_count;
static char ini_loaded_path[1024];

static char *trim_left(char *text)
{
    while (*text != '\0' && isspace((unsigned char)*text))
        text++;
    return text;
}

static void trim_right(char *text)
{
    size_t length = strlen(text);
    while (length > 0 && isspace((unsigned char)text[length - 1]))
        text[--length] = '\0';
}

static void record_section(const char *name)
{
    for (int index = 0; index < ini_section_count; index++)
        if (strcmp(ini_sections[index], name) == 0)
            return;
    if (ini_section_count >= IGI1VM_INI_SECTIONS)
        return;
    snprintf(ini_sections[ini_section_count], sizeof ini_sections[0], "%s", name);
    ini_section_count++;
}

int igi1vm_ini_load(const char *path)
{
    ini_entry_count = 0;
    ini_section_count = 0;
    ini_loaded_path[0] = '\0';
    if (path == NULL || path[0] == '\0')
        return 0;
    FILE *stream = fopen(path, "r");
    if (stream == NULL)
        return 0;
    char line[1024];
    char section[80] = "runtime";
    record_section(section);
    while (fgets(line, sizeof line, stream) != NULL) {
        trim_right(line);
        char *text = trim_left(line);
        if (*text == '\0' || *text == ';' || *text == '#')
            continue;
        if (*text == '[') {
            char *close = strchr(text, ']');
            if (close == NULL)
                continue;
            *close = '\0';
            snprintf(section, sizeof section, "%s", trim_left(text + 1));
            trim_right(section);
            record_section(section);
            continue;
        }
        char *equals = strchr(text, '=');
        if (equals == NULL)
            continue;
        *equals = '\0';
        char *key = trim_left(text);
        trim_right(key);
        char *value = trim_left(equals + 1);
        trim_right(value);
        if (*key == '\0' || ini_entry_count >= IGI1VM_INI_ENTRIES)
            continue;
        snprintf(ini_entries[ini_entry_count].section,
                 sizeof ini_entries[ini_entry_count].section, "%s", section);
        snprintf(ini_entries[ini_entry_count].key,
                 sizeof ini_entries[ini_entry_count].key, "%s", key);
        snprintf(ini_entries[ini_entry_count].value,
                 sizeof ini_entries[ini_entry_count].value, "%s", value);
        ini_entry_count++;
    }
    fclose(stream);
    snprintf(ini_loaded_path, sizeof ini_loaded_path, "%s", path);
    return 1;
}

const char *igi1vm_ini_get(const char *section, const char *key)
{
    if (section == NULL || key == NULL)
        return NULL;
    for (int index = ini_entry_count - 1; index >= 0; index--) {
        if (strcmp(ini_entries[index].section, section) == 0 &&
            strcmp(ini_entries[index].key, key) == 0)
            return ini_entries[index].value;
    }
    return NULL;
}

int igi1vm_ini_has_section(const char *section)
{
    if (section == NULL)
        return 0;
    for (int index = 0; index < ini_section_count; index++)
        if (strcmp(ini_sections[index], section) == 0)
            return 1;
    return 0;
}

const char *igi1vm_ini_path(void)
{
    return ini_loaded_path;
}

int igi1vm_ini_section_count(void)
{
    return ini_section_count;
}

const char *igi1vm_ini_section_name(int index)
{
    if (index < 0 || index >= ini_section_count)
        return NULL;
    return ini_sections[index];
}

char *igi1vm_ini_expand(const char *value, const char *game_path, char *buffer,
                        size_t size)
{
    if (buffer == NULL || size == 0)
        return buffer;
    buffer[0] = '\0';
    if (value == NULL)
        return buffer;
    size_t used = 0;
    for (const char *cursor = value; *cursor != '\0' && used + 1 < size;) {
        if (cursor[0] == '$' && cursor[1] == '{') {
            const char *close = strchr(cursor + 2, '}');
            if (close != NULL) {
                char name[80];
                size_t length = (size_t)(close - (cursor + 2));
                if (length >= sizeof name)
                    length = sizeof name - 1;
                memcpy(name, cursor + 2, length);
                name[length] = '\0';
                const char *replacement = getenv(name);
                if ((replacement == NULL || replacement[0] == '\0') &&
                    strcmp(name, "IGI_GAME_PATH") == 0 && game_path != NULL)
                    replacement = game_path;
                if (replacement != NULL) {
                    for (const char *source = replacement;
                         *source != '\0' && used + 1 < size; source++)
                        buffer[used++] = *source;
                }
                cursor = close + 1;
                continue;
            }
        }
        buffer[used++] = *cursor++;
    }
    buffer[used] = '\0';
    return buffer;
}

/* ---- writing one key --------------------------------------------------- */

typedef struct ini_out_buffer {
    char *text;
    size_t length;
    size_t capacity;
} ini_out_buffer;

static int ini_out_append(ini_out_buffer *buffer, const char *text, size_t length)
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

static int ini_out_append_string(ini_out_buffer *buffer, const char *text)
{
    return ini_out_append(buffer, text, strlen(text));
}

/* Rewrite `key = value` under `section`, keeping every other line, comment
 * and section untouched; a missing key is added to its section and a missing
 * section is appended. */
int igi1vm_ini_write_value(const char *path, const char *section,
                           const char *key, const char *value)
{
    if (path == NULL || section == NULL || key == NULL || value == NULL)
        return 0;
    FILE *input = fopen(path, "rb");
    char *existing = NULL;
    size_t existing_length = 0;
    if (input != NULL) {
        fseek(input, 0, SEEK_END);
        long size = ftell(input);
        rewind(input);
        if (size > 0) {
            existing = (char *)malloc((size_t)size);
            if (existing != NULL) {
                existing_length = fread(existing, 1, (size_t)size, input);
                if (existing_length != (size_t)size) {
                    free(existing);
                    existing = NULL;
                    existing_length = 0;
                }
            }
        }
        fclose(input);
    }

    ini_out_buffer output = { NULL, 0, 0 };
    char entry[1024];
    snprintf(entry, sizeof entry, "%s = %s\n", key, value);
    char current[80] = "";
    int in_target = 0;
    int seen_section = 0;
    int wrote_value = 0;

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
        size_t copy_length = text_length < sizeof line - 1 ? text_length : sizeof line - 1;
        memcpy(line, existing + line_start, copy_length);
        line[copy_length] = '\0';
        char *start = trim_left(line);
        trim_right(start);
        if (*start == '[') {
            if (in_target && !wrote_value) {
                if (!ini_out_append_string(&output, entry)) {
                    free(existing);
                    free(output.text);
                    return 0;
                }
                wrote_value = 1;
            }
            char *close = strchr(start, ']');
            if (close != NULL) {
                *close = '\0';
                snprintf(current, sizeof current, "%s", trim_left(start + 1));
                trim_right(current);
                in_target = strcmp(current, section) == 0;
                if (in_target) {
                    seen_section = 1;
                    wrote_value = 0;
                }
            }
            if (!ini_out_append(&output, existing + line_start, raw_length)) {
                free(existing);
                free(output.text);
                return 0;
            }
            continue;
        }
        int is_target_key = 0;
        if (in_target && *start != '\0' && *start != ';' && *start != '#') {
            char key_line[1024];
            snprintf(key_line, sizeof key_line, "%s", start);
            char *equals = strchr(key_line, '=');
            if (equals != NULL) {
                *equals = '\0';
                trim_right(key_line);
                is_target_key = strcmp(trim_left(key_line), key) == 0;
            }
        }
        if (is_target_key) {
            if (!wrote_value) {
                if (!ini_out_append_string(&output, entry)) {
                    free(existing);
                    free(output.text);
                    return 0;
                }
                wrote_value = 1;
            }
        } else if (!ini_out_append(&output, existing + line_start, raw_length)) {
            free(existing);
            free(output.text);
            return 0;
        }
    }
    free(existing);

    if (in_target && !wrote_value && !ini_out_append_string(&output, entry)) {
        free(output.text);
        return 0;
    }
    if (!seen_section) {
        if (output.length > 0 && output.text[output.length - 1] != '\n' &&
            !ini_out_append_string(&output, "\n")) {
            free(output.text);
            return 0;
        }
        char header[128];
        snprintf(header, sizeof header, "[%s]\n", section);
        if ((output.length > 0 && !ini_out_append_string(&output, "\n")) ||
            !ini_out_append_string(&output, header) ||
            !ini_out_append_string(&output, entry)) {
            free(output.text);
            return 0;
        }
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
