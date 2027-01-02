/*
 * The [runtime] game_path setting shared by the CLI and the GUI Settings
 * dialog: folder validation, ini persistence and the effective game folder.
 */
#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include "igi1vm_ini.h"

#define IGI1VM_SETTINGS_PATH_CHARS 1024
#define IGI1VM_SETTINGS_KEY_CHARS 128

typedef struct SettingBuffer {
    char *text;
    size_t length;
    size_t capacity;
} SettingBuffer;

static void settings_message(char *message, size_t message_size,
                             const char *format, const char *argument)
{
    if (message == NULL || message_size == 0)
        return;
    if (argument != NULL)
        snprintf(message, message_size, format, argument);
    else
        snprintf(message, message_size, "%s", format);
}

static void trim_setting_line(char *text)
{
    size_t length = strlen(text);
    while (length > 0 && isspace((unsigned char)text[length - 1]))
        text[--length] = '\0';
    size_t start = 0;
    while (text[start] != '\0' && isspace((unsigned char)text[start]))
        start++;
    if (start > 0)
        memmove(text, text + start, length - start + 1);
}

static int expand_setting_path(const char *input, char *output, size_t size)
{
    if (input == NULL || input[0] == '\0' || output == NULL || size == 0)
        return 0;
    char probe[IGI1VM_SETTINGS_PATH_CHARS];
    snprintf(probe, sizeof probe, "%s", input);
    trim_setting_line(probe);
    if (probe[0] == '\0')
        return 0;

    char expanded[IGI1VM_SETTINGS_PATH_CHARS];
    const char *home = getenv("HOME");
    if (probe[0] == '~' && (probe[1] == '/' || probe[1] == '\0') &&
        home != NULL && home[0] != '\0') {
        if (probe[1] == '\0')
            snprintf(expanded, sizeof expanded, "%s", home);
        else
            snprintf(expanded, sizeof expanded, "%s/%s", home, probe + 2);
    } else {
        snprintf(expanded, sizeof expanded, "%s", probe);
    }

    if (expanded[0] != '/') {
        char working[IGI1VM_SETTINGS_PATH_CHARS];
        if (getcwd(working, sizeof working) == NULL)
            return 0;
        char joined[IGI1VM_SETTINGS_PATH_CHARS];
        if (strncmp(expanded, "./", 2) == 0)
            snprintf(joined, sizeof joined, "%s/%s", working, expanded + 2);
        else
            snprintf(joined, sizeof joined, "%s/%s", working, expanded);
        snprintf(expanded, sizeof expanded, "%s", joined);
    }

    size_t length = strlen(expanded);
    while (length > 1 && expanded[length - 1] == '/')
        expanded[--length] = '\0';
    if (length + 1 > size)
        return 0;
    memcpy(output, expanded, length + 1);
    return 1;
}

/* Case-insensitive lookup of a filename in `directory`, so a Windows-style
 * install whose folders differ in case is still recognised. */
static int directory_has_entry(const char *directory, const char *name,
                               int want_directory)
{
    DIR *handle = opendir(directory);
    if (handle == NULL)
        return 0;
    int found = 0;
    struct dirent *entry = NULL;
    while (!found && (entry = readdir(handle)) != NULL) {
        if (strcasecmp(entry->d_name, name) != 0)
            continue;
        char candidate[IGI1VM_SETTINGS_PATH_CHARS];
        snprintf(candidate, sizeof candidate, "%s/%s", directory, entry->d_name);
        struct stat status;
        if (stat(candidate, &status) == 0) {
            if (want_directory)
                found = S_ISDIR(status.st_mode);
            else
                found = !S_ISDIR(status.st_mode);
        }
    }
    closedir(handle);
    return found;
}

int igi1vm_game_dir_valid(const char *directory, char *message,
                          size_t message_size)
{
    if (directory == NULL || directory[0] == '\0') {
        settings_message(message, message_size, "game path is empty", NULL);
        return 0;
    }
    char normalized[IGI1VM_SETTINGS_PATH_CHARS];
    if (!expand_setting_path(directory, normalized, sizeof normalized)) {
        settings_message(message, message_size, "game path is not valid", NULL);
        return 0;
    }
    struct stat status;
    if (stat(normalized, &status) != 0 || !S_ISDIR(status.st_mode)) {
        settings_message(message, message_size, "%s is not a directory",
                         normalized);
        return 0;
    }
    if (!directory_has_entry(normalized, "IGI.EXE", 0)) {
        settings_message(message, message_size,
                         "IGI.EXE not found in %s (not a Project I.G.I. install)",
                         normalized);
        return 0;
    }
    static const char *const folders[] = { "WEAPONS", "MISSIONS", "COMMON" };
    char missing[256] = "";
    for (int index = 0; index < 3; index++) {
        if (directory_has_entry(normalized, folders[index], 1))
            continue;
        if (missing[0] != '\0')
            strncat(missing, ", ", sizeof missing - strlen(missing) - 1);
        strncat(missing, folders[index], sizeof missing - strlen(missing) - 1);
    }
    if (missing[0] != '\0') {
        if (message != NULL && message_size > 0)
            snprintf(message, message_size,
                     "%s is missing the game folders: %s", normalized, missing);
        return 0;
    }
    return 1;
}

