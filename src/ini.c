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
