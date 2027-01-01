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
 *   igi1vm-gui --screen NAME         disassembly | run | inspector | opcodes | settings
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
#include "editor.hp"

extern int stbi_write_png(const char *filename, int w, int h, int comp,
                          const void *data, int stride_in_bytes);

#define GUI_SCREEN_INSPECTOR 1
#define GUI_SCREEN_OPCODES 2
#define GUI_SCREEN_RUN 3
#define GUI_SCREEN_SETTINGS 4
#define GUI_ROWS_SHOWN 240

class GuiApp {
    GuiModel model;
    GuiEditor editor;
    SDL_Window *window;
    int screen;
    int frame_limit;
    int quit;
    int cursor_line;
    char shot_path[GUI_PATH_CHARS];
    char opcode_filter[64];
    int opcode_selected;

    int run(int argc, char **argv);
    void draw_frame(struct nk_context *ctx, float width, float height);
    void draw_title_bar(struct nk_context *ctx);
    void draw_screen_tab(struct nk_context *ctx, int screen_index,
                         const char *label);
    void draw_vm_controls(struct nk_context *ctx);
    void draw_run(struct nk_context *ctx);
    void draw_inspector(struct nk_context *ctx);
    void draw_opcode_row(struct nk_context *ctx, const GuiOpcodeRow *row,
                         int row_index);
    void draw_opcodes(struct nk_context *ctx, float height);
    void draw_settings(struct nk_context *ctx);
    void draw_main(struct nk_context *ctx, float width, float height);
    void draw_toolbar(struct nk_context *ctx);
    void draw_editor_pane(struct nk_context *ctx, float width, float height);
    void draw_output_pane(struct nk_context *ctx, float height);
    void draw_status_bar(struct nk_context *ctx);
    void draw_workspace_panel(struct nk_context *ctx);
    void draw_binary_inspector(struct nk_context *ctx);
    void draw_supported_formats(struct nk_context *ctx);
    void draw_privacy_note(struct nk_context *ctx);
    void open_chosen_file(const char *chosen);
    int compile_editor(void);
    int compile_editor_to(const char *qvm_path);
    int decompile_editor(void);
    int validate_editor(void);
    void save_editor(void);
    void draw_file_tab(struct nk_context *ctx, float width);
};

/* Native file picker: SDL_ShowOpenFileDialog (NSOpenPanel on macOS).  The
 * dialog is asynchronous, so the callback only records the chosen path and the
 * frame loop applies it on the next frame. */
#define GUI_FILE_OPEN 0
#define GUI_FILE_SAVE_SOURCE 1
#define GUI_FILE_SAVE_QVM 2

typedef struct GuiFileRequest {
    SDL_AtomicInt ready;
    SDL_AtomicInt target;
    char path[GUI_PATH_CHARS];
} GuiFileRequest;

static GuiFileRequest gui_file_request;

static void SDLCALL gui_file_chosen(void *userdata, const char * const *filelist,
                                    int filter)
{
    GuiFileRequest *request = (GuiFileRequest *)userdata;
    (void)filter;
    if (filelist == NULL || filelist[0] == NULL)
        return;
    snprintf(request->path, sizeof(request->path), "%s", filelist[0]);
    SDL_SetAtomicInt(&request->ready, 1);
}

static void gui_ask_for_file(SDL_Window *window, int target)
{
    static const SDL_DialogFileFilter open_filters[] = {
        { "QSC source or QVM image", "qsc;qas;qvm;txt" },
    };
    static const SDL_DialogFileFilter source_filters[] = {
        { "QSC source", "qsc;qas" },
    };
    static const SDL_DialogFileFilter image_filters[] = {
        { "QVM image", "qvm" },
    };
    SDL_SetAtomicInt(&gui_file_request.target, target);
    if (target == GUI_FILE_SAVE_SOURCE)
        SDL_ShowSaveFileDialog(gui_file_chosen, &gui_file_request, window,
                               source_filters, 1, NULL);
    else if (target == GUI_FILE_SAVE_QVM)
        SDL_ShowSaveFileDialog(gui_file_chosen, &gui_file_request, window,
                               image_filters, 1, NULL);
    else
        SDL_ShowOpenFileDialog(gui_file_chosen, &gui_file_request, window,
                               open_filters, 1, NULL, false);
}

static int gui_has_suffix(const char *path, const char *suffix)
{
    size_t path_length = strlen(path);
    size_t suffix_length = strlen(suffix);
    if (path_length <= suffix_length)
        return 0;
    return strcmp(path + path_length - suffix_length, suffix) == 0;
}

/* Apply a path chosen in the native dialog: a .qvm image is inspected and its
 * QSC text loaded into the editor, a source file opens straight in the editor. */
void GuiApp::open_chosen_file(const char *chosen)
{
    if (gui_has_suffix(chosen, ".qvm")) {
        this->model.open_qvm(chosen);
        this->editor.open_image(chosen);
        return;
    }
    this->editor.open_source(chosen);
    this->model.set_paths(NULL, chosen);
}

int GuiApp::decompile_editor(void)
{
    char qvm_path[GUI_PATH_CHARS];
    qvm_path[0] = '\0';
    if (gui_has_suffix(this->editor.path(), ".qvm"))
        snprintf(qvm_path, sizeof(qvm_path), "%s", this->editor.path());
    else if (this->model.qvm_path[0] != '\0')
        snprintf(qvm_path, sizeof(qvm_path), "%s", this->model.qvm_path);
    if (qvm_path[0] == '\0') {
        this->editor.record("Open a .qvm image before decompiling to QSC.");
        return GUI_EDITOR_FAILED;
    }
    return this->editor.open_image(qvm_path);
}

