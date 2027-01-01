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
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "igi1vm_engine.h"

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

int igi1vm_engine_run(int argc, char **argv)
{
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
