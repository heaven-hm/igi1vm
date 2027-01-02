/*
 * igi1vm GTK4 Game Runtime bridge implementation.
 */
#include "runtime_view.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "igi1vm.h"
#include "gtk_document.h"

/* The section kinds the Game Runtime dispatches on.  The Settings dialog
 * lists all of them so a section of any kind can be added or switched. */
static const IgiRuntimeKind g_runtime_kinds[] = {
    { "model", "3D model view" },
    { "human", "Human / player model view" },
    { "hud", "Game HUD (weapon, ammo, health)" },
    { "sound", "Sound playback" },
    { "script", "Compiled script run" },
    { "game", "Playable game mode" },
    { "config", "Configuration script view" },
    { "map", "Map / level view" },
    { "status", "Status message" },
};

int igi_runtime_kind_count(void)
{
    return (int)(sizeof(g_runtime_kinds) / sizeof(g_runtime_kinds[0]));
}

const IgiRuntimeKind *igi_runtime_kind_at(int index)
{
    if (index < 0 || index >= igi_runtime_kind_count())
        return NULL;
    return &g_runtime_kinds[index];
}

const IgiRuntimeKind *igi_runtime_kind_find(const char *kind)
{
    if (kind == NULL)
        return NULL;
    for (int index = 0; index < igi_runtime_kind_count(); index++)
        if (strcmp(g_runtime_kinds[index].kind, kind) == 0)
            return &g_runtime_kinds[index];
    return NULL;
}

int igi_runtime_kind_is_playable(const char *kind)
{
    return kind != NULL && strcmp(kind, "game") == 0;
}

static void set_message(char *message, size_t size, const char *text)
{
    if (message != NULL && size > 0)
        snprintf(message, size, "%s", text != NULL ? text : "");
}

static int ends_with_ci(const char *text, const char *suffix)
{
    size_t text_length = strlen(text);
    size_t suffix_length = strlen(suffix);
    if (text_length < suffix_length)
        return 0;
    for (size_t index = 0; index < suffix_length; index++) {
        int left = tolower((unsigned char)text[text_length - suffix_length + index]);
        int right = tolower((unsigned char)suffix[index]);
        if (left != right)
            return 0;
    }
    return 1;
}

int igi_runtime_find_section_kind(const char *ini_path, const char *kind,
                                  char *section, size_t section_size)
{
    if (ini_path == NULL || kind == NULL || section == NULL || section_size == 0)
        return 0;
    IgiGtkIniRow rows[IGI_GTK_INI_MAX_ROWS];
    int count = igi_gtk_settings_read_rows(ini_path, rows,
                                           (int)(sizeof(rows) / sizeof(rows[0])));
    for (int index = 0; index < count; index++) {
        if (strcmp(rows[index].key, "kind") == 0 &&
            strcmp(rows[index].value, kind) == 0) {
            snprintf(section, section_size, "%s", rows[index].section);
            return 1;
        }
    }
    return 0;
}

static int ini_section_exists(const char *ini_path, const char *name)
{
    IgiGtkIniRow rows[IGI_GTK_INI_MAX_ROWS];
    int count = igi_gtk_settings_read_rows(ini_path, rows, IGI_GTK_INI_MAX_ROWS);
    for (int index = 0; index < count; index++)
        if (strcmp(rows[index].section, name) == 0)
            return 1;
    return 0;
}

int igi_runtime_section_ensure(const char *ini_path, const char *kind,
                               char *section, size_t section_size)
{
    if (ini_path == NULL || kind == NULL || section == NULL || section_size == 0)
        return 0;
    const IgiRuntimeKind *known = igi_runtime_kind_find(kind);
    if (known == NULL)
        return 0;
    if (igi_runtime_find_section_kind(ini_path, kind, section, section_size))
        return 1;
    char name[IGI_GTK_INI_SECTION_CHARS];
    snprintf(name, sizeof(name), "%s", kind);
    if (ini_section_exists(ini_path, name)) {
        snprintf(name, sizeof(name), "%s-viewer", kind);
        for (int suffix = 2; ini_section_exists(ini_path, name); suffix++)
            snprintf(name, sizeof(name), "%s-viewer%d", kind, suffix);
    }
    if (!igi_gtk_settings_write_value(ini_path, name, "kind", kind))
        return 0;
    if (!igi_gtk_settings_write_value(ini_path, name, "description", known->label))
        return 0;
    snprintf(section, section_size, "%s", name);
    return 1;
}

