#define _DARWIN_C_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "igi1vm.h"

static int failures;

#define CHECK(condition, message)                                             \
    do {                                                                      \
        if (!(condition)) {                                                   \
            fprintf(stderr, "FAIL %s (line %d)\n", message, __LINE__);        \
            failures++;                                                       \
        } else {                                                              \
            printf("PASS %s\n", message);                                     \
        }                                                                     \
    } while (0)

static void write_bytes(const char *path, const void *data, size_t size)
{
    FILE *stream = fopen(path, "wb");
    if (stream == NULL) {
        fprintf(stderr, "cannot write %s\n", path);
        exit(2);
    }
    fwrite(data, 1, size, stream);
    fclose(stream);
}

static void write_text(const char *path, const char *text)
{
    write_bytes(path, text, strlen(text));
}

static void put_u32(uint8_t *bytes, size_t offset, uint32_t value)
{
    bytes[offset] = (uint8_t)value;
    bytes[offset + 1] = (uint8_t)(value >> 8);
    bytes[offset + 2] = (uint8_t)(value >> 16);
    bytes[offset + 3] = (uint8_t)(value >> 24);
}

static size_t make_image(uint8_t *buffer, const uint8_t *code, size_t code_size)
{
    memset(buffer, 0, 60);
    memcpy(buffer, "LOOP", 4);
    put_u32(buffer, 4, 8);
    put_u32(buffer, 8, 5);
    put_u32(buffer, 0x0C, 60);
    put_u32(buffer, 0x10, 60);
    put_u32(buffer, 0x1C, 60);
    put_u32(buffer, 0x20, 60);
    put_u32(buffer, 0x2C, 60);
    put_u32(buffer, 0x30, (uint32_t)code_size);
    memcpy(buffer + 60, code, code_size);
    return 60 + code_size;
}

static void expect_compile_failure(const char *name, const char *text,
                                   const char *needle)
{
    char source[128];
    char output[128];
    char error[512] = {0};
    snprintf(source, sizeof source, "/tmp/igi1vm_neg_%s.qas", name);
    snprintf(output, sizeof output, "/tmp/igi1vm_neg_%s.qvm", name);
    write_text(source, text);
    igi1vm_status status = igi1vm_compile(source, output, error, sizeof error);
    if (status == IGI1VM_OK || strstr(error, needle) == NULL) {
        fprintf(stderr, "FAIL compile-reject %s: status=%d error='%s'\n",
                name, (int)status, error);
        failures++;
    } else {
        printf("PASS compile-reject %s: %s\n", name, error);
    }
    remove(source);
    remove(output);
}