int igi1vm_settings_read_value(const char *ini_path, const char *section,
                               const char *key, char *value, size_t value_size)
{
    if (ini_path == NULL || section == NULL || key == NULL)
        return 0;
    FILE *stream = fopen(ini_path, "rb");
    if (stream == NULL)
        return 0;
    char line[2048];
    char current[IGI1VM_SETTINGS_KEY_CHARS] = "";
    int found = 0;
    char last[IGI1VM_SETTINGS_PATH_CHARS] = "";
    while (fgets(line, sizeof line, stream) != NULL) {
        trim_setting_line(line);
        if (line[0] == '\0' || line[0] == ';' || line[0] == '#')
            continue;
        if (line[0] == '[') {
            char *close = strchr(line, ']');
            if (close != NULL) {
                close[0] = '\0';
                char name[IGI1VM_SETTINGS_KEY_CHARS];
                snprintf(name, sizeof name, "%s", line + 1);
                trim_setting_line(name);
                snprintf(current, sizeof current, "%s", name);
            }
            continue;
        }
        if (strcmp(current, section) != 0)
            continue;
        char *equals = strchr(line, '=');
        if (equals == NULL)
            continue;
        equals[0] = '\0';
        trim_setting_line(line);
        trim_setting_line(equals + 1);
        if (strcmp(line, key) == 0) {
            snprintf(last, sizeof last, "%s", equals + 1);
            found = 1;
        }
    }
    fclose(stream);
    if (found && value != NULL && value_size > 0)
        snprintf(value, value_size, "%s", last);
    return found;
}

static int setting_buffer_append(SettingBuffer *buffer, const char *text,
                                 size_t length)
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

static int setting_buffer_text(SettingBuffer *buffer, const char *text)
{
    return setting_buffer_append(buffer, text, strlen(text));
}

static char *read_setting_file(const char *path, size_t *length_out)
{
    FILE *stream = fopen(path, "rb");
    if (stream == NULL) {
        *length_out = 0;
        return NULL;
    }
    fseek(stream, 0, SEEK_END);
    long size = ftell(stream);
    rewind(stream);
    if (size < 0)
        size = 0;
    char *text = (char *)malloc((size_t)size + 1);
    if (text == NULL) {
        fclose(stream);
        *length_out = 0;
        return NULL;
    }
    size_t got = fread(text, 1, (size_t)size, stream);
    fclose(stream);
    text[got] = '\0';
    *length_out = got;
    return text;
}

int igi1vm_settings_write_value(const char *ini_path, const char *section,
                                const char *key, const char *value)
{
    if (ini_path == NULL || section == NULL || key == NULL || value == NULL)
        return 0;
    size_t existing_length = 0;
    char *existing = read_setting_file(ini_path, &existing_length);
    SettingBuffer output = { NULL, 0, 0 };
    char current[IGI1VM_SETTINGS_KEY_CHARS] = "";
    int in_target = 0;
    int seen_target = 0;
    int wrote_value = 0;
    char entry[IGI1VM_SETTINGS_KEY_CHARS + IGI1VM_SETTINGS_PATH_CHARS + 8];
    snprintf(entry, sizeof entry, "%s = %s\n", key, value);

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

        char line[2048];
        size_t copy_length = text_length < sizeof(line) - 1
                                 ? text_length
                                 : sizeof(line) - 1;
        memcpy(line, existing + line_start, copy_length);
        line[copy_length] = '\0';
        trim_setting_line(line);

        if (line[0] == '[') {
            if (in_target && !wrote_value) {
                if (!setting_buffer_text(&output, entry)) {
                    free(existing);
                    free(output.text);
                    return 0;
                }
                wrote_value = 1;
            }
            char *close = strchr(line, ']');
            if (close != NULL) {
                close[0] = '\0';
                char name[IGI1VM_SETTINGS_KEY_CHARS];
                snprintf(name, sizeof name, "%s", line + 1);
                trim_setting_line(name);
                snprintf(current, sizeof current, "%s", name);
                in_target = strcmp(current, section) == 0;
                if (in_target) {
                    seen_target = 1;
                    wrote_value = 0;
                }
            }
            if (!setting_buffer_append(&output, existing + line_start, raw_length)) {
                free(existing);
                free(output.text);
                return 0;
            }
            continue;
        }

        int is_target_key = 0;
        if (in_target && line[0] != '\0' && line[0] != ';' && line[0] != '#') {
            char key_line[2048];
            snprintf(key_line, sizeof key_line, "%s", line);
            char *equals = strchr(key_line, '=');
            if (equals != NULL) {
                equals[0] = '\0';
                trim_setting_line(key_line);
                is_target_key = strcmp(key_line, key) == 0;
            }
        }
        if (is_target_key) {
            if (!wrote_value) {
                if (!setting_buffer_text(&output, entry)) {
                    free(existing);
                    free(output.text);
                    return 0;
                }
                wrote_value = 1;
            }
            continue;
        }
        if (!setting_buffer_append(&output, existing + line_start, raw_length)) {
            free(existing);
            free(output.text);
            return 0;
        }
    }
    if (in_target && !wrote_value) {
        if (!setting_buffer_text(&output, entry)) {
            free(existing);
            free(output.text);
            return 0;
        }
    }
    if (!seen_target) {
        if (output.length > 0 && output.text[output.length - 1] != '\n')
            setting_buffer_text(&output, "\n");
        char heading[IGI1VM_SETTINGS_KEY_CHARS + 8];
        snprintf(heading, sizeof heading, "[%s]\n", section);
        setting_buffer_text(&output, heading);
        setting_buffer_text(&output, entry);
    }
    free(existing);

    FILE *stream = fopen(ini_path, "wb");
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

