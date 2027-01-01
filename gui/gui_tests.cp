/*
 * igi1vm GUI model test: assemble -> open -> disassemble -> round-trip ->
 * load -> step -> run through the same gui/model.cp the GUI window calls.
 * No window is opened, so this runs on a headless machine.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cplus/cplus.h"
#include "stdlib/error.hp"

#include "model.hp"
#include "editor.hp"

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
    model.init();
    check("default theme dark", model.theme == GUI_THEME_DARK);
    check("script written", write_script(qas_path, "PUSH 1234\nPUSH1\nADD\nBRK\n"));

    model.set_paths(qvm_path, qas_path);
    check("assemble .qas", model.assemble() == GUI_OK);
    check("image present", model.has_image == 1);
    check("four instructions", model.image_info.instruction_count == 4);

    check("open .qvm", model.open_qvm(qvm_path) == GUI_OK);
    check("disassembly rows", model.row_count == 4);
    check("row text", strncmp(model.row_text(0), "PUSHW", 5) == 0 &&
                           strcmp(model.row_text(3), "BRK") == 0);

    check("round-trip", model.verify_roundtrip() == GUI_OK);
    check("round-trip flag", model.roundtrip_ok == 1);

    /* The run pane: load opens a live session at pc 0 with an empty stack. */
    check("load image into a session", model.load_vm() == GUI_OK);
    check("load outcome", model.outcome == GUI_OUTCOME_LOADED);
    check("load outcome name", strcmp(model.outcome_name(model.outcome), "LOADED") == 0);
    check("snapshot after load", model.has_snapshot == 1 && model.snapshot.pc == 0 &&
                                     model.snapshot.sp == model.snapshot.stack_size &&
                                     model.snapshot.stack_depth == 0);
    check("no instruction executed on load", model.instructions_executed == 0);

    /* The inspector refreshes after every single step. */
    check("first step", model.step() == GUI_OK);
    check("step outcome", model.outcome == GUI_OUTCOME_STEPPED);
    check("one instruction executed", model.instructions_executed == 1);
    check("step advanced pc", model.snapshot.pc > 0);
    check("step pushed 1234 into a typed cell",
          model.snapshot.stack_depth == 1 && model.snapshot.stack_values[0] == 1234 &&
              model.snapshot.stack_types[0] == 1);
    check("second step", model.step() == GUI_OK);
    check("third step reaches the sum", model.step() == GUI_OK &&
                                            model.snapshot.stack_values[0] == 1235 &&
                                            model.snapshot.stack_depth == 1);
    check("fourth step reaches BRK", model.step() == GUI_OK &&
                                         model.outcome == GUI_OUTCOME_STOPPED &&
                                         model.snapshot.stop != 0 &&
                                         model.snapshot.error == 0);
    check("four instructions executed", model.instructions_executed == 4);
    check("stepping a stopped VM restarts from pc 0",
          model.step() == GUI_OK && model.outcome == GUI_OUTCOME_STEPPED &&
              model.instructions_executed == 1 && model.snapshot.stack_depth == 1);

    check("reset returns to the loaded state",
          model.reset_vm() == GUI_OK && model.outcome == GUI_OUTCOME_LOADED &&
              model.snapshot.pc == 0 && model.snapshot.stack_depth == 0 &&
              model.instructions_executed == 0);

    /* Running from a loaded session ends at BRK with the stack intact. */
    check("run", model.run() == GUI_OK);
    check("run outcome", model.outcome == GUI_OUTCOME_STOPPED &&
                             strcmp(model.outcome_name(model.outcome), "STOPPED AT BRK") == 0);
    check("snapshot present", model.has_snapshot == 1);
    check("no VM error", model.snapshot.error == 0);
    check("stopped at BRK", model.snapshot.stop != 0);
    check("one stack cell", model.snapshot.stack_depth == 1);
    check("stack value 1235", model.snapshot.stack_values[0] == 1235);
    check("stack type INT", model.snapshot.stack_types[0] == 1);
    check("stack type name", strcmp(model.stack_type_name(model.snapshot.stack_types[0]),
                                    "INT") == 0);
    check("run executed four instructions", model.instructions_executed == 4);

    /* A VM error leaves the outcome and error state on the run pane. */
    check("error script written",
          write_script(qas_path, "PUSH 1\nJSR\n"));
    check("assemble error script", model.assemble() == GUI_OK);
    check("run reports the VM error", model.run() == GUI_FAILED);
    check("error outcome", model.outcome == GUI_OUTCOME_ERROR &&
                               strcmp(model.outcome_name(model.outcome), "ERROR") == 0);
    check("error code is illegal instruction", model.snapshot.error == 5 &&
                                                   model.snapshot.error_pc == model.snapshot.pc &&
                                                   strcmp(model.vm_error_name(model.snapshot.error),
                                                          "illegal instruction") == 0);
    check("error text shown", model.error[0] != '\0' && strstr(model.status, "error 5") != NULL);
    check("stepping an errored VM restarts",
          model.step() == GUI_OK && model.outcome == GUI_OUTCOME_STEPPED &&
              model.instructions_executed == 1 && model.error[0] == '\0');

    /* A missing image fails cleanly instead of leaving a stale session. */
    static GuiModel missing;
    missing.init();
    missing.set_paths("/tmp/igi1vm-gui-test-missing.qvm", NULL);
    check("missing image fails to load",
          missing.load_vm() == GUI_FAILED && missing.has_vm == 0 &&
              missing.has_snapshot == 0 && missing.error[0] != '\0');
    check("nothing run after a failed load",
          missing.step() == GUI_FAILED && missing.outcome == GUI_OUTCOME_NONE);
    check("unknown error name", strcmp(model.vm_error_name(99), "unknown error") == 0 &&
                                    strcmp(model.outcome_name(GUI_OUTCOME_NONE), "NOT RUN") == 0);

    const GuiOpcodeRow *table = model.opcode_table();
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
            all_match += model.opcode_matches(&table[index], "");
            push_match += model.opcode_matches(&table[index], "push");
            handler_match += model.opcode_matches(&table[index], "0x004BEC80");
            note_match += model.opcode_matches(&table[index], "CONCATENAT");
            no_match += model.opcode_matches(&table[index], "zzzz");
        }
    }
    check("empty filter matches every row", all_match == GUI_OPCODE_ROWS);
    check("filter matches mnemonics", push_match == 16);
    check("filter matches handler address", handler_match == 1);
    check("filter is case-insensitive over notes", note_match == 1);
    check("unmatched filter matches nothing", no_match == 0);
    check("null filter matches every row",
          table != NULL && model.opcode_matches(&table[0], NULL) == 1);

    check("theme switch persists", model.set_theme(GUI_THEME_LIGHT) == GUI_OK);
    model.load_settings();
    check("theme restored from ini", model.theme == GUI_THEME_LIGHT);

    check("ini fixture written",
          write_script(settings_path, "[runtime]\nmode = stub\n\n[gui]\ntheme = dark\n"));
    model.load_settings();
    check("ini theme read", model.theme == GUI_THEME_DARK);
    check("ini theme rewritten", model.set_theme(GUI_THEME_LIGHT) == GUI_OK);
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

    static GuiEditor editor;
    editor.init();
    check("editor starts empty", editor.is_empty() == 1);
    check("editor shows both columns", editor.line_numbers_visible() == 1 &&
                                        editor.opcodes_visible() == 1);
    editor.toggle_opcodes();
    check("opcode column toggles off", editor.opcodes_visible() == 0);
    editor.toggle_opcodes();

    const char *editor_source = "/tmp/igi1vm-editor-test.qsc";
    const char *editor_image = "/tmp/igi1vm-editor-test.qvm";
    check("editor source written",
          write_script(editor_source, "PUSH 1234\nPUSH1\nADD\nBRK\n"));
    check("editor opens the source", editor.open_source(editor_source) == GUI_EDITOR_OK);
    check("editor counts the lines", editor.line_total() == 5);
    check("editor reports the first opcode",
          strcmp(editor.line_text(0), "PUSH 1234") == 0);
    char first_opcode[32];
    editor.line_opcode(0, first_opcode, (int)sizeof(first_opcode));
    check("opcode column reads PUSH", strcmp(first_opcode, "PUSH") == 0);

    snprintf(editor.line(1), GUI_EDITOR_LINE_CHARS, "PUSH 99");
    editor.sync_text();
    editor.mark_dirty();
    check("editor marks the document modified", editor.is_dirty() == 1);
    check("editor compiles the edited text", editor.compile_to(editor_image) == GUI_EDITOR_OK);
    check("compiling keeps the buffer modified", editor.is_dirty() == 1);

    static GuiModel image_model;
    image_model.init();
    check("compiled image opens", image_model.open_qvm(editor_image) == GUI_OK);
    check("compiled image has 4 instructions",
          image_model.image_info.instruction_count == 4);

    check("editor decompiles the image", editor.open_image(editor_image) == GUI_EDITOR_OK);
    check("decompiled text carries the edit",
          strstr(editor.line_text(1), "99") != NULL);
    check("decompile resets the modified flag", editor.is_dirty() == 0);
    check("editor validates the buffer", editor.validate() == GUI_EDITOR_OK);

    editor.open_source(editor_source);
    editor.caret_at(0, 4);
    editor.insert_text("_X");
    check("typing inserts at the caret", strcmp(editor.line_text(0), "PUSH_X 1234") == 0);
    check("caret follows the insert", editor.caret_column() == 6);
    editor.delete_backward();
    check("backspace removes the typed text", strcmp(editor.line_text(0), "PUSH_ 1234") == 0);
    editor.delete_forward();
    check("delete removes forward", strcmp(editor.line_text(0), "PUSH_1234") == 0);
    editor.caret_up();
    check("up stays on the first line", editor.caret_line_index() == 0);
    editor.caret_down();
    check("down moves to the second line", editor.caret_line_index() == 1);
    editor.caret_home();
    check("home goes to column one", editor.caret_column() == 0);
    editor.caret_end();
    check("end goes past the last character", editor.caret_column() == 5);
    check("caret edit marks the buffer modified", editor.is_dirty() == 1);

    remove(editor_source);
    remove(editor_image);
    printf("GUI model tests: %d failure(s)\n", failures);
    return failures == 0 ? 0 : 1;
}