int main(void)
{
    if (igi1vm_init() != IGI1VM_OK) {
        fprintf(stderr, "init failed\n");
        return 2;
    }

    /* Authored valid programs. */
    const char *valid_scripts[] = {
        "PUSH 1234\nPUSH1\nADD\nPOP\nBRK\n",
        "PUSH0\nPUSH1\nSUB\nPUSH 2\nMUL\nPOP\nBRK\n",
        "PUSH 7\nPUSH 3\nXOR\nPUSH 1\nADD\nPOP\nBRK\n",
        "PUSH 10\nNOT\nNOT\nPOP\nBRK\n",
        "PUSH1\nMINUS\nINV\nPOP\nBRK\n",
        "PUSH 1234\nPUSH1\nADD\nBRK\n",
    };
    for (size_t index = 0; index < sizeof valid_scripts / sizeof valid_scripts[0];
         index++) {
        char source[128];
        char image[128];
        char error[512] = {0};
        snprintf(source, sizeof source, "/tmp/igi1vm_pos_%zu.qas", index);
        snprintf(image, sizeof image, "/tmp/igi1vm_pos_%zu.qvm", index);
        write_text(source, valid_scripts[index]);
        igi1vm_status compile = igi1vm_compile(source, image, error, sizeof error);
        igi1vm_status run = compile == IGI1VM_OK
                                ? igi1vm_run(image, error, sizeof error)
                                : compile;
        char message[128];
        snprintf(message, sizeof message, "valid script %zu compiles and runs", index);
        CHECK(compile == IGI1VM_OK && run == IGI1VM_OK, message);
        remove(source);
        remove(image);
    }

    /* Deliberately broken scripts and images. */
    expect_compile_failure("missing_operand", "PUSH\n", "requires an operand");
    expect_compile_failure("unknown_mnemonic", "NOT_AN_OPCODE\n", "unknown mnemonic");
    expect_compile_failure("unclosed_string", "PUSHS \"hello\n", "closed quoted string");
    expect_compile_failure("bad_label", "BRA @nowhere\n", "invalid label");
    expect_compile_failure("bad_call", "CALL (@nowhere)\n", "invalid label");
    /* An undefined symbolic label must come back as a clean assembler error;
       this path used to fault while the assembler cleaned up its label list. */
    expect_compile_failure("undefined_label", "BRA missing_label\n", "Unknown label");

    /* An output path inside a missing directory must come back as an I/O
       error: the recovered assembler and QSC compiler both faulted on the
       failed fopen of their output instead of reporting it. */
    {
        char directory_error[512] = {0};
        write_text("/tmp/igi1vm_neg_missing_dir.qas", "PUSH 1\nBRK\n");
        igi1vm_status compile_status = igi1vm_compile(
            "/tmp/igi1vm_neg_missing_dir.qas",
            "/tmp/igi1vm_missing_directory/out.qvm", directory_error,
            sizeof directory_error);
        CHECK(compile_status == IGI1VM_ERROR_IO &&
                  strstr(directory_error, "does not exist") != NULL,
              "assembler reports a missing output directory as an I/O error");
        remove("/tmp/igi1vm_neg_missing_dir.qas");
        memset(directory_error, 0, sizeof directory_error);
        write_text("/tmp/igi1vm_neg_missing_dir.qsc", "PUSH 1\nBRK\n");
        compile_status = igi1vm_compile_qsc(
            "/tmp/igi1vm_neg_missing_dir.qsc",
            "/tmp/igi1vm_missing_directory/out.qvm", directory_error,
            sizeof directory_error);
        CHECK(compile_status == IGI1VM_ERROR_IO &&
                  strstr(directory_error, "does not exist") != NULL,
              "QSC compiler reports a missing output directory as an I/O error");
        remove("/tmp/igi1vm_neg_missing_dir.qsc");
    }

    uint8_t buffer[1024];
    uint8_t error[512];
    char message[512];

    /* Truncated header. */
    memset(buffer, 0, sizeof buffer);
    memcpy(buffer, "LOOP", 4);
    write_bytes("/tmp/igi1vm_neg_truncated.qvm", buffer, 10);
    memset(error, 0, sizeof error);
    CHECK(igi1vm_run("/tmp/igi1vm_neg_truncated.qvm", (char *)error,
                     sizeof error) != IGI1VM_OK,
          "truncated QVM header is rejected");
    remove("/tmp/igi1vm_neg_truncated.qvm");

    /* Wrong magic. */
    uint8_t code_one[] = {0x00};
    size_t size = make_image(buffer, code_one, sizeof code_one);
    memcpy(buffer, "XXXX", 4);
    write_bytes("/tmp/igi1vm_neg_magic.qvm", buffer, size);
    memset(error, 0, sizeof error);
    CHECK(igi1vm_decompile("/tmp/igi1vm_neg_magic.qvm", "/tmp/igi1vm_neg_magic.qas",
                           0, (char *)error, sizeof error) != IGI1VM_OK,
          "wrong QVM magic is rejected");
    remove("/tmp/igi1vm_neg_magic.qvm");

    /* Code section outside the file. */
    make_image(buffer, code_one, sizeof code_one);
    put_u32(buffer, 0x30, 0x100000);
    write_bytes("/tmp/igi1vm_neg_offset.qvm", buffer, size);
    memset(error, 0, sizeof error);
    CHECK(igi1vm_run("/tmp/igi1vm_neg_offset.qvm", (char *)error,
                     sizeof error) != IGI1VM_OK,
          "out-of-range code section is rejected");
    remove("/tmp/igi1vm_neg_offset.qvm");

    /* Invalid opcode. */
    uint8_t bad_opcode[] = {0xFF, 0x00};
    size = make_image(buffer, bad_opcode, sizeof bad_opcode);
    write_bytes("/tmp/igi1vm_neg_opcode.qvm", buffer, size);
    memset(error, 0, sizeof error);
    CHECK(igi1vm_run("/tmp/igi1vm_neg_opcode.qvm", (char *)error,
                     sizeof error) != IGI1VM_OK,
          "invalid opcode is rejected before execution");
    remove("/tmp/igi1vm_neg_opcode.qvm");

    /* Truncated instruction operand. */
    uint8_t truncated_instruction[] = {0x02, 0x01};
    size = make_image(buffer, truncated_instruction, sizeof truncated_instruction);
    write_bytes("/tmp/igi1vm_neg_truncinstr.qvm", buffer, size);
    memset(error, 0, sizeof error);
    CHECK(igi1vm_run("/tmp/igi1vm_neg_truncinstr.qvm", (char *)error,
                     sizeof error) != IGI1VM_OK,
          "truncated instruction is rejected before execution");
    remove("/tmp/igi1vm_neg_truncinstr.qvm");

    /* Stack underflow. */
    uint8_t underflow[] = {0x12, 0x00};
    size = make_image(buffer, underflow, sizeof underflow);
    write_bytes("/tmp/igi1vm_neg_underflow.qvm", buffer, size);
    memset(error, 0, sizeof error);
    igi1vm_vm_snapshot snapshot;
    CHECK(igi1vm_run_snapshot("/tmp/igi1vm_neg_underflow.qvm", &snapshot,
                              (char *)error, sizeof error) != IGI1VM_OK
              && snapshot.error == 1,
          "stack underflow reports VM error 1");
    remove("/tmp/igi1vm_neg_underflow.qvm");

    /* Stack overflow. */
    uint8_t overflow[515];
    for (int index = 0; index < 513; index++)
        overflow[index] = 0x10;
    overflow[513] = 0x00;
    size = make_image(buffer, overflow, 514);
    write_bytes("/tmp/igi1vm_neg_overflow.qvm", buffer, size);
    memset(error, 0, sizeof error);
    CHECK(igi1vm_run_snapshot("/tmp/igi1vm_neg_overflow.qvm", &snapshot,
                              (char *)error, sizeof error) != IGI1VM_OK
              && snapshot.error == 2,
          "stack overflow reports VM error 2");
    remove("/tmp/igi1vm_neg_overflow.qvm");

    /* Bad string index. */
    uint8_t bad_string_index[] = {0x09, 0xC8, 0x00};
    size = make_image(buffer, bad_string_index, sizeof bad_string_index);
    write_bytes("/tmp/igi1vm_neg_stringindex.qvm", buffer, size);
    memset(error, 0, sizeof error);
    CHECK(igi1vm_run_snapshot("/tmp/igi1vm_neg_stringindex.qvm", &snapshot,
                              (char *)error, sizeof error) != IGI1VM_OK
              && snapshot.error == 15,
          "out-of-range string index reports VM error 15");
    remove("/tmp/igi1vm_neg_stringindex.qvm");

    /* Unsupported image version. */
    make_image(buffer, code_one, sizeof code_one);
    put_u32(buffer, 8, 9);
    write_bytes("/tmp/igi1vm_neg_version.qvm", buffer, size);
    memset(error, 0, sizeof error);
    CHECK(igi1vm_run("/tmp/igi1vm_neg_version.qvm", (char *)error,
                     sizeof error) != IGI1VM_OK,
          "unsupported QVM version is rejected");
    remove("/tmp/igi1vm_neg_version.qvm");

    /* String table outside the file. */
    make_image(buffer, code_one, sizeof code_one);
    put_u32(buffer, 0x1C, 0x100000);
    put_u32(buffer, 0x24, 12);
    write_bytes("/tmp/igi1vm_neg_table.qvm", buffer, size);
    memset(error, 0, sizeof error);
    CHECK(igi1vm_run("/tmp/igi1vm_neg_table.qvm", (char *)error,
                     sizeof error) != IGI1VM_OK,
          "out-of-range string table is rejected");
    remove("/tmp/igi1vm_neg_table.qvm");

    /* Branch target outside the code section. */
    uint8_t bad_branch[] = {0x14, 0x00, 0x00, 0x10, 0x00};
    size = make_image(buffer, bad_branch, sizeof bad_branch);
    write_bytes("/tmp/igi1vm_neg_branch.qvm", buffer, size);
    memset(error, 0, sizeof error);
    CHECK(igi1vm_run("/tmp/igi1vm_neg_branch.qvm", (char *)error,
                     sizeof error) != IGI1VM_OK,
          "out-of-range branch target is rejected");
    remove("/tmp/igi1vm_neg_branch.qvm");

    snprintf(message, sizeof message, "negative suite complete (%d failures)", failures);
    printf("%s\n", message);
    return failures == 0 ? 0 : 1;
}
