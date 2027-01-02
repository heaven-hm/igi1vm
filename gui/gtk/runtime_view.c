/*
 * igi1vm GTK4 Game Runtime bridge implementation.
 */
#include "runtime_view.h"

#include <ctype.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "igi1vm.h"
#include "gtk_document.h"

/* The section kinds the Game Runtime dispatches on (the engine's
 * viewer_presentation.c table).  The Settings dialog lists all of them so a
 * section of any kind can be added or switched. */
static const IgiRuntimeKind g_runtime_kinds[] = {
    { "model", "3D model view" },
    { "human", "Human / player model view" },
    { "hud", "Game HUD (weapon, ammo, health)" },
    { "sound", "Sound playback" },
    { "script", "Compiled script run" },
    { "status", "Status message" },
    { "game", "Playable game mode" },
};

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
    static const char *const game_keys[] = { "level", NULL };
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
    if (strcmp(kind, "game") == 0)
        return game_keys;
    return NULL;
}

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

/* ---- per-kind run values ------------------------------------------------
 *
 * A run section carries the keys the kind needs, with values the file being
 * run names where it names one:
 *
 *   model    asset + model_dir + model_file (a .mtp/.res pack, or the model
 *            the script names, in the script's own container)
 *   human    asset (the skeleton the script names) + view + the container
 *   hud      weapon (the id the compiled image's DefineWeaponType declares)
 *   sound    asset (the DefineSound name the sound script defines)
 *   status   asset (the message id a StatusMessage task names)
 *   script   script (the compiled image at its game-relative path)
 *   game     level (the DefineMission level or the LEVELn folder)
 *
 * A value the file does not name keeps what the section already holds, so a
 * value the person set in Settings still decides the run. */

/* The game's own human body skeleton: the model the third-person player
 * object (`HumanPlayer_CreateHandler`) is built on (viewer_human.c). */
#define HUMAN_DEFAULT_SKELETON "000_01_1"
/* The container the mission loaders put the human body skeleton in (the
 * game's own LEVEL1 container; the skeleton is not in location0.MTP). */
#define HUMAN_DEFAULT_DIR "LOCAL:MISSIONS/location0/LEVEL1/"
#define HUMAN_DEFAULT_FILE "LEVEL1"

static const char *skip_blanks(const char *text)
{
    while (*text == ' ' || *text == '\t' || *text == '\r' || *text == '\n')
        text++;
    return text;
}

static int is_word_character(unsigned char character)
{
    return (character >= 'a' && character <= 'z') ||
           (character >= 'A' && character <= 'Z') ||
           (character >= '0' && character <= '9') || character == '_';
}

/* 1 for a model key token: letters, digits and underscores with at least one
 * underscore (e.g. 000_01_1, 108_04_1). */
