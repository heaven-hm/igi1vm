/*
 * igi1vm GUI file explorer implementation: directory listing, expansion,
 * and the file operations the explorer panel performs.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <direct.h>
#include <io.h>
#include <sys/stat.h>
#else
#include <dirent.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#endif

#include "explorer.hp"

static int explorer_valid_name(const char *name)
{
    if (name == NULL || name[0] == '\0')
        return 0;
    if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0)
        return 0;
    for (int index = 0; name[index] != '\0'; index++) {
        char current = name[index];
        if (current == '/' || current == '\\')
            return 0;
    }
    return 1;
}

static void explorer_join(const char *directory_path, const char *child_name,
                          char *out_path, int size)
{
    int length = (int)strlen(directory_path);
    if (length > 0 && (directory_path[length - 1] == '/' || directory_path[length - 1] == '\\'))
        snprintf(out_path, (size_t)size, "%s%s", directory_path, child_name);
    else
        snprintf(out_path, (size_t)size, "%s/%s", directory_path, child_name);
}

static int explorer_path_exists(const char *target_path)
{
#ifdef _WIN32
    struct _stat info;
    return _stat(target_path, &info) == 0;
#else
    struct stat info;
    return stat(target_path, &info) == 0;
#endif
}

/* lstat on POSIX so a symlinked directory lists as a plain entry and cannot
 * lead the scan back into an ancestor. */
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

static void explorer_state_path(char *buffer, int size)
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
    snprintf(buffer, (size_t)size, "%s/igi1vm-explorer-working.txt", directory);
}

typedef struct GuiExplorerChild {
    char name[GUI_EXPLORER_NAME_CHARS];
    int is_directory;
} GuiExplorerChild;

static int explorer_compare_children(const void *left, const void *right)
{
    const GuiExplorerChild *first = (const GuiExplorerChild *)left;
    const GuiExplorerChild *second = (const GuiExplorerChild *)right;
    if (first->is_directory != second->is_directory)
        return first->is_directory ? -1 : 1;
    return strcmp(first->name, second->name);
}

static void explorer_parent_directory(const char *entry_path, char *out_directory, int size)
{
    int length = (int)strlen(entry_path);
    int cut = -1;
    for (int index = 0; index < length; index++) {
        if (entry_path[index] == '/' || entry_path[index] == '\\')
            cut = index;
    }
    if (cut <= 0)
        snprintf(out_directory, (size_t)size, ".");
    else
        snprintf(out_directory, (size_t)size, "%.*s", cut, entry_path);
}

static int explorer_remove_tree(const char *target_path)
{
    if (!explorer_path_is_directory(target_path))
        return remove(target_path) == 0;
#ifdef _WIN32
    char pattern[GUI_EXPLORER_PATH_CHARS];
    explorer_join(target_path, "*", pattern, (int)sizeof(pattern));
    struct _finddata_t found;
    intptr_t handle = _findfirst(pattern, &found);
    if (handle != -1) {
        do {
            const char *child_name = found.name;
            if (strcmp(child_name, ".") == 0 || strcmp(child_name, "..") == 0)
                continue;
            char child_path[GUI_EXPLORER_PATH_CHARS];
            explorer_join(target_path, child_name, child_path, (int)sizeof(child_path));
            explorer_remove_tree(child_path);
        } while (_findnext(handle, &found) == 0);
        _findclose(handle);
    }
    return _rmdir(target_path) == 0;
#else
    DIR *folder = opendir(target_path);
    if (folder == NULL)
        return 0;
    CPLUS_NULLABLE struct dirent *item = readdir(folder);
    while (item != NULL) {
        const char *child_name = item->d_name;
        if (strcmp(child_name, ".") == 0 || strcmp(child_name, "..") == 0) {
            item = readdir(folder);
            continue;
        }
        char child_path[GUI_EXPLORER_PATH_CHARS];
        explorer_join(target_path, child_name, child_path, (int)sizeof(child_path));
        explorer_remove_tree(child_path);
        item = readdir(folder);
    }
    closedir(folder);
    return rmdir(target_path) == 0;
#endif
}

GuiExplorer::GuiExplorer(void)
{
    this->init();
}

void GuiExplorer::init(void)
{
    this->root_path[0] = '\0';
    this->entry_count = 0;
    this->expanded_count = 0;
    this->working_path[0] = '\0';
}

