/*
 * Headless tests for the igi1vm GTK4 panel model (gui/gtk/panel_model.c):
 * opcode table filtering, the output log, the inspector naming/formatting
 * helpers and the explorer tree scan.  No GTK is required to run this test.
 *
 *   cc -std=c11 -Iinclude -Igui/gtk tests/test_gtk_panels.c \
 *      gui/gtk/panel_model.c -o build/test_gtk_panels
 *   ./build/test_gtk_panels
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <direct.h>
#include <io.h>
#define MKDIR(path) _mkdir(path)
#else
#include <sys/stat.h>
#include <unistd.h>
#define MKDIR(path) mkdir(path, 0755)
#endif

#include "panel_model.h"

static int checks_run = 0;
static int checks_failed = 0;

#define CHECK(condition, ...)                                                \
    do {                                                                     \
        checks_run++;                                                        \
        if (!(condition)) {                                                  \
            checks_failed++;                                                 \
            fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__);             \
            fprintf(stderr, __VA_ARGS__);                                    \
            fprintf(stderr, "\n");                                           \
        }                                                                    \
    } while (0)

static void test_opcode_table(void)
{
    size_t row_count = 0;
    const IgiOpcodeRow *rows = igi_opcode_table(&row_count);
    CHECK(rows != NULL, "opcode table is null");
    CHECK(row_count == IGI_OPCODE_ROW_COUNT, "row count %zu != %d",
          row_count, IGI_OPCODE_ROW_COUNT);
    CHECK(row_count == 49, "expected 49 opcodes, got %zu", row_count);
    CHECK(rows[0].code == 0x00, "first row code %d", rows[0].code);
    CHECK(strcmp(rows[0].mnemonic, "BRK") == 0, "first mnemonic %s",
          rows[0].mnemonic);
    CHECK(rows[2].code == 0x02 && strcmp(rows[2].mnemonic, "PUSH") == 0,
          "row 2 should be PUSH");
    CHECK(strstr(rows[2].handler, "0x004BE8F0") != NULL,
          "PUSH handler %s", rows[2].handler);
    CHECK(rows[48].code == 0x30 &&
              strcmp(rows[48].mnemonic, "ILLEGAL") == 0,
          "last row should be ILLEGAL 0x30, got 0x%02X %s", rows[48].code,
          rows[48].mnemonic);

    CHECK(igi_opcode_row_matches(&rows[0], NULL), "null filter must match");
    CHECK(igi_opcode_row_matches(&rows[0], ""), "empty filter must match");
    CHECK(igi_opcode_row_matches(&rows[0], "brk"), "mnemonic match");
    CHECK(igi_opcode_row_matches(&rows[2], "PUSHf") == 0,
          "PUSH must not match PUSHf");
    CHECK(igi_opcode_row_matches(&rows[5], "PUSHf"), "case-insensitive match");
    CHECK(igi_opcode_row_matches(&rows[2], "0x02"), "opcode hex match");
    CHECK(igi_opcode_row_matches(&rows[0], "0x004BEC80"),
          "handler address match");
    CHECK(igi_opcode_row_matches(&rows[2], "signed imm32"),
          "operand match");
    CHECK(igi_opcode_row_matches(&rows[0], "ends qvm_execute"),
          "notes match case-insensitively");
    CHECK(igi_opcode_row_matches(&rows[0], "zzz-no-such-opcode") == 0,
          "bogus filter must not match");

    size_t matching_brk = 0;
    for (size_t index = 0; index < row_count; index++) {
        if (igi_opcode_row_matches(&rows[index], "brk"))
            matching_brk++;
    }
    CHECK(matching_brk >= 1, "at least BRK matches its own mnemonic");
}

static void test_output_log(void)
{
    IgiOutputLog log;
    igi_output_log_init(&log);
    CHECK(log.count == 0, "fresh log must be empty");
    CHECK(log.next_sequence == 1, "first sequence is 1");

    igi_output_log_append(&log, IGI_OUTPUT_INFO, "first line");
    igi_output_log_append(&log, IGI_OUTPUT_ERROR, "second line");
    igi_output_log_append(&log, IGI_OUTPUT_SUCCESS, "third line");
    igi_output_log_append(&log, IGI_OUTPUT_WARN, "fourth line");
    CHECK(log.count == 4, "count %zu", log.count);
    CHECK(log.entries[0].sequence == 1 && log.entries[3].sequence == 4,
          "sequences %llu..%llu",
          (unsigned long long)log.entries[0].sequence,
          (unsigned long long)log.entries[3].sequence);
    CHECK(log.entries[1].level == IGI_OUTPUT_ERROR, "level not preserved");
    CHECK(strcmp(log.entries[2].text, "third line") == 0, "text %s",
          log.entries[2].text);

    char long_text[700];
    memset(long_text, 'x', sizeof(long_text) - 1);
    long_text[sizeof(long_text) - 1] = '\0';
    igi_output_log_append(&log, IGI_OUTPUT_INFO, long_text);
    CHECK(strlen(log.entries[4].text) == IGI_OUTPUT_TEXT_CHARS - 1,
          "long line must be truncated, got %zu",
          strlen(log.entries[4].text));

    igi_output_log_clear(&log);
    CHECK(log.count == 0, "clear must empty the log");
    igi_output_log_append(&log, IGI_OUTPUT_INFO, "after clear");
    CHECK(log.count == 1, "append after clear");
    CHECK(log.entries[0].sequence == 6,
          "sequence keeps counting after clear, got %llu",
          (unsigned long long)log.entries[0].sequence);

    igi_output_log_init(&log);
    for (int index = 0; index < IGI_OUTPUT_MAX_ENTRIES + 6; index++) {
        char text[32];
        snprintf(text, sizeof(text), "line-%d", index);
        igi_output_log_append(&log, IGI_OUTPUT_INFO, text);
    }
    CHECK(log.count == IGI_OUTPUT_MAX_ENTRIES,
          "log must cap at %d entries, got %zu", IGI_OUTPUT_MAX_ENTRIES,
          log.count);
    CHECK(log.entries[0].sequence == 7,
          "oldest kept sequence should be 7, got %llu",
          (unsigned long long)log.entries[0].sequence);
    CHECK(log.entries[log.count - 1].sequence ==
              IGI_OUTPUT_MAX_ENTRIES + 6,
          "newest sequence %llu",
          (unsigned long long)log.entries[log.count - 1].sequence);

    CHECK(strcmp(igi_output_level_name(IGI_OUTPUT_INFO), "info") == 0,
          "info level name");
    CHECK(strcmp(igi_output_level_name(IGI_OUTPUT_ERROR), "error") == 0,
          "error level name");
    CHECK(strcmp(igi_output_level_name(IGI_OUTPUT_WARN), "warn") == 0,
          "warn level name");
    CHECK(strcmp(igi_output_level_name(IGI_OUTPUT_SUCCESS), "ok") == 0,
          "success level name");
}

static void test_inspector_helpers(void)
{
    CHECK(strcmp(igi_stack_type_name(IGI_STACK_TYPE_INT), "INT") == 0,
          "INT type name");
    CHECK(strcmp(igi_stack_type_name(IGI_STACK_TYPE_REAL), "REAL") == 0,
          "REAL type name");
    CHECK(strcmp(igi_stack_type_name(IGI_STACK_TYPE_STRING), "STRING") == 0,
          "STRING type name");
    CHECK(strcmp(igi_stack_type_name(99), "UNKNOWN") == 0,
          "unknown type name");

    CHECK(strcmp(igi_vm_error_name(0), "no error") == 0, "error 0");
    CHECK(strcmp(igi_vm_error_name(1), "stack underflow") == 0, "error 1");
    CHECK(strcmp(igi_vm_error_name(5), "illegal instruction") == 0,
          "error 5");
    CHECK(strcmp(igi_vm_error_name(15), "index out of range") == 0,
          "error 15");
    CHECK(strcmp(igi_vm_error_name(4), "unknown error") == 0,
          "error 4 is unused in retail");

    CHECK(strcmp(igi_outcome_name(IGI_OUTCOME_NONE), "NOT RUN") == 0,
          "outcome none");
    CHECK(strcmp(igi_outcome_name(IGI_OUTCOME_STEPPED), "STEPPED") == 0,
          "outcome stepped");
    CHECK(strcmp(igi_outcome_name(IGI_OUTCOME_STOPPED), "STOPPED AT BRK") == 0,
          "outcome stopped");
    CHECK(strcmp(igi_outcome_name(IGI_OUTCOME_BUDGET), "PAUSED AT BUDGET") == 0,
          "outcome budget");
    CHECK(strcmp(igi_outcome_name(IGI_OUTCOME_ERROR), "ERROR") == 0,
          "outcome error");

    char text[64];
    igi_stack_cell_format(IGI_STACK_TYPE_INT, 42, text, sizeof(text));
    CHECK(strcmp(text, "42") == 0, "INT cell format %s", text);
    igi_stack_cell_format(IGI_STACK_TYPE_INT, -8, text, sizeof(text));
    CHECK(strcmp(text, "-8") == 0, "negative INT cell format %s", text);
    igi_stack_cell_format(IGI_STACK_TYPE_ADDRESS, 0x004A2C10, text,
                          sizeof(text));
    CHECK(strcmp(text, "4860944") == 0, "ADDRESS cell format %s", text);

    float real_value = 1.5f;
    int32_t real_bits = 0;
    memcpy(&real_bits, &real_value, sizeof(real_bits));
    igi_stack_cell_format(IGI_STACK_TYPE_REAL, real_bits, text, sizeof(text));
    CHECK(strcmp(text, "1.5") == 0, "REAL cell format %s", text);
    real_value = -0.25f;
    memcpy(&real_bits, &real_value, sizeof(real_bits));
    igi_stack_cell_format(IGI_STACK_TYPE_REAL, real_bits, text, sizeof(text));
    CHECK(strcmp(text, "-0.25") == 0, "negative REAL cell format %s", text);
}

static void write_text_file(const char *path, const char *text)
{
    FILE *file = fopen(path, "wb");
    if (file == NULL) {
        perror(path);
        return;
    }
    fputs(text, file);
    fclose(file);
}

static void test_explorer_model(void)
{
    char root_template[] = "/tmp/igi-gtk-panels-XXXXXX";
#ifdef _WIN32
    /* The explorer model is POSIX-scanned on the macOS build; on Windows
       the same tree is still created under the temp directory. */
    char *root = root_template;
    MKDIR(root);