int GuiApp::compile_editor_to(const char *qvm_path)
{
    if (this->editor.compile_to(qvm_path) != GUI_EDITOR_OK)
        return GUI_EDITOR_FAILED;
    this->model.open_qvm(qvm_path);
    return GUI_EDITOR_OK;
}

int GuiApp::compile_editor(void)
{
    char qvm_path[GUI_PATH_CHARS];
    if (this->editor.path()[0] == '\0') {
        gui_ask_for_file(this->window, GUI_FILE_SAVE_QVM);
        return GUI_EDITOR_FAILED;
    }
    snprintf(qvm_path, sizeof(qvm_path), "%s", this->editor.path());
    int length = (int)strlen(qvm_path);
    if (length > 5 && (gui_has_suffix(qvm_path, ".qsc") || gui_has_suffix(qvm_path, ".qas")))
        snprintf(qvm_path + length - 4, 5, ".qvm");
    else
        snprintf(qvm_path + length, sizeof(qvm_path) - (size_t)length, ".qvm");
    return this->compile_editor_to(qvm_path);
}

int GuiApp::validate_editor(void)
{
    return this->editor.validate();
}

void GuiApp::save_editor(void)
{
    if (this->editor.path()[0] == '\0') {
        gui_ask_for_file(this->window, GUI_FILE_SAVE_SOURCE);
        return;
    }
    this->editor.save_source();
}

static void gui_apply_file_request(GuiApp *app)
{
    if (SDL_GetAtomicInt(&gui_file_request.ready) == 0)
        return;
    SDL_SetAtomicInt(&gui_file_request.ready, 0);
    char chosen[GUI_PATH_CHARS];
    snprintf(chosen, sizeof(chosen), "%s", gui_file_request.path);
    int target = SDL_GetAtomicInt(&gui_file_request.target);
    if (target == GUI_FILE_SAVE_SOURCE)
        app->editor.save_source_as(chosen);
    else if (target == GUI_FILE_SAVE_QVM)
        app->compile_editor_to(chosen);
    else
        app->open_chosen_file(chosen);
}

void GuiApp::draw_screen_tab(struct nk_context *ctx, int screen_index,
                             const char *label)
{
    nk_bool selected = (this->screen == screen_index) ? 1 : 0;
    if (nk_selectable_label(ctx, label, NK_TEXT_CENTERED | NK_TEXT_LEFT, &selected))
        this->screen = screen_index;
}

void GuiApp::draw_vm_controls(struct nk_context *ctx)
{
    GuiModel *model = &this->model;
    nk_layout_row_begin(ctx, NK_STATIC, 28.0f, 4);
    nk_layout_row_push(ctx, 110.0f);
    if (nk_button_label(ctx, "Load image"))
        model->load_vm();
    nk_layout_row_push(ctx, 110.0f);
    if (nk_button_label(ctx, "Step"))
        model->step();
    nk_layout_row_push(ctx, 110.0f);
    if (nk_button_label(ctx, "Run"))
        model->run();
    nk_layout_row_push(ctx, 110.0f);
    if (nk_button_label(ctx, "Reset"))
        model->reset_vm();
    nk_layout_row_end(ctx);
}