void GuiExplorer::set_root(const char *directory_path)
{
    this->expanded_count = 0;
    if (directory_path == NULL)
        this->root_path[0] = '\0';
    else
        snprintf(this->root_path, sizeof(this->root_path), "%s", directory_path);
    int length = (int)strlen(this->root_path);
    while (length > 1 && (this->root_path[length - 1] == '/' || this->root_path[length - 1] == '\\')) {
        this->root_path[length - 1] = '\0';
        length--;
    }
    this->refresh();
    if (this->root_path[0] != '\0' && explorer_path_is_directory(this->root_path))
        this->remember_working_directory();
}

void GuiExplorer::refresh(void)
{
    this->entry_count = 0;
    if (this->root_path[0] == '\0')
        return;
    this->scan_directory(this->root_path, 0);
}

/* Read one directory, sort its children (directories first, then names), and
 * append each child in display order, recursing straight after an expanded
 * directory so its subtree follows it in the flat list. */
void GuiExplorer::scan_directory(const char *directory_path, int entry_depth)
{
    if (entry_depth > GUI_EXPLORER_MAX_DEPTH || this->entry_count >= GUI_EXPLORER_ENTRIES)
        return;
    CPLUS_NULLABLE GuiExplorerChild *children =
        (GuiExplorerChild *)malloc(sizeof(GuiExplorerChild) * GUI_EXPLORER_ENTRIES);
    if (children == NULL)
        return;
    int child_count = 0;
#ifdef _WIN32
    char pattern[GUI_EXPLORER_PATH_CHARS];
    explorer_join(directory_path, "*", pattern, (int)sizeof(pattern));
    struct _finddata_t found;
    intptr_t handle = _findfirst(pattern, &found);
    if (handle == -1) {
        free(children);
        return;
    }
    do {
        const char *child_name = found.name;
        if (child_name[0] != '.' && child_count < GUI_EXPLORER_ENTRIES) {
            GuiExplorerChild *child = &children[child_count];
            snprintf(child->name, sizeof(child->name), "%s", child_name);
            char child_path[GUI_EXPLORER_PATH_CHARS];
            explorer_join(directory_path, child_name, child_path, (int)sizeof(child_path));
            child->is_directory = explorer_path_is_directory(child_path);
            child_count++;
        }
    } while (_findnext(handle, &found) == 0);
    _findclose(handle);
#else
    DIR *folder = opendir(directory_path);
    if (folder == NULL) {
        free(children);
        return;
    }
    CPLUS_NULLABLE struct dirent *item = readdir(folder);
    while (item != NULL) {
        const char *child_name = item->d_name;
        if (child_name[0] != '.' && child_count < GUI_EXPLORER_ENTRIES) {
            GuiExplorerChild *child = &children[child_count];
            snprintf(child->name, sizeof(child->name), "%s", child_name);
            char child_path[GUI_EXPLORER_PATH_CHARS];
            explorer_join(directory_path, child_name, child_path, (int)sizeof(child_path));
            child->is_directory = explorer_path_is_directory(child_path);
            child_count++;
        }
        item = readdir(folder);
    }
    closedir(folder);
#endif
    if (child_count > 1)
        qsort(children, (size_t)child_count, sizeof(GuiExplorerChild),
              explorer_compare_children);
    for (int index = 0; index < child_count; index++) {
        if (this->entry_count >= GUI_EXPLORER_ENTRIES)
            break;
        char child_name[GUI_EXPLORER_NAME_CHARS];
        snprintf(child_name, sizeof(child_name), "%s", children[index].name);
        this->append_entry(directory_path, child_name, entry_depth);
        int appended_index = this->entry_count - 1;
        if (!this->entries[appended_index].is_directory || !this->entries[appended_index].expanded)
            continue;
        char child_path[GUI_EXPLORER_PATH_CHARS];
        snprintf(child_path, sizeof(child_path), "%s", this->entries[appended_index].path);
        this->scan_directory(child_path, entry_depth + 1);
    }
    free(children);
}

void GuiExplorer::append_entry(const char *directory_path, const char *child_name,
                               int entry_depth)
{
    if (this->entry_count >= GUI_EXPLORER_ENTRIES)
        return;
    GuiExplorerEntry *entry = &this->entries[this->entry_count];
    snprintf(entry->name, sizeof(entry->name), "%s", child_name);
    explorer_join(directory_path, child_name, entry->path, (int)sizeof(entry->path));
    entry->is_directory = explorer_path_is_directory(entry->path);
    entry->expanded = entry->is_directory && this->is_expanded(entry->path);
    entry->depth = entry_depth;
    this->entry_count++;
}