int igi_runtime_section_switch(const char *ini_path, const char *section,
                               const char *kind)
{
    if (ini_path == NULL || section == NULL || section[0] == '\0' ||
        igi_runtime_kind_find(kind) == NULL)
        return 0;
    return igi_gtk_settings_write_value(ini_path, section, "kind", kind);
}

int igi_runtime_section_activate(const char *ini_path, const char *section)
{
    if (ini_path == NULL || section == NULL || section[0] == '\0')
        return 0;
    return igi_gtk_settings_write_value(ini_path, "runtime", "active", section);
}

static int directory_exists(const char *path)
{
    struct stat status;
    return path != NULL && path[0] != '\0' && stat(path, &status) == 0 &&
           S_ISDIR(status.st_mode);
}

int igi_runtime_game_dir(const char *ini_path, char *directory,
                         size_t directory_size, char *message,
                         size_t message_size)
{
    if (directory == NULL || directory_size == 0)
        return 0;
    directory[0] = '\0';
    const char *environment = getenv("IGI_GAME_PATH");
    if (environment != NULL && environment[0] != '\0') {
        if (directory_exists(environment)) {
            snprintf(directory, directory_size, "%s", environment);
            return 1;
        }
        set_message(message, message_size, "IGI_GAME_PATH is not a directory");
        return 0;
    }
    if (ini_path != NULL) {
        IgiGtkIniRow rows[IGI_GTK_INI_MAX_ROWS];
        int count = igi_gtk_settings_read_rows(ini_path, rows,
                                               (int)(sizeof(rows) / sizeof(rows[0])));
        for (int index = 0; index < count; index++) {
            if (strcmp(rows[index].section, "runtime") == 0 &&
                strcmp(rows[index].key, "game_path") == 0) {
                const char *value = rows[index].value;
                if (strstr(value, "${IGI_GAME_PATH}") == NULL &&
                    directory_exists(value)) {
                    snprintf(directory, directory_size, "%s", value);
                    return 1;
                }
            }
        }
    }
    const char *home = getenv("HOME");
    if (home != NULL && home[0] != '\0') {
        char fallback[IGI_GTK_PATH_CHARS];
        snprintf(fallback, sizeof(fallback), "%s/Downloads/IGI", home);
        if (directory_exists(fallback)) {
            snprintf(directory, directory_size, "%s", fallback);
            return 1;
        }
    }
    set_message(message, message_size,
                "No game folder: set IGI_GAME_PATH or [runtime] game_path");
    return 0;
}

int igi_runtime_make_shadow(char *directory, size_t directory_size)
{
    if (directory == NULL || directory_size == 0)
        return 0;
    const char *temp = getenv("TMPDIR");
    if (temp == NULL || temp[0] == '\0')
        temp = "/tmp";
    snprintf(directory, directory_size, "%s/igi1vm-shadow-XXXXXX", temp);
    if (mkdtemp(directory) == NULL) {
        directory[0] = '\0';
        return 0;
    }
    return 1;
}

static int make_parent_directories(const char *path)
{
    char buffer[IGI_GTK_PATH_CHARS];
    snprintf(buffer, sizeof(buffer), "%s", path);
    size_t length = strlen(buffer);
    for (size_t index = 1; index < length; index++) {
        if (buffer[index] != '/')
            continue;
        buffer[index] = '\0';
        if (mkdir(buffer, 0700) != 0 && errno != EEXIST)
            return 0;
        buffer[index] = '/';
    }
    return 1;
}

static int copy_file(const char *source, const char *target)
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