int igi1vm_settings_set_game_path(const char *ini_path, const char *directory,
                                  char *message, size_t message_size)
{
    if (ini_path == NULL || ini_path[0] == '\0') {
        settings_message(message, message_size, "no igi1vm.ini file to write",
                         NULL);
        return 0;
    }
    if (!igi1vm_game_dir_valid(directory, message, message_size))
        return 0;
    char normalized[IGI1VM_SETTINGS_PATH_CHARS];
    if (!expand_setting_path(directory, normalized, sizeof normalized)) {
        settings_message(message, message_size, "game path is not valid", NULL);
        return 0;
    }
    if (!igi1vm_settings_write_value(ini_path, "runtime", "game_path",
                                     normalized)) {
        settings_message(message, message_size, "cannot write %s", ini_path);
        return 0;
    }
    if (message != NULL && message_size > 0)
        message[0] = '\0';
    return 1;
}

int igi1vm_settings_resolve_game_path(const char *ini_path, char *directory,
                                      size_t directory_size, char *message,
                                      size_t message_size)
{
    if (directory != NULL && directory_size > 0)
        directory[0] = '\0';
    char reason[IGI1VM_SETTINGS_PATH_CHARS];
    char configured[IGI1VM_SETTINGS_PATH_CHARS] = "";
    if (ini_path != NULL &&
        igi1vm_settings_read_value(ini_path, "runtime", "game_path", configured,
                                   sizeof configured)) {
        if (strstr(configured, "${") != NULL) {
            const char *environment = getenv("IGI_GAME_PATH");
            snprintf(configured, sizeof configured, "%s",
                     environment != NULL ? environment : "");
        }
        if (configured[0] != '\0') {
            char normalized[IGI1VM_SETTINGS_PATH_CHARS];
            if (expand_setting_path(configured, normalized, sizeof normalized) &&
                igi1vm_game_dir_valid(normalized, reason, sizeof reason)) {
                if (directory != NULL && directory_size > 0)
                    snprintf(directory, directory_size, "%s", normalized);
                return 1;
            }
            if (message != NULL && message_size > 0) {
                if (reason[0] != '\0')
                    snprintf(message, message_size,
                             "the configured game path is not an IGI install: %s",
                             reason);
                else
                    snprintf(message, message_size,
                             "the configured game path '%s' is not an IGI install",
                             configured);
            }
            return 0;
        }
    }
    const char *environment = getenv("IGI_GAME_PATH");
    if (environment != NULL && environment[0] != '\0') {
        char normalized[IGI1VM_SETTINGS_PATH_CHARS];
        if (expand_setting_path(environment, normalized, sizeof normalized) &&
            igi1vm_game_dir_valid(normalized, reason, sizeof reason)) {
            if (directory != NULL && directory_size > 0)
                snprintf(directory, directory_size, "%s", normalized);
            return 1;
        }
        if (message != NULL && message_size > 0)
            snprintf(message, message_size,
                     "IGI_GAME_PATH is not an IGI install: %s", reason);
        return 0;
    }
    const char *home = getenv("HOME");
    if (home != NULL && home[0] != '\0') {
        char fallback[IGI1VM_SETTINGS_PATH_CHARS];
        snprintf(fallback, sizeof fallback, "%s/Downloads/IGI", home);
        if (igi1vm_game_dir_valid(fallback, reason, sizeof reason)) {
            if (directory != NULL && directory_size > 0)
                snprintf(directory, directory_size, "%s", fallback);
            return 1;
        }
    }
    if (message != NULL && message_size > 0)
        snprintf(message, message_size,
                 "game path is not set: choose the IGI install folder in Settings, "
                 "or run 'igi1vm settings game-path <dir>'");
    return 0;
}