int GuiExplorer::toggle(int dir_index)
{
    if (dir_index < 0 || dir_index >= this->entry_count)
        return GUI_EXPLORER_FAILED;
    if (!this->entries[dir_index].is_directory)
        return GUI_EXPLORER_FAILED;
    char target[GUI_EXPLORER_PATH_CHARS];
    snprintf(target, sizeof(target), "%s", this->entries[dir_index].path);
    if (this->is_expanded(target))
        this->expanded_remove(target);
    else if (this->expanded_add(target) != GUI_EXPLORER_OK)
        return GUI_EXPLORER_FAILED;
    this->refresh();
    return GUI_EXPLORER_OK;
}

int GuiExplorer::is_expanded(const char *directory_path)
{
    if (directory_path == NULL)
        return 0;
    for (int index = 0; index < this->expanded_count; index++) {
        if (strcmp(this->expanded_paths[index], directory_path) == 0)
            return 1;
    }
    return 0;
}

int GuiExplorer::expanded_add(const char *directory_path)
{
    if (this->is_expanded(directory_path))
        return GUI_EXPLORER_OK;
    if (this->expanded_count >= GUI_EXPLORER_EXPANDED)
        return GUI_EXPLORER_FAILED;
    snprintf(this->expanded_paths[this->expanded_count], GUI_EXPLORER_PATH_CHARS,
             "%s", directory_path);
    this->expanded_count++;
    return GUI_EXPLORER_OK;
}

void GuiExplorer::expanded_remove(const char *directory_path)
{
    int write = 0;
    for (int read = 0; read < this->expanded_count; read++) {
        if (strcmp(this->expanded_paths[read], directory_path) == 0)
            continue;
        if (write != read)
            snprintf(this->expanded_paths[write], GUI_EXPLORER_PATH_CHARS,
                     "%s", this->expanded_paths[read]);
        write++;
    }
    this->expanded_count = write;
}

/* Drop the expansion marks of a removed subtree. */
void GuiExplorer::expanded_remove_prefix(const char *directory_path)
{
    int prefix_length = (int)strlen(directory_path);
    int write = 0;
    for (int read = 0; read < this->expanded_count; read++) {
        int matches = strncmp(this->expanded_paths[read], directory_path,
                              (size_t)prefix_length) == 0;
        if (matches) {
            char next_char = this->expanded_paths[read][prefix_length];
            if (next_char != '\0' && next_char != '/' && next_char != '\\')
                matches = 0;
        }
        if (matches)
            continue;
        if (write != read)
            snprintf(this->expanded_paths[write], GUI_EXPLORER_PATH_CHARS,
                     "%s", this->expanded_paths[read]);
        write++;
    }
    this->expanded_count = write;
}

/* A renamed directory keeps its subtree expanded under the new path. */
void GuiExplorer::rewrite_expanded_paths(const char *old_path, const char *new_path)
{
    int old_length = (int)strlen(old_path);
    for (int index = 0; index < this->expanded_count; index++) {
        const char *current = this->expanded_paths[index];
        if (strncmp(current, old_path, (size_t)old_length) != 0)
            continue;
        char next_char = current[old_length];
        if (next_char != '\0' && next_char != '/' && next_char != '\\')
            continue;
        char updated[GUI_EXPLORER_PATH_CHARS];
        snprintf(updated, sizeof(updated), "%s%s", new_path, current + old_length);
        snprintf(this->expanded_paths[index], GUI_EXPLORER_PATH_CHARS, "%s", updated);
    }
}

int GuiExplorer::count(void)
{
    return this->entry_count;
}

const char *GuiExplorer::name(int index)
{
    if (index < 0 || index >= this->entry_count)
        return "";
    return this->entries[index].name;
}

const char *GuiExplorer::path(int index)
{
    if (index < 0 || index >= this->entry_count)
        return "";
    return this->entries[index].path;
}

int GuiExplorer::is_directory(int index)
{
    if (index < 0 || index >= this->entry_count)
        return 0;
    return this->entries[index].is_directory;
}

int GuiExplorer::depth(int index)
{
    if (index < 0 || index >= this->entry_count)
        return 0;
    return this->entries[index].depth;
}

