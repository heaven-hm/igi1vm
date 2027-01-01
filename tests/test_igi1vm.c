#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include "igi1vm.h"
#include "igi1vm_internal.h"

static void write_text(const char *path, const char *text)
{
    FILE *stream = fopen(path, "wb");
    assert(stream != NULL);
    fwrite(text, 1, strlen(text), stream);
    fclose(stream);
}

static unsigned char *read_bytes(const char *path, size_t *length)
{
    int handle = open(path, O_RDONLY);
    assert(handle >= 0);
    unsigned char *bytes = (unsigned char *)malloc(1u << 20);
    assert(bytes != NULL);
    ssize_t got = read(handle, bytes, 1u << 20);
    close(handle);
    assert(got >= 0);
    *length = (size_t)got;
    return bytes;
}

int main(void)
{
    char error[512];
    const char *source_path = "/tmp/igi1vm_test_source.qas";
    const char *binary_path = "/tmp/igi1vm_test_image.qvm";
    const char *round_path = "/tmp/igi1vm_test_round.qas";
    const char *second_path = "/tmp/igi1vm_test_second.qvm";

    assert(igi1vm_version() != NULL);
    assert(strlen(igi1vm_version()) > 0);
    assert(strstr(igi1vm_banner(), "Project I.G.I.") != NULL);
    assert(igi1vm_init() == IGI1VM_OK);

    /* Assemble, disassemble and re-assemble a minimal program. */
    write_text(source_path, "PUSH 1234\nPUSH1\nADD\nPOP\nBRK\n");
    assert(igi1vm_compile(source_path, binary_path, error, sizeof error) == IGI1VM_OK);
    assert(igi1vm_decompile(binary_path, round_path, 0, error, sizeof error) == IGI1VM_OK);
    assert(igi1vm_compile(round_path, second_path, error, sizeof error) == IGI1VM_OK);

    size_t first_length = 0, second_length = 0;
    unsigned char *first = read_bytes(binary_path, &first_length);
    unsigned char *second = read_bytes(second_path, &second_length);
    assert(first_length == second_length);
    assert(memcmp(first, second, first_length) == 0);
    free(first);
    free(second);

    /* The minimal program runs to completion through the recovered VM. */
    assert(igi1vm_run(binary_path, error, sizeof error) == IGI1VM_OK);

    /* A script CALL is answered by the sandbox host's labelled test stub. */
    write_text(source_path, "PUSHIIB    SandboxTestStub\nCALL       ()\nPOP\nBRK\n");
    assert(igi1vm_compile(source_path, binary_path, error, sizeof error) == IGI1VM_OK);
    assert(igi1vm_run(binary_path, error, sizeof error) == IGI1VM_OK);
    assert(igi1vm_script_native_call_count() == 1);
    assert(strcmp(igi1vm_script_runtime_mode(), "stub") == 0);

    /* The single-file INI drives sections and ${IGI_GAME_PATH} expansion. */
    const char *ini_path = "/tmp/igi1vm_test_config.ini";
    write_text(ini_path,
               "[runtime]\n"
               "mode = stub\n"
               "\n"
               "[weapon]\n"
               "mode = stub\n"
               "script = ${IGI_GAME_PATH}/WEAPONS/weaponconfig.qvm\n"
               "description = test section\n");
    assert(igi1vm_ini_load(ini_path) == 1);
    assert(igi1vm_ini_has_section("weapon"));
    assert(strcmp(igi1vm_ini_get("weapon", "mode"), "stub") == 0);
    setenv("IGI_GAME_PATH", "/games/igi", 1);
    char expanded[256];
    igi1vm_ini_expand(igi1vm_ini_get("weapon", "script"), NULL, expanded,
                      sizeof expanded);
    assert(strcmp(expanded, "/games/igi/WEAPONS/weaponconfig.qvm") == 0);

    /* Inspection reports the image header. */
    assert(igi1vm_inspect(binary_path, error, sizeof error) == IGI1VM_OK);

    /* A live session pauses after every instruction and exposes the stack. */
    write_text(source_path, "PUSH 1234\nPUSH1\nADD\nBRK\n");
    assert(igi1vm_compile(source_path, binary_path, error, sizeof error) == IGI1VM_OK);
    igi1vm_vm *session = NULL;
    igi1vm_vm_snapshot snapshot;
    assert(igi1vm_vm_open(binary_path, &session, error, sizeof error) == IGI1VM_OK);
    assert(igi1vm_vm_read_snapshot(session, &snapshot, error, sizeof error) == IGI1VM_OK);
    assert(snapshot.pc == 0 && snapshot.sp == snapshot.stack_size);
    assert(snapshot.stack_depth == 0 && snapshot.stop == 0 && snapshot.error == 0);
    assert(igi1vm_vm_instruction_count(session) == 0);
    assert(igi1vm_vm_step(session, &snapshot, error, sizeof error) == IGI1VM_OK);
    assert(snapshot.stack_depth == 1 && snapshot.stack_values[0] == 1234);
    assert(snapshot.stack_types[0] == 1 && snapshot.pc > 0);
    assert(igi1vm_vm_instruction_count(session) == 1);
    assert(igi1vm_vm_step(session, &snapshot, error, sizeof error) == IGI1VM_OK);
    assert(igi1vm_vm_step(session, &snapshot, error, sizeof error) == IGI1VM_OK);
    assert(snapshot.stack_depth == 1 && snapshot.stack_values[0] == 1235);
    assert(igi1vm_vm_step(session, &snapshot, error, sizeof error) == IGI1VM_OK);
    assert(snapshot.stop != 0 && snapshot.error == 0);
    assert(igi1vm_vm_instruction_count(session) == 4);
    /* Stepping a machine that already stopped at BRK changes nothing. */
    assert(igi1vm_vm_step(session, &snapshot, error, sizeof error) == IGI1VM_ERROR_ARGUMENT);
    assert(igi1vm_vm_instruction_count(session) == 4);
    igi1vm_vm_close(session);

    /* A run budget pauses before BRK and leaves the session runnable. */
    assert(igi1vm_vm_open(binary_path, &session, error, sizeof error) == IGI1VM_OK);
    assert(igi1vm_vm_run(session, &snapshot, 2, error, sizeof error) == IGI1VM_OK);
    assert(snapshot.stop == 0 && igi1vm_vm_instruction_count(session) == 2);
    assert(igi1vm_vm_run(session, &snapshot, 0, error, sizeof error) == IGI1VM_OK);
    assert(snapshot.stop != 0 && igi1vm_vm_instruction_count(session) == 4);
    igi1vm_vm_close(session);

    /* A VM error reports its code and leaves the snapshot in the error state. */
    write_text(source_path, "PUSH 1\nJSR\n");
    const char *illegal_path = "/tmp/igi1vm_test_illegal.qvm";
    assert(igi1vm_compile(source_path, illegal_path, error, sizeof error) == IGI1VM_OK);
    assert(igi1vm_vm_open(illegal_path, &session, error, sizeof error) == IGI1VM_OK);
    assert(igi1vm_vm_step(session, &snapshot, error, sizeof error) == IGI1VM_OK);
    assert(igi1vm_vm_step(session, &snapshot, error, sizeof error) == IGI1VM_ERROR_RUN);
    assert(snapshot.error == 5 && snapshot.error_pc == snapshot.pc);
    assert(igi1vm_vm_step(session, &snapshot, error, sizeof error) == IGI1VM_ERROR_RUN);
    igi1vm_vm_close(session);

    /* Another command resets the guest heap, which invalidates a live session. */
    assert(igi1vm_vm_open(binary_path, &session, error, sizeof error) == IGI1VM_OK);
    assert(igi1vm_run(binary_path, error, sizeof error) == IGI1VM_OK);
    assert(igi1vm_vm_step(session, &snapshot, error, sizeof error) == IGI1VM_ERROR_ARGUMENT);
    igi1vm_vm_close(session);

    assert(igi1vm_vm_open("/tmp/igi1vm_does_not_exist.qvm", &session,
                          error, sizeof error) != IGI1VM_OK);
    assert(session == NULL);

    /* Invalid input is rejected rather than crashing. */
    assert(igi1vm_compile("/tmp/igi1vm_does_not_exist.qas", NULL,
                          error, sizeof error) != IGI1VM_OK);
    write_text(source_path, "NOT_AN_OPCODE\n");
    assert(igi1vm_compile(source_path, binary_path, error, sizeof error) != IGI1VM_OK);

    printf("igi1vm unit tests passed (version %s)\n", igi1vm_version());
    return 0;
}
