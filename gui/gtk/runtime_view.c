/*
 * igi1vm GTK4 VM Runtime bridge implementation.
 */
#include "runtime_view.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "igi1vm.h"
#include "igi1vm_ini.h"
#include "igi1vm_safe_mode.h"
#include "gtk_document.h"

/* The section kinds the VM Runtime dispatches on.  The Settings dialog
 * lists all of them so a section of any kind can be added or switched. */
static const IgiRuntimeKind g_runtime_kinds[] = {
    { "model", "3D model view" },
    { "human", "Human / player model view" },
    { "hud", "Game HUD (weapon, ammo, health)" },
    { "sound", "Sound playback" },
    { "script", "Compiled script run" },
    { "level", "Level geometry with its OBJECTS places" },
    { "menu", "Menu screen (the game's menu built from its script)" },
    { "game", "Playable game mode" },
    { "status", "Status message" },
    { "vehicle", "A level's placed vehicle (its OBJECTS place and vehicle script)" },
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

int igi_runtime_viewer_frames_for_kind(const char *kind)
{
    /* The status message text is laid out by the game's own status screen a
     * few frames in (fade in, then the text wraps); a 2-frame capture never
     * shows it. */
    if (kind != NULL && strcmp(kind, "status") == 0)
        return 120;
    return 2;
}

/* The section keys each kind needs for the runtime to show it: a human model
 * and view, a sound asset, a status message id, the script path, a model and
 * its container, the HUD weapon, or the playable mission level. */
const char *const *igi_runtime_kind_keys(const char *kind)
{
    static const char *const model_keys[] = {
        "asset", "model_dir", "model_file", NULL
    };
    static const char *const human_keys[] = {
        "asset", "model_dir", "model_file", "view", "anim", NULL
    };
    static const char *const hud_keys[] = {
        "weapon", "ammo", "mag", "health", NULL
    };
    static const char *const sound_keys[] = { "asset", NULL };
    static const char *const script_keys[] = {
        "script", "asset", "model_dir", "model_file", NULL
    };
    static const char *const status_keys[] = { "asset", NULL };
    static const char *const level_keys[] = { "level", "script", NULL };
    static const char *const menu_keys[] = { "script", NULL };
    static const char *const game_keys[] = { "level", NULL };
    static const char *const vehicle_keys[] = {
        "level", "asset", "script", NULL
    };
    if (kind == NULL)
        return NULL;
    if (strcmp(kind, "model") == 0)
        return model_keys;
    if (strcmp(kind, "human") == 0)
        return human_keys;
    if (strcmp(kind, "hud") == 0)
        return hud_keys;
    if (strcmp(kind, "sound") == 0)
        return sound_keys;
    if (strcmp(kind, "script") == 0)
        return script_keys;
    if (strcmp(kind, "status") == 0)
        return status_keys;
    if (strcmp(kind, "level") == 0)
        return level_keys;
    if (strcmp(kind, "menu") == 0)
        return menu_keys;
    if (strcmp(kind, "game") == 0)
        return game_keys;
    if (strcmp(kind, "vehicle") == 0)
        return vehicle_keys;
    return NULL;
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

int igi_runtime_game_dir(const char *ini_path, char *directory,
                         size_t directory_size, char *message,
                         size_t message_size)
{
    if (directory == NULL || directory_size == 0)
        return 0;
    char reason[IGI_GTK_MESSAGE_CHARS] = "";
    if (!igi1vm_settings_resolve_game_path(ini_path, directory, directory_size,
                                           reason, sizeof reason)) {
        set_message(message, message_size, reason);
        return 0;
    }
    return 1;
}

int igi_runtime_safe_mode(const char *ini_path)
{
    return igi1vm_safe_mode_read(ini_path);
}

int igi_runtime_set_safe_mode(const char *ini_path, int safe_mode)
{
    if (ini_path == NULL || ini_path[0] == '\0')
        return 0;
    return igi_gtk_settings_write_value(ini_path, "runtime", "safe_mode",
                                        safe_mode ? "true" : "false");
}

void igi_runtime_remove_shadow(const char *directory)
{
    igi1vm_safe_run_folder_remove(directory);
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

/* ---- run identity from the file ----------------------------------------
 *
 * A run started from a file takes its identity from that file: the kind its
 * type selects, the script at the file's game-relative path, and the asset
 * the file itself names.  Nothing the file does not supply is left to an
 * ini default or an earlier run. */

static const char *skip_blanks(const char *text)
{
    while (*text == ' ' || *text == '\t' || *text == '\r' || *text == '\n')
        text++;
    return text;
}

/* The first argument of the first `call(...)` in the script text. */
static const char *script_call_argument(const char *script_text, const char *call)
{
    if (script_text == NULL || call == NULL || call[0] == '\0')
        return NULL;
    const char *cursor = strstr(script_text, call);
    if (cursor == NULL)
        return NULL;
    cursor += strlen(call);
    cursor = skip_blanks(cursor);
    if (*cursor != '(')
        return NULL;
    cursor++;
    return skip_blanks(cursor);
}

int igi_runtime_string_argument_from_script(const char *script_text,
                                            const char *call, char *value,
                                            size_t value_size)
{
    if (value != NULL && value_size > 0)
        value[0] = '\0';
    const char *cursor = script_call_argument(script_text, call);
    if (cursor == NULL || *cursor != '"')
        return 0;
    cursor++;
    const char *end = strchr(cursor, '"');
    if (end == NULL)
        return 0;
    size_t length = (size_t)(end - cursor);
    if (value != NULL && value_size > 0) {
        if (length >= value_size)
            length = value_size - 1;
        memcpy(value, cursor, length);
        value[length] = '\0';
    }
    return 1;
}

int igi_runtime_number_argument_from_script(const char *script_text,
                                            const char *call, char *value,
                                            size_t value_size)
{
    if (value != NULL && value_size > 0)
        value[0] = '\0';
    const char *cursor = script_call_argument(script_text, call);
    if (cursor == NULL)
        return 0;
    const char *start = cursor;
    if (*cursor == '-' || *cursor == '+')
        cursor++;
    while (*cursor >= '0' && *cursor <= '9')
        cursor++;
    if (cursor == start ||
        (cursor == start + 1 && (*start == '-' || *start == '+')))
        return 0;
    size_t length = (size_t)(cursor - start);
    if (value != NULL && value_size > 0) {
        if (length >= value_size)
            length = value_size - 1;
        memcpy(value, start, length);
        value[length] = '\0';
    }
    return 1;
}

static void file_stem(const char *path, char *stem, size_t stem_size)
{
    if (stem == NULL || stem_size == 0)
        return;
    stem[0] = '\0';
    if (path == NULL)
        return;
    const char *slash = strrchr(path, '/');
    const char *backslash = strrchr(path, '\\');
    const char *base = slash > backslash ? slash : backslash;
    base = base != NULL ? base + 1 : path;
    const char *dot = strrchr(base, '.');
    size_t length = dot != NULL && dot > base ? (size_t)(dot - base) : strlen(base);
    if (length >= stem_size)
        length = stem_size - 1;
    memcpy(stem, base, length);
    stem[length] = '\0';
}

static void relative_model_dir(const char *relative_path, char *directory,
                               size_t directory_size)
{
    if (directory == NULL || directory_size == 0)
        return;
    directory[0] = '\0';
    if (relative_path == NULL || relative_path[0] == '\0')
        return;
    const char *slash = strrchr(relative_path, '/');
    if (slash == NULL) {
        snprintf(directory, directory_size, "LOCAL:");
        return;
    }
    size_t length = (size_t)(slash - relative_path) + 1;
    if (length + 6 >= directory_size)
        length = directory_size > 7 ? directory_size - 7 : 0;
    snprintf(directory, directory_size, "LOCAL:%.*s", (int)length, relative_path);
}

static uint8_t *read_pack_file(const char *path, size_t *length)
{
    FILE *stream = fopen(path, "rb");
    if (stream == NULL)
        return NULL;
    if (fseek(stream, 0, SEEK_END) != 0) {
        fclose(stream);
        return NULL;
    }
    long size = ftell(stream);
    if (size <= 0) {
        fclose(stream);
        return NULL;
    }
    rewind(stream);
    uint8_t *bytes = (uint8_t *)malloc((size_t)size + 1u);
    if (bytes == NULL) {
        fclose(stream);
        return NULL;
    }
    size_t got = fread(bytes, 1, (size_t)size, stream);
    fclose(stream);
    if (got != (size_t)size) {
        free(bytes);
        return NULL;
    }
    bytes[got] = 0;
    if (length != NULL)
        *length = got;
    return bytes;
}

static int is_model_token_character(unsigned char character)
{
    return (character >= 'a' && character <= 'z') ||
           (character >= 'A' && character <= 'Z') ||
           (character >= '0' && character <= '9') ||
           character == '_' || character == '-';
}

/* The first model name of a .mtp container: the first NUL-terminated name in
 * its MODS chunk.  Returns 1 and copies it into `asset`. */
static int mtp_first_model(const uint8_t *bytes, size_t length, char *asset,
                           size_t asset_size)
{
    size_t index = 0;
    size_t found = (size_t)-1;
    for (index = 0; index + 4 <= length; index++) {
        if (bytes[index] == 'M' && bytes[index + 1] == 'O' &&
            bytes[index + 2] == 'D' && bytes[index + 3] == 'S') {
            found = index + 4;
            break;
        }
    }
    if (found == (size_t)-1)
        return 0;
    size_t cursor = found;
    while (cursor < length) {
        /* skip the chunk header and any non-token bytes */
        while (cursor < length && !is_model_token_character(bytes[cursor]))
            cursor++;
        if (cursor >= length)
            return 0;
        size_t start = cursor;
        while (cursor < length && is_model_token_character(bytes[cursor]))
            cursor++;
        size_t token_length = cursor - start;
        if (token_length >= 2 && cursor < length && bytes[cursor] == 0) {
            if (token_length >= asset_size)
                token_length = asset_size - 1;
            memcpy(asset, bytes + start, token_length);
            asset[token_length] = '\0';
            return 1;
        }
    }
    return 0;
}

/* The model a .res resource pack names: the model file its first
 * `LOCAL:models/<name>.mef` entry names. */
static int res_first_model(const uint8_t *bytes, size_t length, char *asset,
                           size_t asset_size)
{
    static const char prefix[] = "LOCAL:models/";
    size_t prefix_length = sizeof(prefix) - 1;
    for (size_t index = 0; index + prefix_length < length; index++) {
        if (memcmp(bytes + index, prefix, prefix_length) != 0)
            continue;
        size_t cursor = index + prefix_length;
        size_t start = cursor;
        while (cursor < length && is_model_token_character(bytes[cursor]))
            cursor++;
        size_t token_length = cursor - start;
        if (token_length == 0)
            continue;
        if (token_length >= asset_size)
            token_length = asset_size - 1;
        memcpy(asset, bytes + start, token_length);
        asset[token_length] = '\0';
        return 1;
    }
    return 0;
}

int igi_runtime_model_pack_identity(const char *file_path,
                                    const char *relative_path, char *asset,
                                    size_t asset_size, char *model_dir,
                                    size_t model_dir_size, char *model_file,
                                    size_t model_file_size)
{
    if (asset != NULL && asset_size > 0)
        asset[0] = '\0';
    if (model_dir != NULL && model_dir_size > 0)
        model_dir[0] = '\0';
    if (model_file != NULL && model_file_size > 0)
        model_file[0] = '\0';
    if (file_path == NULL || (relative_path == NULL || relative_path[0] == '\0'))
        return 0;
    int is_mtp = ends_with_ci(file_path, ".mtp");
    int is_res = ends_with_ci(file_path, ".res");
    if (!is_mtp && !is_res)
        return 0;
    size_t length = 0;
    uint8_t *bytes = read_pack_file(file_path, &length);
    if (bytes == NULL)
        return 0;
    int have_asset = is_mtp ? mtp_first_model(bytes, length, asset, asset_size)
                            : res_first_model(bytes, length, asset, asset_size);
    free(bytes);
    relative_model_dir(relative_path, model_dir, model_dir_size);
    file_stem(relative_path, model_file, model_file_size);
    return have_asset ? 1 : 0;
}

/* The model list of a .mtp model pack: the IFF FORM 'MTP ' chunk directory,
 * and the MODS chunk's uint32 count followed by that many NUL-terminated
 * model names.  Copies up to `max_models` names into `names` (each slot
 * `stride` bytes).  Returns the number of names, or -1 when the file is not a
 * .mtp pack. */
int igi_runtime_model_pack_models(const char *file_path, char *names,
                                  size_t stride, int max_models)
{
    if (file_path == NULL || names == NULL || stride == 0 || max_models <= 0)
        return -1;
    size_t length = 0;
    uint8_t *bytes = read_pack_file(file_path, &length);
    if (bytes == NULL)
        return -1;
    if (length < 12 || memcmp(bytes, "FORM", 4) != 0 ||
        memcmp(bytes + 8, "MTP ", 4) != 0) {
        free(bytes);
        return -1;
    }
    int model_count = 0;
    size_t position = 12;
    while (position + 8 <= length) {
        uint32_t chunk_size = ((uint32_t)bytes[position + 4] << 24) |
                              ((uint32_t)bytes[position + 5] << 16) |
                              ((uint32_t)bytes[position + 6] << 8) |
                              (uint32_t)bytes[position + 7];
        size_t body = position + 8;
        if (body + chunk_size > length)
            break;
        if (memcmp(bytes + position, "MODS", 4) == 0) {
            size_t cursor = body + 4;
            size_t end = body + chunk_size;
            while (cursor < end && model_count < max_models) {
                size_t start = cursor;
                while (cursor < end && bytes[cursor] != 0)
                    cursor++;
                size_t name_length = cursor - start;
                if (name_length > 0) {
                    if (name_length >= stride)
                        name_length = stride - 1;
                    char *slot = names + (size_t)model_count * stride;
                    memcpy(slot, bytes + start, name_length);
                    slot[name_length] = '\0';
                    model_count++;
                }
                cursor++;
            }
            free(bytes);
            return model_count;
        }
        position = body + (size_t)chunk_size + (chunk_size & 1u);
    }
    free(bytes);
    return 0;
}

static int path_is_directory(const char *path)
{
    struct stat status;
    return path != NULL && path[0] != '\0' && stat(path, &status) == 0 &&
           S_ISDIR(status.st_mode);
}

static int path_is_file(const char *path)
{
    struct stat status;
    return path != NULL && path[0] != '\0' && stat(path, &status) == 0 &&
           S_ISREG(status.st_mode);
}

static int starts_with_ci_path(const char *text, const char *prefix)
{
    size_t index = 0;
    while (prefix[index] != '\0') {
        if (text[index] == '\0' ||
            tolower((unsigned char)text[index]) !=
                tolower((unsigned char)prefix[index]))
            return 0;
        index++;
    }
    return 1;
}

/* The pack's path inside `game_dir`, or 0 when the file is not under it. */
int igi_runtime_pack_relative(const char *game_dir, const char *pack_path,
                              char *relative, size_t relative_size)
{
    if (relative != NULL && relative_size > 0)
        relative[0] = '\0';
    if (game_dir == NULL || pack_path == NULL || relative == NULL ||
        relative_size == 0)
        return 0;
    size_t game_length = strlen(game_dir);
    while (game_length > 1 && game_dir[game_length - 1] == '/')
        game_length--;
    if (strlen(pack_path) <= game_length + 1 ||
        !starts_with_ci_path(pack_path, game_dir) ||
        pack_path[game_length] != '/')
        return 0;
    snprintf(relative, relative_size, "%s", pack_path + game_length + 1);
    return relative[0] != '\0';
}

/* The game folder that holds the pack: the closest ancestor directory with a
 * MISSIONS folder or the retail IGI.EXE beside it.  This is what makes a pack
 * opened from a scratch copy of the game run against that copy's files. */
int igi_runtime_model_pack_game(const char *pack_path, char *game_dir,
                                size_t game_dir_size, char *relative,
                                size_t relative_size)
{
    if (game_dir != NULL && game_dir_size > 0)
        game_dir[0] = '\0';
    if (relative != NULL && relative_size > 0)
        relative[0] = '\0';
    if (pack_path == NULL || pack_path[0] == '\0' || game_dir == NULL ||
        game_dir_size == 0 || relative == NULL || relative_size == 0)
        return 0;
    char absolute[IGI_GTK_PATH_CHARS];
    if (pack_path[0] == '/') {
        snprintf(absolute, sizeof(absolute), "%s", pack_path);
    } else {
        char cwd[IGI_GTK_PATH_CHARS];
        if (getcwd(cwd, sizeof(cwd)) == NULL)
            return 0;
        snprintf(absolute, sizeof(absolute), "%s/%s", cwd, pack_path);
    }
    if (!path_is_file(absolute))
        return 0;
    char candidate[IGI_GTK_PATH_CHARS];
    snprintf(candidate, sizeof(candidate), "%s", absolute);
    for (int level = 0; level < 8; level++) {
        char *slash = strrchr(candidate, '/');
        if (slash == NULL || slash == candidate)
            break;
        *slash = '\0';
        char missions[IGI_GTK_PATH_CHARS + 16];
        snprintf(missions, sizeof(missions), "%s/MISSIONS", candidate);
        char exe[IGI_GTK_PATH_CHARS + 16];
        snprintf(exe, sizeof(exe), "%s/IGI.EXE", candidate);
        if (path_is_directory(missions) || path_is_file(exe)) {
            snprintf(game_dir, game_dir_size, "%s", candidate);
            return igi_runtime_pack_relative(game_dir, absolute, relative,
                                             relative_size);
        }
    }
    return 0;
}

/* Write a model pack's run section: the model the person picked, the
 * pack's directory and its container name, all taken from the file path. */
int igi_runtime_model_pack_select(const char *ini_path, const char *section,
                                  const char *file_path,
                                  const char *relative_path,
                                  const char *model_name)
{
    if (ini_path == NULL || section == NULL || section[0] == '\0' ||
        file_path == NULL || relative_path == NULL ||
        relative_path[0] == '\0' || model_name == NULL || model_name[0] == '\0')
        return 0;
    if (!ends_with_ci(relative_path, ".mtp") && !ends_with_ci(relative_path, ".res"))
        return 0;
    char model_dir[IGI_GTK_PATH_CHARS + 16] = "";
    char model_file[IGI_GTK_INI_VALUE_CHARS] = "";
    relative_model_dir(relative_path, model_dir, sizeof(model_dir));
    file_stem(relative_path, model_file, sizeof(model_file));
    if (model_dir[0] == '\0' || model_file[0] == '\0')
        return 0;
    if (!igi_runtime_section_switch(ini_path, section, "model"))
        return 0;
    if (!igi_gtk_settings_write_value(ini_path, section, "asset", model_name) ||
        !igi_gtk_settings_write_value(ini_path, section, "model_dir", model_dir) ||
        !igi_gtk_settings_write_value(ini_path, section, "model_file", model_file) ||
        !igi_gtk_settings_write_value(ini_path, section, "script", "") ||
        !igi_gtk_settings_write_value(ini_path, section, "view", "") ||
        !igi_gtk_settings_write_value(ini_path, section, "anim", "") ||
        !igi_gtk_settings_write_value(ini_path, section, "level", "") ||
        !igi_gtk_settings_write_value(ini_path, section, "weapon", ""))
        return 0;
    return 1;
}

/* The game's own human body skeleton: the model the third-person player
 * object is built on.  Its container is the game's LEVEL1 container (the
 * skeleton is not in location0.MTP). */
#define HUMAN_DEFAULT_SKELETON "000_01_1"
#define HUMAN_DEFAULT_DIR "LOCAL:MISSIONS/location0/LEVEL1/"
#define HUMAN_DEFAULT_FILE "LEVEL1"

static int is_kind_word_character(unsigned char character)
{
    return (character >= 'a' && character <= 'z') ||
           (character >= 'A' && character <= 'Z') ||
           (character >= '0' && character <= '9') || character == '_';
}

/* 1 for a model key token: letters, digits and underscores with at least one
 * underscore (e.g. 000_01_1, 108_04_1). */
static int is_script_model_token(const char *token, size_t length)
{
    if (length < 3)
        return 0;
    int has_underscore = 0;
    for (size_t index = 0; index < length; index++) {
        if (!is_kind_word_character((unsigned char)token[index]))
            return 0;
        if (token[index] == '_')
            has_underscore = 1;
    }
    return has_underscore;
}

/* 1 for a status message resource id: uppercase letters, digits and
 * underscores, at least one underscore and one letter (e.g.
 * SECURITYBUILDING_TITLE, CAMERASOFFLINE_1MIN). */
static int is_message_id_token(const char *token, size_t length)
{
    if (length < 4)
        return 0;
    int has_underscore = 0;
    int has_letter = 0;
    for (size_t index = 0; index < length; index++) {
        unsigned char character = (unsigned char)token[index];
        if (character == '_') {
            has_underscore = 1;
            continue;
        }
        if (character >= '0' && character <= '9')
            continue;
        if (character >= 'A' && character <= 'Z') {
            has_letter = 1;
            continue;
        }
        return 0;
    }
    return has_underscore && has_letter;
}

/* The first quoted token after `anchor` in `script_text` that `accept`s. */
static int quoted_token_after(const char *script_text, const char *anchor,
                              int (*accept)(const char *, size_t), char *value,
                              size_t value_size)
{
    if (value != NULL && value_size > 0)
        value[0] = '\0';
    if (script_text == NULL || anchor == NULL || anchor[0] == '\0')
        return 0;
    const char *cursor = strstr(script_text, anchor);
    if (cursor == NULL)
        return 0;
    cursor += strlen(anchor);
    for (;;) {
        cursor = strchr(cursor, '"');
        if (cursor == NULL)
            return 0;
        cursor++;
        const char *end = strchr(cursor, '"');
        if (end == NULL)
            return 0;
        size_t length = (size_t)(end - cursor);
        if (accept(cursor, length)) {
            if (value != NULL && value_size > 0) {
                if (length >= value_size)
                    length = value_size - 1;
                memcpy(value, cursor, length);
                value[length] = '\0';
            }
            return 1;
        }
        cursor = end + 1;
    }
}

/* The model a human task in the script names (HumanSoldier / HumanPlayer). */
static int script_human_model(const char *script_text, char *asset,
                              size_t asset_size)
{
    if (asset != NULL && asset_size > 0)
        asset[0] = '\0';
    if (script_text == NULL)
        return 0;
    if (quoted_token_after(script_text, "\"HumanSoldier\"",
                           is_script_model_token, asset, asset_size))
        return 1;
    return quoted_token_after(script_text, "\"HumanPlayer\"",
                              is_script_model_token, asset, asset_size);
}

/* The ')' that closes the Task_New(...) call at `call_open`, skipping quoted
 * strings; NULL when the call does not close. */
static const char *task_call_end(const char *call_open)
{
    int depth = 0;
    int quoted = 0;
    for (const char *scan = call_open; *scan != '\0'; scan++) {
        if (quoted) {
            if (*scan == '\\' && scan[1] != '\0') {
                scan++;
                continue;
            }
            if (*scan == '"')
                quoted = 0;
            continue;
        }
        if (*scan == '"') {
            quoted = 1;
            continue;
        }
        if (*scan == '(') {
            depth++;
        } else if (*scan == ')') {
            depth--;
            if (depth == 0)
                return scan;
        }
    }
    return NULL;
}

/* The first message-id token between `start` and `end` (one Task_New call's
 * arguments), or 0. */
static int message_id_between(const char *start, const char *end, char *message,
                              size_t message_size)
{
    const char *cursor = start;
    while (cursor < end) {
        const char *open = cursor;
        while (open < end && *open != '"')
            open++;
        if (open + 1 >= end)
            return 0;
        const char *close = open + 1;
        while (close < end && *close != '"')
            close++;
        if (close >= end)
            return 0;
        size_t length = (size_t)(close - open - 1);
        if (is_message_id_token(open + 1, length)) {
            if (message != NULL && message_size > 0) {
                if (length >= message_size)
                    length = message_size - 1;
                memcpy(message, open + 1, length);
                message[length] = '\0';
            }
            return 1;
        }
        cursor = close + 1;
    }
    return 0;
}

/* The message id a StatusMessage task in the script names: the id is read
 * from a Task_New(..., "StatusMessage", ...) call, never from a resource id
 * that happens to follow the word StatusMessage elsewhere in the file (a
 * level's Gun tasks name WEAPON_ID_AK47 before the first message task). */
static int script_message_id(const char *script_text, char *message,
                             size_t message_size)
{
    if (message != NULL && message_size > 0)
        message[0] = '\0';
    if (script_text == NULL)
        return 0;
    const char *cursor = script_text;
    while ((cursor = strstr(cursor, "Task_New(")) != NULL) {
        const char *call_open = cursor + strlen("Task_New");
        const char *call_end = task_call_end(call_open);
        if (call_end == NULL)
            return 0;
        const char *task_type = strstr(call_open, "\"StatusMessage\"");
        if (task_type != NULL && task_type < call_end &&
            message_id_between(task_type + strlen("\"StatusMessage\""),
                               call_end, message, message_size))
            return 1;
        cursor = call_end + 1;
    }
    return 0;
}

/* 1 when the relative path runs through a LEVELn folder or is a model pack:
 * only then does the path name the container the model lives in. */
static int path_level_container(const char *relative_path, char *directory,
                                size_t directory_size, char *container,
                                size_t container_size)
{
    if (directory != NULL && directory_size > 0)
        directory[0] = '\0';
    if (container != NULL && container_size > 0)
        container[0] = '\0';
    if (relative_path == NULL || relative_path[0] == '\0')
        return 0;
    const char *level = NULL;
    for (const char *cursor = relative_path; *cursor != '\0'; cursor++) {
        if ((cursor[0] == 'L' || cursor[0] == 'l') &&
            (cursor[1] == 'E' || cursor[1] == 'e') &&
            (cursor[2] == 'V' || cursor[2] == 'v') &&
            (cursor[3] == 'E' || cursor[3] == 'e') &&
            (cursor[4] == 'L' || cursor[4] == 'l') &&
            cursor[5] >= '0' && cursor[5] <= '9') {
            level = cursor;
            break;
        }
    }
    if (level == NULL && !(ends_with_ci(relative_path, ".mtp") ||
                           ends_with_ci(relative_path, ".res")))
        return 0;
    relative_model_dir(relative_path, directory, directory_size);
    if (level != NULL) {
        const char *end = level + 5;
        while (*end >= '0' && *end <= '9')
            end++;
        size_t length = (size_t)(end - level);
        if (length >= container_size)
            length = container_size - 1;
        memcpy(container, level, length);
        container[length] = '\0';
    } else {
        file_stem(relative_path, container, container_size);
    }
    return 1;
}

static int write_section_value(const char *ini_path, const char *section,
                               const char *key, const char *value)
{
    return igi_gtk_settings_write_value(ini_path, section, key, value);
}

int igi_runtime_section_prepare_identity(const char *ini_path,
                                         const char *section, const char *kind,
                                         const char *relative_script,
                                         const char *file_path,
                                         const char *script_text, char *summary,
                                         size_t summary_size)
{
    if (summary != NULL && summary_size > 0)
        summary[0] = '\0';
    if (ini_path == NULL || section == NULL || section[0] == '\0' ||
        kind == NULL || kind[0] == '\0')
        return 0;
    /* A kind the runtime does not dispatch would fall back to its model
     * default; refuse it instead of letting the default decide the run. */
    if (igi_runtime_kind_find(kind) == NULL)
        return 0;
    char previous_kind[64];
    previous_kind[0] = '\0';
    if (!igi_gtk_settings_read_value(ini_path, section, "kind", previous_kind,
                                     sizeof(previous_kind)))
        previous_kind[0] = '\0';
    if (!igi_runtime_section_switch(ini_path, section, kind))
        return 0;

    /* Only the script kind runs the compiled image as a viewer script: the
     * other kinds drive their own natives from the values below, and a
     * definition script (a human or weapon script) is not a viewer script. */
    char script_value[IGI_GTK_PATH_CHARS + 16];
    if ((strcmp(kind, "script") == 0 || strcmp(kind, "level") == 0 ||
         strcmp(kind, "menu") == 0) &&
        relative_script != NULL && relative_script[0] != '\0')
        snprintf(script_value, sizeof(script_value), "LOCAL:%s", relative_script);
    else
        script_value[0] = '\0';
    if (!write_section_value(ini_path, section, "script", script_value))
        return 0;
    /* A kind change clears the previous kind's presentation keys, so a
     * previous run or an ini default cannot decide what this run shows.  When
     * the kind stays, the section's own values are kept (the Settings form
     * writes them) and only a value the file names overrides them. */
    if (strcmp(previous_kind, kind) != 0) {
        if (!write_section_value(ini_path, section, "asset", "") ||
            !write_section_value(ini_path, section, "model_dir", "") ||
            !write_section_value(ini_path, section, "model_file", "") ||
            !write_section_value(ini_path, section, "view", "") ||
            !write_section_value(ini_path, section, "anim", "") ||
            !write_section_value(ini_path, section, "level", ""))
            return 0;
    }

    char asset[IGI_GTK_INI_VALUE_CHARS] = "";
    char model_dir[IGI_GTK_PATH_CHARS + 16] = "";
    char model_file[IGI_GTK_INI_VALUE_CHARS] = "";
    char level[24] = "";
    if (strcmp(kind, "human") == 0) {
        char existing_asset[IGI_GTK_INI_VALUE_CHARS] = "";
        int has_asset = script_human_model(script_text, asset, sizeof(asset));
        if (!has_asset) {
            has_asset = igi_gtk_settings_read_value(ini_path, section, "asset",
                                                    existing_asset,
                                                    sizeof(existing_asset)) &&
                        existing_asset[0] != '\0';
            if (has_asset)
                snprintf(asset, sizeof(asset), "%s", existing_asset);
        }
        if (!has_asset)
            snprintf(asset, sizeof(asset), "%s", HUMAN_DEFAULT_SKELETON);
        if (!write_section_value(ini_path, section, "asset", asset))
            return 0;
        char view[32] = "";
        int has_view = igi_gtk_settings_read_value(ini_path, section, "view",
                                                   view, sizeof(view));
        if (!has_view || (strcmp(view, "first") != 0 &&
                          strcmp(view, "third") != 0)) {
            if (!write_section_value(ini_path, section, "view", "third"))
                return 0;
        }
        char anim[16] = "";
        if (!igi_gtk_settings_read_value(ini_path, section, "anim", anim,
                                         sizeof(anim)) ||
            anim[0] == '\0') {
            if (!write_section_value(ini_path, section, "anim", "2"))
                return 0;
        }
        if (!path_level_container(relative_script, model_dir, sizeof(model_dir),
                                  model_file, sizeof(model_file))) {
            char existing_dir[IGI_GTK_INI_VALUE_CHARS] = "";
            if (!igi_gtk_settings_read_value(ini_path, section, "model_dir",
                                             existing_dir,
                                             sizeof(existing_dir)) ||
                existing_dir[0] == '\0') {
                snprintf(model_dir, sizeof(model_dir), "%s", HUMAN_DEFAULT_DIR);
                snprintf(model_file, sizeof(model_file), "%s", HUMAN_DEFAULT_FILE);
            }
        }
        if (model_dir[0] != '\0' &&
            (!write_section_value(ini_path, section, "model_dir", model_dir) ||
             !write_section_value(ini_path, section, "model_file", model_file)))
            return 0;
    } else if (strcmp(kind, "status") == 0) {
        if (script_message_id(script_text, asset, sizeof(asset)) &&
            !write_section_value(ini_path, section, "asset", asset))
            return 0;
    } else if (strcmp(kind, "sound") == 0) {
        if (!igi_runtime_string_argument_from_script(script_text, "DefineSound",
                                                     asset, sizeof(asset)))
            igi_runtime_string_argument_from_script(script_text, "Sound_PlayName",
                                                    asset, sizeof(asset));
        if (asset[0] != '\0' &&
            !write_section_value(ini_path, section, "asset", asset))
            return 0;
    } else if (strcmp(kind, "model") == 0) {
        if (file_path != NULL && relative_script != NULL &&
            igi_runtime_model_pack_identity(file_path, relative_script, asset,
                                            sizeof(asset), model_dir,
                                            sizeof(model_dir), model_file,
                                            sizeof(model_file))) {
            if (!write_section_value(ini_path, section, "asset", asset))
                return 0;
            if (!write_section_value(ini_path, section, "model_dir", model_dir))
                return 0;
            if (!write_section_value(ini_path, section, "model_file", model_file))
                return 0;
        } else if (relative_script != NULL && relative_script[0] != '\0' &&
                   path_level_container(relative_script, model_dir,
                                        sizeof(model_dir), model_file,
                                        sizeof(model_file))) {
            /* A model script names its model by the file itself. */
            file_stem(relative_script, asset, sizeof(asset));
            if (asset[0] != '\0' &&
                !write_section_value(ini_path, section, "asset", asset))
                return 0;
            if (model_dir[0] != '\0' &&
                !write_section_value(ini_path, section, "model_dir", model_dir))
                return 0;
            if (!write_section_value(ini_path, section, "model_file", model_file))
                return 0;
        }
    } else if (strcmp(kind, "level") == 0 || strcmp(kind, "game") == 0) {
        if (!igi_runtime_number_argument_from_script(script_text, "DefineMission",
                                                     level, sizeof(level))) {
            /* The level folder (LEVELn) is the mission's own identity. */
            const char *scan = relative_script != NULL ? relative_script : "";
            for (; *scan != '\0'; scan++) {
                if ((scan[0] == 'L' || scan[0] == 'l') &&
                    (scan[1] == 'E' || scan[1] == 'e') &&
                    (scan[2] == 'V' || scan[2] == 'v') &&
                    (scan[3] == 'E' || scan[3] == 'e') &&
                    (scan[4] == 'L' || scan[4] == 'l') &&
                    scan[5] >= '0' && scan[5] <= '9') {
                    const char *digit = scan + 5;
                    size_t length = 0;
                    while (digit[length] >= '0' && digit[length] <= '9' &&
                           length + 1 < sizeof(level))
                        length++;
                    memcpy(level, digit, length);
                    level[length] = '\0';
                    break;
                }
            }
        }
        if (level[0] != '\0' &&
            !write_section_value(ini_path, section, "level", level))
            return 0;
    } else if (strcmp(kind, "vehicle") == 0) {
        /* The vehicle kind loads the mission named by `level` and runs its
         * OBJECTS script, so the picked file only has to say which level it
         * belongs to: the LEVELn folder in its path names both the mission and
         * the OBJECTS.QVM the run reads. */
        const char *scan = relative_script != NULL ? relative_script : "";
        const char *level_dir = NULL;
        for (; *scan != '\0'; scan++) {
            if ((scan[0] == 'L' || scan[0] == 'l') &&
                (scan[1] == 'E' || scan[1] == 'e') &&
                (scan[2] == 'V' || scan[2] == 'v') &&
                (scan[3] == 'E' || scan[3] == 'e') &&
                (scan[4] == 'L' || scan[4] == 'l') &&
                scan[5] >= '0' && scan[5] <= '9') {
                level_dir = scan;
                break;
            }
        }
        if (!igi_runtime_number_argument_from_script(script_text, "DefineMission",
                                                     level, sizeof(level)) &&
            level_dir != NULL) {
            const char *digit = level_dir + 5;
            size_t length = 0;
            while (digit[length] >= '0' && digit[length] <= '9' &&
                   length + 1 < sizeof(level))
                length++;
            memcpy(level, digit, length);
            level[length] = '\0';
        }
        if (level[0] != '\0' &&
            !write_section_value(ini_path, section, "level", level))
            return 0;
        if (level_dir != NULL) {
            const char *end = level_dir + 5;
            while (*end >= '0' && *end <= '9')
                end++;
            char level_script[IGI_GTK_PATH_CHARS + 16];
            snprintf(level_script, sizeof(level_script), "LOCAL:%.*s/OBJECTS.QVM",
                     (int)(end - relative_script), relative_script);
            if (!write_section_value(ini_path, section, "script", level_script))
                return 0;
        }
    }

    if (summary != NULL && summary_size > 0) {
        snprintf(summary, summary_size, "kind %s%s%s%s%s",
                 kind, asset[0] != '\0' ? " asset " : "",
                 asset[0] != '\0' ? asset : "",
                 relative_script != NULL && relative_script[0] != '\0'
                     ? " script " : "",
                 relative_script != NULL && relative_script[0] != '\0'
                     ? relative_script : "");
    }
    return 1;
}