int GuiExplorer::create_file(const char *directory_path, const char *file_name)
{
    if (!explorer_valid_name(file_name))
        return GUI_EXPLORER_FAILED;
    char target[GUI_EXPLORER_PATH_CHARS];
    explorer_join(directory_path, file_name, target, (int)sizeof(target));
    if (explorer_path_exists(target))
        return GUI_EXPLORER_FAILED;
    FILE *stream = fopen(target, "wb");
    if (stream == NULL)
        return GUI_EXPLORER_FAILED;
    fclose(stream);
    this->refresh();
    return GUI_EXPLORER_OK;
}

int GuiExplorer::make_directory(const char *directory_path, const char *directory_name)
{
    if (!explorer_valid_name(directory_name))
        return GUI_EXPLORER_FAILED;
    char target[GUI_EXPLORER_PATH_CHARS];
    explorer_join(directory_path, directory_name, target, (int)sizeof(target));
    if (explorer_path_exists(target))
        return GUI_EXPLORER_FAILED;
#ifdef _WIN32
    if (_mkdir(target) != 0)
        return GUI_EXPLORER_FAILED;
#else
    if (mkdir(target, 0755) != 0)
        return GUI_EXPLORER_FAILED;
#endif
    this->refresh();
    return GUI_EXPLORER_OK;
}

int GuiExplorer::rename_entry(int index, const char *new_name)
{
    if (index < 0 || index >= this->entry_count)
        return GUI_EXPLORER_FAILED;
    if (!explorer_valid_name(new_name))
        return GUI_EXPLORER_FAILED;
    char old_path[GUI_EXPLORER_PATH_CHARS];
    snprintf(old_path, sizeof(old_path), "%s", this->entries[index].path);
    char parent_path[GUI_EXPLORER_PATH_CHARS];
    explorer_parent_directory(old_path, parent_path, (int)sizeof(parent_path));
    char new_path[GUI_EXPLORER_PATH_CHARS];
    explorer_join(parent_path, new_name, new_path, (int)sizeof(new_path));
    if (strcmp(old_path, new_path) == 0)
        return GUI_EXPLORER_OK;
    if (explorer_path_exists(new_path))
        return GUI_EXPLORER_FAILED;
    if (rename(old_path, new_path) != 0)
        return GUI_EXPLORER_FAILED;
    this->rewrite_expanded_paths(old_path, new_path);
    this->refresh();
    return GUI_EXPLORER_OK;
}

int GuiExplorer::delete_entry(int index)
{
    if (index < 0 || index >= this->entry_count)
        return GUI_EXPLORER_FAILED;
    char target[GUI_EXPLORER_PATH_CHARS];
    snprintf(target, sizeof(target), "%s", this->entries[index].path);
    if (!explorer_remove_tree(target))
        return GUI_EXPLORER_FAILED;
    this->expanded_remove_prefix(target);
    this->refresh();
    return GUI_EXPLORER_OK;
}

void GuiExplorer::remember_working_directory(void)
{
    char state_path[GUI_EXPLORER_PATH_CHARS];
    explorer_state_path(state_path, (int)sizeof(state_path));
    snprintf(this->working_path, sizeof(this->working_path), "%s", this->root_path);
    FILE *stream = fopen(state_path, "wb");
    if (stream != NULL) {
        fprintf(stream, "%s\n", this->root_path);
        fclose(stream);
    }
}

int GuiExplorer::restore_working_directory(void)
{
    char state_path[GUI_EXPLORER_PATH_CHARS];
    explorer_state_path(state_path, (int)sizeof(state_path));
    char remembered[GUI_EXPLORER_PATH_CHARS];
    remembered[0] = '\0';
    FILE *stream = fopen(state_path, "rb");
    if (stream != NULL) {
        if (fgets(remembered, (int)sizeof(remembered), stream) != NULL) {
            int length = (int)strlen(remembered);
            while (length > 0 && (remembered[length - 1] == '\n' ||
                                  remembered[length - 1] == '\r')) {
                remembered[length - 1] = '\0';
                length--;
            }
        }
        fclose(stream);
    }
    if (remembered[0] == '\0' || !explorer_path_is_directory(remembered))
        return GUI_EXPLORER_FAILED;
    this->set_root(remembered);
    return GUI_EXPLORER_OK;
}

const char *GuiExplorer::working_directory(void)
{
    return this->working_path;
}