int igi_runtime_prepare_shadow(const char *game_dir, const char *origin_path,
                               const char *compiled_image,
                               const char *shadow_dir, char *relative,
                               size_t relative_size, char *message,
                               size_t message_size)
{
    if (game_dir == NULL || origin_path == NULL || compiled_image == NULL ||
        shadow_dir == NULL || relative == NULL || relative_size == 0)
        return 0;
    size_t game_length = strlen(game_dir);
    while (game_length > 1 && game_dir[game_length - 1] == '/')
        game_length--;
    if (strncmp(origin_path, game_dir, game_length) != 0 ||
        origin_path[game_length] != '/') {
        set_message(message, message_size,
                    "The script is outside the game folder; the runtime keeps the game copy");
        return 0;
    }
    const char *inside = origin_path + game_length + 1;
    if (inside[0] == '\0' || strstr(inside, "..") != NULL) {
        set_message(message, message_size, "Cannot map the script into the game folder");
        return 0;
    }
    char relative_name[IGI_GTK_PATH_CHARS];
    snprintf(relative_name, sizeof(relative_name), "%s", inside);
    if (ends_with_ci(relative_name, ".qsc") || ends_with_ci(relative_name, ".qas")) {
        char *dot = strrchr(relative_name, '.');
        size_t length = strlen(relative_name);
        int upper = length > 0 && isupper((unsigned char)relative_name[length - 1]);
        if (dot != NULL)
            snprintf(dot, (size_t)(relative_name + sizeof(relative_name) - dot),
                     upper ? ".QVM" : ".qvm");
    }
    snprintf(relative, relative_size, "%s", relative_name);
    char target[IGI_GTK_PATH_CHARS];
    snprintf(target, sizeof(target), "%s/%s", shadow_dir, relative_name);
    if (!copy_file(compiled_image, target)) {
        set_message(message, message_size, "Cannot copy the compiled image into the shadow folder");
        return 0;
    }
    return 1;
}

/* Write the run's viewer section from the compiled image: its kind, the
 * game-relative path of the compiled image (as a LOCAL: script the runtime
 * loads through the shadow directory) and the weapon the image's
 * DefineWeaponType call declares, resolved through the game's own image
 * reader.  A previous run's script and weapon are cleared when the image
 * declares none, so no earlier section value decides the run.
 *
 * A `hud` run names no script: the HUD's WeaponType_LoadAll loads the weapon
 * definitions itself (the shadowed compiled image is the one it reads), and a
 * viewer script run sets the QVM-only flag, which would make that load fail.
 * Returns 1 and writes the weapon id into `weapon` when the image declares
 * one. */
int igi_runtime_section_prepare_run(const char *ini_path, const char *section,
                                    const char *kind, const char *relative_script,
                                    const char *compiled_image, char *weapon,
                                    size_t weapon_size)
{
    if (weapon != NULL && weapon_size > 0)
        weapon[0] = '\0';
    if (ini_path == NULL || section == NULL || section[0] == '\0')
        return 0;
    if (kind != NULL && kind[0] != '\0' &&
        !igi_runtime_section_switch(ini_path, section, kind))
        return 0;
    int hud_kind = kind != NULL && strcmp(kind, "hud") == 0;
    char script_value[IGI_GTK_PATH_CHARS + 16];
    if (!hud_kind && relative_script != NULL && relative_script[0] != '\0')
        snprintf(script_value, sizeof(script_value), "LOCAL:%s", relative_script);
    else
        script_value[0] = '\0';
    if (!igi_gtk_settings_write_value(ini_path, section, "script", script_value))
        return 0;
    int has_weapon = 0;
    if (compiled_image != NULL && compiled_image[0] != '\0') {
        igi1vm_weapon_info info;
        char weapon_message[128] = "";
        if (igi1vm_resolve_weapon_id(compiled_image, &info, weapon_message,
                                     sizeof(weapon_message)) == IGI1VM_OK) {
            has_weapon = 1;
            if (weapon != NULL && weapon_size > 0)
                snprintf(weapon, weapon_size, "%d", (int)info.id);
        }
    }
    if (!igi_gtk_settings_write_value(ini_path, section, "weapon",
                                      has_weapon ? weapon : ""))
        return 0;
    return has_weapon ? 1 : 0;
}
