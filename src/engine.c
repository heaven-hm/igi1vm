/*
 * igi1vm - routing between the QVM toolchain and the linked VM Runtime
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
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "igi1vm.h"
#include "igi1vm_engine.h"
#include "igi1vm_ini.h"
#include "igi1vm_safe_mode.h"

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

/* ---- viewer runs from a compiled weapon image ---------------------------
 * A `kind = hud` viewer run takes its weapon from the compiled weapon image it
 * runs.  The CLI resolves that image with the shared weapon resolver and hands
 * the engine a section carrying the resolved id, without running the weapon
 * image itself (running it before the HUD's WeaponType_LoadAll defines the
 * weapon twice).  A script that is not a weapon image is passed through. */

static const char *option_argument(int argc, char **argv, const char *name)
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

static const char *viewer_section_argument(int argc, char **argv)
{
    const char *section = option_argument(argc, argv, "--viewer");
    if (section != NULL)
        return section;
    section = option_argument(argc, argv, "--runtime");
    if (section != NULL)
        return section;
    if (strcmp(argv[1], "start") == 0) {
        int index = 2;
        if (index < argc && (strcmp(argv[index], "runtime-cli") == 0 ||
                             strcmp(argv[index], "runtime-game") == 0))
            index++;
        if (index < argc && argv[index][0] != '-')
            return argv[index];
    }
    return NULL;
}

static const char *configured_ini_path(int argc, char **argv)
{
    const char *path = option_argument(argc, argv, "--ini");
    if (path != NULL)
        return path;
    path = getenv("IGI1VM_INI");
    if (path != NULL && path[0] != '\0')
        return path;
    return local_ini_exists() ? "igi1vm.ini" : NULL;
}

static int file_readable(const char *path)
{
    FILE *probe = fopen(path, "rb");
    if (probe == NULL)
        return 0;
    fclose(probe);
    return 1;
}

static void script_image_path(const char *script, const char *game_dir,
                              char *out, size_t size)
{
    char source[1200];
    size_t start = strncmp(script, "LOCAL:", 6) == 0 ? 6 : 0;
    size_t used = 0;
    for (size_t index = start; script[index] != '\0' && used + 1 < sizeof source; index++)
        source[used++] = script[index];
    source[used] = '\0';
    if (source[0] == '/' || access(source, F_OK) == 0 || game_dir == NULL ||
        game_dir[0] == '\0') {
        snprintf(out, size, "%s", source);
        return;
    }
    snprintf(out, size, "%s/%s", game_dir, source);
}

/* Copies `source` to `target`, replacing (or adding) the section's `weapon`
 * key with the resolved id; everything else is kept byte for byte. */
static int write_section_weapon(const char *source, const char *target,
                                const char *section, int weapon_id)
{
    FILE *input = fopen(source, "rb");
    if (input == NULL)
        return 0;
    FILE *output = fopen(target, "wb");
    if (output == NULL) {
        fclose(input);
        return 0;
    }
    char line[2048];
    int inside = 0, found = 0, written = 0;
    while (fgets(line, sizeof line, input) != NULL) {
        size_t start = 0;
        while (line[start] == ' ' || line[start] == '\t')
            start++;
        if (line[start] == '[') {
            size_t probe = start + 1;
            while (line[probe] != '\0' && line[probe] != ']')
                probe++;
            if (line[probe] == ']') {
                char name[128];
                size_t length = 0;
                for (size_t index = start + 1; index < probe && length + 1 < sizeof name; index++)
                    name[length++] = line[index];
                name[length] = '\0';
                if (inside && !written) {
                    fprintf(output, "weapon = %d\n", weapon_id);
                    written = 1;
                }
                inside = strcmp(name, section) == 0;
                if (inside)
                    found = 1;
            }
        } else if (inside && !written) {
            char key[16];
            size_t length = 0;
            for (size_t index = start; line[index] != '\0' && line[index] != ' ' &&
                                         line[index] != '\t' && line[index] != '=' &&
                                         line[index] != '\r' && line[index] != '\n' &&
                                         length + 1 < sizeof key; index++)
                key[length++] = line[index];
            key[length] = '\0';
            if (strcmp(key, "weapon") == 0) {
                fprintf(output, "weapon = %d\n", weapon_id);
                written = 1;
                continue;
            }
        }
        fputs(line, output);
    }
    if (inside && !written) {
        fprintf(output, "weapon = %d\n", weapon_id);
        written = 1;
    }
    if (!found)
        fprintf(output, "[%s]\nweapon = %d\n", section, weapon_id);
    fclose(input);
    fclose(output);
    return 1;
}