#else
    char *root = mkdtemp(root_template);
    CHECK(root != NULL, "mkdtemp failed");
    if (root == NULL)
        return;
#endif

    char path[IGI_EXPLORER_PATH_CHARS];
    snprintf(path, sizeof(path), "%s/a.qsc", root);
    write_text_file(path, "// a");
    snprintf(path, sizeof(path), "%s/b.qvm", root);
    write_text_file(path, "LOOP");
    snprintf(path, sizeof(path), "%s/.hidden", root);
    write_text_file(path, "hidden");
    snprintf(path, sizeof(path), "%s/sub", root);
    MKDIR(path);
    snprintf(path, sizeof(path), "%s/sub/inner.qvm", root);
    write_text_file(path, "LOOP");
    snprintf(path, sizeof(path), "%s/.hiddendir", root);
    MKDIR(path);

    IgiExplorerModel model;
    igi_explorer_model_init(&model);
    igi_explorer_model_set_root(&model, root);

    CHECK(model.entry_count == 3, "root entries %zu (expected 3)",
          model.entry_count);
    CHECK(model.entries[0].is_directory &&
              strcmp(model.entries[0].name, "sub") == 0,
          "directories must sort first, got %s", model.entries[0].name);
    CHECK(!model.entries[1].is_directory &&
              strcmp(model.entries[1].name, "a.qsc") == 0,
          "then files alphabetically, got %s", model.entries[1].name);
    CHECK(strcmp(model.entries[2].name, "b.qvm") == 0,
          "second file %s", model.entries[2].name);
    CHECK(model.entries[0].depth == 0 && model.entries[1].depth == 0,
          "root depth must be 0");
    CHECK(!model.entries[0].expanded, "new directories start collapsed");

    CHECK(igi_explorer_model_toggle(&model, 1) == 0,
          "toggling a file must do nothing");
    CHECK(model.entry_count == 3, "file toggle must not rescan");

    CHECK(igi_explorer_model_toggle(&model, 0) == 1,
          "toggle must expand the directory");
    CHECK(model.entry_count == 4, "expanded entries %zu", model.entry_count);
    CHECK(model.entries[0].expanded, "directory must report expanded");
    CHECK(strcmp(model.entries[1].name, "inner.qvm") == 0 &&
              model.entries[1].depth == 1,
          "child must follow its parent at depth 1, got %s depth %d",
          model.entries[1].name, model.entries[1].depth);
    CHECK(igi_explorer_model_is_expanded(&model, model.entries[0].path),
          "expanded path must be remembered");

    CHECK(igi_explorer_model_toggle(&model, 0) == 1,
          "toggle must collapse the directory");
    CHECK(model.entry_count == 3, "collapsed entries %zu", model.entry_count);
    CHECK(!igi_explorer_model_is_expanded(&model, model.entries[0].path),
          "collapsed path must be forgotten");

    igi_explorer_model_set_root(&model, "/nonexistent-igi-path-xyz");
    CHECK(model.entry_count == 0, "missing root must list nothing");

    /* Re-rooting drops the previous expansion state. */
    igi_explorer_model_set_root(&model, root);
    CHECK(model.entry_count == 3, "re-root entries %zu", model.entry_count);
    CHECK(igi_explorer_model_toggle(&model, 0) == 1, "expand on rereoot");
    igi_explorer_model_set_root(&model, root);
    CHECK(model.entry_count == 3, "fresh root must start collapsed, got %zu",
          model.entry_count);
}

int main(void)
{
    test_opcode_table();
    test_output_log();
    test_inspector_helpers();
    test_explorer_model();
    printf("gtk panel model tests: %d checks, %d failure(s)\n", checks_run,
           checks_failed);
    return checks_failed == 0 ? 0 : 1;
}
