/*
 * igi1vm GUI — C-Plus desktop front end for the Project I.G.I. (2000) QVM
 * assembler, disassembler and virtual machine.
 *
 * The window is SDL3 and the widgets are Nuklear, both through the C-Plus
 * standard library (stdlib/window.hp, stdlib/graphics.hp, stdlib/gui.hp).
 * Every action goes through gui/model.cp, which calls the public C API in
 * include/igi1vm.h; no VM logic lives in the GUI.
 *
 *   igi1vm-gui                       open the window
 *   igi1vm-gui --qvm file.qvm        open an image on start
 *   igi1vm-gui --qas file.qas        set the assembler source path
 *   igi1vm-gui --run                 run the image once on start
 *   igi1vm-gui --screen NAME         disassembly | inspector | opcodes | settings
 *   igi1vm-gui --theme NAME          dark | light (overrides igi1vm.ini)
 *   igi1vm-gui --shot FILE.png       render, write the frame as PNG and exit
 *   igi1vm-gui --frames N            render N frames then exit
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cplus/cplus.h"
#include "stdlib/error.hp"
#include "stdlib/window.hp"
#include "stdlib/graphics.hp"
#include "stdlib/gui.hp"

#include "model.hp"
#include "theme.hp"

extern int stbi_write_png(const char *filename, int w, int h, int comp,
                          const void *data, int stride_in_bytes);

#define GUI_SCREEN_DISASSEMBLY 0
#define GUI_SCREEN_INSPECTOR 1
#define GUI_SCREEN_OPCODES 2
#define GUI_SCREEN_SETTINGS 3
#define GUI_ROWS_SHOWN 240

typedef struct GuiApp {
    GuiModel model;
    int screen;
    int frame_limit;
    int quit;
    char shot_path[GUI_PATH_CHARS];
    char opcode_filter[64];
    int opcode_selected;
} GuiApp;

static void draw_sidebar(struct nk_context *ctx, GuiApp *app)
{
    GuiModel *model = &app->model;
    char line[GUI_TEXT_CHARS];

    nk_layout_row_dynamic(ctx, 20.0f, 1);
    nk_label_colored(ctx, "FILES", NK_TEXT_LEFT, GUI_COLOR(accent));

    nk_layout_row_dynamic(ctx, 16.0f, 1);
    nk_label_colored(ctx, "QVM image", NK_TEXT_LEFT, GUI_COLOR(text_muted));
    nk_layout_row_dynamic(ctx, 26.0f, 1);
    nk_edit_string_zero_terminated(ctx, NK_EDIT_FIELD, model->qvm_path,
                                   GUI_PATH_CHARS, nk_filter_default);

    nk_layout_row_dynamic(ctx, 16.0f, 1);
    nk_label_colored(ctx, "QAS text", NK_TEXT_LEFT, GUI_COLOR(text_muted));
    nk_layout_row_dynamic(ctx, 26.0f, 1);
    nk_edit_string_zero_terminated(ctx, NK_EDIT_FIELD, model->qas_path,
                                   GUI_PATH_CHARS, nk_filter_default);

    nk_layout_row_dynamic(ctx, 28.0f, 1);
    if (nk_button_label(ctx, "Open QVM")) {
        app->screen = GUI_SCREEN_DISASSEMBLY;
        gui_model_open_qvm(model, model->qvm_path);
    }

    nk_layout_row_dynamic(ctx, 20.0f, 1);
    nk_label_colored(ctx, "ACTIONS", NK_TEXT_LEFT, GUI_COLOR(accent));

    nk_layout_row_dynamic(ctx, 26.0f, 1);
    if (nk_button_label(ctx, "Disassemble -> QAS")) {
        app->screen = GUI_SCREEN_DISASSEMBLY;
        gui_model_disassemble(model);
    }
    nk_layout_row_dynamic(ctx, 26.0f, 1);
    if (nk_button_label(ctx, "Assemble QAS -> QVM"))
        gui_model_assemble(model);
    nk_layout_row_dynamic(ctx, 26.0f, 1);
    if (nk_button_label(ctx, "Run VM")) {
        app->screen = GUI_SCREEN_INSPECTOR;
        gui_model_run(model);
    }
    nk_layout_row_dynamic(ctx, 26.0f, 1);
    if (nk_button_label(ctx, "Verify round-trip"))
        gui_model_verify_roundtrip(model);

    nk_layout_row_dynamic(ctx, 20.0f, 1);
    nk_label_colored(ctx, "STATUS", NK_TEXT_LEFT, GUI_COLOR(accent));
    nk_layout_row_dynamic(ctx, 34.0f, 1);
    if (model->error[0] != '\0')
        nk_label_colored_wrap(ctx, model->error, GUI_COLOR(error));
    else
        nk_label_colored_wrap(ctx, model->status, GUI_COLOR(text));

    if (model->has_image) {
        nk_layout_row_dynamic(ctx, 20.0f, 1);
        nk_label_colored(ctx, "IMAGE", NK_TEXT_LEFT, GUI_COLOR(accent));
        nk_layout_row_dynamic(ctx, 18.0f, 1);
        snprintf(line, sizeof(line), "Version %u.%u",
                 (unsigned)model->image_info.version_major,
                 (unsigned)model->image_info.version_minor);
        nk_label(ctx, line, NK_TEXT_LEFT);
        nk_layout_row_dynamic(ctx, 18.0f, 1);
        snprintf(line, sizeof(line), "File size %u bytes",
                 (unsigned)model->image_info.file_size);
        nk_label(ctx, line, NK_TEXT_LEFT);
        nk_layout_row_dynamic(ctx, 18.0f, 1);
        snprintf(line, sizeof(line), "Code %u / %u bytes",
                 (unsigned)model->image_info.code_offset,
                 (unsigned)model->image_info.code_size);
        nk_label(ctx, line, NK_TEXT_LEFT);
        nk_layout_row_dynamic(ctx, 18.0f, 1);
        snprintf(line, sizeof(line), "Instructions %u",
                 (unsigned)model->image_info.instruction_count);
        nk_label(ctx, line, NK_TEXT_LEFT);
        nk_layout_row_dynamic(ctx, 18.0f, 1);
        snprintf(line, sizeof(line), "Identifiers %u   Strings %u",
                 (unsigned)model->image_info.identifier_count,
                 (unsigned)model->image_info.string_count);
        nk_label(ctx, line, NK_TEXT_LEFT);
    }

    if (model->has_snapshot) {
        nk_layout_row_dynamic(ctx, 20.0f, 1);
        nk_label_colored(ctx, "VM SUMMARY", NK_TEXT_LEFT, GUI_COLOR(accent));
        nk_layout_row_dynamic(ctx, 18.0f, 1);
        snprintf(line, sizeof(line), "PC %d   SP %d   TSP %d",
                 (int)model->snapshot.pc, (int)model->snapshot.sp,
                 (int)model->snapshot.tsp);
        nk_label(ctx, line, NK_TEXT_LEFT);
        nk_layout_row_dynamic(ctx, 18.0f, 1);
        snprintf(line, sizeof(line), "Error %d   Stop %s",
                 (int)model->snapshot.error, model->snapshot.stop ? "true" : "false");
        nk_label(ctx, line, NK_TEXT_LEFT);
    }
}

static void draw_screen_tab(struct nk_context *ctx, GuiApp *app, int screen,
                            const char *label)
{
    nk_bool selected = (app->screen == screen) ? 1 : 0;
    if (nk_selectable_label(ctx, label, NK_TEXT_CENTERED | NK_TEXT_LEFT, &selected))
        app->screen = screen;
}

static void draw_disassembly_row(struct nk_context *ctx, const GuiModel *model,
                                 int row_index)
{
    char number[16];
    char mnemonic[40];
    const char *text = gui_model_row_text(model, row_index);

    snprintf(number, sizeof(number), "%04d", row_index);
    const char *space = strchr(text, ' ');
    int mnemonic_length = space != NULL ? (int)(space - text) : (int)strlen(text);
    if (mnemonic_length >= (int)sizeof(mnemonic))
        mnemonic_length = (int)sizeof(mnemonic) - 1;
    memcpy(mnemonic, text, (size_t)mnemonic_length);
    mnemonic[mnemonic_length] = '\0';

    nk_layout_row_begin(ctx, NK_STATIC, 16.0f, 3);
    nk_layout_row_push(ctx, 52.0f);
    nk_label_colored(ctx, number, NK_TEXT_LEFT, GUI_COLOR(text_dim));
    nk_layout_row_push(ctx, 110.0f);
    nk_label_colored(ctx, mnemonic, NK_TEXT_LEFT, GUI_COLOR(accent_strong));
    nk_layout_row_push(ctx, 600.0f);
    nk_label(ctx, space != NULL ? space + 1 : "", NK_TEXT_LEFT);
    nk_layout_row_end(ctx);
}

static void draw_disassembly(struct nk_context *ctx, GuiApp *app, float height)
{
    GuiModel *model = &app->model;
    char header[GUI_TEXT_CHARS];

    nk_layout_row_dynamic(ctx, 22.0f, 1);
    nk_label_colored(ctx, "DISASSEMBLY", NK_TEXT_LEFT, GUI_COLOR(accent));

    nk_layout_row_dynamic(ctx, 16.0f, 1);
    if (model->row_count == 0) {
        nk_label_colored(ctx, "No disassembly loaded. Open a .qvm image or press Disassemble.",
                         NK_TEXT_LEFT, GUI_COLOR(text_muted));
    } else {
        snprintf(header, sizeof(header), "%d lines from %s%s", model->row_count,
                 model->qas_path,
                 model->row_count > GUI_ROWS_SHOWN ? " (first 240 shown)" : "");
        nk_label_colored(ctx, header, NK_TEXT_LEFT, GUI_COLOR(text_muted));
    }

    nk_layout_row_dynamic(ctx, height - 70.0f, 1);
    if (nk_group_begin(ctx, "disassembly_rows", NK_WINDOW_BORDER)) {
        int shown = model->row_count < GUI_ROWS_SHOWN ? model->row_count : GUI_ROWS_SHOWN;
        for (int row = 0; row < shown; row++)
            draw_disassembly_row(ctx, model, row);
        if (shown == 0) {
            nk_layout_row_dynamic(ctx, 18.0f, 1);
            nk_label_colored(ctx, "Load a .qvm image and its recovered QVM text appears here.",
                             NK_TEXT_LEFT, GUI_COLOR(text_dim));
        }
        nk_group_end(ctx);
    }
}

static void draw_inspector(struct nk_context *ctx, GuiApp *app)
{
    GuiModel *model = &app->model;
    const igi1vm_vm_snapshot *snapshot = &model->snapshot;
    char value[64];

    nk_layout_row_dynamic(ctx, 22.0f, 1);
    nk_label_colored(ctx, "VM INSPECTOR", NK_TEXT_LEFT, GUI_COLOR(accent));
    nk_layout_row_dynamic(ctx, 16.0f, 1);
    nk_label_colored(ctx, "final state and operand stack", NK_TEXT_LEFT,
                     GUI_COLOR(text_muted));

    if (!model->has_snapshot) {
        nk_layout_row_dynamic(ctx, 18.0f, 1);
        nk_label_colored(ctx, "Run a .qvm to inspect pc, sp, stack cells and error state.",
                         NK_TEXT_LEFT, GUI_COLOR(text_dim));
        return;
    }

    nk_layout_row_begin(ctx, NK_STATIC, 18.0f, 5);
    nk_layout_row_push(ctx, 130.0f);
    nk_label_colored(ctx, "PC", NK_TEXT_LEFT, GUI_COLOR(text_muted));
    nk_layout_row_push(ctx, 130.0f);
    nk_label_colored(ctx, "SP", NK_TEXT_LEFT, GUI_COLOR(text_muted));
    nk_layout_row_push(ctx, 130.0f);
    nk_label_colored(ctx, "TSP", NK_TEXT_LEFT, GUI_COLOR(text_muted));
    nk_layout_row_push(ctx, 130.0f);
    nk_label_colored(ctx, "ERROR", NK_TEXT_LEFT, GUI_COLOR(text_muted));
    nk_layout_row_push(ctx, 130.0f);
    nk_label_colored(ctx, "STOP", NK_TEXT_LEFT, GUI_COLOR(text_muted));
    nk_layout_row_end(ctx);

    char pc_text[24];
    char sp_text[24];
    char tsp_text[24];
    char error_text[24];
    char stop_text[24];
    snprintf(pc_text, sizeof(pc_text), "%d", (int)snapshot->pc);
    snprintf(sp_text, sizeof(sp_text), "%d", (int)snapshot->sp);
    snprintf(tsp_text, sizeof(tsp_text), "%d", (int)snapshot->tsp);
    snprintf(error_text, sizeof(error_text), "%d", (int)snapshot->error);
    snprintf(stop_text, sizeof(stop_text), "%s", snapshot->stop ? "true" : "false");
    nk_layout_row_begin(ctx, NK_STATIC, 26.0f, 5);
    nk_layout_row_push(ctx, 130.0f);
    nk_label_colored(ctx, pc_text, NK_TEXT_LEFT, GUI_COLOR(text_bright));
    nk_layout_row_push(ctx, 130.0f);
    nk_label_colored(ctx, sp_text, NK_TEXT_LEFT, GUI_COLOR(text_bright));
    nk_layout_row_push(ctx, 130.0f);
    nk_label_colored(ctx, tsp_text, NK_TEXT_LEFT, GUI_COLOR(text_bright));
    nk_layout_row_push(ctx, 130.0f);
    nk_label_colored(ctx, error_text, NK_TEXT_LEFT,
                     snapshot->error == 0 ? GUI_COLOR(success) : GUI_COLOR(error));
    nk_layout_row_push(ctx, 130.0f);
    nk_label_colored(ctx, stop_text, NK_TEXT_LEFT,
                     snapshot->stop ? GUI_COLOR(success) : GUI_COLOR(text_bright));
    nk_layout_row_end(ctx);

    nk_layout_row_dynamic(ctx, 18.0f, 1);
    snprintf(value, sizeof(value), "code size: %d   stack size: %d   depth: %d   error pc: %d",
             (int)snapshot->code_size, (int)snapshot->stack_size,
             (int)snapshot->stack_depth, (int)snapshot->error_pc);
    nk_label_colored(ctx, value, NK_TEXT_LEFT, GUI_COLOR(text_muted));

    if (snapshot->message[0] != '\0') {
        nk_layout_row_dynamic(ctx, 18.0f, 1);
        nk_label_colored_wrap(ctx, snapshot->message, GUI_COLOR(warning));
    }

    nk_layout_row_dynamic(ctx, 22.0f, 1);
    nk_label_colored(ctx, "STACK CELLS", NK_TEXT_LEFT, GUI_COLOR(accent));

    nk_layout_row_begin(ctx, NK_STATIC, 18.0f, 4);
    nk_layout_row_push(ctx, 50.0f);
    nk_label_colored(ctx, "#", NK_TEXT_LEFT, GUI_COLOR(text_muted));
    nk_layout_row_push(ctx, 110.0f);
    nk_label_colored(ctx, "TYPE", NK_TEXT_LEFT, GUI_COLOR(text_muted));
    nk_layout_row_push(ctx, 130.0f);
    nk_label_colored(ctx, "VALUE", NK_TEXT_LEFT, GUI_COLOR(text_muted));
    nk_layout_row_push(ctx, 240.0f);
    nk_label_colored(ctx, "HEX / FLOAT", NK_TEXT_LEFT, GUI_COLOR(text_muted));
    nk_layout_row_end(ctx);

    int shown = snapshot->stack_depth < IGI1VM_SNAPSHOT_STACK_CELLS
                    ? (int)snapshot->stack_depth
                    : IGI1VM_SNAPSHOT_STACK_CELLS;
    if (shown <= 0) {
        nk_layout_row_dynamic(ctx, 18.0f, 1);
        nk_label_colored(ctx, "(empty)", NK_TEXT_LEFT, GUI_COLOR(text_dim));
    }
    for (int cell = 0; cell < shown; cell++) {
        char number[16];
        char cell_value[24];
        char detail[64];
        float real = 0.0f;
        memcpy(&real, &snapshot->stack_values[cell], sizeof(real));
        snprintf(number, sizeof(number), "%d", cell);
        snprintf(cell_value, sizeof(cell_value), "%d", (int)snapshot->stack_values[cell]);
        snprintf(detail, sizeof(detail), "0x%08X   %.4f",
                 (unsigned)snapshot->stack_values[cell], (double)real);
        nk_layout_row_begin(ctx, NK_STATIC, 18.0f, 4);
        nk_layout_row_push(ctx, 50.0f);
        nk_label_colored(ctx, number, NK_TEXT_LEFT, GUI_COLOR(text_dim));
        nk_layout_row_push(ctx, 110.0f);
        nk_label_colored(ctx, gui_stack_type_name(snapshot->stack_types[cell]), NK_TEXT_LEFT,
                         GUI_COLOR(accent));
        nk_layout_row_push(ctx, 130.0f);
        nk_label(ctx, cell_value, NK_TEXT_LEFT);
        nk_layout_row_push(ctx, 240.0f);
        nk_label_colored(ctx, detail, NK_TEXT_LEFT, GUI_COLOR(text_muted));
        nk_layout_row_end(ctx);
    }

    nk_layout_row_dynamic(ctx, 20.0f, 1);
    if (model->roundtrip_ok)
        nk_label_colored(ctx, "round-trip byte-identical", NK_TEXT_LEFT,
                         GUI_COLOR(success));
    else
        nk_label_colored(ctx, "round-trip not checked yet", NK_TEXT_LEFT,
                         GUI_COLOR(text_dim));
}

static void draw_opcode_row(struct nk_context *ctx, GuiApp *app,
                            const GuiOpcodeRow *row, int row_index)
{
    char code[16];
    snprintf(code, sizeof(code), "0x%02X", row->code);
    nk_bool selected = app->opcode_selected == row_index ? 1 : 0;

    nk_layout_row_begin(ctx, NK_STATIC, 16.0f, 7);
    nk_layout_row_push(ctx, 40.0f);
    nk_label_colored(ctx, code, NK_TEXT_LEFT,
                     app->opcode_selected == row_index ? GUI_COLOR(text) : GUI_COLOR(text_dim));
    nk_layout_row_push(ctx, 84.0f);
    if (nk_selectable_label(ctx, row->mnemonic, NK_TEXT_LEFT, &selected))
        app->opcode_selected = row_index;
    nk_layout_row_push(ctx, 84.0f);
    nk_label(ctx, row->encoding, NK_TEXT_LEFT);
    nk_layout_row_push(ctx, 136.0f);
    nk_label_colored(ctx, row->operand, NK_TEXT_LEFT, GUI_COLOR(text_muted));
    nk_layout_row_push(ctx, 154.0f);
    nk_label_colored(ctx, row->stack, NK_TEXT_LEFT, GUI_COLOR(text));
    nk_layout_row_push(ctx, 200.0f);
    nk_label_colored(ctx, row->handler, NK_TEXT_LEFT, GUI_COLOR(accent));
    nk_layout_row_push(ctx, 186.0f);
    nk_label_colored(ctx, row->quake, NK_TEXT_LEFT, GUI_COLOR(text_muted));
    nk_layout_row_end(ctx);
}

static void draw_opcodes(struct nk_context *ctx, GuiApp *app, float height)
{
    const GuiOpcodeRow *table = gui_opcode_table();
    if (table == NULL)
        return;

    nk_layout_row_dynamic(ctx, 22.0f, 1);
    nk_label_colored(ctx, "OPCODE REFERENCE", NK_TEXT_LEFT, GUI_COLOR(accent));
    nk_layout_row_dynamic(ctx, 16.0f, 1);
    nk_label_colored(ctx,
                     "Project I.G.I. QVM instruction set, mirrored from docs/vm-spec.md",
                     NK_TEXT_LEFT, GUI_COLOR(text_muted));

    int matches = 0;
    for (int index = 0; index < GUI_OPCODE_ROWS; index++) {
        if (gui_opcode_row_matches(&table[index], app->opcode_filter))
            matches++;
    }
    char count[64];
    snprintf(count, sizeof(count), "%d / %d", matches, GUI_OPCODE_ROWS);

    nk_layout_row_begin(ctx, NK_STATIC, 26.0f, 5);
    nk_layout_row_push(ctx, 56.0f);
    nk_label_colored(ctx, "SEARCH", NK_TEXT_LEFT, GUI_COLOR(text_muted));
    nk_layout_row_push(ctx, 300.0f);
    nk_edit_string_zero_terminated(ctx, NK_EDIT_FIELD, app->opcode_filter,
                                   (int)sizeof(app->opcode_filter), nk_filter_default);
    nk_layout_row_push(ctx, 84.0f);
    if (nk_button_label(ctx, "Clear"))
        app->opcode_filter[0] = '\0';
    nk_layout_row_push(ctx, 84.0f);
    nk_label_colored(ctx, count, NK_TEXT_LEFT,
                     matches > 0 ? GUI_COLOR(text_muted) : GUI_COLOR(error));
    nk_layout_row_push(ctx, 260.0f);
    nk_label_colored(ctx, "search all columns (case-insensitive)",
                     NK_TEXT_LEFT, GUI_COLOR(text_dim));
    nk_layout_row_end(ctx);

    nk_layout_row_begin(ctx, NK_STATIC, 18.0f, 7);
    nk_layout_row_push(ctx, 40.0f);
    nk_label_colored(ctx, "OP", NK_TEXT_LEFT, GUI_COLOR(accent));
    nk_layout_row_push(ctx, 84.0f);
    nk_label_colored(ctx, "MNEMONIC", NK_TEXT_LEFT, GUI_COLOR(accent));
    nk_layout_row_push(ctx, 84.0f);
    nk_label_colored(ctx, "ENCODING", NK_TEXT_LEFT, GUI_COLOR(accent));
    nk_layout_row_push(ctx, 136.0f);
    nk_label_colored(ctx, "OPERAND", NK_TEXT_LEFT, GUI_COLOR(accent));
    nk_layout_row_push(ctx, 154.0f);
    nk_label_colored(ctx, "STACK EFFECT", NK_TEXT_LEFT, GUI_COLOR(accent));
    nk_layout_row_push(ctx, 200.0f);
    nk_label_colored(ctx, "ENGINE HANDLER", NK_TEXT_LEFT, GUI_COLOR(accent));
    nk_layout_row_push(ctx, 186.0f);
    nk_label_colored(ctx, "QUAKE III", NK_TEXT_LEFT, GUI_COLOR(accent));
    nk_layout_row_end(ctx);

    nk_layout_row_dynamic(ctx, height - 300.0f, 1);
    if (nk_group_begin(ctx, "opcode_rows", NK_WINDOW_BORDER)) {
        if (matches == 0) {
            nk_layout_row_dynamic(ctx, 18.0f, 1);
            nk_label_colored(ctx, "No opcode matches this filter.", NK_TEXT_LEFT,
                             GUI_COLOR(text_dim));
        }
        for (int index = 0; index < GUI_OPCODE_ROWS; index++) {
            if (gui_opcode_row_matches(&table[index], app->opcode_filter))
                draw_opcode_row(ctx, app, &table[index], index);
        }
        nk_group_end(ctx);
    }

    const GuiOpcodeRow *detail = NULL;
    if (app->opcode_selected >= 0 && app->opcode_selected < GUI_OPCODE_ROWS &&
        gui_opcode_row_matches(&table[app->opcode_selected], app->opcode_filter))
        detail = &table[app->opcode_selected];
    if (detail == NULL) {
        for (int index = 0; index < GUI_OPCODE_ROWS; index++) {
            if (gui_opcode_row_matches(&table[index], app->opcode_filter)) {
                detail = &table[index];
                break;
            }
        }
    }
    nk_layout_row_dynamic(ctx, 20.0f, 1);
    if (detail != NULL) {
        char note[448];
        snprintf(note, sizeof(note), "0x%02X %s - %s", detail->code,
                 detail->mnemonic, detail->notes);
        nk_label_colored_wrap(ctx, note, GUI_COLOR(text_muted));
    } else {
        nk_label_colored(ctx, "Adjust the search to include at least one opcode.",
                         NK_TEXT_LEFT, GUI_COLOR(text_dim));
    }
}

static void draw_settings(struct nk_context *ctx, GuiApp *app);

static void draw_main(struct nk_context *ctx, GuiApp *app, float width, float height)
{
    nk_layout_row_begin(ctx, NK_STATIC, 26.0f, 4);
    nk_layout_row_push(ctx, 130.0f);
    draw_screen_tab(ctx, app, GUI_SCREEN_DISASSEMBLY, "Disassembly");
    nk_layout_row_push(ctx, 130.0f);
    draw_screen_tab(ctx, app, GUI_SCREEN_INSPECTOR, "Inspector");
    nk_layout_row_push(ctx, 150.0f);
    draw_screen_tab(ctx, app, GUI_SCREEN_OPCODES, "Opcode Reference");
    nk_layout_row_push(ctx, 120.0f);
    draw_screen_tab(ctx, app, GUI_SCREEN_SETTINGS, "Settings");
    nk_layout_row_end(ctx);

    if (app->screen == GUI_SCREEN_DISASSEMBLY)
        draw_disassembly(ctx, app, height);
    else if (app->screen == GUI_SCREEN_INSPECTOR)
        draw_inspector(ctx, app);
    else if (app->screen == GUI_SCREEN_SETTINGS)
        draw_settings(ctx, app);
    else
        draw_opcodes(ctx, app, height);
    (void)width;
}

static void draw_title_bar(struct nk_context *ctx)
{
    char version[32];
    snprintf(version, sizeof(version), "v%s", igi1vm_version());

    nk_layout_row_begin(ctx, NK_STATIC, 34.0f, 3);
    nk_layout_row_push(ctx, 150.0f);
    nk_label_colored(ctx, "IGI 1 VM", NK_TEXT_LEFT, GUI_COLOR(accent));
    nk_layout_row_push(ctx, 900.0f);
    nk_label_colored(ctx, "Project I.G.I. (2000) QVM assembler, disassembler and virtual machine",
                     NK_TEXT_LEFT, GUI_COLOR(text_bright));
    nk_layout_row_push(ctx, 140.0f);
    nk_label_colored(ctx, version, NK_TEXT_RIGHT, GUI_COLOR(text_dim));
    nk_layout_row_end(ctx);
}

static void draw_menu_bar(struct nk_context *ctx, GuiApp *app)
{
    nk_menubar_begin(ctx);
    nk_layout_row_begin(ctx, NK_STATIC, 24.0f, 4);
    nk_layout_row_push(ctx, 70.0f);
    if (nk_menu_begin_label(ctx, "File", NK_TEXT_LEFT, nk_vec2(220.0f, 190.0f))) {
        nk_layout_row_dynamic(ctx, 22.0f, 1);
        if (nk_menu_item_label(ctx, "Open QVM", NK_TEXT_LEFT)) {
            app->screen = GUI_SCREEN_DISASSEMBLY;
            gui_model_open_qvm(&app->model, app->model.qvm_path);
        }
        if (nk_menu_item_label(ctx, "Disassemble -> QAS", NK_TEXT_LEFT)) {
            app->screen = GUI_SCREEN_DISASSEMBLY;
            gui_model_disassemble(&app->model);
        }
        if (nk_menu_item_label(ctx, "Assemble QAS -> QVM", NK_TEXT_LEFT))
            gui_model_assemble(&app->model);
        if (nk_menu_item_label(ctx, "Verify round-trip", NK_TEXT_LEFT))
            gui_model_verify_roundtrip(&app->model);
        if (nk_menu_item_label(ctx, "Quit", NK_TEXT_LEFT))
            app->quit = 1;
        nk_menu_end(ctx);
    }
    nk_layout_row_push(ctx, 70.0f);
    if (nk_menu_begin_label(ctx, "VM", NK_TEXT_LEFT, nk_vec2(180.0f, 80.0f))) {
        nk_layout_row_dynamic(ctx, 22.0f, 1);
        if (nk_menu_item_label(ctx, "Run VM", NK_TEXT_LEFT)) {
            app->screen = GUI_SCREEN_INSPECTOR;
            gui_model_run(&app->model);
        }
        nk_menu_end(ctx);
    }
    nk_layout_row_push(ctx, 70.0f);
    if (nk_menu_begin_label(ctx, "View", NK_TEXT_LEFT, nk_vec2(220.0f, 190.0f))) {
        nk_layout_row_dynamic(ctx, 22.0f, 1);
        if (nk_menu_item_label(ctx, "Disassembly", NK_TEXT_LEFT))
            app->screen = GUI_SCREEN_DISASSEMBLY;
        if (nk_menu_item_label(ctx, "Inspector", NK_TEXT_LEFT))
            app->screen = GUI_SCREEN_INSPECTOR;
        if (nk_menu_item_label(ctx, "Opcode Reference", NK_TEXT_LEFT))
            app->screen = GUI_SCREEN_OPCODES;
        if (nk_menu_item_label(ctx, "Settings", NK_TEXT_LEFT))
            app->screen = GUI_SCREEN_SETTINGS;
        if (nk_menu_item_label(ctx, "Theme: Dark", NK_TEXT_LEFT)) {
            gui_model_set_theme(&app->model, GUI_THEME_DARK);
            gui_theme_select(app->model.theme);
        }
        if (nk_menu_item_label(ctx, "Theme: Light", NK_TEXT_LEFT)) {
            gui_model_set_theme(&app->model, GUI_THEME_LIGHT);
            gui_theme_select(app->model.theme);
        }
        nk_menu_end(ctx);
    }
    nk_layout_row_push(ctx, 70.0f);
    if (nk_menu_begin_label(ctx, "Help", NK_TEXT_LEFT, nk_vec2(200.0f, 80.0f))) {
        nk_layout_row_dynamic(ctx, 22.0f, 1);
        if (nk_menu_item_label(ctx, "About", NK_TEXT_LEFT))
            app->screen = GUI_SCREEN_SETTINGS;
        nk_menu_end(ctx);
    }
    nk_layout_row_end(ctx);
    nk_menubar_end(ctx);
}

static void draw_settings(struct nk_context *ctx, GuiApp *app)
{
    char settings_path[GUI_PATH_CHARS];
    gui_model_settings_path(settings_path, sizeof(settings_path));

    nk_layout_row_dynamic(ctx, 22.0f, 1);
    nk_label_colored(ctx, "SETTINGS", NK_TEXT_LEFT, GUI_COLOR(accent));
    nk_layout_row_dynamic(ctx, 16.0f, 1);
    nk_label_colored(ctx, "Application preferences, stored in igi1vm.ini",
                     NK_TEXT_LEFT, GUI_COLOR(text_muted));

    nk_layout_row_dynamic(ctx, 260.0f, 1);
    if (nk_group_begin(ctx, "settings_panel", NK_WINDOW_BORDER)) {
        nk_layout_row_dynamic(ctx, 20.0f, 1);
        nk_label_colored(ctx, "APPEARANCE", NK_TEXT_LEFT, GUI_COLOR(accent));
        nk_layout_row_dynamic(ctx, 16.0f, 1);
        nk_label_colored(ctx, "Theme", NK_TEXT_LEFT, GUI_COLOR(text_muted));

        nk_layout_row_begin(ctx, NK_STATIC, 28.0f, 2);
        nk_layout_row_push(ctx, 120.0f);
        nk_bool dark_selected = app->model.theme == GUI_THEME_DARK ? 1 : 0;
        if (nk_selectable_label(ctx, "Dark", NK_TEXT_LEFT, &dark_selected) &&
            app->model.theme != GUI_THEME_DARK) {
            gui_model_set_theme(&app->model, GUI_THEME_DARK);
            gui_theme_select(app->model.theme);
        }
        nk_layout_row_push(ctx, 120.0f);
        nk_bool light_selected = app->model.theme == GUI_THEME_LIGHT ? 1 : 0;
        if (nk_selectable_label(ctx, "Light", NK_TEXT_LEFT, &light_selected) &&
            app->model.theme != GUI_THEME_LIGHT) {
            gui_model_set_theme(&app->model, GUI_THEME_LIGHT);
            gui_theme_select(app->model.theme);
        }
        nk_layout_row_end(ctx);

        nk_layout_row_dynamic(ctx, 16.0f, 1);
        nk_label_colored(ctx,
                         app->model.theme == GUI_THEME_LIGHT
                             ? "Light theme: pale slate panels with a blue accent."
                             : "Dark theme: deep navy panels with a sky-blue accent.",
                         NK_TEXT_LEFT, GUI_COLOR(text_muted));
        nk_layout_row_dynamic(ctx, 16.0f, 1);
        nk_label_colored(ctx, "The selected theme applies to the whole window.",
                         NK_TEXT_LEFT, GUI_COLOR(text_dim));
        nk_layout_row_dynamic(ctx, 16.0f, 1);
        nk_label_colored(ctx, settings_path, NK_TEXT_LEFT, GUI_COLOR(text_dim));

        nk_layout_row_dynamic(ctx, 24.0f, 1);
        nk_label_colored(ctx, "ABOUT", NK_TEXT_LEFT, GUI_COLOR(accent));
        char about[160];
        snprintf(about, sizeof(about),
                 "IGI 1 VM GUI v%s - C-Plus stdlib GUI (SDL3 + Nuklear)",
                 igi1vm_version());
        nk_layout_row_dynamic(ctx, 16.0f, 1);
        nk_label_colored(ctx, about, NK_TEXT_LEFT, GUI_COLOR(text_muted));
        nk_layout_row_dynamic(ctx, 16.0f, 1);
        nk_label_colored(ctx, "Opcode reference generated from docs/vm-spec.md.",
                         NK_TEXT_LEFT, GUI_COLOR(text_dim));
        nk_group_end(ctx);
    }
}

static void draw_frame(struct nk_context *ctx, GuiApp *app, float width, float height)
{
    if (nk_begin(ctx, "igi1vm GUI",
                 nk_rect(0.0f, 0.0f, width, height),
                 NK_WINDOW_NO_SCROLLBAR | NK_WINDOW_BACKGROUND)) {
        draw_menu_bar(ctx, app);
        draw_title_bar(ctx);

        nk_layout_row_begin(ctx, NK_DYNAMIC, height - 112.0f, 2);
        nk_layout_row_push(ctx, 0.30f);
        if (nk_group_begin(ctx, "sidebar", NK_WINDOW_BORDER)) {
            draw_sidebar(ctx, app);
            nk_group_end(ctx);
        }
        nk_layout_row_push(ctx, 0.70f);
        if (nk_group_begin(ctx, "main", NK_WINDOW_BORDER)) {
            draw_main(ctx, app, width * 0.70f, height);
            nk_group_end(ctx);
        }
        nk_layout_row_end(ctx);
    }
    nk_end(ctx);
}

/* Read the rendered frame back from the SDL renderer and write it as a PNG. */
static int save_screenshot(SDL_Renderer *handle, const char *path)
{
    if (handle == NULL || path == NULL)
        return 0;
    SDL_Surface *frame = SDL_RenderReadPixels(handle, NULL);
    if (frame == NULL)
        return 0;
    SDL_Surface *rgba = SDL_ConvertSurface(frame, SDL_PIXELFORMAT_RGBA32);
    int saved = 0;
    if (rgba != NULL) {
        saved = stbi_write_png(path, rgba->w, rgba->h, 4, rgba->pixels, rgba->pitch) != 0;
        SDL_DestroySurface(rgba);
    }
    SDL_DestroySurface(frame);
    return saved;
}