static char g_viewer_temporary_ini[1024];

static void remove_viewer_temporary_ini(void)
{
    if (g_viewer_temporary_ini[0] != '\0') {
        remove(g_viewer_temporary_ini);
        g_viewer_temporary_ini[0] = '\0';
    }
}

/* Resolves the viewer's `--script` image; on a weapon image, runs the engine
 * with a temporary ini carrying the image's weapon id and no --script. */
static int engine_run_with_weapon_image(int argc, char **argv)
{
    const char *script = option_argument(argc, argv, "--script");
    if (script == NULL || script[0] == '\0')
        return -1;
    const char *ini_path = configured_ini_path(argc, argv);
    if (ini_path == NULL || !file_readable(ini_path))
        return -1;

    char game_dir[1024] = "";
    const char *configured_game_dir = option_argument(argc, argv, "--game-dir");
    if (configured_game_dir == NULL)
        configured_game_dir = option_argument(argc, argv, "--dir");
    if (configured_game_dir != NULL) {
        snprintf(game_dir, sizeof game_dir, "%s", configured_game_dir);
        /* The section kind is read from the ini below, so the ini is loaded
         * even when the game folder came from the command line. */
        igi1vm_ini_load(ini_path);
    } else if (igi1vm_ini_load(ini_path)) {
        const char *ini_game_path = igi1vm_ini_get("runtime", "game_path");
        if (ini_game_path != NULL && ini_game_path[0] != '\0' &&
            strstr(ini_game_path, "${") == NULL) {
            char message[512] = "";
            if (!igi1vm_settings_resolve_game_path(ini_path, game_dir,
                                                   sizeof game_dir, message,
                                                   sizeof message)) {
                fprintf(stderr, "igi1vm: error: %s\n",
                        message[0] != '\0' ? message : "invalid game path");
                return -1;
            }
        } else {
            const char *environment = getenv("IGI_GAME_PATH");
            if (environment == NULL)
                environment = getenv("IGI_DIR");
            if (environment == NULL)
                environment = getenv("IGI_PATH");
            if (environment != NULL)
                snprintf(game_dir, sizeof game_dir, "%s", environment);
        }
    }
    char image_path[1200];
    script_image_path(script, game_dir, image_path, sizeof image_path);

    igi1vm_weapon_info weapon;
    char message[256] = "";
    if (igi1vm_resolve_weapon_id(image_path, &weapon, message, sizeof message) != IGI1VM_OK)
        return -1;

    const char *section = viewer_section_argument(argc, argv);
    if (section == NULL && igi1vm_ini_has_section("viewer"))
        section = "viewer";
    if (section == NULL || section[0] == '\0')
        return -1;
    if (!igi1vm_ini_has_section(section))
        return -1;
    const char *kind = igi1vm_ini_get(section, "kind");
    if (kind == NULL || strcmp(kind, "hud") != 0)
        return -1;

    const char *temp_dir = getenv("TMPDIR");
    if (temp_dir == NULL || temp_dir[0] == '\0')
        temp_dir = "/tmp";
    char temporary[1024];
    snprintf(temporary, sizeof temporary, "%s/igi1vm-viewer-XXXXXX", temp_dir);
    int descriptor = mkstemp(temporary);
    if (descriptor < 0)
        return -1;
    close(descriptor);
    if (!write_section_weapon(ini_path, temporary, section, weapon.id)) {
        remove(temporary);
        return -1;
    }
    /* The runtime ends through the guest's ExitProcess; an atexit handler
     * removes the temporary ini when the engine does not return normally. */
    snprintf(g_viewer_temporary_ini, sizeof(g_viewer_temporary_ini), "%s", temporary);
    atexit(remove_viewer_temporary_ini);

    char **forwarded = calloc((size_t)(argc + 4), sizeof(*forwarded));
    if (forwarded == NULL) {
        remove(temporary);
        return -1;
    }
    int count = 0;
    int ini_given = 0;
    forwarded[count++] = argv[0];
    for (int index = 1; index < argc; index++) {
        if (strcmp(argv[index], "--script") == 0) {
            index++;
            continue;
        }
        if (strncmp(argv[index], "--script=", 9) == 0)
            continue;
        if (strcmp(argv[index], "--ini") == 0 && index + 1 < argc) {
            forwarded[count++] = argv[index];
            forwarded[count++] = temporary;
            ini_given = 1;
            index++;
            continue;
        }
        if (strncmp(argv[index], "--ini=", 6) == 0) {
            forwarded[count++] = "--ini";
            forwarded[count++] = temporary;
            ini_given = 1;
            continue;
        }
        forwarded[count++] = argv[index];
    }
    if (!ini_given) {
        forwarded[count++] = "--ini";
        forwarded[count++] = temporary;
    }
    forwarded[count] = NULL;
    int status = igi_engine_main(count, forwarded);
    free(forwarded);
    remove(temporary);
    return status;
}

