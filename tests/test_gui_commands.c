/*
 * Tests for the GUI's CLI-parity command layer (gui/gui_commands.c): every
 * mode of the `igi1vm` command line is reachable from the GUI through these
 * functions, so they are checked here without a display.
 */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "igi1vm.h"
#include "gui_commands.h"

static void write_text(const char *path, const char *text)
{
    FILE *stream = fopen(path, "wb");
    assert(stream != NULL);
    fwrite(text, 1, strlen(text), stream);
    fclose(stream);
}

static unsigned char *read_bytes(const char *path, size_t *length)
{
    FILE *stream = fopen(path, "rb");
    assert(stream != NULL);
    fseek(stream, 0, SEEK_END);
    long size = ftell(stream);
    rewind(stream);
    assert(size >= 0);
    unsigned char *bytes = (unsigned char *)malloc((size_t)size + 1);
    assert(bytes != NULL);
    size_t got = fread(bytes, 1, (size_t)size, stream);
    fclose(stream);
    bytes[got] = '\0';
    *length = got;
    return bytes;
}

int main(void)
{
    char resolved[1024];
    char message[1024];

    /* Extension handling: replace after the last dot of the file name, never
     * a dot in a directory, and append when there is no extension. */
    igi1vm_gui_with_extension("/tmp/igi1vm_gui_source.qas", ".qvm", resolved,
                              sizeof resolved);
    assert(strcmp(resolved, "/tmp/igi1vm_gui_source.qvm") == 0);
    igi1vm_gui_with_extension("/tmp/igi1vm.gui/source", ".qvm", resolved,
                              sizeof resolved);
    assert(strcmp(resolved, "/tmp/igi1vm.gui/source.qvm") == 0);
    igi1vm_gui_with_extension("/tmp/igi1vm.gui/name.with.dots.qas", ".qsc",
                              resolved, sizeof resolved);
    assert(strcmp(resolved, "/tmp/igi1vm.gui/name.with.dots.qsc") == 0);

    assert(igi1vm_init() == IGI1VM_OK);
    assert(igi1vm_version() != NULL && strlen(igi1vm_version()) > 0);

    const char *source_path = "/tmp/igi1vm_gui_test_source.qas";
    const char *cli_image = "/tmp/igi1vm_gui_test_cli.qvm";
    write_text(source_path, "PUSH 1234\nPUSH1\nADD\nPOP\nBRK\n");
    message[0] = '\0';
    assert(igi1vm_compile(source_path, cli_image, message, sizeof message) == IGI1VM_OK);

    /* Assemble the same source through the GUI command layer: the output path
     * is derived from the source and the image is byte-identical to the CLI's. */
    resolved[0] = '\0';
    message[0] = '\0';
    assert(igi1vm_gui_assemble(source_path, NULL, resolved, sizeof resolved,
                               message, sizeof message) == IGI1VM_OK);
    assert(strcmp(resolved, "/tmp/igi1vm_gui_test_source.qvm") == 0);
    size_t gui_length = 0;
    size_t cli_length = 0;
    unsigned char *gui_bytes = read_bytes(resolved, &gui_length);
    unsigned char *cli_bytes = read_bytes(cli_image, &cli_length);
    assert(gui_length > 0 && gui_length == cli_length);
    assert(memcmp(gui_bytes, cli_bytes, cli_length) == 0);
    free(cli_bytes);

    /* Decompile to QVM assembly text, then re-assemble to the same image. */
    const char *plain_path = "/tmp/igi1vm_gui_test_plain.qas";
    const char *listed_path = "/tmp/igi1vm_gui_test_listed.qas";
    message[0] = '\0';
    assert(igi1vm_gui_decompile(cli_image, plain_path, 0, resolved,
                                sizeof resolved, message,
                                sizeof message) == IGI1VM_OK);
    assert(strcmp(resolved, plain_path) == 0);
    message[0] = '\0';
    assert(igi1vm_gui_decompile(cli_image, listed_path, 1, resolved,
                                sizeof resolved, message,
                                sizeof message) == IGI1VM_OK);
    assert(strcmp(resolved, listed_path) == 0);

    size_t plain_length = 0;
    size_t listed_length = 0;
    unsigned char *plain_text = read_bytes(plain_path, &plain_length);
    unsigned char *listed_text = read_bytes(listed_path, &listed_length);
    assert(listed_length > plain_length);
    assert(strstr((const char *)listed_text, "00000000") == listed_text);
    free(plain_text);
    free(listed_text);

    /* The plain disassembly reassembles to the original image. */
    char round_image[1024] = "/tmp/igi1vm_gui_test_round.qvm";
    message[0] = '\0';
    assert(igi1vm_gui_assemble(plain_path, round_image, resolved, sizeof resolved,
                               message, sizeof message) == IGI1VM_OK);
    assert(strcmp(resolved, round_image) == 0);
    size_t round_length = 0;
    unsigned char *round_bytes = read_bytes(round_image, &round_length);
    assert(round_length == gui_length);
    assert(memcmp(round_bytes, gui_bytes, gui_length) == 0);
    free(round_bytes);
    free(gui_bytes);

    /* Decompile to QSC script text, then compile that script back to a .qvm:
     * a .qsc source goes through the QSC compiler, not the assembler. */
    const char *qsc_path = "/tmp/igi1vm_gui_test_script.qsc";
    message[0] = '\0';
    assert(igi1vm_gui_decompile_qsc(round_image, qsc_path, resolved,
                                    sizeof resolved, message,
                                    sizeof message) == IGI1VM_OK);
    assert(strcmp(resolved, qsc_path) == 0);
    char qsc_image[1024] = "/tmp/igi1vm_gui_test_script.qvm";
    message[0] = '\0';
    assert(igi1vm_gui_assemble(qsc_path, NULL, resolved, sizeof resolved,
                               message, sizeof message) == IGI1VM_OK);
    assert(strcmp(resolved, qsc_image) == 0);
    size_t qsc_image_length = 0;
    unsigned char *qsc_image_bytes = read_bytes(qsc_image, &qsc_image_length);
    assert(qsc_image_length > 0);
    free(qsc_image_bytes);

    /* The explicit Compile action always uses the QSC compiler, even when the
     * script's name does not end in .qsc; the assembler path rejects it. */
    const char *forced_source = "/tmp/igi1vm_gui_test_forced.qas";
    const char *forced_image = "/tmp/igi1vm_gui_test_forced.qvm";
    write_text(forced_source, "1234 + 1;\n");
    message[0] = '\0';
    assert(igi1vm_gui_compile_qsc(forced_source, forced_image, resolved,
                                  sizeof resolved, message,
                                  sizeof message) == IGI1VM_OK);
    assert(strcmp(resolved, forced_image) == 0);
    message[0] = '\0';
    assert(igi1vm_gui_assemble(forced_source, "/tmp/igi1vm_gui_test_forced_asm.qvm",
                               resolved, sizeof resolved, message,
                               sizeof message) != IGI1VM_OK);

    /* Inspect captures the text `igi1vm -i` prints. */
    char summary[16384];
    summary[0] = '\0';
    message[0] = '\0';
    assert(igi1vm_gui_inspect(round_image, summary, sizeof summary, message,
                              sizeof message) == IGI1VM_OK);
    assert(strstr(summary, "QVM image: /tmp/igi1vm_gui_test_round.qvm") != NULL);
    assert(strstr(summary, "instructions:") != NULL);
    assert(strstr(summary, "identifier table:") != NULL);
    assert(igi1vm_gui_inspect("/tmp/igi1vm_gui_no_such.qvm", summary,
                              sizeof summary, message,
                              sizeof message) != IGI1VM_OK);
    assert(message[0] != '\0');

    /* List the sections of a configuration file, matching --list-sections. */
    const char *ini_path = "/tmp/igi1vm_gui_test.ini";
    write_text(ini_path, "[alpha]\ndescription = first section\n\n"
                         "[beta]\ndescription = second section\n\n"
                         "[gamma]\n");
    summary[0] = '\0';
    message[0] = '\0';
    /* The ini layer always provides the runtime section, so the file's own
     * three sections come out after it, exactly as --list-sections prints. */
    assert(igi1vm_gui_list_sections(ini_path, summary, sizeof summary, message,
                                    sizeof message) >= 3);
    assert(strstr(summary, "alpha - first section") != NULL);
    assert(strstr(summary, "beta - second section") != NULL);
    assert(strstr(summary, "gamma\n") != NULL);
    assert(igi1vm_gui_list_sections("/tmp/igi1vm_gui_no_such.ini", summary,
                                    sizeof summary, message,
                                    sizeof message) == -1);
    assert(strstr(message, "cannot read INI file") != NULL);

    printf("igi1vm GUI command tests passed\n");
    return 0;
}
