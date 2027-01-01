#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include "igi1vm.h"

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

    /* Floats are written in the only fixed-point form the assembler's number
       grammar accepts, at enough precision to rebuild the identical 32-bit
       value.  These are the shapes that broke a "%g"-style disassembly:
       a small value, a large value with no fraction, a negative value and the
       smallest single-precision denormal. */
    write_text(source_path,
               "PUSHF 0.00001\nBRK\nPUSHF 181059296.0\nBRK\n"
               "PUSHF -3.14159274\nBRK\nPUSHF 0.75\nBRK\n"
               "PUSHF 0.00000000000000000000000000000000000000000000140129846\nBRK\n");
    assert(igi1vm_compile(source_path, binary_path, error, sizeof error) == IGI1VM_OK);
    assert(igi1vm_decompile(binary_path, round_path, 0, error, sizeof error) == IGI1VM_OK);
    assert(igi1vm_compile(round_path, second_path, error, sizeof error) == IGI1VM_OK);
    first = read_bytes(binary_path, &first_length);
    second = read_bytes(second_path, &second_length);
    assert(first_length == second_length);
    assert(memcmp(first, second, first_length) == 0);
    free(first);
    free(second);

    /* A symbolic label (which the disassembler never writes but the assembler
       accepts) resolves to the instruction that follows the branch. */
    write_text(source_path, "PUSH 1\nBRA done\nBRK\ndone:\nBRK\n");
    assert(igi1vm_compile(source_path, binary_path, error, sizeof error) == IGI1VM_OK);
    assert(igi1vm_run(binary_path, error, sizeof error) == IGI1VM_OK);

    /* Inspection reports the image header. */
    assert(igi1vm_inspect(binary_path, error, sizeof error) == IGI1VM_OK);

    /* Invalid input is rejected rather than crashing. */
    assert(igi1vm_compile("/tmp/igi1vm_does_not_exist.qas", NULL,
                          error, sizeof error) != IGI1VM_OK);
    write_text(source_path, "NOT_AN_OPCODE\n");
    assert(igi1vm_compile(source_path, binary_path, error, sizeof error) != IGI1VM_OK);

    printf("igi1vm unit tests passed (version %s)\n", igi1vm_version());
    return 0;
}
