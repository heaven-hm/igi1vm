/*
 * Safe Mode support: the setting, the per-run temporary folder, the copy of
 * the changed files into it and its removal when the run ends.
 */
#include "igi1vm_safe_mode.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#if defined(_WIN32)
#include <direct.h>
#include <io.h>
#define safe_mode_mkdir(path) _mkdir(path)
#define safe_mode_rmdir(path) _rmdir(path)
#define safe_mode_unlink(path) _unlink(path)
#else
#include <unistd.h>
#define safe_mode_mkdir(path) mkdir(path, 0700)
#define safe_mode_rmdir(path) rmdir(path)
#define safe_mode_unlink(path) unlink(path)
#endif

static void copy_text(char *target, size_t size, const char *text)
{
    if (target != NULL && size > 0)
        snprintf(target, size, "%s", text != NULL ? text : "");
}

static char *trimmed(char *text)
{
    while (*text != '\0' && isspace((unsigned char)*text))
        text++;
    size_t length = strlen(text);
    while (length > 0 && isspace((unsigned char)text[length - 1]))
        text[--length] = '\0';
    return text;
}

int igi1vm_safe_mode_parse(const char *value)
{
    if (value == NULL)
        return -1;
    while (*value != '\0' && isspace((unsigned char)*value))
        value++;
    char word[32];
    size_t used = 0;
    while (*value != '\0' && !isspace((unsigned char)*value) &&
           used + 1 < sizeof(word)) {
        word[used++] = (char)tolower((unsigned char)*value);
        value++;
    }
    word[used] = '\0';
    if (strcmp(word, "true") == 0 || strcmp(word, "on") == 0 ||
        strcmp(word, "1") == 0 || strcmp(word, "yes") == 0)
        return 1;
    if (strcmp(word, "false") == 0 || strcmp(word, "off") == 0 ||
        strcmp(word, "0") == 0 || strcmp(word, "no") == 0)
        return 0;
    return -1;
}

int igi1vm_safe_mode_read(const char *ini_path)
{
    if (ini_path == NULL || ini_path[0] == '\0')
        return 1;
    FILE *stream = fopen(ini_path, "r");
    if (stream == NULL)
        return 1;
    char line[1024];
    char section[80] = "runtime";
    int result = 1;
    while (fgets(line, sizeof(line), stream) != NULL) {
        char *text = trimmed(line);
        if (*text == '\0' || *text == ';' || *text == '#')
            continue;
        if (*text == '[') {
            char *close = strchr(text, ']');
            if (close == NULL)
                continue;
            *close = '\0';
            copy_text(section, sizeof(section), trimmed(text + 1));
            continue;
        }
        if (strcmp(section, "runtime") != 0)
            continue;
        char *equals = strchr(text, '=');
        if (equals == NULL)
            continue;
        *equals = '\0';
        char *key = trimmed(text);
        char *value = trimmed(equals + 1);
        if (strcmp(key, "safe_mode") != 0)
            continue;
        int parsed = igi1vm_safe_mode_parse(value);
        if (parsed >= 0)
            result = parsed;
    }
    fclose(stream);
    return result;
}

const char *igi1vm_safe_mode_text(int safe_mode)
{
    return safe_mode ? "on" : "off";
}

int igi1vm_safe_run_folder_create(char *folder, size_t folder_size)
{
    if (folder == NULL || folder_size == 0)
        return 0;
    const char *temp = getenv("TMPDIR");
    if (temp == NULL || temp[0] == '\0')
        temp = "/tmp";
    snprintf(folder, folder_size, "%s/igi1vm-run-XXXXXX", temp);
#if defined(_WIN32)
    if (_mktemp(folder) == NULL)
        return 0;
    if (safe_mode_mkdir(folder) != 0) {
        folder[0] = '\0';
        return 0;
    }
#else
    if (mkdtemp(folder) == NULL) {
        folder[0] = '\0';
        return 0;
    }
#endif
    return 1;
}

static int make_parent_directories(const char *path)
{
    char buffer[4096];
    snprintf(buffer, sizeof(buffer), "%s", path);
    size_t length = strlen(buffer);
    for (size_t index = 1; index < length; index++) {
        if (buffer[index] != '/')
            continue;
        buffer[index] = '\0';
        if (safe_mode_mkdir(buffer) != 0 && errno != EEXIST)
            return 0;
        buffer[index] = '/';
    }
    return 1;
}