static int is_model_token(const char *token, size_t length)
{
    if (length < 3)
        return 0;
    int has_underscore = 0;
    for (size_t index = 0; index < length; index++) {
        if (!is_word_character((unsigned char)token[index]))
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

/* The first quoted token after `anchor` in `script_text` that `accept`s.
 * Returns 1 and copies it into `value`. */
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

static int script_string_argument(const char *script_text, const char *call,
                                  char *value, size_t value_size)
{
    if (value != NULL && value_size > 0)
        value[0] = '\0';
    if (script_text == NULL || call == NULL)
        return 0;
    const char *cursor = strstr(script_text, call);
    if (cursor == NULL)
        return 0;
    cursor += strlen(call);
    cursor = skip_blanks(cursor);
    if (*cursor != '(')
        return 0;
    cursor = skip_blanks(cursor + 1);
    if (*cursor != '"')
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

static int script_number_argument(const char *script_text, const char *call,
                                  char *value, size_t value_size)
{
    if (value != NULL && value_size > 0)
        value[0] = '\0';
    if (script_text == NULL || call == NULL)
        return 0;
    const char *cursor = strstr(script_text, call);
    if (cursor == NULL)
        return 0;
    cursor += strlen(call);
    cursor = skip_blanks(cursor);
    if (*cursor != '(')
        return 0;
    cursor = skip_blanks(cursor + 1);
    const char *start = cursor;
    while (*cursor >= '0' && *cursor <= '9')
        cursor++;
    if (cursor == start)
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

/* "LOCAL:" + the relative path's directory, e.g.
 * MISSIONS/location0/LEVEL1/OBJECTS.QVM -> LOCAL:MISSIONS/location0/LEVEL1/ */
static void relative_container_dir(const char *relative_path, char *directory,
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
    if (length + 7 >= directory_size)
        length = directory_size > 7 ? directory_size - 7 : 0;
    snprintf(directory, directory_size, "LOCAL:%.*s", (int)length, relative_path);
}

/* The pack name a relative path lives in: the LEVELn directory when the path
 * runs through one (MISSIONS/location0/LEVEL1/OBJECTS.QVM -> LEVEL1), else the
 * file's own stem (COMMON/COMMON.MTP -> COMMON). */
static void relative_container_file(const char *relative_path, char *container,
                                    size_t container_size)
{
    if (container == NULL || container_size == 0)
        return;
    container[0] = '\0';
    if (relative_path == NULL || relative_path[0] == '\0')
        return;
    const char *cursor = relative_path;
    while (*cursor != '\0') {
        if ((cursor[0] == 'L' || cursor[0] == 'l') &&
            (cursor[1] == 'E' || cursor[1] == 'e') &&
            (cursor[2] == 'V' || cursor[2] == 'v') &&
            (cursor[3] == 'E' || cursor[3] == 'e') &&
            (cursor[4] == 'L' || cursor[4] == 'l') &&
            cursor[5] >= '0' && cursor[5] <= '9') {
            const char *end = cursor + 5;
            while (*end >= '0' && *end <= '9')
                end++;
            if (*end == '/' || *end == '\0') {
                size_t length = (size_t)(end - cursor);
                if (length >= container_size)
                    length = container_size - 1;
                memcpy(container, cursor, length);
                container[length] = '\0';
                return;
            }
        }
        cursor++;
    }
    const char *base = strrchr(relative_path, '/');
    base = base != NULL ? base + 1 : relative_path;
    const char *dot = strrchr(base, '.');
    size_t length = dot != NULL && dot > base ? (size_t)(dot - base) : strlen(base);
    if (length >= container_size)
        length = container_size - 1;
    memcpy(container, base, length);
    container[length] = '\0';
}

static int relative_level_number(const char *relative_path, char *level,
                                 size_t level_size);

/* 1 when the relative path runs through a LEVELn folder (or is a model pack
 * itself): only then does the path name a container the model lives in. */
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
    char level[16] = "";
    if (relative_level_number(relative_path, level, sizeof(level))) {
        relative_container_dir(relative_path, directory, directory_size);
        relative_container_file(relative_path, container, container_size);
        return 1;
    }
    if (ends_with_ci(relative_path, ".mtp") || ends_with_ci(relative_path, ".res")) {
        relative_container_dir(relative_path, directory, directory_size);
        relative_container_file(relative_path, container, container_size);
        return 1;
    }
    return 0;
}

static int relative_level_number(const char *relative_path, char *level,
                                 size_t level_size)
{
    if (level == NULL || level_size == 0)
        return 0;
    level[0] = '\0';
    if (relative_path == NULL)
        return 0;
    const char *cursor = relative_path;
    while (*cursor != '\0') {
        if ((cursor[0] == 'L' || cursor[0] == 'l') &&
            (cursor[1] == 'E' || cursor[1] == 'e') &&
            (cursor[2] == 'V' || cursor[2] == 'v') &&
            (cursor[3] == 'E' || cursor[3] == 'e') &&
            (cursor[4] == 'L' || cursor[4] == 'l') &&
            cursor[5] >= '0' && cursor[5] <= '9') {
            const char *digit = cursor + 5;
            size_t length = 0;
            while (digit[length] >= '0' && digit[length] <= '9' &&
                   length + 1 < level_size)
                length++;
            memcpy(level, digit, length);
            level[length] = '\0';
            return 1;
        }
        cursor++;
    }
    return 0;
}

static uint8_t *read_pack_bytes(const char *path, size_t *length)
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

/* 1 for a name read out of a model pack: a word of letters, digits and
 * underscores with at least one letter (e.g. 000_01_1). */
static int is_pack_name_token(const char *token, size_t length)
{
    if (length < 3)
        return 0;
    int has_letter = 0;
    for (size_t index = 0; index < length; index++) {
        unsigned char character = (unsigned char)token[index];
        if (!is_word_character(character))
            return 0;
        if ((character >= 'a' && character <= 'z') ||
            (character >= 'A' && character <= 'Z'))
            has_letter = 1;
    }
    return has_letter;
}

/* The first model name a .mtp container's MODS chunk, or a .res resource's
 * LOCAL:models/ entry, names. */
static int model_pack_asset(const char *path, char *asset, size_t asset_size)
{
    if (asset != NULL && asset_size > 0)
        asset[0] = '\0';
    if (path == NULL)
        return 0;
    int is_mtp = ends_with_ci(path, ".mtp");
    int is_res = ends_with_ci(path, ".res");
    if (!is_mtp && !is_res)
        return 0;
    size_t length = 0;
    uint8_t *bytes = read_pack_bytes(path, &length);
    if (bytes == NULL)
        return 0;
    const char *anchor = is_mtp ? "MODS" : "LOCAL:models/";
    size_t anchor_length = strlen(anchor);
    int found = 0;
    for (size_t index = 0; index + anchor_length < length && !found; index++) {
        if (memcmp(bytes + index, anchor, anchor_length) != 0)
            continue;
        size_t cursor = index + anchor_length;
        while (cursor < length) {
            while (cursor < length && !is_word_character((unsigned char)bytes[cursor]))
                cursor++;
            size_t start = cursor;
            while (cursor < length && is_word_character((unsigned char)bytes[cursor]))
                cursor++;
            size_t token_length = cursor - start;
            if (is_pack_name_token((const char *)bytes + start, token_length)) {
                if (token_length >= asset_size)
                    token_length = asset_size - 1;
                memcpy(asset, bytes + start, token_length);
                asset[token_length] = '\0';
                found = 1;
            }
            break;
        }
    }
    free(bytes);
    return found;
}

/* 1 for a script that issues a StatusMessage task. */
static int script_message_id(const char *script_text, char *message,
                             size_t message_size)
{
    if (message != NULL && message_size > 0)
        message[0] = '\0';
    if (script_text == NULL || strstr(script_text, "\"StatusMessage\"") == NULL)
        return 0;
    return quoted_token_after(script_text, "\"StatusMessage\"",
                              is_message_id_token, message, message_size);
}

/* The model a human task in the script names (HumanSoldier / HumanPlayer). */
static int script_human_model(const char *script_text, char *asset,
                              size_t asset_size)
{
    if (asset != NULL && asset_size > 0)
        asset[0] = '\0';
    if (script_text == NULL)
        return 0;
    if (quoted_token_after(script_text, "\"HumanSoldier\"", is_model_token,
                           asset, asset_size))
        return 1;
    return quoted_token_after(script_text, "\"HumanPlayer\"", is_model_token,
                              asset, asset_size);
}

static int section_value_is_empty(const char *ini_path, const char *section,
                                  const char *key)
{
    char value[IGI_GTK_INI_VALUE_CHARS] = "";
    if (!igi_gtk_settings_read_value(ini_path, section, key, value, sizeof(value)))
        return 1;
    return value[0] == '\0';
}

int igi_runtime_section_prepare_kind(const char *ini_path, const char *section,
                                     const char *kind,
                                     const char *relative_script,
                                     const char *compiled_image,
                                     const char *file_path,
                                     const char *script_text,
                                     char *weapon, size_t weapon_size,
                                     char *summary, size_t summary_size)
{
    if (weapon != NULL && weapon_size > 0)
        weapon[0] = '\0';
    if (summary != NULL && summary_size > 0)
        summary[0] = '\0';
    if (ini_path == NULL || section == NULL || section[0] == '\0' ||
        kind == NULL || igi_runtime_kind_find(kind) == NULL)
        return 0;
    if (!igi_runtime_section_switch(ini_path, section, kind))
        return 0;

    /* Only the script kind runs the compiled image as a viewer script: the
     * other kinds drive their own natives from the values below, and a
     * definition script (a human or weapon script) is not a viewer script. */
    char script_value[IGI_GTK_PATH_CHARS + 16];
    if (strcmp(kind, "script") == 0 && relative_script != NULL &&
        relative_script[0] != '\0')
        snprintf(script_value, sizeof(script_value), "LOCAL:%s", relative_script);
    else
        script_value[0] = '\0';
    if (!igi_gtk_settings_write_value(ini_path, section, "script", script_value))
        return 0;

    int has_weapon = 0;
    if (strcmp(kind, "hud") == 0 && compiled_image != NULL &&
        compiled_image[0] != '\0') {
        igi1vm_weapon_info info;
        char weapon_message[128] = "";
        if (igi1vm_resolve_weapon_id(compiled_image, &info, weapon_message,
                                     sizeof(weapon_message)) == IGI1VM_OK) {
            has_weapon = 1;
            if (weapon != NULL && weapon_size > 0)
                snprintf(weapon, weapon_size, "%d", (int)info.id);
        }
    }
    if (strcmp(kind, "hud") == 0 &&
        !igi_gtk_settings_write_value(ini_path, section, "weapon",
                                      has_weapon ? weapon : ""))
        return 0;

    char asset[IGI_GTK_INI_VALUE_CHARS] = "";
    char model_dir[IGI_GTK_PATH_CHARS + 16] = "";
    char model_file[IGI_GTK_INI_VALUE_CHARS] = "";
    char extra[IGI_GTK_INI_VALUE_CHARS] = "";

    if (strcmp(kind, "sound") == 0) {
        if (!script_string_argument(script_text, "DefineSound", asset,
                                    sizeof(asset)))
            script_string_argument(script_text, "Sound_PlayName", asset,
                                   sizeof(asset));
        if (asset[0] != '\0' &&
            !igi_gtk_settings_write_value(ini_path, section, "asset", asset))
            return 0;
    } else if (strcmp(kind, "status") == 0) {
        if (script_message_id(script_text, asset, sizeof(asset)) &&
            !igi_gtk_settings_write_value(ini_path, section, "asset", asset))
            return 0;
    } else if (strcmp(kind, "human") == 0) {
        if (!script_human_model(script_text, asset, sizeof(asset)) &&
            section_value_is_empty(ini_path, section, "asset"))
            snprintf(asset, sizeof(asset), "%s", HUMAN_DEFAULT_SKELETON);
        if (asset[0] != '\0' &&
            !igi_gtk_settings_write_value(ini_path, section, "asset", asset))
            return 0;
        char view[32] = "";
        int has_view = igi_gtk_settings_read_value(ini_path, section, "view",
                                                   view, sizeof(view));
        if (!has_view || (strcmp(view, "first") != 0 && strcmp(view, "third") != 0))
            if (!igi_gtk_settings_write_value(ini_path, section, "view", "third"))
                return 0;
        if (section_value_is_empty(ini_path, section, "anim") &&
            !igi_gtk_settings_write_value(ini_path, section, "anim", "2"))
            return 0;
        if (!path_level_container(relative_script, model_dir, sizeof(model_dir),
                                  model_file, sizeof(model_file))) {
            snprintf(model_dir, sizeof(model_dir), "%s", HUMAN_DEFAULT_DIR);
            snprintf(model_file, sizeof(model_file), "%s", HUMAN_DEFAULT_FILE);
        }
        if (!igi_gtk_settings_write_value(ini_path, section, "model_dir",
                                          model_dir) ||
            !igi_gtk_settings_write_value(ini_path, section, "model_file",
                                          model_file))
            return 0;
    } else if (strcmp(kind, "model") == 0) {
        int have_asset = 0;
        if (file_path != NULL && relative_script != NULL)
            have_asset = model_pack_asset(file_path, asset, sizeof(asset));
        if (!have_asset)
            have_asset = quoted_token_after(script_text, "\"Model\"",
                                            is_model_token, asset, sizeof(asset));
        if (!have_asset)
            have_asset = quoted_token_after(script_text, "ModelFile_Load",
                                            is_model_token, asset, sizeof(asset));
        if (have_asset &&
            !igi_gtk_settings_write_value(ini_path, section, "asset", asset))
            return 0;
        if (path_level_container(relative_script, model_dir, sizeof(model_dir),
                                 model_file, sizeof(model_file))) {
            if (!igi_gtk_settings_write_value(ini_path, section, "model_dir",
                                              model_dir) ||
                !igi_gtk_settings_write_value(ini_path, section, "model_file",
                                              model_file))
                return 0;
        }
    } else if (strcmp(kind, "game") == 0) {
        if (!script_number_argument(script_text, "DefineMission", extra,
                                    sizeof(extra)))
            relative_level_number(relative_script, extra, sizeof(extra));
        if (extra[0] != '\0' &&
            !igi_gtk_settings_write_value(ini_path, section, "level", extra))
            return 0;
    }

    if (summary != NULL && summary_size > 0) {
        snprintf(summary, summary_size, "kind %s%s%s%s%s", kind,
                 asset[0] != '\0' ? " asset " : "",
                 asset[0] != '\0' ? asset : "",
                 relative_script != NULL && relative_script[0] != '\0' ? " " : "",
                 relative_script != NULL && relative_script[0] != '\0'
                     ? relative_script : "");
    }
    return 1;
}
