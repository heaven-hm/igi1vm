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

int main(void)
{
    static GuiModel model;
    const char *qas_path = "/tmp/igi1vm-gui-test.qas";
    const char *qvm_path = "/tmp/igi1vm-gui-test.qvm";

    gui_model_init(&model);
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

    remove(qas_path);
    remove(qvm_path);
    printf("GUI model tests: %d failure(s)\n", failures);
    return failures == 0 ? 0 : 1;
}