static int copy_file_contents(const char *source, const char *target)
{
    FILE *input = fopen(source, "rb");
    if (input == NULL)
        return 0;
    if (!make_parent_directories(target)) {
        fclose(input);
        return 0;
    }
    FILE *output = fopen(target, "wb");
    if (output == NULL) {
        fclose(input);
        return 0;
    }
    char buffer[8192];
    size_t read_bytes = 0;
    int ok = 1;
    while ((read_bytes = fread(buffer, 1, sizeof(buffer), input)) > 0) {
        if (fwrite(buffer, 1, read_bytes, output) != read_bytes) {
            ok = 0;
            break;
        }
    }
    if (fclose(output) != 0)
        ok = 0;
    fclose(input);
    return ok;
}

int igi1vm_safe_run_folder_copy_file(const char *folder, const char *relative,
                                     const char *source)
{
    if (folder == NULL || folder[0] == '\0' || relative == NULL ||
        relative[0] == '\0' || source == NULL)
        return 0;
    if (strstr(relative, "..") != NULL)
        return 0;
    char target[4096];
    snprintf(target, sizeof(target), "%s/%s", folder, relative);
    return copy_file_contents(source, target);
}

static int copy_tree_directory(const char *folder, const char *relative_dir,
                               const char *changed_folder, int *copied)
{
    char source_dir[4096];
    if (relative_dir[0] != '\0')
        snprintf(source_dir, sizeof(source_dir), "%s/%s", changed_folder,
                 relative_dir);
    else
        snprintf(source_dir, sizeof(source_dir), "%s", changed_folder);
    DIR *directory = opendir(source_dir);
    if (directory == NULL)
        return 0;
    int ok = 1;
    struct dirent *entry;
    while ((entry = readdir(directory)) != NULL) {
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0)
            continue;
        char relative[4096];
        if (relative_dir[0] != '\0')
            snprintf(relative, sizeof(relative), "%s/%s", relative_dir,
                     entry->d_name);
        else
            snprintf(relative, sizeof(relative), "%s", entry->d_name);
        char entry_path[4096];
        snprintf(entry_path, sizeof(entry_path), "%s/%s", source_dir,
                 entry->d_name);
        struct stat status;
        if (stat(entry_path, &status) != 0) {
            ok = 0;
            break;
        }
        if (S_ISDIR(status.st_mode)) {
            char target[4096];
            snprintf(target, sizeof(target), "%s/%s", folder, relative);
            if (safe_mode_mkdir(target) != 0 && errno != EEXIST) {
                ok = 0;
                break;
            }
            if (!copy_tree_directory(folder, relative, changed_folder, copied)) {
                ok = 0;
                break;
            }
            continue;
        }
        if (!igi1vm_safe_run_folder_copy_file(folder, relative, entry_path)) {
            ok = 0;
            break;
        }
        (*copied)++;
    }
    closedir(directory);
    return ok;
}

int igi1vm_safe_run_folder_copy_tree(const char *folder,
                                     const char *changed_folder)
{
    if (folder == NULL || folder[0] == '\0' || changed_folder == NULL ||
        changed_folder[0] == '\0')
        return -1;
    int copied = 0;
    if (!copy_tree_directory(folder, "", changed_folder, &copied))
        return -1;
    return copied;
}

static void remove_tree(const char *path)
{
    struct stat status;
    if (stat(path, &status) != 0)
        return;
    if (!S_ISDIR(status.st_mode)) {
        safe_mode_unlink(path);
        return;
    }
    DIR *directory = opendir(path);
    if (directory != NULL) {
        struct dirent *entry;
        while ((entry = readdir(directory)) != NULL) {
            if (strcmp(entry->d_name, ".") == 0 ||
                strcmp(entry->d_name, "..") == 0)
                continue;
            char child[4096];
            snprintf(child, sizeof(child), "%s/%s", path, entry->d_name);
            remove_tree(child);
        }
        closedir(directory);
    }
    safe_mode_rmdir(path);
}

void igi1vm_safe_run_folder_remove(const char *folder)
{
    if (folder == NULL || folder[0] == '\0')
        return;
    remove_tree(folder);
}