/* The runtime resolves its game folder from the [runtime] game_path setting
 * first and only then the environment.  An explicit --game-dir/--dir on the
 * command line stays the highest priority. */
static int apply_ini_game_path(int argc, char **argv)
{
    if (option_argument(argc, argv, "--game-dir") != NULL ||
        option_argument(argc, argv, "--dir") != NULL)
        return 1;
    const char *ini_path = configured_ini_path(argc, argv);
    if (ini_path == NULL || !file_readable(ini_path) || !igi1vm_ini_load(ini_path))
        return 1;
    const char *configured = igi1vm_ini_get("runtime", "game_path");
    if (configured == NULL || configured[0] == '\0' ||
        strstr(configured, "${") != NULL)
        return 1;
    char directory[1024] = "";
    char message[512] = "";
    if (!igi1vm_settings_resolve_game_path(ini_path, directory,
                                           sizeof directory, message,
                                           sizeof message)) {
        fprintf(stderr, "igi1vm: error: %s\n",
                message[0] != '\0' ? message : "invalid game path");
        return 0;
    }
    setenv("IGI_GAME_PATH", directory, 1);
    return 1;
}

static int engine_run_direct(int argc, char **argv)
{
    if (!apply_ini_game_path(argc, argv))
        return 1;
    int weapon_status = engine_run_with_weapon_image(argc, argv);
    if (weapon_status >= 0)
        return weapon_status;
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

/* ---- Safe Mode ---------------------------------------------------------
 *
 * On (the default: [runtime] safe_mode = true|false, overridden for one run
 * by --safe-mode / --no-safe-mode), a VM Runtime run never loads the game
 * folder in place: the files the user changed — the --shadow folder and a
 * --script image inside the game folder — are copied into a temporary run
 * folder laid out like the game folder, the run reads from there through
 * --shadow, and the folder is removed when the run ends.  Off, a run loads
 * the game folder itself. */

static int directory_exists(const char *path)
{
    struct stat status;
    return path != NULL && path[0] != '\0' && stat(path, &status) == 0 &&
           S_ISDIR(status.st_mode);
}

static void safe_mode_ini_path(int argc, char **argv, const char *game_dir,
                               char *path, size_t size)
{
    path[0] = '\0';
    const char *explicit_path = option_argument(argc, argv, "--ini");
    if (explicit_path != NULL && explicit_path[0] != '\0') {
        snprintf(path, size, "%s", explicit_path);
        return;
    }
    const char *environment = getenv("IGI1VM_INI");
    if (environment != NULL && environment[0] != '\0') {
        snprintf(path, size, "%s", environment);
        return;
    }
    if (game_dir[0] != '\0') {
        char candidate[1200];
        snprintf(candidate, sizeof(candidate), "%s/igi1vm.ini", game_dir);
        if (file_readable(candidate)) {
            snprintf(path, size, "%s", candidate);
            return;
        }
    }
    if (local_ini_exists())
        snprintf(path, size, "%s", "igi1vm.ini");
}

static void safe_mode_game_directory(int argc, char **argv, const char *ini_path,
                                     char *directory, size_t size)
{
    directory[0] = '\0';
    const char *configured = option_argument(argc, argv, "--game-dir");
    if (configured == NULL)
        configured = option_argument(argc, argv, "--dir");
    if (configured == NULL || configured[0] == '\0') {
        static const char *const names[] = { "IGI_GAME_PATH", "IGI_DIR", "IGI_PATH" };
        for (int index = 0; index < 3; index++) {
            configured = getenv(names[index]);
            if (configured != NULL && configured[0] != '\0')
                break;
        }
    }
    if ((configured == NULL || configured[0] == '\0') && ini_path != NULL &&
        ini_path[0] != '\0' && igi1vm_ini_load(ini_path)) {
        const char *ini_game_path = igi1vm_ini_get("runtime", "game_path");
        if (ini_game_path != NULL && strstr(ini_game_path, "${") == NULL)
            configured = ini_game_path;
    }
    if (configured != NULL)
        snprintf(directory, size, "%s", configured);
    size_t length = strlen(directory);
    while (length > 1 && directory[length - 1] == '/')
        directory[--length] = '\0';
}

/* The --shadow folder the changed files live in: absolute as given, else
 * relative to the working directory or to the game folder. */
static int safe_mode_changed_folder(const char *given, const char *game_dir,
                                    char *folder, size_t size)
{
    folder[0] = '\0';
    if (given == NULL || given[0] == '\0')
        return 0;
    if (directory_exists(given)) {
        snprintf(folder, size, "%s", given);
        return 1;
    }
    if (given[0] != '/' && game_dir[0] != '\0') {
        char joined[1200];
        snprintf(joined, sizeof(joined), "%s/%s", game_dir, given);
        if (directory_exists(joined)) {
            snprintf(folder, size, "%s", joined);
            return 1;
        }
    }
    return 0;
}

/* A --script image inside the game folder is one of the files the user
 * changed: copy it into the run folder at its game-relative path. */
static void safe_mode_copy_script(const char *run_folder, const char *game_dir,
                                  const char *script)
{
    if (script == NULL || script[0] == '\0' || game_dir[0] == '\0')
        return;
    char source[1200];
    const char *relative = NULL;
    size_t game_length = strlen(game_dir);
    if (strncmp(script, game_dir, game_length) == 0 &&
        script[game_length] == '/') {
        snprintf(source, sizeof(source), "%s", script);
        relative = script + game_length + 1;
    } else if (script[0] != '/') {
        snprintf(source, sizeof(source), "%s/%s", game_dir, script);
        if (access(source, F_OK) == 0)
            relative = script;
    }
    if (relative == NULL || relative[0] == '\0' || strstr(relative, "..") != NULL)
        return;
    /* A changed copy already in the run folder (from the --shadow folder)
     * wins over the game folder's image. */
    char target[1200];
    snprintf(target, sizeof(target), "%s/%s", run_folder, relative);
    if (access(target, F_OK) == 0)
        return;
    igi1vm_safe_run_folder_copy_file(run_folder, relative, source);
}

/* The arguments the engine receives: the Safe Mode flags dropped and the
 * shadow folder replaced by `shadow_folder` (unchanged when it is empty). */
static char **safe_mode_forwarded(int argc, char **argv, const char *shadow_folder,
                                  int *count_out)
{
    char **forwarded = malloc((size_t)(argc + 3) * sizeof(*forwarded));
    if (forwarded == NULL)
        return NULL;
    int count = 0;
    for (int index = 0; index < argc; index++) {
        if (strcmp(argv[index], "--safe-mode") == 0 ||
            strcmp(argv[index], "--no-safe-mode") == 0)
            continue;
        if (strcmp(argv[index], "--shadow") == 0) {
            if (index + 1 < argc)
                index++;
            continue;
        }
        if (strncmp(argv[index], "--shadow=", 9) == 0)
            continue;
        forwarded[count++] = argv[index];
    }
    if (shadow_folder != NULL && shadow_folder[0] != '\0') {
        forwarded[count++] = "--shadow";
        forwarded[count++] = (char *)shadow_folder;
    }
    forwarded[count] = NULL;
    *count_out = count;
    return forwarded;
}

/* 1 on, 0 off, -1 when neither flag is given. */
static int safe_mode_flag(int argc, char **argv)
{
    int value = -1;
    for (int index = 1; index < argc; index++) {
        if (strcmp(argv[index], "--safe-mode") == 0)
            value = 1;
        else if (strcmp(argv[index], "--no-safe-mode") == 0)
            value = 0;
    }
    return value;
}

static int safe_mode_applies(int argc, char **argv)
{
    if (argc < 2)
        return 0;
    if (strcmp(argv[1], "start") == 0 || strcmp(argv[1], "restart") == 0)
        return 1;
    return viewer_flag_command(argc, argv);
}

static int detached_run(int argc, char **argv)
{
    return argc > 1 && (strcmp(argv[1], "start") == 0 ||
                        strcmp(argv[1], "restart") == 0);
}

static void safe_mode_child_exit(void)
{
    const char *folder = getenv("IGI1VM_RUN_DIR");
    if (folder != NULL && folder[0] != '\0')
        igi1vm_safe_run_folder_remove(folder);
}

static void safe_mode_child_signal(int number)
{
    safe_mode_child_exit();
    signal(number, SIG_DFL);
    raise(number);
}

/* The detached child inherits the run folder it must remove when it ends. */
static void safe_mode_set_run_folder(const char *folder)
{
#if defined(_WIN32)
    _putenv_s("IGI1VM_RUN_DIR", folder);
#else
    setenv("IGI1VM_RUN_DIR", folder, 1);
#endif
}

static int engine_run_with_safe_mode(int argc, char **argv)
{
    char game_dir[1200] = "";
    safe_mode_game_directory(argc, argv, NULL, game_dir, sizeof(game_dir));
    char ini_path[1200] = "";
    safe_mode_ini_path(argc, argv, game_dir, ini_path, sizeof(ini_path));
    if (game_dir[0] == '\0')
        safe_mode_game_directory(argc, argv, ini_path, game_dir, sizeof(game_dir));

    int safe_mode = safe_mode_flag(argc, argv);
    if (safe_mode < 0)
        safe_mode = igi1vm_safe_mode_read(ini_path[0] != '\0' ? ini_path : NULL);

    const char *given_shadow = option_argument(argc, argv, "--shadow");
    char changed_folder[1200] = "";
    int have_changed = safe_mode_changed_folder(given_shadow, game_dir,
                                                changed_folder,
                                                sizeof(changed_folder));
    int count = 0;
    int detached = detached_run(argc, argv);

    if (!safe_mode) {
        char **forwarded = safe_mode_forwarded(argc, argv, given_shadow, &count);
        if (forwarded == NULL)
            return 1;
        const char *loaded = have_changed ? changed_folder
                           : (game_dir[0] != '\0' ? game_dir : "(game folder)");
        fprintf(stderr, "safe-mode: off; loading from %s\n", loaded);
        int status = engine_run_direct(count, forwarded);
        free(forwarded);
        return status;
    }

    char run_folder[1200];
    if (!igi1vm_safe_run_folder_create(run_folder, sizeof(run_folder))) {
        fprintf(stderr, "igi1vm: Safe Mode cannot create a temporary run folder\n");
        return 1;
    }
    if (have_changed) {
        if (igi1vm_safe_run_folder_copy_tree(run_folder, changed_folder) < 0) {
            fprintf(stderr, "igi1vm: Safe Mode cannot copy the changed files from %s\n",
                    changed_folder);
            igi1vm_safe_run_folder_remove(run_folder);
            return 1;
        }
    } else if (given_shadow != NULL && given_shadow[0] != '\0') {
        fprintf(stderr,
                "safe-mode: changed-file folder %s is missing; loading the game folder only\n",
                given_shadow);
    }
    safe_mode_copy_script(run_folder, game_dir,
                          option_argument(argc, argv, "--script"));

    char **forwarded = safe_mode_forwarded(argc, argv, run_folder, &count);
    if (forwarded == NULL) {
        igi1vm_safe_run_folder_remove(run_folder);
        return 1;
    }
    fprintf(stderr, "safe-mode: on; loading from %s (game folder %s)\n",
            run_folder, game_dir[0] != '\0' ? game_dir : "(unknown)");
    /* The runtime ends through the guest's ExitProcess, so the folder is
     * removed by an atexit handler (and the detached child inherits its
     * folder name in the environment). */
    safe_mode_set_run_folder(run_folder);
    if (!detached)
        atexit(safe_mode_child_exit);
    int status = engine_run_direct(count, forwarded);
    free(forwarded);
    if (!detached || status != 0)
        igi1vm_safe_run_folder_remove(run_folder);
    return status;
}

int igi1vm_engine_run(int argc, char **argv)
{
    if (argc > 1 && strcmp(argv[1], "__runtime-run") == 0) {
        const char *folder = getenv("IGI1VM_RUN_DIR");
        if (folder != NULL && folder[0] != '\0') {
            fprintf(stderr, "safe-mode: on; loading from %s\n", folder);
            atexit(safe_mode_child_exit);
            signal(SIGTERM, safe_mode_child_signal);
            signal(SIGINT, safe_mode_child_signal);
        }
        return engine_run_direct(argc, argv);
    }
    if (!safe_mode_applies(argc, argv))
        return engine_run_direct(argc, argv);
    return engine_run_with_safe_mode(argc, argv);
}
