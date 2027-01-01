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

    /* The run pane: load opens a live session at pc 0 with an empty stack. */
    check("load image into a session", gui_model_load_vm(&model) == GUI_OK);
    check("load outcome", model.outcome == GUI_OUTCOME_LOADED);
    check("load outcome name", strcmp(gui_outcome_name(model.outcome), "LOADED") == 0);
    check("snapshot after load", model.has_snapshot == 1 && model.snapshot.pc == 0 &&
                                     model.snapshot.sp == model.snapshot.stack_size &&
                                     model.snapshot.stack_depth == 0);
    check("no instruction executed on load", model.instructions_executed == 0);

    /* The inspector refreshes after every single step. */
    check("first step", gui_model_step(&model) == GUI_OK);
    check("step outcome", model.outcome == GUI_OUTCOME_STEPPED);
    check("one instruction executed", model.instructions_executed == 1);
    check("step advanced pc", model.snapshot.pc > 0);
    check("step pushed 1234 into a typed cell",
          model.snapshot.stack_depth == 1 && model.snapshot.stack_values[0] == 1234 &&
              model.snapshot.stack_types[0] == 1);
    check("second step", gui_model_step(&model) == GUI_OK);
    check("third step reaches the sum", gui_model_step(&model) == GUI_OK &&
                                            model.snapshot.stack_values[0] == 1235 &&
                                            model.snapshot.stack_depth == 1);
    check("fourth step reaches BRK", gui_model_step(&model) == GUI_OK &&
                                         model.outcome == GUI_OUTCOME_STOPPED &&
                                         model.snapshot.stop != 0 &&
                                         model.snapshot.error == 0);
    check("four instructions executed", model.instructions_executed == 4);
    check("stepping a stopped VM restarts from pc 0",
          gui_model_step(&model) == GUI_OK && model.outcome == GUI_OUTCOME_STEPPED &&
              model.instructions_executed == 1 && model.snapshot.stack_depth == 1);

    check("reset returns to the loaded state",
          gui_model_reset_vm(&model) == GUI_OK && model.outcome == GUI_OUTCOME_LOADED &&
              model.snapshot.pc == 0 && model.snapshot.stack_depth == 0 &&
              model.instructions_executed == 0);

    /* Running from a loaded session ends at BRK with the stack intact. */
    check("run", gui_model_run(&model) == GUI_OK);
    check("run outcome", model.outcome == GUI_OUTCOME_STOPPED &&
                             strcmp(gui_outcome_name(model.outcome), "STOPPED AT BRK") == 0);
    check("snapshot present", model.has_snapshot == 1);
    check("no VM error", model.snapshot.error == 0);
    check("stopped at BRK", model.snapshot.stop != 0);
    check("one stack cell", model.snapshot.stack_depth == 1);
    check("stack value 1235", model.snapshot.stack_values[0] == 1235);
    check("stack type INT", model.snapshot.stack_types[0] == 1);
    check("stack type name", strcmp(gui_stack_type_name(model.snapshot.stack_types[0]),
                                    "INT") == 0);
    check("run executed four instructions", model.instructions_executed == 4);

    /* A VM error leaves the outcome and error state on the run pane. */
    check("error script written",
          write_script(qas_path, "PUSH 1\nJSR\n"));
    check("assemble error script", gui_model_assemble(&model) == GUI_OK);
    check("run reports the VM error", gui_model_run(&model) == GUI_FAILED);
    check("error outcome", model.outcome == GUI_OUTCOME_ERROR &&
                               strcmp(gui_outcome_name(model.outcome), "ERROR") == 0);
    check("error code is illegal instruction", model.snapshot.error == 5 &&
                                                   model.snapshot.error_pc == model.snapshot.pc &&
                                                   strcmp(gui_vm_error_name(model.snapshot.error),
                                                          "illegal instruction") == 0);
    check("error text shown", model.error[0] != '\0' && strstr(model.status, "error 5") != NULL);
    check("stepping an errored VM restarts",
          gui_model_step(&model) == GUI_OK && model.outcome == GUI_OUTCOME_STEPPED &&
              model.instructions_executed == 1 && model.error[0] == '\0');

    /* A missing image fails cleanly instead of leaving a stale session. */
    static GuiModel missing;
    gui_model_init(&missing);
    gui_model_set_paths(&missing, "/tmp/igi1vm-gui-test-missing.qvm", NULL);
    check("missing image fails to load",
          gui_model_load_vm(&missing) == GUI_FAILED && missing.has_vm == 0 &&
              missing.has_snapshot == 0 && missing.error[0] != '\0');
    check("nothing run after a failed load",
          gui_model_step(&missing) == GUI_FAILED && missing.outcome == GUI_OUTCOME_NONE);
    check("unknown error name", strcmp(gui_vm_error_name(99), "unknown error") == 0 &&
                                    strcmp(gui_outcome_name(GUI_OUTCOME_NONE), "NOT RUN") == 0);

    const GuiOpcodeRow *table = gui_opcode_table();
    check("opcode table", table != NULL && table[0].code == 0x00 &&
                              strcmp(table[0].mnemonic, "BRK") == 0 &&
                              table[GUI_OPCODE_ROWS - 1].code == 0x30);

    remove(qas_path);
    remove(qvm_path);
    printf("GUI model tests: %d failure(s)\n", failures);
    return failures == 0 ? 0 : 1;
}
