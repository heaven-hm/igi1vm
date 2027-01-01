/*
 * igi1vm - standalone Project I.G.I. (2000) QVM assembler, disassembler and VM.
 *
 * Command line interface modelled on Id Software's q3asm/q3vm workflow.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "igi1vm.h"
#include "igi1vm_internal.h"

static void print_usage(FILE *stream)
{
    fprintf(stream,
        "Usage:\n"
        "  igi1vm [options] <input.qas>          assemble to .qvm (q3asm style)\n"
        "  igi1vm -d <input.qvm> [-o out.qas]    disassemble to QVM assembly text\n"
        "  igi1vm -r <input.qvm>                 execute with the recovered VM\n"
        "  igi1vm -i <input.qvm>                 print header, tables and code info\n"
        "  igi1vm -v | -h                        version / this help\n"
        "\n"
        "Options:\n"
        "  -o <file>               output file (default: replace extension with\n"
        "                          .qvm for assemble, .qas for disassemble)\n"
        "  -d, --disasm            disassemble a .qvm image\n"
        "  -r, --run               load and run a .qvm image\n"
        "  -i, --inspect           inspect a .qvm header and tables\n"
        "  -L, --listing           include byte offsets in disassembly output\n"
        "  --state                 after -r, print VM snapshot JSON\n"
        "  -v, --version           print version and recovered-native provenance\n"
        "  -h, --help              print this message\n"
        "\n"
        "Subcommands (equivalent to the modes above):\n"
        "  compile <in.qas> [out.qvm]     decompile <in.qvm> [out.qas]\n"
        "  run <in.qvm>                   inspect <in.qvm>\n"
        "  version                        help\n");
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
    MODE_RUN,
    MODE_INSPECT
} command_mode;

int main(int argc, char **argv)
{
    if (argc < 2) {
        print_usage(stderr);
        return 2;
    }
    if (getenv("IGI1VM_VERBOSE") != NULL)
        igi1vm_enable_logging(1);

    const char *command = argv[1];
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

    if (strcmp(command, "compile") == 0) {
        mode = MODE_ASSEMBLE;
        mode_set = 1;
    } else if (strcmp(command, "decompile") == 0) {
        mode = MODE_DISASSEMBLE;
        mode_set = 1;
    } else if (strcmp(command, "run") == 0) {
        mode = MODE_RUN;
        mode_set = 1;
    } else if (strcmp(command, "inspect") == 0) {
        mode = MODE_INSPECT;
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

    if (input_path == NULL) {
        fprintf(stderr, "igi1vm: no input file given\n\n");
        print_usage(stderr);
        return 2;
    }

    char error[1024] = "";
    igi1vm_status status = IGI1VM_ERROR_ARGUMENT;
    if (mode == MODE_ASSEMBLE) {
        status = igi1vm_compile(input_path, output_path, error, sizeof error);
        if (status == IGI1VM_OK)
            printf("assemble %s -> %s\n", input_path, output_path ? output_path : "(.qvm)");
    } else if (mode == MODE_DISASSEMBLE) {
        status = igi1vm_decompile(input_path, output_path, listing, error, sizeof error);
        if (status == IGI1VM_OK)
            printf("disassemble %s -> %s\n", input_path, output_path ? output_path : "(.qas)");
    } else if (mode == MODE_RUN) {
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
    } else {
        status = igi1vm_inspect(input_path, error, sizeof error);
    }
    return report_status(status, error);
}
