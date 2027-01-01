/*
 * QVM -> QSC decompiler tests.
 *
 * Golden output is the text the web QSC/QVM editor (qvm_native decompile)
 * produces for the same images; the round-trip cases compile QSC with the
 * recovered QscGen_Compile (the game's own lexer, parser and assembly writer)
 * and the recovered QvmAsm_Assemble.
 */
#define _DARWIN_C_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "igi1vm.h"
#include "igi1vm_internal.h"
#include "igi1vm_qsc.h"

static int failures;
static int checks;

#define CHECK(condition, message)                                             \
    do {                                                                      \
        checks++;                                                             \
        if (condition) {                                                      \
            printf("PASS %s\n", message);                                     \
        } else {                                                              \
            printf("FAIL %s (line %d)\n", message, __LINE__);                 \
            failures++;                                                       \
        }                                                                     \
    } while (0)

static void write_text(const char *path, const char *text)
{
    FILE *stream = fopen(path, "wb");
    if (stream == NULL) {
        fprintf(stderr, "cannot write %s\n", path);
        exit(2);
    }
    fwrite(text, 1, strlen(text), stream);
    fclose(stream);
}

static char *read_text(const char *path)
{
    FILE *stream = fopen(path, "rb");
    if (stream == NULL)
        return NULL;
    fseek(stream, 0, SEEK_END);
    long size = ftell(stream);
    rewind(stream);
    char *text = (char *)malloc((size_t)size + 1);
    if (text == NULL) {
        fclose(stream);
        return NULL;
    }
    size_t got = fread(text, 1, (size_t)size, stream);
    fclose(stream);
    text[got] = '\0';
    return text;
}

static uint8_t *read_bytes(const char *path, size_t *length)
{
    FILE *stream = fopen(path, "rb");
    if (stream == NULL)
        return NULL;
    fseek(stream, 0, SEEK_END);
    long size = ftell(stream);
    rewind(stream);
    uint8_t *bytes = (uint8_t *)malloc((size_t)size);
    if (bytes == NULL) {
        fclose(stream);
        return NULL;
    }
    *length = fread(bytes, 1, (size_t)size, stream);
    fclose(stream);
    return bytes;
}

static uint32_t read_u32le(const uint8_t *bytes)
{
    return (uint32_t)bytes[0] | ((uint32_t)bytes[1] << 8) |
           ((uint32_t)bytes[2] << 16) | ((uint32_t)bytes[3] << 24);
}

typedef struct roundtrip_case {
    const char *name;
    const char *source;
} roundtrip_case;

static void roundtrip(const roundtrip_case *cases, size_t count)
{
    for (size_t index = 0; index < count; index++) {
        char name[128];
        char source_path[256];
        char first_qvm[256];
        char qsc_path[256];
        char second_qvm[256];
        char second_qsc[256];
        char error[512] = "";
        snprintf(name, sizeof name, "roundtrip %s", cases[index].name);
        snprintf(source_path, sizeof source_path, "/tmp/igi1vm_qsc_source_%zu.qsc", index);
        snprintf(first_qvm, sizeof first_qvm, "/tmp/igi1vm_qsc_first_%zu.qvm", index);
        snprintf(qsc_path, sizeof qsc_path, "/tmp/igi1vm_qsc_source_%zu_round.qsc", index);
        snprintf(second_qvm, sizeof second_qvm, "/tmp/igi1vm_qsc_second_%zu.qvm", index);
        snprintf(second_qsc, sizeof second_qsc, "/tmp/igi1vm_qsc_second_%zu.qsc", index);
        write_text(source_path, cases[index].source);
        igi1vm_status compiled =
            igi1vm_compile_qsc(source_path, first_qvm, error, sizeof error);
        CHECK(compiled == IGI1VM_OK, name);
        if (compiled != IGI1VM_OK) {
            fprintf(stderr, "  compile error: %s\n", error);
            continue;
        }
        igi1vm_status decompiled =
            igi1vm_decompile_qsc(first_qvm, qsc_path, error, sizeof error);
        CHECK(decompiled == IGI1VM_OK, "decompile after compile");
        if (decompiled != IGI1VM_OK) {
            fprintf(stderr, "  decompile error: %s\n", error);
            continue;
        }
        char *decompiled_text = read_text(qsc_path);
        CHECK(decompiled_text != NULL &&
                  qsc_source_parses(decompiled_text, strlen(decompiled_text),
                                    error, sizeof error),
              "decompiled source parses as QSC");
        igi1vm_status recompiled =
            igi1vm_compile_qsc(qsc_path, second_qvm, error, sizeof error);
        CHECK(recompiled == IGI1VM_OK, "recompile decompiled source");
        if (recompiled != IGI1VM_OK) {
            fprintf(stderr, "  recompile error: %s\n", error);
            free(decompiled_text);
            continue;
        }
        size_t first_length = 0, second_length = 0;
        uint8_t *first = read_bytes(first_qvm, &first_length);
        uint8_t *second = read_bytes(second_qvm, &second_length);
        CHECK(first_length == second_length &&
                  memcmp(first, second, first_length) == 0,
              "QSC round trip preserves the QVM image");
        qvm_image first_image, second_image;
        CHECK(qvm_image_parse(first, first_length, &first_image, error,
                              sizeof error) &&
                  qvm_image_parse(second, second_length, &second_image, error,
                                  sizeof error),
              "round-trip images parse");
        CHECK(qvm_images_equivalent(&first_image, &second_image, error,
                                    sizeof error),
              "round-trip images are semantically equivalent");
        qvm_image_free(&first_image);
        qvm_image_free(&second_image);
        free(first);
        free(second);
        igi1vm_status twice =
            igi1vm_decompile_qsc(second_qvm, second_qsc, error, sizeof error);
        char *again = twice == IGI1VM_OK ? read_text(second_qsc) : NULL;
        CHECK(again != NULL && strcmp(again, decompiled_text) == 0,
              "decompiled source is stable across round trips");
        free(again);
        free(decompiled_text);
        remove(source_path);
        remove(first_qvm);
        remove(qsc_path);
        remove(second_qvm);
        remove(second_qsc);
    }
}