static int parse_screen_name(const char *name)
{
    if (strcmp(name, "inspector") == 0)
        return GUI_SCREEN_INSPECTOR;
    if (strcmp(name, "opcodes") == 0 || strcmp(name, "opcode") == 0)
        return GUI_SCREEN_OPCODES;
    if (strcmp(name, "settings") == 0)
        return GUI_SCREEN_SETTINGS;
    return GUI_SCREEN_DISASSEMBLY;
}

int main(int argc, char **argv)
{
    static GuiApp app;
    int run_on_start = 0;

    memset(&app, 0, sizeof(app));
    app.opcode_selected = -1;
    gui_model_init(&app.model);
    for (int index = 1; index < argc; index++) {
        if (strcmp(argv[index], "--qvm") == 0 && index + 1 < argc)
            gui_model_set_paths(&app.model, argv[++index], NULL);
        else if (strcmp(argv[index], "--qas") == 0 && index + 1 < argc)
            gui_model_set_paths(&app.model, NULL, argv[++index]);
        else if (strcmp(argv[index], "--screen") == 0 && index + 1 < argc)
            app.screen = parse_screen_name(argv[++index]);
        else if (strcmp(argv[index], "--shot") == 0 && index + 1 < argc)
            snprintf(app.shot_path, sizeof(app.shot_path), "%s", argv[++index]);
        else if (strcmp(argv[index], "--frames") == 0 && index + 1 < argc)
            app.frame_limit = atoi(argv[++index]);
        else if (strcmp(argv[index], "--run") == 0)
            run_on_start = 1;
        else if (strcmp(argv[index], "--theme") == 0 && index + 1 < argc)
            app.model.theme = strcmp(argv[++index], "light") == 0 ? GUI_THEME_LIGHT
                                                                   : GUI_THEME_DARK;
    }
    gui_theme_select(app.model.theme);

    if (app.model.qvm_path[0] != '\0')
        gui_model_open_qvm(&app.model, app.model.qvm_path);
    if (run_on_start && app.model.qvm_path[0] != '\0')
        gui_model_run(&app.model);

    Error err = Error();
    sdl core = sdl((unsigned)(SDL_INIT_VIDEO | SDL_INIT_EVENTS), &err);
    if (!core.valid()) {
        fprintf(stderr, "igi1vm-gui: SDL init failed: %s\n", err.message());
        return 1;
    }
    unsigned window_flags = app.shot_path[0] != '\0' ? (unsigned)SDL_WINDOW_HIDDEN
                                                      : (unsigned)SDL_WINDOW_RESIZABLE;
    char window_title[96];
    snprintf(window_title, sizeof(window_title),
             "IGI 1 VM - Project I.G.I. (2000) QVM tools v%s", igi1vm_version());
    window win = window(window_title, 1400, 880, window_flags, &err);
    if (!win.valid()) {
        fprintf(stderr, "igi1vm-gui: window failed: %s\n", err.message());
        return 2;
    }
    const char *driver = app.shot_path[0] != '\0' ? "software" : NULL;
    renderer draw = renderer(win.native(), driver, &err);
    if (!draw.valid()) {
        fprintf(stderr, "igi1vm-gui: renderer failed: %s\n", err.message());
        return 3;
    }
    gui ui = gui(win.native(), draw.native(), &err);
    if (!ui.valid()) {
        fprintf(stderr, "igi1vm-gui: Nuklear failed: %s\n", err.message());
        return 4;
    }
    struct nk_context *ctx = ui.native();
    gui_apply_theme(ctx);

    int frames_left = app.frame_limit > 0 ? app.frame_limit : 0;
    int shot_frames = app.shot_path[0] != '\0' ? (frames_left > 0 ? frames_left : 4) : 0;
    int rendered = 0;
    int running = 1;
    while (running) {
        if (app.quit)
            running = 0;
        SDL_Event event;
        ui.input_begin();
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_EVENT_QUIT)
                running = 0;
            ui.handle_event(&event);
        }
        ui.input_end();

        int width = 1400;
        int height = 880;
        win.size(&width, &height, &err);
        gui_apply_theme(ctx);
        draw.set_color(gui_active_palette.backdrop.r, gui_active_palette.backdrop.g,
                       gui_active_palette.backdrop.b, 255, &err);
        draw.clear(&err);
        draw_frame(ctx, &app, (float)width, (float)height);
        ui.render(1);
        rendered++;

        if (shot_frames > 0) {
            shot_frames--;
            if (shot_frames == 0) {
                if (!save_screenshot(draw.native(), app.shot_path))
                    fprintf(stderr, "igi1vm-gui: screenshot failed: %s\n",
                            SDL_GetError());
                running = 0;
            }
        }
        if (frames_left > 0 && rendered >= frames_left)
            running = 0;
    }
    return 0;
}
