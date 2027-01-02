/*
 * igi1vm - standalone Project I.G.I. (2000) QVM assembler, disassembler and VM.
 *
 * Command line interface modelled on Id Software's q3asm/q3vm workflow.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "igi1vm.h"
#include "igi1vm_engine.h"
#include "igi1vm_ini.h"
#include "igi1vm_internal.h"

static void print_usage(FILE *stream)
{
    fprintf(stream,
        "Usage:\n"
        "  igi1vm [options] <input.qas>          assemble to .qvm (q3asm style)\n"
        "  igi1vm compile <input.qsc> [out.qvm]  compile QSC script source to .qvm\n"
        "  igi1vm -d <input.qvm> [-o out.qas]    disassemble to QVM assembly text\n"
        "  igi1vm --qsc <input.qvm> [-o out.qsc]  decompile to QSC script text\n"
        "  igi1vm -r <input.qvm>                 execute with the recovered VM\n"
        "  igi1vm -i <input.qvm>                 print header, tables and code info\n"
        "  igi1vm weapon <input.qvm>             resolve the weapon id and model key\n"
        "  igi1vm -v | -h                        version / this help\n"
        "\n"
        "Options:\n"
        "  -o <file>               output file (default: replace extension with\n"
        "                          .qvm for assemble, .qas/.qsc for disassembly)\n"
        "  -d, --disasm            disassemble a .qvm image\n"
        "  --qsc                   decompile a .qvm image to QSC script text\n"
        "  -r, --run               load and run a .qvm image\n"
        "  -i, --inspect           inspect a .qvm header and tables\n"
        "  -L, --listing           include byte offsets in disassembly output\n"
        "  --state                 after -r, print VM snapshot JSON\n"
        "  --ini <file>            runtime configuration (default: igi1vm.ini)\n"
        "  --section <name>        run the section's script with its VM mode\n"
        "  --profile <name>        alias for --section\n"
        "  --mode stub|hybrid      override the VM native mode\n"
        "  --list-sections         list the sections in the configuration\n"
        "  -v, --version           print version and recovered-native provenance\n"
        "  -h, --help              print this message\n"
        "\n"
        "Subcommands (equivalent to the modes above):\n"
        "  compile <in.qas> [out.qvm]     decompile <in.qvm> [out.qas]\n"
        "  qsc <in.qvm> [out.qsc]         run <in.qvm>        inspect <in.qvm>\n"
        "  weapon <in.qvm>                version             help\n"
        "\n"
        "VM Runtime (the linked engine; sections come from the same igi1vm.ini):\n"
        "  igi1vm start runtime <name> [--mode console|game] [--frames N] [--logs]\n"
        "                              [--capture out.png] [--game-dir DIR]\n"
        "  igi1vm start runtime-game <name> [...]  alias for --mode game\n"
        "  igi1vm start runtime-cli <name> [...]   alias for --mode console\n"
        "  igi1vm ps | stop | restart | pause | resume runtime <name>\n"
        "  igi1vm runtime list                     list the viewer sections (--list-viewer)\n"
        "  igi1vm --viewer <name> [--frames N]     run the viewer in this process\n"
        "  runtime-game / runtime-console are aliases for --mode game / --mode console\n"
        "\n"
        "Safe Mode ([runtime] safe_mode, on by default):\n"
        "  --safe-mode             copy the changed files into a temporary run folder\n"
        "                          and load from there; the game folder is never written\n"
        "  --no-safe-mode          load the game folder directly\n"
        "Settings (the Game path every runtime kind, script section and the\n"
        "GUI use, stored in [runtime] game_path of igi1vm.ini):\n"
        "  igi1vm settings game-path <dir>         validate an IGI install and save it\n"
        "  igi1vm settings show [--ini file]       show the setting and resolved folder\n");
}

static const char *settings_ini_path(int argc, char **argv)
{
    for (int index = 2; index < argc; index++) {
        if (strcmp(argv[index], "--ini") == 0 && index + 1 < argc)
            return argv[index + 1];
        if (strncmp(argv[index], "--ini=", 6) == 0)
            return argv[index] + 6;
    }
    const char *environment = getenv("IGI1VM_INI");
    if (environment != NULL && environment[0] != '\0')
        return environment;
    return "igi1vm.ini";
}

static int run_settings_command(int argc, char **argv)
{
    const char *ini_path = settings_ini_path(argc, argv);
    const char *arguments[8];
    int argument_count = 0;
    for (int index = 2; index < argc; index++) {
        if (strcmp(argv[index], "--ini") == 0) {
            index++;
            continue;
        }
        if (strncmp(argv[index], "--ini=", 6) == 0)
            continue;
        if (argument_count < 8)
            arguments[argument_count++] = argv[index];
    }
    if (argument_count == 0 || strcmp(arguments[0], "show") == 0) {
        char configured[1024] = "";
        int has_setting = igi1vm_settings_read_value(ini_path, "runtime",
                                                     "game_path", configured,
                                                     sizeof configured);
        printf("configuration: %s\n", ini_path);
        if (has_setting && configured[0] != '\0' &&
            strstr(configured, "${") == NULL)
            printf("game path setting: %s\n", configured);
        else if (has_setting && configured[0] != '\0')
            printf("game path setting: %s (from IGI_GAME_PATH)\n", configured);
        else
            printf("game path setting: (not set)\n");
        char directory[1024] = "";
        char message[1024] = "";
        if (igi1vm_settings_resolve_game_path(ini_path, directory,
                                              sizeof directory, message,
                                              sizeof message))
            printf("game path: %s\n", directory);
        else
            printf("game path: not resolved (%s)\n", message);
        char safe_mode[32] = "";
        int safe_mode_on = 1;
        if (igi1vm_settings_read_value(ini_path, "runtime", "safe_mode",
                                       safe_mode, sizeof safe_mode) &&
            (strcasecmp(safe_mode, "off") == 0 ||
             strcasecmp(safe_mode, "false") == 0 ||
             strcasecmp(safe_mode, "no") == 0 || strcmp(safe_mode, "0") == 0))
            safe_mode_on = 0;
        printf("safe mode: %s\n", safe_mode_on ? "on" : "off");
        return 0;
    }
    if (strcmp(arguments[0], "game-path") == 0) {
        if (argument_count < 2) {
            fprintf(stderr, "igi1vm: settings game-path requires a folder\n");
            return 2;
        }
        char message[1024] = "";
        if (!igi1vm_settings_set_game_path(ini_path, arguments[1], message,
                                           sizeof message)) {
            fprintf(stderr, "igi1vm: error: %s\n",
                    message[0] != '\0' ? message : "cannot set the game path");
            return 1;
        }
        char saved[1024] = "";
        igi1vm_settings_read_value(ini_path, "runtime", "game_path", saved,
                                   sizeof saved);
        printf("game path set to %s in %s\n", saved, ini_path);
        return 0;
    }
    fprintf(stderr,
            "igi1vm: unknown settings key '%s' "
            "(use: settings show | settings game-path <dir>)\n",
            arguments[0]);
    return 2;
}

static int report_status(igi1vm_status status, const char *error)
{
    if (status == IGI1VM_OK)
        return 0;
    if (error != NULL && error[0] != '\0')
        fprintf(stderr, "igi1vm: error: %s\n", error);
    else
        fprintf(stderr, "igi1vm: failed with status %d\n", (int)status);
    return 1;
}

typedef enum command_mode {
    MODE_ASSEMBLE,
    MODE_DISASSEMBLE,
    MODE_QSC,
    MODE_RUN,
    MODE_INSPECT,
    MODE_WEAPON
} command_mode;

int main(int argc, char **argv)
{
    if (argc < 2) {
        print_usage(stderr);
        return 2;
    }
    if (igi1vm_engine_command(argc, argv))
        return igi1vm_engine_run(argc, argv);
    if (getenv("IGI1VM_VERBOSE") != NULL)
        igi1vm_enable_logging(1);

    const char *command = argv[1];
    if (strcmp(command, "settings") == 0)
        return run_settings_command(argc, argv);
    if (strcmp(command, "version") == 0 || strcmp(command, "-v") == 0 ||
        strcmp(command, "--version") == 0 || strcmp(command, "-V") == 0) {
        printf("%s\n\n%s\n", igi1vm_banner(), igi1vm_description());
        return 0;
    }
    if (strcmp(command, "help") == 0 || strcmp(command, "-h") == 0 ||
        strcmp(command, "--help") == 0) {
        printf("%s\n\n", igi1vm_banner());
        print_usage(stdout);
        return 0;
    }

    command_mode mode = MODE_ASSEMBLE;
    int mode_set = 0;
    int listing = 0;
    int state_requested = 0;
    const char *output_path = NULL;
    const char *input_path = NULL;
    const char *ini_path = NULL;
    const char *section_name = NULL;
    const char *mode_override = NULL;
    int list_sections = 0;

    if (strcmp(command, "compile") == 0) {
        mode = MODE_ASSEMBLE;
        mode_set = 1;
    } else if (strcmp(command, "decompile") == 0) {
        mode = MODE_DISASSEMBLE;
        mode_set = 1;
    } else if (strcmp(command, "qsc") == 0) {
        mode = MODE_QSC;
        mode_set = 1;
    } else if (strcmp(command, "run") == 0) {
        mode = MODE_RUN;
        mode_set = 1;
    } else if (strcmp(command, "inspect") == 0) {
        mode = MODE_INSPECT;
        mode_set = 1;
    } else if (strcmp(command, "weapon") == 0) {
        mode = MODE_WEAPON;
        mode_set = 1;
    }

    int first_option = mode_set ? 2 : 1;
    for (int index = first_option; index < argc; index++) {
        const char *argument = argv[index];
        if (strcmp(argument, "-o") == 0) {
            if (index + 1 >= argc) {
                fprintf(stderr, "igi1vm: -o requires a file name\n");
                return 2;
            }
            output_path = argv[++index];
        } else if (strcmp(argument, "-d") == 0 || strcmp(argument, "--disasm") == 0) {
            mode = MODE_DISASSEMBLE;
            mode_set = 1;
        } else if (strcmp(argument, "--qsc") == 0) {
            mode = MODE_QSC;
            mode_set = 1;
        } else if (strcmp(argument, "-r") == 0 || strcmp(argument, "--run") == 0) {
            mode = MODE_RUN;
            mode_set = 1;
        } else if (strcmp(argument, "-i") == 0 || strcmp(argument, "--inspect") == 0) {
            mode = MODE_INSPECT;
            mode_set = 1;
        } else if (strcmp(argument, "-L") == 0 || strcmp(argument, "--listing") == 0) {
            listing = 1;
        } else if (strcmp(argument, "--state") == 0) {
            state_requested = 1;
        } else if (strcmp(argument, "--ini") == 0) {
            if (index + 1 >= argc) {
                fprintf(stderr, "igi1vm: --ini requires a file name\n");
                return 2;
            }
            ini_path = argv[++index];
        } else if (strcmp(argument, "--section") == 0 ||
                   strcmp(argument, "--profile") == 0) {
            if (index + 1 >= argc) {
                fprintf(stderr, "igi1vm: --section requires a name\n");
                return 2;
            }
            section_name = argv[++index];
        } else if (strcmp(argument, "--mode") == 0) {
            if (index + 1 >= argc) {
                fprintf(stderr, "igi1vm: --mode requires stub or hybrid\n");
                return 2;
            }
            mode_override = argv[++index];
        } else if (strcmp(argument, "--list-sections") == 0) {
            list_sections = 1;
        } else if (strcmp(argument, "-h") == 0 || strcmp(argument, "--help") == 0) {
            printf("%s\n\n", igi1vm_banner());
            print_usage(stdout);
            return 0;
        } else if (argument[0] == '-' && argument[1] != '\0') {
            fprintf(stderr, "igi1vm: unknown option '%s'\n", argument);
            return 2;
        } else if (input_path == NULL) {
            input_path = argument;
        } else if (output_path == NULL && mode_set && mode != MODE_RUN &&
                   mode != MODE_INSPECT) {
            output_path = argument;
        } else {
            fprintf(stderr, "igi1vm: unexpected argument '%s'\n", argument);
            return 2;
        }
    }
    (void)mode_set;

    if (ini_path == NULL)
        ini_path = getenv("IGI1VM_INI");
    if (ini_path == NULL) {
        FILE *probe = fopen("igi1vm.ini", "r");
        if (probe != NULL) {
            fclose(probe);
            ini_path = "igi1vm.ini";
        }
    }
    if (ini_path != NULL && !list_sections) {
        if (!igi1vm_ini_load(ini_path)) {
            fprintf(stderr, "igi1vm: cannot read INI file '%s'\n", ini_path);
            return 2;
        }
    }
    if (list_sections) {
        if (ini_path == NULL || !igi1vm_ini_load(ini_path)) {
            fprintf(stderr, "igi1vm: no configuration file to list\n");
            return 2;
        }
        for (int index = 0; index < igi1vm_ini_section_count(); index++) {
            const char *name = igi1vm_ini_section_name(index);
            const char *description = igi1vm_ini_get(name, "description");
            if (description != NULL && description[0] != '\0')
                printf("%s - %s\n", name, description);
            else
                printf("%s\n", name);
        }
        return 0;
    }

    char resolved_game_path[1024] = "";
    char game_path_message[1024] = "";
    int have_game_path =
        igi1vm_settings_resolve_game_path(ini_path, resolved_game_path,
                                          sizeof resolved_game_path,
                                          game_path_message,
                                          sizeof game_path_message);
    const char *game_path = have_game_path ? resolved_game_path : NULL;
    if (have_game_path)
        setenv("IGI_GAME_PATH", resolved_game_path, 1);

    char expanded_script[1024];
    const char *resolved_mode = mode_override;
    if (section_name != NULL) {
        if (!igi1vm_ini_has_section(section_name)) {
            fprintf(stderr, "igi1vm: INI section [%s] not found in %s\n",
                    section_name, ini_path != NULL ? ini_path : "(none)");
            return 2;
        }
        if (resolved_mode == NULL)
            resolved_mode = igi1vm_ini_get(section_name, "mode");
        if (input_path == NULL) {
            const char *script = igi1vm_ini_get(section_name, "script");
            if (script != NULL && script[0] != '\0') {
                if (strstr(script, "${IGI_GAME_PATH}") != NULL &&
                    !have_game_path) {
                    fprintf(stderr, "igi1vm: error: %s\n",
                            game_path_message[0] != '\0'
                                ? game_path_message
                                : "game path is not set");
                    return 2;
                }
                igi1vm_ini_expand(script, game_path, expanded_script,
                                  sizeof expanded_script);
                input_path = expanded_script;
            }
        }
    } else if (resolved_mode == NULL) {
        resolved_mode = igi1vm_ini_get("runtime", "mode");
    }
    if (resolved_mode != NULL)
        igi1vm_script_runtime_configure(resolved_mode);

    if (input_path == NULL) {
        fprintf(stderr, "igi1vm: no input file given\n\n");
        print_usage(stderr);
        return 2;
    }

    char error[1024] = "";
    igi1vm_status status = IGI1VM_ERROR_ARGUMENT;
    if (mode == MODE_ASSEMBLE) {
        size_t input_length = strlen(input_path);
        int is_qsc_source = input_length > 4 &&
                            strcmp(input_path + input_length - 4, ".qsc") == 0;
        status = is_qsc_source
                     ? igi1vm_compile_qsc(input_path, output_path, error, sizeof error)
                     : igi1vm_compile(input_path, output_path, error, sizeof error);
        if (status == IGI1VM_OK)
            printf("%s %s -> %s\n", is_qsc_source ? "compile-qsc" : "assemble",
                   input_path, output_path ? output_path : "(.qvm)");
    } else if (mode == MODE_DISASSEMBLE) {
        status = igi1vm_decompile(input_path, output_path, listing, error, sizeof error);
        if (status == IGI1VM_OK)
            printf("disassemble %s -> %s\n", input_path, output_path ? output_path : "(.qas)");
    } else if (mode == MODE_QSC) {
        status = igi1vm_decompile_qsc(input_path, output_path, error, sizeof error);
        if (status == IGI1VM_OK)
            printf("decompile-qsc %s -> %s\n", input_path, output_path ? output_path : "(.qsc)");
    } else if (mode == MODE_RUN) {
        if (section_name != NULL)
            fprintf(stderr, "igi1vm: profile=%s mode=%s script=%s\n",
                    section_name, igi1vm_script_runtime_mode(), input_path);
        else
            fprintf(stderr, "igi1vm: mode=%s script=%s\n",
                    igi1vm_script_runtime_mode(), input_path);
        if (igi1vm_script_runtime_is_stub())
            fprintf(stderr, "igi1vm: sandbox test stubs: every script native call is answered by a stub (not a game native) and logged below\n");
        if (state_requested) {
            igi1vm_vm_snapshot snapshot;
            status = igi1vm_run_snapshot(input_path, &snapshot, error, sizeof error);
            printf("{\"status\":\"%s\",\"error\":\"%s\",\"pc\":%d,\"sp\":%d,"
                   "\"tsp\":%d,\"error_code\":%d,\"stop\":%d,\"code_size\":%d,"
                   "\"stack_size\":%d,\"stack_depth\":%d,\"stack_values\":[",
                   status == IGI1VM_OK ? "ok" : "error", error, snapshot.pc,
                   snapshot.sp, snapshot.tsp, snapshot.error, snapshot.stop,
                   snapshot.code_size, snapshot.stack_size, snapshot.stack_depth);
            int count = snapshot.stack_depth < IGI1VM_SNAPSHOT_STACK_CELLS
                            ? snapshot.stack_depth
                            : IGI1VM_SNAPSHOT_STACK_CELLS;
            for (int index = 0; index < count; index++)
                printf("%s%d", index ? "," : "", snapshot.stack_values[index]);
            printf("],\"stack_types\":[");
            for (int index = 0; index < count; index++)
                printf("%s%d", index ? "," : "", snapshot.stack_types[index]);
            printf("]}\n");
        } else {
            status = igi1vm_run(input_path, error, sizeof error);
        }
        fprintf(stderr, "igi1vm: stub-calls=%d mode=%s\n",
                igi1vm_script_native_call_count(),
                igi1vm_script_runtime_mode());
    } else if (mode == MODE_WEAPON) {
        igi1vm_weapon_info weapon;
        status = igi1vm_resolve_weapon_id(input_path, &weapon, error, sizeof error);
        if (status == IGI1VM_OK)
            printf("weapon %s: id=%d key=%s\n", input_path, (int)weapon.id,
                   weapon.key);
    } else {
        status = igi1vm_inspect(input_path, error, sizeof error);
    }
    return report_status(status, error);
}
