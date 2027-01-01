/*
 * igi1vm GUI model test: assemble -> open -> disassemble -> round-trip -> run
 * through the same gui/model.cp the GUI window calls.  No window is opened, so
 * this runs on a headless machine.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cplus/cplus.h"
#include "stdlib/error.hp"

#include "model.hp"

static int failures = 0;

static void check(const char *what, int condition)
{
    if (condition)
        printf("  ok   %s\n", what);
    else {
        printf("  FAIL %s\n", what);
        failures++;
    }
}

static int write_script(const char *path, const char *text)
{
    FILE *stream = fopen(path, "wb");
    int written = 0;
    if (stream != NULL) {
        written = fputs(text, stream) >= 0;
        fclose(stream);
    }
    return written;
}

static void set_settings_path(const char *path)
{
#ifdef _WIN32
    _putenv_s("IGI1VM_INI", path);
#else
    setenv("IGI1VM_INI", path, 1);
#endif
}

static int count_occurrences(const char *text, const char *needle)
{
    int count = 0;
    while (text != NULL) {
        const char *found = strstr(text, needle);
        if (found == NULL)
            break;
        count++;
        text = found + strlen(needle);
    }
    return count;
}

int main(void)
{
    static GuiModel model;
    const char *qas_path = "/tmp/igi1vm-gui-test.qas";
    const char *qvm_path = "/tmp/igi1vm-gui-test.qvm";
    const char *settings_path = "/tmp/igi1vm-gui-test.ini";

    remove(settings_path);
    set_settings_path(settings_path);
    gui_model_init(&model);
    check("default theme dark", model.theme == GUI_THEME_DARK);
    check("script written", write_script(qas_path, "PUSH 1234\nPUSH1\nADD\nBRK\n"));

    gui_model_set_paths(&model, qvm_path, qas_path);
    check("assemble .qas", gui_model_assemble(&model) == GUI_OK);
    check("image present", model.has_image == 1);
    check("four instructions", model.image_info.instruction_count == 4);

    check("open .qvm", gui_model_open_qvm(&model, qvm_path) == GUI_OK);
    check("disassembly rows", model.row_count == 4);
    check("row text", strncmp(gui_model_row_text(&model, 0), "PUSHW", 5) == 0 &&
                           strcmp(gui_model_row_text(&model, 3), "BRK") == 0);

    check("round-trip", gui_model_verify_roundtrip(&model) == GUI_OK);
    check("round-trip flag", model.roundtrip_ok == 1);

    check("run", gui_model_run(&model) == GUI_OK);
    check("snapshot present", model.has_snapshot == 1);
    check("no VM error", model.snapshot.error == 0);
    check("stopped at BRK", model.snapshot.stop != 0);
    check("one stack cell", model.snapshot.stack_depth == 1);
    check("stack value 1235", model.snapshot.stack_values[0] == 1235);
    check("stack type INT", model.snapshot.stack_types[0] == 1);
    check("stack type name", strcmp(gui_stack_type_name(model.snapshot.stack_types[0]),
                                    "INT") == 0);

    const GuiOpcodeRow *table = gui_opcode_table();
    check("opcode table", table != NULL && table[0].code == 0x00 &&
                              strcmp(table[0].mnemonic, "BRK") == 0 &&
                              table[GUI_OPCODE_ROWS - 1].code == 0x30);

    int complete_rows = table != NULL ? 1 : 0;
    if (table != NULL) {
        for (int index = 0; index < GUI_OPCODE_ROWS; index++) {
            const GuiOpcodeRow *row = &table[index];
            if (row->code != index || row->mnemonic[0] == '\0' ||
                row->encoding[0] == '\0' || row->operand[0] == '\0' ||
                row->stack[0] == '\0' || row->handler[0] == '\0' ||
                row->quake[0] == '\0' || row->notes[0] == '\0')
                complete_rows = 0;
        }
    }
    check("every opcode row carries all spec columns", complete_rows);
    check("CALL row matches docs/vm-spec.md",
          table != NULL && strcmp(table[0x18].mnemonic, "CALL") == 0 &&
              strcmp(table[0x18].encoding, "1 + 4 + 4n") == 0 &&
              strcmp(table[0x18].handler, "Qvm_OpCall 0x004BD880") == 0);

    int all_match = 0;
    int push_match = 0;
    int handler_match = 0;
    int note_match = 0;
    int no_match = 0;
    if (table != NULL) {
        for (int index = 0; index < GUI_OPCODE_ROWS; index++) {
            all_match += gui_opcode_row_matches(&table[index], "");
            push_match += gui_opcode_row_matches(&table[index], "push");
            handler_match += gui_opcode_row_matches(&table[index], "0x004BEC80");
            note_match += gui_opcode_row_matches(&table[index], "CONCATENAT");
            no_match += gui_opcode_row_matches(&table[index], "zzzz");
        }
    }
    check("empty filter matches every row", all_match == GUI_OPCODE_ROWS);
    check("filter matches mnemonics", push_match == 16);
    check("filter matches handler address", handler_match == 1);
    check("filter is case-insensitive over notes", note_match == 1);
    check("unmatched filter matches nothing", no_match == 0);
    check("null filter matches every row",
          table != NULL && gui_opcode_row_matches(&table[0], NULL) == 1);

    check("theme switch persists", gui_model_set_theme(&model, GUI_THEME_LIGHT) == GUI_OK);
    gui_model_load_settings(&model);
    check("theme restored from ini", model.theme == GUI_THEME_LIGHT);

    check("ini fixture written",
          write_script(settings_path, "[runtime]\nmode = stub\n\n[gui]\ntheme = dark\n"));
    gui_model_load_settings(&model);
    check("ini theme read", model.theme == GUI_THEME_DARK);
    check("ini theme rewritten", gui_model_set_theme(&model, GUI_THEME_LIGHT) == GUI_OK);
    char settings_text[512] = { 0 };
    FILE *ini_stream = fopen(settings_path, "rb");
    if (ini_stream != NULL) {
        size_t got = fread(settings_text, 1, sizeof(settings_text) - 1, ini_stream);
        settings_text[got] = '\0';
        fclose(ini_stream);
    }
    check("ini keeps other sections", strstr(settings_text, "mode = stub") != NULL);
    check("ini stores light theme", strstr(settings_text, "theme = light") != NULL);
    check("ini keeps a single theme key",
          count_occurrences(settings_text, "theme = ") == 1);

    remove(settings_path);
    remove(qas_path);
    remove(qvm_path);
    printf("GUI model tests: %d failure(s)\n", failures);
    return failures == 0 ? 0 : 1;
}
