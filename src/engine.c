/*
 * igi1vm - routing between the QVM toolchain and the linked Game Runtime
 * engine.
 *
 * One binary serves both surfaces.  The engine's command line is the Game
 * Runtime's own (runtime/include/runtime_cli.h): the instance lifecycle
 * (start, ps/status, stop, restart, pause, resume), the section listing
 * (runtime list, --list-viewer), the detached child marker (__runtime-run),
 * and the single-process viewer run (--viewer <section>, --runtime <section>).
 * Everything else — assemble, disassemble, decompile, run, inspect, version,
 * help — is the QVM toolchain's.
 *
 * Both halves are driven from the one igi1vm.ini in the working directory, so a
 * viewer command with no --ini of its own reads that file rather than the game
 * folder's copy when the game folder carries one.
 */
#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "igi1vm.h"
#include "igi1vm_engine.h"
#include "igi1vm_ini.h"

static int runtime_command(const char *command)
{
    static const char *const commands[] = {
        "start", "stop", "restart", "pause", "resume", "ps", "status",
        "runtime", "--list-viewer", "list-viewer", "__runtime-run", NULL
    };
    for (int index = 0; commands[index] != NULL; index++)
        if (strcmp(command, commands[index]) == 0)
            return 1;
    return 0;
}

static int viewer_flag_command(int argc, char *const *argv)
{
    for (int index = 1; index < argc; index++)
        if (strcmp(argv[index], "--viewer") == 0 || strcmp(argv[index], "--runtime") == 0)
            return 1;
    return 0;
}

int igi1vm_engine_command(int argc, char *const *argv)
{
    if (argc < 2)
        return 0;
    return runtime_command(argv[1]) || viewer_flag_command(argc, argv);
}

static int ini_flag_given(int argc, char *const *argv)
{
    for (int index = 1; index < argc; index++)
        if (strcmp(argv[index], "--ini") == 0 || strncmp(argv[index], "--ini=", 6) == 0)
            return 1;
    return 0;
}

static int local_ini_exists(void)
{
    FILE *probe = fopen("igi1vm.ini", "rb");
    if (probe == NULL)
        return 0;
    fclose(probe);
    return 1;
}


/* ---- script identity for a viewer run ----------------------------------- */

/* Value of an option (`--name value` or `--name=value`), or NULL. */
static const char *option_value(int argc, char **argv, const char *name)
{
    size_t length = strlen(name);
    for (int index = 1; index < argc; index++) {
        if (strcmp(argv[index], name) == 0 && index + 1 < argc)
            return argv[index + 1];
        if (strncmp(argv[index], name, length) == 0 && argv[index][length] == '=')
            return argv[index] + length + 1;
    }
    return NULL;
}

static int ends_with_qvm(const char *name)
{
    size_t length = strlen(name);
    if (length < 4)
        return 0;
    const char *tail = name + length - 4;
    return tolower((unsigned char)tail[0]) == '.' &&
           tolower((unsigned char)tail[1]) == 'q' &&
           tolower((unsigned char)tail[2]) == 'v' &&
           tolower((unsigned char)tail[3]) == 'm';
}

typedef struct shadow_identity {
    char image_path[1200];
    int has_weapon;
    igi1vm_weapon_info weapon;
    int has_model;
    char model_asset[128];
} shadow_identity;

static void collect_image_identity(const char *path, shadow_identity *found)
{
    igi1vm_weapon_info weapon;
    char message[256] = "";
    if (igi1vm_resolve_weapon_id(path, &weapon, message, sizeof message) == IGI1VM_OK) {
        snprintf(found->image_path, sizeof found->image_path, "%s", path);
        found->has_weapon = 1;
        found->weapon = weapon;
        return;
    }
    char model_asset[128] = "";
    if (igi1vm_resolve_model_asset(path, model_asset, sizeof model_asset, message,
                                   sizeof message) == IGI1VM_OK) {
        snprintf(found->image_path, sizeof found->image_path, "%s", path);
        found->has_model = 1;
        snprintf(found->model_asset, sizeof found->model_asset, "%s", model_asset);
    }
}

/* The newest defined script below `directory`: a .qvm that defines a weapon
 * or references a model key. */
static int scan_shadow_identity(const char *directory, shadow_identity *found,
                                long *newest_time, int depth)
{
    if (depth > 6)
        return 0;
    DIR *handle = opendir(directory);
    if (handle == NULL)
        return 0;
    int result = 0;
    struct dirent *entry;
    while ((entry = readdir(handle)) != NULL) {
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0)
            continue;
        char path[1200];
        snprintf(path, sizeof path, "%s/%s", directory, entry->d_name);
        struct stat info;
        if (stat(path, &info) != 0)
            continue;
        if (S_ISDIR(info.st_mode)) {
            if (scan_shadow_identity(path, found, newest_time, depth + 1))
                result = 1;
            continue;
        }
        if (!ends_with_qvm(entry->d_name))
            continue;
        shadow_identity candidate;
        memset(&candidate, 0, sizeof candidate);
        collect_image_identity(path, &candidate);
        if (!candidate.has_weapon && !candidate.has_model)
            continue;
        if (!result || (long)info.st_mtime >= *newest_time) {
            *found = candidate;
            *newest_time = (long)info.st_mtime;
            result = 1;
        }
    }
    closedir(handle);
    return result;
}

/* Resolve a `--script` value (a path or the game's `LOCAL:` resource form)
 * against the game folder. */