void GuiApp::draw_run(struct nk_context *ctx)
{
    GuiModel *model = &this->model;
    const igi1vm_vm_snapshot *snapshot = &model->snapshot;
    char value[GUI_TEXT_CHARS];

    nk_layout_row_dynamic(ctx, 22.0f, 1);
    nk_label_colored(ctx, "RUN", NK_TEXT_LEFT, GUI_COLOR(accent));
    nk_layout_row_dynamic(ctx, 16.0f, 1);
    nk_label_colored(ctx, "load a .qvm, step or run it, and read the outcome",
                     NK_TEXT_LEFT, GUI_COLOR(text_muted));

    this->draw_vm_controls(ctx);

    nk_layout_row_dynamic(ctx, 20.0f, 1);
    nk_label_colored(ctx, "IMAGE", NK_TEXT_LEFT, GUI_COLOR(accent));
    nk_layout_row_dynamic(ctx, 18.0f, 1);
    if (model->qvm_path[0] == '\0')
        nk_label_colored(ctx, "No image path set.  Enter one in the sidebar.", NK_TEXT_LEFT,
                         GUI_COLOR(text_dim));
    else
        nk_label(ctx, model->qvm_path, NK_TEXT_LEFT);
    if (model->has_image) {
        nk_layout_row_dynamic(ctx, 18.0f, 1);
        snprintf(value, sizeof(value), "version %u.%u   %u bytes   %u instructions   code %u / %u",
                 (unsigned)model->image_info.version_major,
                 (unsigned)model->image_info.version_minor,
                 (unsigned)model->image_info.file_size,
                 (unsigned)model->image_info.instruction_count,
                 (unsigned)model->image_info.code_offset,
                 (unsigned)model->image_info.code_size);
        nk_label_colored(ctx, value, NK_TEXT_LEFT, GUI_COLOR(text_muted));
    }

    nk_layout_row_dynamic(ctx, 20.0f, 1);
    nk_label_colored(ctx, "OUTCOME", NK_TEXT_LEFT, GUI_COLOR(accent));
    nk_layout_row_dynamic(ctx, 18.0f, 1);
    struct nk_color outcome_color = GUI_COLOR(text_muted);
    if (model->outcome == GUI_OUTCOME_ERROR)
        outcome_color = GUI_COLOR(error);
    else if (model->outcome == GUI_OUTCOME_STOPPED || model->outcome == GUI_OUTCOME_LOADED ||
             model->outcome == GUI_OUTCOME_STEPPED)
        outcome_color = GUI_COLOR(success);
    else if (model->outcome == GUI_OUTCOME_BUDGET)
        outcome_color = GUI_COLOR(warning);
    nk_label_colored(ctx, model->outcome_name(model->outcome), NK_TEXT_LEFT, outcome_color);

    if (!model->has_snapshot) {
        nk_layout_row_dynamic(ctx, 18.0f, 1);
        nk_label_colored(ctx, "Load the image or press Run to execute it.", NK_TEXT_LEFT,
                         GUI_COLOR(text_dim));
    } else {
        nk_layout_row_dynamic(ctx, 18.0f, 1);
        snprintf(value, sizeof(value), "instructions executed: %d",
                 (int)model->instructions_executed);
        nk_label_colored(ctx, value, NK_TEXT_LEFT, GUI_COLOR(text_muted));

        nk_layout_row_dynamic(ctx, 18.0f, 1);
        snprintf(value, sizeof(value), "pc %d   sp %d   tsp %d   stack depth %d",
                 (int)snapshot->pc, (int)snapshot->sp, (int)snapshot->tsp,
                 (int)snapshot->stack_depth);
        nk_label_colored(ctx, value, NK_TEXT_LEFT, GUI_COLOR(text_bright));

        nk_layout_row_dynamic(ctx, 18.0f, 1);
        if (snapshot->error == 0) {
            nk_label_colored(ctx, "error state: none", NK_TEXT_LEFT, GUI_COLOR(success));
        } else {
            snprintf(value, sizeof(value), "error state: %d (%s) at pc %d",
                     (int)snapshot->error, model->vm_error_name(snapshot->error),
                     (int)snapshot->error_pc);
            nk_label_colored(ctx, value, NK_TEXT_LEFT, GUI_COLOR(error));
        }

        if (snapshot->message[0] != '\0') {
            nk_layout_row_dynamic(ctx, 18.0f, 1);
            nk_label_colored_wrap(ctx, snapshot->message, GUI_COLOR(warning));
        }
    }

    if (model->error[0] != '\0') {
        nk_layout_row_dynamic(ctx, 18.0f, 1);
        nk_label_colored_wrap(ctx, model->error, GUI_COLOR(error));
    }
}