int main(void)
{
    char error[512] = "";
    if (igi1vm_init() != IGI1VM_OK) {
        fprintf(stderr, "igi1vm_init failed\n");
        return 2;
    }

    /* Golden output: the same image decompiled by the web editor. */
    const char *golden_source =
        "a = 1 + 2 * 3;\n"
        "b = (a << 2) | 4;\n"
        "c = !a && b != 0;\n"
        "Foo(\"hello\", 2001, 3.5);\n"
        "if (a == 1) { Foo(2); if (b) { Bar(3); } } else { Baz(4); }\n"
        "while (a < 5) { a = a + 1; }\n"
        "Task_New(2001, \"HumanSoldier\", FALSE, -1);\n";
    const char *golden_expected =
        "a = (1 + (2 * 3));\n"
        "b = ((a << 2) | 4);\n"
        "c = (!a && (b != 0));\n"
        "Foo(\"hello\", 2001, 3.5);\n"
        "if(a == 1)\n"
        "{\n"
        "\tFoo(2);\n"
        "\tif(b)\n"
        "\t{\n"
        "\t\tBar(3);\n"
        "\t}\n"
        "}\n"
        "else\n"
        "{\n"
        "\tBaz(4);\n"
        "}\n"
        "while(a < 5)\n"
        "{\n"
        "\ta = (a + 1);\n"
        "}\n"
        "Task_New(2001, \"HumanSoldier\", FALSE, -1);\n";
    write_text("/tmp/igi1vm_golden.qsc", golden_source);
    CHECK(igi1vm_compile_qsc("/tmp/igi1vm_golden.qsc", "/tmp/igi1vm_golden.qvm",
                             error, sizeof error) == IGI1VM_OK,
          "golden source compiles");
    CHECK(igi1vm_decompile_qsc("/tmp/igi1vm_golden.qvm", "/tmp/igi1vm_golden.rt.qsc",
                               error, sizeof error) == IGI1VM_OK,
          "golden image decompiles");
    char *golden_text = read_text("/tmp/igi1vm_golden.rt.qsc");
    CHECK(golden_text != NULL && strcmp(golden_text, golden_expected) == 0,
          "golden QSC matches the web editor output");
    free(golden_text);
    remove("/tmp/igi1vm_golden.qsc");
    remove("/tmp/igi1vm_golden.qvm");
    remove("/tmp/igi1vm_golden.rt.qsc");

    /* QSC round trips through the QSC compiler and recovered assembler. */
    const roundtrip_case cases[] = {
        { "task call",
          "Task_New(2001, \"HumanSoldier\", \"\", 126893824.0, -38029724.0, "
          "175332848.0, 3.1400001049041748, \"013_01_1\", 1, 6, 5);\n" },
        { "nested calls",
          "Task_New(1, \"AIGraph\", \"\", 52730.5, 197655.7, 61505.2, FALSE, 1, "
          "100, 0, 1, 2.0, 3.0, 0.3, 1, FALSE, 0.05, "
          "Task_New(1504, \"PatrolPath\", \"\", "
          "Task_New(-1, \"PatrolPathCommand\", \"End script\", 6, -1), "
          "Task_New(1505, \"HumanSoldier\", \"\", 22683652.0, -60990340.0, "
          "174936032.0, 0, \"000_01_1\", 1, 0, -1, "
          "Task_New(1506, \"HumanAI\", \"\", \"AITYPE_PATROL_AK\", 1))));\n" },
        { "operators",
          "a = 1 + 2 * 3; b = (a << 2) | 4; c = !a && b != 0;\n"
          "d = ~a; e = a - b; f = a / b; g = a >> 1; h = a & b; i = a ^ b;\n"
          "j = a || b; k = a <= b; l = a >= b; m = a > b; n = a < b;\n" },
        { "control flow",
          "if (a == 1) { Foo(2); if (b) { Bar(3); } } else { Baz(4); }\n"
          "while (a < 5) { a = a + 1; }\n" },
        { "strings and numbers",
          "Task_New(-1, \"C:\\\\missions\\\\test\", \"a\\\"b\", FALSE, "
          "-2147483648);\n" },
        { "immediate widths",
          "Foo(0, 1, -1, 127, 128, 255, 32767, 65536, 2147483647, "
          "-2147483648);\n" },
        { "float extremes",
          "Foo(0.00001, 181059296.0, -3.14159274, 0.75, "
          "0.00000000000000000000000000000000000000000000140129846);\n" },
        { "empty program", "" },
    };
    roundtrip(cases, sizeof cases / sizeof cases[0]);

    /* Semantic comparison folds compact immediate encodings. */
    write_text("/tmp/igi1vm_eq_a.qas", "PUSH 0\nPUSH 1\nADD\nPOP\nBRK\n");
    write_text("/tmp/igi1vm_eq_b.qas", "PUSH0\nPUSH1\nADD\nPOP\nBRK\n");
    write_text("/tmp/igi1vm_eq_c.qas", "PUSH0\nPUSH1\nSUB\nPOP\nBRK\n");
    CHECK(igi1vm_compile("/tmp/igi1vm_eq_a.qas", "/tmp/igi1vm_eq_a.qvm", error,
                         sizeof error) == IGI1VM_OK &&
              igi1vm_compile("/tmp/igi1vm_eq_b.qas", "/tmp/igi1vm_eq_b.qvm",
                             error, sizeof error) == IGI1VM_OK &&
              igi1vm_compile("/tmp/igi1vm_eq_c.qas", "/tmp/igi1vm_eq_c.qvm",
                             error, sizeof error) == IGI1VM_OK,
          "comparison fixtures compile");
    size_t length_a = 0, length_b = 0, length_c = 0;
    uint8_t *bytes_a = read_bytes("/tmp/igi1vm_eq_a.qvm", &length_a);
    uint8_t *bytes_b = read_bytes("/tmp/igi1vm_eq_b.qvm", &length_b);
    uint8_t *bytes_c = read_bytes("/tmp/igi1vm_eq_c.qvm", &length_c);
    qvm_image image_a, image_b, image_c;
    CHECK(qvm_image_parse(bytes_a, length_a, &image_a, error, sizeof error) &&
              qvm_image_parse(bytes_b, length_b, &image_b, error, sizeof error) &&
              qvm_image_parse(bytes_c, length_c, &image_c, error, sizeof error),
          "comparison fixtures parse");
    CHECK(qvm_images_equivalent(&image_a, &image_b, error, sizeof error),
          "compact PUSH encodings compare equal");
    CHECK(!qvm_images_equivalent(&image_a, &image_c, error, sizeof error),
          "different opcodes compare unequal");
    qvm_image_free(&image_a);
    qvm_image_free(&image_b);
    qvm_image_free(&image_c);
    free(bytes_a);
    free(bytes_b);
    free(bytes_c);

    /* Invalid inputs are rejected with a diagnostic. */
    CHECK(igi1vm_decompile_qsc("/tmp/igi1vm_missing.qvm", NULL, error,
                               sizeof error) != IGI1VM_OK &&
              error[0] != '\0',
          "missing image is rejected");
    write_text("/tmp/igi1vm_bad_header.qvm", "LOOP");
    CHECK(igi1vm_decompile_qsc("/tmp/igi1vm_bad_header.qvm", NULL, error,
                               sizeof error) == IGI1VM_ERROR_DECOMPILE &&
              strstr(error, "File too small") != NULL,
          "truncated QVM is rejected");
    write_text("/tmp/igi1vm_bad_signature.qvm",
               "LOOPLOOPLOOPLOOPLOOPLOOPLOOPLOOPLOOPLOOPLOOPLOOPLOOPLOOPLOOP");
    CHECK(igi1vm_decompile_qsc("/tmp/igi1vm_bad_signature.qvm", NULL, error,
                               sizeof error) == IGI1VM_ERROR_DECOMPILE,
          "invalid signature is rejected");

    write_text("/tmp/igi1vm_bad_call.qas", "PUSHIIB X\nCALL ()\nPOP\nBRK\n");
    CHECK(igi1vm_compile("/tmp/igi1vm_bad_call.qas", "/tmp/igi1vm_bad_call.qvm",
                         error, sizeof error) == IGI1VM_OK,
          "CALL without skip BRA fixture assembles");
    CHECK(igi1vm_decompile_qsc("/tmp/igi1vm_bad_call.qvm", NULL, error,
                               sizeof error) == IGI1VM_ERROR_DECOMPILE &&
              strstr(error, "skip BRA") != NULL,
          "CALL without skip BRA is rejected");

    write_text("/tmp/igi1vm_bad_opcode.qas", "PUSHIIB X\nPOP\nBRK\n");
    CHECK(igi1vm_compile("/tmp/igi1vm_bad_opcode.qas", "/tmp/igi1vm_bad_opcode.qvm",
                         error, sizeof error) == IGI1VM_OK,
          "opcode mutation fixture assembles");
    size_t mutated_length = 0;
    uint8_t *mutated =
        read_bytes("/tmp/igi1vm_bad_opcode.qvm", &mutated_length);
    uint32_t code_offset = read_u32le(mutated + 0x2c);
    mutated[code_offset] = 0x2f; /* BLK: parse accepts, the walk rejects it */
    FILE *mutated_stream = fopen("/tmp/igi1vm_bad_opcode_mutated.qvm", "wb");
    fwrite(mutated, 1, mutated_length, mutated_stream);
    fclose(mutated_stream);
    free(mutated);
    CHECK(igi1vm_decompile_qsc("/tmp/igi1vm_bad_opcode_mutated.qvm", NULL, error,
                               sizeof error) == IGI1VM_ERROR_DECOMPILE &&
              strstr(error, "Unsupported opcode") != NULL,
          "unsupported opcode is rejected");

    write_text("/tmp/igi1vm_bad_source.qsc", "Foo(;\n");
    CHECK(igi1vm_compile_qsc("/tmp/igi1vm_bad_source.qsc", NULL, error,
                             sizeof error) == IGI1VM_ERROR_COMPILE &&
              error[0] != '\0',
          "invalid QSC source is rejected");

    CHECK(qsc_source_parses(golden_source, strlen(golden_source), error,
                            sizeof error),
          "QSC parser accepts the golden source");
    CHECK(!qsc_source_parses("Foo(;", 5, error, sizeof error) &&
              error[0] != '\0',
          "QSC parser rejects malformed source");

    remove("/tmp/igi1vm_bad_header.qvm");
    remove("/tmp/igi1vm_bad_signature.qvm");
    remove("/tmp/igi1vm_bad_call.qas");
    remove("/tmp/igi1vm_bad_call.qvm");
    remove("/tmp/igi1vm_bad_opcode.qas");
    remove("/tmp/igi1vm_bad_opcode.qvm");
    remove("/tmp/igi1vm_bad_opcode_mutated.qvm");
    remove("/tmp/igi1vm_bad_source.qsc");
    remove("/tmp/igi1vm_eq_a.qas");
    remove("/tmp/igi1vm_eq_b.qas");
    remove("/tmp/igi1vm_eq_c.qas");
    remove("/tmp/igi1vm_eq_a.qvm");
    remove("/tmp/igi1vm_eq_b.qvm");
    remove("/tmp/igi1vm_eq_c.qvm");

    printf("QSC decompiler tests: %d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