static void resolve_script_path(const char *value, const char *game_dir,
                                char *out, size_t size)
{
    const char *source = value;
    if (strncmp(source, "LOCAL:", 6) == 0)
        source += 6;
    if (source[0] == '/' || (game_dir == NULL || game_dir[0] == '\0') ||
        access(source, F_OK) == 0) {
        snprintf(out, size, "%s", source);
        return;
    }
    snprintf(out, size, "%s/%s", game_dir, source);
}

/* Write the compiled script's identity into `section` so the runtime starts
 * on the file's own weapon (or model) instead of the section's old value. */
static int apply_identity(const char *ini_path, const char *section,
                          const char *image_path)
{
    if (ini_path == NULL || section == NULL || image_path == NULL)
        return 0;
    if (!igi1vm_ini_load(ini_path) || !igi1vm_ini_has_section(section))
        return 0;
    const char *section_kind = igi1vm_ini_get(section, "kind");
    char message[256] = "";
    int applied = 0;
    if (section_kind != NULL && strcmp(section_kind, "model") == 0) {
        char model_asset[128] = "";
        if (igi1vm_resolve_model_asset(image_path, model_asset,
                                       sizeof model_asset, message,
                                       sizeof message) == IGI1VM_OK) {
            if (igi1vm_ini_write_value(ini_path, section, "asset", model_asset)) {
                fprintf(stderr, "igi1vm: compiled script defines model '%s' (%s)\n",
                        model_asset, image_path);
                applied = 1;
            }
        }
        return applied;
    }
    igi1vm_weapon_info weapon;
    if (igi1vm_resolve_weapon_id(image_path, &weapon, message, sizeof message) !=
        IGI1VM_OK)
        return 0;
    char weapon_text[32];
    snprintf(weapon_text, sizeof weapon_text, "%d", (int)weapon.id);
    if (igi1vm_ini_write_value(ini_path, section, "weapon", weapon_text)) {
        fprintf(stderr, "igi1vm: compiled script defines weapon %d (%s)\n",
                (int)weapon.id, image_path);
        applied = 1;
    }
    return applied;
}

/* A viewer command started from a compiled file (--script or an edited file
 * in --shadow) takes that file's identity.  The ini is the channel the
 * engine's viewer reads, so the derived value lands in its section. */
static void apply_viewer_identity(int argc, char **argv)
{
    const char *viewer = option_value(argc, argv, "--viewer");
    if (viewer == NULL)
        viewer = option_value(argc, argv, "--runtime");
    if (viewer == NULL) {
        if (argc < 2 || strcmp(argv[1], "start") != 0)
            return;
        int index = 2;
        if (index < argc && (strcmp(argv[index], "runtime-cli") == 0 ||
                             strcmp(argv[index], "runtime-game") == 0 ||
                             strcmp(argv[index], "cli") == 0 ||
                             strcmp(argv[index], "game") == 0))
            index++;
        if (index < argc && argv[index][0] != '-')
            viewer = argv[index];
    }
    if (viewer == NULL || viewer[0] == '\0')
        return;

    const char *game_dir = option_value(argc, argv, "--game-dir");
    if (game_dir == NULL)
        game_dir = option_value(argc, argv, "--dir");
    const char *ini_path = option_value(argc, argv, "--ini");
    if (ini_path == NULL) {
        const char *environment = getenv("IGI1VM_INI");
        if (environment != NULL && environment[0] != '\0')
            ini_path = environment;
        else if (local_ini_exists())
            ini_path = "igi1vm.ini";
    }

    shadow_identity identity;
    memset(&identity, 0, sizeof identity);
    const char *script = option_value(argc, argv, "--script");
    if (script != NULL && script[0] != '\0') {
        char resolved[1200];
        resolve_script_path(script, game_dir, resolved, sizeof resolved);
        collect_image_identity(resolved, &identity);
    }
    if (!identity.has_weapon && !identity.has_model) {
        const char *shadow = option_value(argc, argv, "--shadow");
        if (shadow != NULL && shadow[0] != '\0') {
            char resolved[1200];
            if (shadow[0] == '/' || access(shadow, F_OK) == 0)
                snprintf(resolved, sizeof resolved, "%s", shadow);
            else if (game_dir != NULL && game_dir[0] != '\0')
                snprintf(resolved, sizeof resolved, "%s/%s", game_dir, shadow);
            else
                snprintf(resolved, sizeof resolved, "%s", shadow);
            long newest = 0;
            scan_shadow_identity(resolved, &identity, &newest, 0);
        }
    }
    if (identity.image_path[0] == '\0')
        return;
    apply_identity(ini_path, viewer, identity.image_path);
}

int igi1vm_engine_run(int argc, char **argv)
{
    apply_viewer_identity(argc, argv);
    const char *command = argv[1];
    const char *environment_ini = getenv("IGI1VM_INI");
    int lists_or_runs = strcmp(command, "start") == 0 || strcmp(command, "runtime") == 0 ||
                        strcmp(command, "--list-viewer") == 0 || strcmp(command, "list-viewer") == 0 ||
                        viewer_flag_command(argc, argv);
    if (!lists_or_runs || ini_flag_given(argc, argv) ||
        (environment_ini != NULL && environment_ini[0] != '\0') || !local_ini_exists())
        return igi_engine_main(argc, argv);

    char **forwarded = malloc((size_t)(argc + 3) * sizeof(*forwarded));
    if (forwarded == NULL)
        return igi_engine_main(argc, argv);
    for (int index = 0; index < argc; index++)
        forwarded[index] = argv[index];
    forwarded[argc] = "--ini";
    forwarded[argc + 1] = "igi1vm.ini";
    forwarded[argc + 2] = NULL;
    int status = igi_engine_main(argc + 2, forwarded);
    free(forwarded);
    return status;
}