void GuiApp::draw_inspector(struct nk_context *ctx)
{
    GuiModel *model = &this->model;
    const igi1vm_vm_snapshot *snapshot = &model->snapshot;
    char value[64];

    this->draw_workspace_panel(ctx);
    this->draw_binary_inspector(ctx);
    this->draw_privacy_note(ctx);
    this->draw_supported_formats(ctx);
    if (!model->has_snapshot)
        return;

    nk_layout_row_dynamic(ctx, 22.0f, 1);
    nk_label_colored(ctx, "VM INSPECTOR", NK_TEXT_LEFT, GUI_COLOR(accent));
    nk_layout_row_dynamic(ctx, 16.0f, 1);
    nk_label_colored(ctx, "live machine state and operand stack after each step",
                     NK_TEXT_LEFT, GUI_COLOR(text_muted));

    this->draw_vm_controls(ctx);

    if (!model->has_snapshot) {
        nk_layout_row_dynamic(ctx, 18.0f, 1);
        nk_label_colored(ctx, "Step or run a .qvm to inspect pc, sp, stack cells and error state.",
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

    nk_layout_row_dynamic(ctx, 18.0f, 1);
    snprintf(value, sizeof(value), "outcome: %s   instructions executed: %d",
             model->outcome_name(model->outcome), (int)model->instructions_executed);
    nk_label_colored(ctx, value, NK_TEXT_LEFT,
                     model->outcome == GUI_OUTCOME_ERROR ? GUI_COLOR(error)
                                                         : GUI_COLOR(text_muted));

    nk_layout_row_dynamic(ctx, 18.0f, 1);
    if (snapshot->error == 0) {
        nk_label_colored(ctx, "error state: none", NK_TEXT_LEFT, GUI_COLOR(success));
    } else {
        snprintf(value, sizeof(value), "error state: %d (%s) at pc %d",
                 (int)snapshot->error, model->vm_error_name(snapshot->error),
                 (int)snapshot->error_pc);
        nk_label_colored(ctx, value, NK_TEXT_LEFT, GUI_COLOR(error));
    }

    if (model->error[0] != '\0') {
        nk_layout_row_dynamic(ctx, 18.0f, 1);
        nk_label_colored_wrap(ctx, model->error, GUI_COLOR(error));
    } else if (snapshot->message[0] != '\0') {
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
        int32_t type_tag = snapshot->stack_types[cell];
        float real = 0.0f;
        memcpy(&real, &snapshot->stack_values[cell], sizeof(real));
        snprintf(number, sizeof(number), "%d", cell);
        snprintf(cell_value, sizeof(cell_value), "%d", (int)snapshot->stack_values[cell]);
        if (type_tag == 2)
            snprintf(detail, sizeof(detail), "0x%08X   %.4f",
                     (unsigned)snapshot->stack_values[cell], (double)real);
        else
            snprintf(detail, sizeof(detail), "0x%08X",
                     (unsigned)snapshot->stack_values[cell]);
        nk_layout_row_begin(ctx, NK_STATIC, 18.0f, 4);
        nk_layout_row_push(ctx, 50.0f);
        nk_label_colored(ctx, number, NK_TEXT_LEFT, GUI_COLOR(text_dim));
        nk_layout_row_push(ctx, 110.0f);
        nk_label_colored(ctx, model->stack_type_name(snapshot->stack_types[cell]), NK_TEXT_LEFT,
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

void GuiApp::draw_opcode_row(struct nk_context *ctx,
                             const GuiOpcodeRow *row, int row_index)
{
    char code[16];
    snprintf(code, sizeof(code), "0x%02X", row->code);
    nk_bool selected = this->opcode_selected == row_index ? 1 : 0;

    nk_layout_row_begin(ctx, NK_STATIC, 16.0f, 7);
    nk_layout_row_push(ctx, 40.0f);
    nk_label_colored(ctx, code, NK_TEXT_LEFT,
                     this->opcode_selected == row_index ? GUI_COLOR(text) : GUI_COLOR(text_dim));
    nk_layout_row_push(ctx, 84.0f);
    if (nk_selectable_label(ctx, row->mnemonic, NK_TEXT_LEFT, &selected))
        this->opcode_selected = row_index;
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

void GuiApp::draw_opcodes(struct nk_context *ctx, float height)
{
    GuiModel *model = &this->model;
    const GuiOpcodeRow *table = model->opcode_table();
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
        if (model->opcode_matches(&table[index], this->opcode_filter))
            matches++;
    }
    char count[64];
    snprintf(count, sizeof(count), "%d / %d", matches, GUI_OPCODE_ROWS);

    nk_layout_row_begin(ctx, NK_STATIC, 26.0f, 5);
    nk_layout_row_push(ctx, 56.0f);
    nk_label_colored(ctx, "SEARCH", NK_TEXT_LEFT, GUI_COLOR(text_muted));
    nk_layout_row_push(ctx, 300.0f);
    nk_edit_string_zero_terminated(ctx, NK_EDIT_FIELD, this->opcode_filter,
                                   (int)sizeof(this->opcode_filter), nk_filter_default);
    nk_layout_row_push(ctx, 84.0f);
    if (nk_button_label(ctx, "Clear"))
        this->opcode_filter[0] = '\0';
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
            if (model->opcode_matches(&table[index], this->opcode_filter))
                this->draw_opcode_row(ctx, &table[index], index);
        }
        nk_group_end(ctx);
    }

    const GuiOpcodeRow *detail = NULL;
    if (this->opcode_selected >= 0 && this->opcode_selected < GUI_OPCODE_ROWS &&
        model->opcode_matches(&table[this->opcode_selected], this->opcode_filter))
        detail = &table[this->opcode_selected];
    if (detail == NULL) {
        for (int index = 0; index < GUI_OPCODE_ROWS; index++) {
            if (model->opcode_matches(&table[index], this->opcode_filter)) {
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

void GuiApp::draw_main(struct nk_context *ctx, float width, float height)
{
    nk_layout_row_begin(ctx, NK_STATIC, 26.0f, 4);
    nk_layout_row_push(ctx, 70.0f);
    this->draw_screen_tab(ctx, GUI_SCREEN_RUN, "Run");
    nk_layout_row_push(ctx, 90.0f);
    this->draw_screen_tab(ctx, GUI_SCREEN_INSPECTOR, "Inspector");
    nk_layout_row_push(ctx, 90.0f);
    this->draw_screen_tab(ctx, GUI_SCREEN_OPCODES, "Opcodes");
    nk_layout_row_push(ctx, 90.0f);
    this->draw_screen_tab(ctx, GUI_SCREEN_SETTINGS, "Settings");
    nk_layout_row_end(ctx);

    if (this->screen == GUI_SCREEN_RUN)
        this->draw_run(ctx);
    else if (this->screen == GUI_SCREEN_SETTINGS)
        this->draw_settings(ctx);
    else if (this->screen == GUI_SCREEN_OPCODES)
        this->draw_opcodes(ctx, height);
    else
        this->draw_inspector(ctx);
    (void)width;
}

void GuiApp::draw_toolbar(struct nk_context *ctx)
{
    nk_layout_row_begin(ctx, NK_DYNAMIC, 38.0f, 7);
    nk_layout_row_push(ctx, 0.10f);
    if (nk_button_label(ctx, "Open file"))
        gui_ask_for_file(this->window, GUI_FILE_OPEN);
    nk_layout_row_push(ctx, 0.07f);
    if (nk_button_label(ctx, "Save"))
        this->save_editor();
    nk_layout_row_push(ctx, 0.26f);
    nk_label(ctx, "", NK_TEXT_LEFT);
    nk_layout_row_push(ctx, 0.14f);
    nk_label_colored(ctx, "Compile target", NK_TEXT_RIGHT, GUI_COLOR(text_muted));
    nk_layout_row_push(ctx, 0.16f);
    nk_label_colored(ctx, "IGI 1 \u00b7 QVM 8.5", NK_TEXT_LEFT, GUI_COLOR(text));
    nk_layout_row_push(ctx, 0.11f);
    if (nk_button_label(ctx, "Validate"))
        this->validate_editor();
    nk_layout_row_push(ctx, 0.16f);
    if (nk_button_label(ctx, "Compile QVM"))
        this->compile_editor();
    nk_layout_row_end(ctx);
}

void GuiApp::draw_editor_pane(struct nk_context *ctx, float width, float height)
{
    GuiEditor *editor = &this->editor;
    char text[GUI_TEXT_CHARS];

    const char *base_name = editor->path();
    for (const char *cursor = editor->path(); *cursor != '\0'; cursor++) {
        if (*cursor == '/' || *cursor == '\\')
            base_name = cursor + 1;
    }
    nk_layout_row_begin(ctx, NK_DYNAMIC, 24.0f, 4);
    nk_layout_row_push(ctx, 0.30f);
    nk_label_colored(ctx, base_name[0] != '\0' ? base_name : "untitled.qsc", NK_TEXT_LEFT,
                     GUI_COLOR(text_bright));
    nk_layout_row_push(ctx, 0.10f);
    nk_label_colored(ctx, editor->is_dirty() ? "QSC \u00b7 modified" : "QSC", NK_TEXT_LEFT,
                     GUI_COLOR(text_dim));
    nk_layout_row_push(ctx, 0.30f);
    nk_label(ctx, "", NK_TEXT_LEFT);
    nk_layout_row_push(ctx, 0.30f);
    nk_layout_row_begin(ctx, NK_DYNAMIC, 22.0f, 2);
    nk_layout_row_push(ctx, 0.5f);
    nk_bool show_numbers = editor->line_numbers_visible() ? 1 : 0;
    if (nk_selectable_label(ctx, "Line numbers", NK_TEXT_LEFT, &show_numbers))
        editor->toggle_line_numbers();
    nk_layout_row_push(ctx, 0.5f);
    nk_bool show_opcodes = editor->opcodes_visible() ? 1 : 0;
    if (nk_selectable_label(ctx, "Opcodes", NK_TEXT_LEFT, &show_opcodes))
        editor->toggle_opcodes();
    nk_layout_row_end(ctx);
    nk_layout_row_end(ctx);

    float rows_height = height - 64.0f;
    if (rows_height < 100.0f)
        rows_height = 100.0f;
    nk_layout_row_begin(ctx, NK_DYNAMIC, rows_height, 1);
    nk_layout_row_push(ctx, 1.0f);
    if (nk_group_begin(ctx, "qsc-rows", NK_WINDOW_BORDER)) {
        if (editor->is_empty()) {
            nk_layout_row_dynamic(ctx, 24.0f, 1);
            nk_label_colored(ctx, "Open a QSC or QVM file to begin.", NK_TEXT_LEFT,
                             GUI_COLOR(text_muted));
            nk_layout_row_dynamic(ctx, 20.0f, 1);
            nk_label_colored(ctx, "Open file loads a .qsc/.qas source or decompiles a .qvm; "
                                   "Compile & download writes the .qvm back.",
                             NK_TEXT_LEFT, GUI_COLOR(text_dim));
        } else {
            float row_width = width - 230.0f;
            if (row_width < 160.0f)
                row_width = 160.0f;
            for (int index = 0; index < editor->line_total(); index++) {
                char *buffer = editor->line(index);
                char before[GUI_EDITOR_LINE_CHARS];
                snprintf(before, sizeof(before), "%s", buffer);
                int length = (int)strlen(buffer);
                nk_layout_row_begin(ctx, NK_STATIC, 20.0f, 3);
                if (editor->line_numbers_visible()) {
                    nk_layout_row_push(ctx, 40.0f);
                    snprintf(text, sizeof(text), "%d", index + 1);
                    nk_label_colored(ctx, text, NK_TEXT_RIGHT, GUI_COLOR(text_dim));
                } else {
                    nk_layout_row_push(ctx, 4.0f);
                    nk_label(ctx, "", NK_TEXT_LEFT);
                }
                if (editor->opcodes_visible()) {
                    nk_layout_row_push(ctx, 92.0f);
                    editor->line_opcode(index, text, (int)sizeof(text));
                    nk_label_colored(ctx, text, NK_TEXT_LEFT, GUI_COLOR(accent_strong));
                } else {
                    nk_layout_row_push(ctx, 4.0f);
                    nk_label(ctx, "", NK_TEXT_LEFT);
                }
                nk_layout_row_push(ctx, row_width);
                unsigned flags = nk_edit_string(ctx, NK_EDIT_FIELD, buffer, &length,
                                                GUI_EDITOR_LINE_CHARS - 1,
                                                nk_filter_default);
                if (flags & NK_EDIT_ACTIVE)
                    this->cursor_line = index;
                nk_layout_row_end(ctx);
                if (strcmp(before, buffer) != 0)
                    editor->mark_dirty();
            }
        }
        nk_group_end(ctx);
    }
    nk_layout_row_end(ctx);

    (void)text;
}

void GuiApp::draw_status_bar(struct nk_context *ctx)
{
    GuiEditor *editor = &this->editor;
    char text[GUI_TEXT_CHARS];
    snprintf(text, sizeof(text), "Ln %d, Col 1   UTF-8 \u00b7 QSC \u00b7 %d line%s%s",
             this->cursor_line + 1, editor->line_total(),
             editor->line_total() == 1 ? "" : "s",
             editor->is_dirty() ? "   (modified)" : "");
    nk_layout_row_dynamic(ctx, 20.0f, 1);
    nk_label_colored(ctx, text, NK_TEXT_LEFT, GUI_COLOR(text_muted));
}

void GuiApp::draw_output_pane(struct nk_context *ctx, float height)
{
    GuiEditor *editor = &this->editor;
    nk_layout_row_begin(ctx, NK_STATIC, 20.0f, 2);
    nk_layout_row_push(ctx, 70.0f);
    nk_label_colored(ctx, "OUTPUT", NK_TEXT_LEFT, GUI_COLOR(text_bright));
    nk_layout_row_push(ctx, 220.0f);
    nk_label_colored(ctx, "Toolchain messages", NK_TEXT_LEFT, GUI_COLOR(text_muted));
    nk_layout_row_end(ctx);

    nk_layout_row_begin(ctx, NK_DYNAMIC, height, 1);
    nk_layout_row_push(ctx, 1.0f);
    if (nk_group_begin(ctx, "output-lines", NK_WINDOW_BORDER)) {
        if (this->model.error[0] != '\0') {
            nk_layout_row_dynamic(ctx, 18.0f, 1);
            nk_label_colored_wrap(ctx, this->model.error, GUI_COLOR(error));
        }
        for (int index = 0; index < editor->log_total(); index++) {
            nk_layout_row_dynamic(ctx, 18.0f, 1);
            nk_label_colored_wrap(ctx, editor->log_text(index), GUI_COLOR(text));
        }
        if (editor->log_total() == 0 && this->model.error[0] == '\0') {
            nk_layout_row_dynamic(ctx, 18.0f, 1);
            nk_label_colored(ctx, this->model.status, NK_TEXT_LEFT, GUI_COLOR(text_dim));
        }
        nk_group_end(ctx);
    }
    nk_layout_row_end(ctx);
}

void GuiApp::draw_workspace_panel(struct nk_context *ctx)
{
    nk_layout_row_dynamic(ctx, 20.0f, 1);
    nk_label_colored(ctx, "WORKSPACE", NK_TEXT_LEFT, GUI_COLOR(accent));
    nk_layout_row_dynamic(ctx, 18.0f, 1);
    nk_label_colored(ctx, "QVM toolchain", NK_TEXT_LEFT, GUI_COLOR(text_bright));

    nk_layout_row_dynamic(ctx, 18.0f, 1);
    nk_label_colored(ctx, "Edit a QSC source script or open a compiled QVM to inspect and decompile it.",
                     NK_TEXT_LEFT, GUI_COLOR(text_muted));
    nk_layout_row_dynamic(ctx, 18.0f, 1);
    nk_label_colored(ctx, "01  Open your file", NK_TEXT_LEFT, GUI_COLOR(text_bright));
    nk_layout_row_dynamic(ctx, 18.0f, 1);
    nk_label_colored(ctx, "    QSC source or IGI QVM", NK_TEXT_LEFT, GUI_COLOR(text_dim));
    nk_layout_row_dynamic(ctx, 18.0f, 1);
    nk_label_colored(ctx, "02  Edit & validate", NK_TEXT_LEFT, GUI_COLOR(text_bright));
    nk_layout_row_dynamic(ctx, 18.0f, 1);
    nk_label_colored(ctx, "    Choose the target game", NK_TEXT_LEFT, GUI_COLOR(text_dim));
    nk_layout_row_dynamic(ctx, 18.0f, 1);
    nk_label_colored(ctx, "03  Compile & download", NK_TEXT_LEFT, GUI_COLOR(text_bright));
    nk_layout_row_dynamic(ctx, 18.0f, 1);
    nk_label_colored(ctx, "    Run the result in your game", NK_TEXT_LEFT, GUI_COLOR(text_dim));
}

void GuiApp::draw_binary_inspector(struct nk_context *ctx)
{
    char text[GUI_TEXT_CHARS];
    nk_layout_row_dynamic(ctx, 16.0f, 1);
    nk_label_colored(ctx, "BINARY INSPECTOR", NK_TEXT_LEFT, GUI_COLOR(text_dim));
    if (!this->model.has_image) {
        nk_layout_row_dynamic(ctx, 18.0f, 1);
        nk_label_colored_wrap(ctx,
                              "Open a .qvm file to detect its format and inspect the binary header.",
                              GUI_COLOR(text_muted));
        return;
    }
    const char *qvm_path = this->model.qvm_path;
    const char *base_name = qvm_path;
    for (const char *cursor = qvm_path; *cursor != '\0'; cursor++) {
        if (*cursor == '/' || *cursor == '\\')
            base_name = cursor + 1;
    }
    nk_layout_row_dynamic(ctx, 22.0f, 1);
    nk_label_colored(ctx, base_name, NK_TEXT_LEFT, GUI_COLOR(text_bright));
    nk_layout_row_dynamic(ctx, 18.0f, 1);
    snprintf(text, sizeof(text), "Detected game      IGI %s",
             this->model.image_info.version_major == 2 ? "2" : "1");
    nk_label_colored(ctx, text, NK_TEXT_LEFT, GUI_COLOR(text_muted));
    nk_layout_row_dynamic(ctx, 18.0f, 1);
    snprintf(text, sizeof(text), "QVM version        %u.%u",
             (unsigned)this->model.image_info.version_major,
             (unsigned)this->model.image_info.version_minor);
    nk_label_colored(ctx, text, NK_TEXT_LEFT, GUI_COLOR(text_muted));
    nk_layout_row_dynamic(ctx, 18.0f, 1);
    snprintf(text, sizeof(text), "Instructions       %u",
             (unsigned)this->model.image_info.instruction_count);
    nk_label_colored(ctx, text, NK_TEXT_LEFT, GUI_COLOR(text_muted));
    nk_layout_row_dynamic(ctx, 18.0f, 1);
    snprintf(text, sizeof(text), "Identifiers        %u",
             (unsigned)this->model.image_info.identifier_count);
    nk_label_colored(ctx, text, NK_TEXT_LEFT, GUI_COLOR(text_muted));
    nk_layout_row_dynamic(ctx, 18.0f, 1);
    snprintf(text, sizeof(text), "Strings            %u",
             (unsigned)this->model.image_info.string_count);
    nk_label_colored(ctx, text, NK_TEXT_LEFT, GUI_COLOR(text_muted));
    nk_layout_row_dynamic(ctx, 18.0f, 1);
    snprintf(text, sizeof(text), "File size          %u bytes",
             (unsigned)this->model.image_info.file_size);
    nk_label_colored(ctx, text, NK_TEXT_LEFT, GUI_COLOR(text_muted));

    nk_layout_row_dynamic(ctx, 28.0f, 1);
    if (nk_button_label(ctx, "Decompile to QSC"))
        this->decompile_editor();
    nk_layout_row_dynamic(ctx, 28.0f, 1);
    if (nk_button_label(ctx, "Download compiled QVM"))
        this->compile_editor();
}

void GuiApp::draw_privacy_note(struct nk_context *ctx)
{
    nk_layout_row_dynamic(ctx, 18.0f, 1);
    nk_label_colored(ctx, "Your files stay here.", NK_TEXT_LEFT, GUI_COLOR(text_bright));
    nk_layout_row_dynamic(ctx, 16.0f, 1);
    nk_label_colored_wrap(ctx, "Compilation runs on your device. Scripts and game files are never uploaded.",
                          GUI_COLOR(text_muted));
}

void GuiApp::draw_supported_formats(struct nk_context *ctx)
{
    nk_layout_row_dynamic(ctx, 20.0f, 1);
    nk_label_colored(ctx, "SUPPORTED FORMATS", NK_TEXT_LEFT, GUI_COLOR(accent));
    nk_layout_row_dynamic(ctx, 18.0f, 1);
    nk_label(ctx, "IGI 1 \u00b7 QVM 8.5", NK_TEXT_LEFT);
    nk_layout_row_dynamic(ctx, 18.0f, 1);
    nk_label(ctx, "IGI 2 \u00b7 QVM 8.7", NK_TEXT_LEFT);
    nk_layout_row_dynamic(ctx, 18.0f, 1);
    nk_label(ctx, "QSC source scripts", NK_TEXT_LEFT);
}

void GuiApp::draw_title_bar(struct nk_context *ctx)
{
    nk_layout_row_begin(ctx, NK_DYNAMIC, 40.0f, 5);
    nk_layout_row_push(ctx, 0.05f);
    nk_label_colored(ctx, "</>", NK_TEXT_CENTERED, GUI_COLOR(accent));
    nk_layout_row_push(ctx, 0.30f);
    nk_label_colored(ctx, "IGI QVM EDITOR", NK_TEXT_LEFT, GUI_COLOR(text_bright));
    nk_layout_row_push(ctx, 0.35f);
    nk_label_colored(ctx, "PROJECT IGI \u00b7 SCRIPT WORKSPACE", NK_TEXT_LEFT,
                     GUI_COLOR(text_dim));
    nk_layout_row_push(ctx, 0.15f);
    nk_label_colored(ctx, this->model.error[0] == '\0' ? "Engine ready" : "Engine error",
                     NK_TEXT_RIGHT,
                     this->model.error[0] == '\0' ? GUI_COLOR(text_muted)
                                                   : GUI_COLOR(error));
    nk_layout_row_push(ctx, 0.15f);
    char theme_label[48];
    snprintf(theme_label, sizeof(theme_label), "Theme: %s",
             gui_theme_active() == GUI_THEME_LIGHT ? "Light" : "Dark");
    if (nk_button_label(ctx, theme_label)) {
        int next = gui_theme_active() == GUI_THEME_LIGHT ? GUI_THEME_DARK : GUI_THEME_LIGHT;
        this->model.set_theme(next);
        gui_theme_select(next);
    }
    nk_layout_row_end(ctx);
}

void GuiApp::draw_settings(struct nk_context *ctx)
{
    char settings_path[GUI_PATH_CHARS];
    this->model.settings_path(settings_path, sizeof(settings_path));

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
        nk_bool dark_selected = this->model.theme == GUI_THEME_DARK ? 1 : 0;
        if (nk_selectable_label(ctx, "Dark", NK_TEXT_LEFT, &dark_selected) &&
            this->model.theme != GUI_THEME_DARK) {
            this->model.set_theme(GUI_THEME_DARK);
            gui_theme_select(this->model.theme);
        }
        nk_layout_row_push(ctx, 120.0f);
        nk_bool light_selected = this->model.theme == GUI_THEME_LIGHT ? 1 : 0;
        if (nk_selectable_label(ctx, "Light", NK_TEXT_LEFT, &light_selected) &&
            this->model.theme != GUI_THEME_LIGHT) {
            this->model.set_theme(GUI_THEME_LIGHT);
            gui_theme_select(this->model.theme);
        }
        nk_layout_row_end(ctx);

        nk_layout_row_dynamic(ctx, 16.0f, 1);
        nk_label_colored(ctx,
                         this->model.theme == GUI_THEME_LIGHT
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

void GuiApp::draw_frame(struct nk_context *ctx, float width, float height)
{
    if (nk_begin(ctx, "IGI 1 VM",
                 nk_rect(0.0f, 0.0f, width, height),
                 NK_WINDOW_NO_SCROLLBAR | NK_WINDOW_BACKGROUND)) {
        this->draw_title_bar(ctx);
        this->draw_toolbar(ctx);

        float body_height = height - 190.0f;
        if (body_height < 200.0f)
            body_height = 200.0f;
        nk_layout_row_begin(ctx, NK_DYNAMIC, body_height, 2);
        nk_layout_row_push(ctx, 0.72f);
        if (nk_group_begin(ctx, "editor-column", NK_WINDOW_BORDER)) {
            this->draw_editor_pane(ctx, width * 0.72f, body_height - 180.0f);
            this->draw_output_pane(ctx, 70.0f);
            this->draw_status_bar(ctx);
            nk_group_end(ctx);
        }
        nk_layout_row_push(ctx, 0.28f);
        if (nk_group_begin(ctx, "side-column", NK_WINDOW_BORDER)) {
            this->draw_main(ctx, width * 0.28f, body_height);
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
    if (strcmp(name, "run") == 0)
        return GUI_SCREEN_RUN;
    if (strcmp(name, "inspector") == 0)
        return GUI_SCREEN_INSPECTOR;
    if (strcmp(name, "opcodes") == 0 || strcmp(name, "opcode") == 0)
        return GUI_SCREEN_OPCODES;
    if (strcmp(name, "settings") == 0)
        return GUI_SCREEN_SETTINGS;
    return GUI_SCREEN_INSPECTOR;
}

int GuiApp::run(int argc, char **argv)
{
    int run_on_start = 0;

    memset(this, 0, sizeof(GuiApp));
    this->opcode_selected = -1;
    this->model.init();
    this->editor.init();
    for (int index = 1; index < argc; index++) {
        if (strcmp(argv[index], "--qvm") == 0 && index + 1 < argc)
            this->model.set_paths(argv[++index], NULL);
        else if ((strcmp(argv[index], "--qas") == 0 || strcmp(argv[index], "--qsc") == 0) &&
                 index + 1 < argc) {
            this->model.set_paths(NULL, argv[++index]);
            this->editor.open_source(argv[index]);
        }
        else if (strcmp(argv[index], "--screen") == 0 && index + 1 < argc)
            this->screen = parse_screen_name(argv[++index]);
        else if (strcmp(argv[index], "--shot") == 0 && index + 1 < argc)
            snprintf(this->shot_path, sizeof(this->shot_path), "%s", argv[++index]);
        else if (strcmp(argv[index], "--frames") == 0 && index + 1 < argc)
            this->frame_limit = atoi(argv[++index]);
        else if (strcmp(argv[index], "--run") == 0)
            run_on_start = 1;
        else if (strcmp(argv[index], "--theme") == 0 && index + 1 < argc)
            this->model.theme = strcmp(argv[++index], "light") == 0 ? GUI_THEME_LIGHT
                                                                   : GUI_THEME_DARK;
    }
    gui_theme_select(this->model.theme);

    if (this->model.qvm_path[0] != '\0') {
        this->model.open_qvm(this->model.qvm_path);
        if (this->editor.is_empty())
            this->editor.open_image(this->model.qvm_path);
    }
    if (run_on_start && this->model.qvm_path[0] != '\0')
        this->model.run();

    Error err = Error();
    sdl core = sdl((unsigned)(SDL_INIT_VIDEO | SDL_INIT_EVENTS), &err);
    if (!core.valid()) {
        fprintf(stderr, "igi1vm-gui: SDL init failed: %s\n", err.message());
        return 1;
    }
    unsigned window_flags = this->shot_path[0] != '\0' ? (unsigned)SDL_WINDOW_HIDDEN
                                                      : (unsigned)SDL_WINDOW_RESIZABLE;
    window win = window("IGI 1 VM", 1400, 880, window_flags, &err);
    if (!win.valid()) {
        fprintf(stderr, "igi1vm-gui: window failed: %s\n", err.message());
        return 2;
    }
    const char *driver = this->shot_path[0] != '\0' ? "software" : NULL;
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
    this->window = win.native();
    struct nk_context *ctx = ui.native();
    gui_apply_theme(ctx);

    int frames_left = this->frame_limit > 0 ? this->frame_limit : 0;
    int shot_frames = this->shot_path[0] != '\0' ? (frames_left > 0 ? frames_left : 4) : 0;
    int rendered = 0;
    int running = 1;
    while (running) {
        if (this->quit)
            running = 0;
        SDL_Event event;
        ui.input_begin();
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_EVENT_QUIT)
                running = 0;
            ui.handle_event(&event);
        }
        ui.input_end();

        gui_apply_file_request(this);

        int width = 1400;
        int height = 880;
        win.size(&width, &height, &err);
        gui_apply_theme(ctx);
        draw.set_color(gui_active_palette.backdrop.r, gui_active_palette.backdrop.g,
                       gui_active_palette.backdrop.b, 255, &err);
        draw.clear(&err);
        this->draw_frame(ctx, (float)width, (float)height);
        ui.render(1);
        rendered++;

        if (shot_frames > 0) {
            shot_frames--;
            if (shot_frames == 0) {
                if (!save_screenshot(draw.native(), this->shot_path))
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

int main(int argc, char **argv)
{
    GuiApp app;
    return app.run(argc, argv);
}
