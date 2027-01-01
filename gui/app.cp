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
 *   igi1vm-gui --screen NAME         disassembly | inspector | opcodes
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

extern int stbi_write_png(const char *filename, int w, int h, int comp,
                          const void *data, int stride_in_bytes);

#define GUI_SCREEN_DISASSEMBLY 0
#define GUI_SCREEN_INSPECTOR 1
#define GUI_SCREEN_OPCODES 2
#define GUI_SCREEN_RUN 3
#define GUI_ROWS_SHOWN 240

typedef struct GuiApp {
    GuiModel model;
    SDL_Window *window;
    int screen;
    int frame_limit;
    char shot_path[GUI_PATH_CHARS];
    char opcode_filter[64];
} GuiApp;

/* Native file picker: SDL_ShowOpenFileDialog (NSOpenPanel on macOS).  The
 * dialog is asynchronous, so the callback only records the chosen path and the
 * frame loop applies it on the next frame. */
#define GUI_FILE_QVM 0
#define GUI_FILE_QAS 1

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
    static const SDL_DialogFileFilter image_filters[] = {
        { "QVM image or QAS script", "qvm;qas" },
    };
    static const SDL_DialogFileFilter script_filters[] = {
        { "QAS script", "qas" },
    };
    SDL_SetAtomicInt(&gui_file_request.target, target);
    if (target == GUI_FILE_QAS)
        SDL_ShowOpenFileDialog(gui_file_chosen, &gui_file_request, window,
                               script_filters, 1, NULL, false);
    else
        SDL_ShowOpenFileDialog(gui_file_chosen, &gui_file_request, window,
                               image_filters, 1, NULL, false);
}

static int gui_has_suffix(const char *path, const char *suffix)
{
    size_t path_length = strlen(path);
    size_t suffix_length = strlen(suffix);
    if (path_length <= suffix_length)
        return 0;
    return strcmp(path + path_length - suffix_length, suffix) == 0;
}

/* Apply a path chosen in the native dialog: a .qvm opens, a .qas assembles
 * into a .qvm first and then opens. */
static void gui_apply_file_request(GuiApp *app)
{
    if (SDL_GetAtomicInt(&gui_file_request.ready) == 0)
        return;
    SDL_SetAtomicInt(&gui_file_request.ready, 0);
    char chosen[GUI_PATH_CHARS];
    snprintf(chosen, sizeof(chosen), "%s", gui_file_request.path);
    int target = SDL_GetAtomicInt(&gui_file_request.target);

    if (target == GUI_FILE_QAS || gui_has_suffix(chosen, ".qas")) {
        gui_model_set_paths(&app->model, "", chosen);
        app->screen = GUI_SCREEN_DISASSEMBLY;
        if (gui_model_assemble(&app->model) == GUI_OK)
            gui_model_open_qvm(&app->model, app->model.qvm_path);
        return;
    }
    app->screen = GUI_SCREEN_DISASSEMBLY;
    gui_model_open_qvm(&app->model, chosen);
}

static int gui_contains_ignore_case(const char *haystack, const char *needle)
{
    if (needle == NULL || needle[0] == '\0')
        return 1;
    size_t needle_length = strlen(needle);
    for (size_t index = 0; haystack[index] != '\0'; index++) {
        size_t matched = 0;
        while (matched < needle_length && haystack[index + matched] != '\0' &&
               tolower((unsigned char)haystack[index + matched]) ==
                   tolower((unsigned char)needle[matched]))
            matched++;
        if (matched == needle_length)
            return 1;
    }
    return 0;
}

static void draw_sidebar(struct nk_context *ctx, GuiApp *app)
{
    GuiModel *model = &app->model;
    char line[GUI_TEXT_CHARS];

    nk_layout_row_dynamic(ctx, 20.0f, 1);
    nk_label_colored(ctx, "FILES", NK_TEXT_LEFT, nk_rgb(125, 211, 252));

    nk_layout_row_dynamic(ctx, 16.0f, 1);
    nk_label_colored(ctx, "QVM image", NK_TEXT_LEFT, nk_rgb(148, 163, 184));
    nk_layout_row_dynamic(ctx, 26.0f, 1);
    nk_edit_string_zero_terminated(ctx, NK_EDIT_FIELD, model->qvm_path,
                                   GUI_PATH_CHARS, nk_filter_default);

    nk_layout_row_dynamic(ctx, 16.0f, 1);
    nk_label_colored(ctx, "QAS text", NK_TEXT_LEFT, nk_rgb(148, 163, 184));
    nk_layout_row_dynamic(ctx, 26.0f, 1);
    nk_edit_string_zero_terminated(ctx, NK_EDIT_FIELD, model->qas_path,
                                   GUI_PATH_CHARS, nk_filter_default);
    nk_layout_row_dynamic(ctx, 26.0f, 1);
    if (nk_button_label(ctx, "Choose QAS file..."))
        gui_ask_for_file(app->window, GUI_FILE_QAS);

    nk_layout_row_dynamic(ctx, 28.0f, 1);
    if (nk_button_label(ctx, "Open QVM file...")) {
        app->screen = GUI_SCREEN_DISASSEMBLY;
        gui_ask_for_file(app->window, GUI_FILE_QVM);
    }
    nk_layout_row_dynamic(ctx, 28.0f, 1);
    if (nk_button_label(ctx, "Open typed path")) {
        app->screen = GUI_SCREEN_DISASSEMBLY;
        gui_model_open_qvm(model, model->qvm_path);
    }

    nk_layout_row_dynamic(ctx, 20.0f, 1);
    nk_label_colored(ctx, "ACTIONS", NK_TEXT_LEFT, nk_rgb(125, 211, 252));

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
    nk_label_colored(ctx, "STATUS", NK_TEXT_LEFT, nk_rgb(125, 211, 252));
    nk_layout_row_dynamic(ctx, 34.0f, 1);
    if (model->error[0] != '\0')
        nk_label_colored_wrap(ctx, model->error, nk_rgb(248, 113, 113));
    else
        nk_label_colored_wrap(ctx, model->status, nk_rgb(203, 213, 225));

    if (model->has_image) {
        nk_layout_row_dynamic(ctx, 20.0f, 1);
        nk_label_colored(ctx, "IMAGE", NK_TEXT_LEFT, nk_rgb(125, 211, 252));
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
        nk_label_colored(ctx, "VM SUMMARY", NK_TEXT_LEFT, nk_rgb(125, 211, 252));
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
    nk_label_colored(ctx, number, NK_TEXT_LEFT, nk_rgb(100, 116, 139));
    nk_layout_row_push(ctx, 110.0f);
    nk_label_colored(ctx, mnemonic, NK_TEXT_LEFT, nk_rgb(56, 189, 248));
    nk_layout_row_push(ctx, 600.0f);
    nk_label(ctx, space != NULL ? space + 1 : "", NK_TEXT_LEFT);
    nk_layout_row_end(ctx);
}

static void draw_disassembly(struct nk_context *ctx, GuiApp *app, float height)
{
    GuiModel *model = &app->model;
    char header[GUI_TEXT_CHARS];

    nk_layout_row_dynamic(ctx, 22.0f, 1);
    nk_label_colored(ctx, "DISASSEMBLY", NK_TEXT_LEFT, nk_rgb(125, 211, 252));

    nk_layout_row_dynamic(ctx, 16.0f, 1);
    if (model->row_count == 0) {
        nk_label_colored(ctx, "No disassembly loaded. Open a .qvm image or press Disassemble.",
                         NK_TEXT_LEFT, nk_rgb(148, 163, 184));
    } else {
        snprintf(header, sizeof(header), "%d lines from %s%s", model->row_count,
                 model->qas_path,
                 model->row_count > GUI_ROWS_SHOWN ? " (first 240 shown)" : "");
        nk_label_colored(ctx, header, NK_TEXT_LEFT, nk_rgb(148, 163, 184));
    }

    nk_layout_row_dynamic(ctx, height - 70.0f, 1);
    if (nk_group_begin(ctx, "disassembly_rows", NK_WINDOW_BORDER)) {
        int shown = model->row_count < GUI_ROWS_SHOWN ? model->row_count : GUI_ROWS_SHOWN;
        for (int row = 0; row < shown; row++)
            draw_disassembly_row(ctx, model, row);
        if (shown == 0) {
            nk_layout_row_dynamic(ctx, 18.0f, 1);
            nk_label_colored(ctx, "Load a .qvm image and its recovered QVM text appears here.",
                             NK_TEXT_LEFT, nk_rgb(100, 116, 139));
        }
        nk_group_end(ctx);
    }
}

static void draw_vm_controls(struct nk_context *ctx, GuiApp *app)
{
    GuiModel *model = &app->model;
    nk_layout_row_begin(ctx, NK_STATIC, 28.0f, 4);
    nk_layout_row_push(ctx, 110.0f);
    if (nk_button_label(ctx, "Load image"))
        gui_model_load_vm(model);
    nk_layout_row_push(ctx, 110.0f);
    if (nk_button_label(ctx, "Step"))
        gui_model_step(model);
    nk_layout_row_push(ctx, 110.0f);
    if (nk_button_label(ctx, "Run"))
        gui_model_run(model);
    nk_layout_row_push(ctx, 110.0f);
    if (nk_button_label(ctx, "Reset"))
        gui_model_reset_vm(model);
    nk_layout_row_end(ctx);
}

static void draw_run(struct nk_context *ctx, GuiApp *app)
{
    GuiModel *model = &app->model;
    const igi1vm_vm_snapshot *snapshot = &model->snapshot;
    char value[GUI_TEXT_CHARS];

    nk_layout_row_dynamic(ctx, 22.0f, 1);
    nk_label_colored(ctx, "RUN", NK_TEXT_LEFT, nk_rgb(125, 211, 252));
    nk_layout_row_dynamic(ctx, 16.0f, 1);
    nk_label_colored(ctx, "load a .qvm, step or run it, and read the outcome",
                     NK_TEXT_LEFT, nk_rgb(148, 163, 184));

    draw_vm_controls(ctx, app);

    nk_layout_row_dynamic(ctx, 20.0f, 1);
    nk_label_colored(ctx, "IMAGE", NK_TEXT_LEFT, nk_rgb(125, 211, 252));
    nk_layout_row_dynamic(ctx, 18.0f, 1);
    if (model->qvm_path[0] == '\0')
        nk_label_colored(ctx, "No image path set.  Enter one in the sidebar.", NK_TEXT_LEFT,
                         nk_rgb(100, 116, 139));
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
        nk_label_colored(ctx, value, NK_TEXT_LEFT, nk_rgb(148, 163, 184));
    }

    nk_layout_row_dynamic(ctx, 20.0f, 1);
    nk_label_colored(ctx, "OUTCOME", NK_TEXT_LEFT, nk_rgb(125, 211, 252));
    nk_layout_row_dynamic(ctx, 18.0f, 1);
    struct nk_color outcome_color = nk_rgb(148, 163, 184);
    if (model->outcome == GUI_OUTCOME_ERROR)
        outcome_color = nk_rgb(248, 113, 113);
    else if (model->outcome == GUI_OUTCOME_STOPPED || model->outcome == GUI_OUTCOME_LOADED ||
             model->outcome == GUI_OUTCOME_STEPPED)
        outcome_color = nk_rgb(74, 222, 128);
    else if (model->outcome == GUI_OUTCOME_BUDGET)
        outcome_color = nk_rgb(251, 191, 36);
    nk_label_colored(ctx, gui_outcome_name(model->outcome), NK_TEXT_LEFT, outcome_color);

    if (!model->has_snapshot) {
        nk_layout_row_dynamic(ctx, 18.0f, 1);
        nk_label_colored(ctx, "Load the image or press Run to execute it.", NK_TEXT_LEFT,
                         nk_rgb(100, 116, 139));
    } else {
        nk_layout_row_dynamic(ctx, 18.0f, 1);
        snprintf(value, sizeof(value), "instructions executed: %d",
                 (int)model->instructions_executed);
        nk_label_colored(ctx, value, NK_TEXT_LEFT, nk_rgb(148, 163, 184));

        nk_layout_row_dynamic(ctx, 18.0f, 1);
        snprintf(value, sizeof(value), "pc %d   sp %d   tsp %d   stack depth %d",
                 (int)snapshot->pc, (int)snapshot->sp, (int)snapshot->tsp,
                 (int)snapshot->stack_depth);
        nk_label_colored(ctx, value, NK_TEXT_LEFT, nk_rgb(248, 250, 252));

        nk_layout_row_dynamic(ctx, 18.0f, 1);
        if (snapshot->error == 0) {
            nk_label_colored(ctx, "error state: none", NK_TEXT_LEFT, nk_rgb(74, 222, 128));
        } else {
            snprintf(value, sizeof(value), "error state: %d (%s) at pc %d",
                     (int)snapshot->error, gui_vm_error_name(snapshot->error),
                     (int)snapshot->error_pc);
            nk_label_colored(ctx, value, NK_TEXT_LEFT, nk_rgb(248, 113, 113));
        }

        if (snapshot->message[0] != '\0') {
            nk_layout_row_dynamic(ctx, 18.0f, 1);
            nk_label_colored_wrap(ctx, snapshot->message, nk_rgb(251, 191, 36));
        }
    }

    if (model->error[0] != '\0') {
        nk_layout_row_dynamic(ctx, 18.0f, 1);
        nk_label_colored_wrap(ctx, model->error, nk_rgb(248, 113, 113));
    }
}

static void draw_inspector(struct nk_context *ctx, GuiApp *app)
{
    GuiModel *model = &app->model;
    const igi1vm_vm_snapshot *snapshot = &model->snapshot;
    char value[64];

    nk_layout_row_dynamic(ctx, 22.0f, 1);
    nk_label_colored(ctx, "VM INSPECTOR", NK_TEXT_LEFT, nk_rgb(125, 211, 252));
    nk_layout_row_dynamic(ctx, 16.0f, 1);
    nk_label_colored(ctx, "live machine state and operand stack after each step",
                     NK_TEXT_LEFT, nk_rgb(148, 163, 184));

    draw_vm_controls(ctx, app);

    if (!model->has_snapshot) {
        nk_layout_row_dynamic(ctx, 18.0f, 1);
        nk_label_colored(ctx, "Step or run a .qvm to inspect pc, sp, stack cells and error state.",
                         NK_TEXT_LEFT, nk_rgb(100, 116, 139));
        return;
    }

    nk_layout_row_begin(ctx, NK_STATIC, 18.0f, 5);
    nk_layout_row_push(ctx, 130.0f);
    nk_label_colored(ctx, "PC", NK_TEXT_LEFT, nk_rgb(148, 163, 184));
    nk_layout_row_push(ctx, 130.0f);
    nk_label_colored(ctx, "SP", NK_TEXT_LEFT, nk_rgb(148, 163, 184));
    nk_layout_row_push(ctx, 130.0f);
    nk_label_colored(ctx, "TSP", NK_TEXT_LEFT, nk_rgb(148, 163, 184));
    nk_layout_row_push(ctx, 130.0f);
    nk_label_colored(ctx, "ERROR", NK_TEXT_LEFT, nk_rgb(148, 163, 184));
    nk_layout_row_push(ctx, 130.0f);
    nk_label_colored(ctx, "STOP", NK_TEXT_LEFT, nk_rgb(148, 163, 184));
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
    nk_label_colored(ctx, pc_text, NK_TEXT_LEFT, nk_rgb(248, 250, 252));
    nk_layout_row_push(ctx, 130.0f);
    nk_label_colored(ctx, sp_text, NK_TEXT_LEFT, nk_rgb(248, 250, 252));
    nk_layout_row_push(ctx, 130.0f);
    nk_label_colored(ctx, tsp_text, NK_TEXT_LEFT, nk_rgb(248, 250, 252));
    nk_layout_row_push(ctx, 130.0f);
    nk_label_colored(ctx, error_text, NK_TEXT_LEFT,
                     snapshot->error == 0 ? nk_rgb(74, 222, 128) : nk_rgb(248, 113, 113));
    nk_layout_row_push(ctx, 130.0f);
    nk_label_colored(ctx, stop_text, NK_TEXT_LEFT,
                     snapshot->stop ? nk_rgb(74, 222, 128) : nk_rgb(248, 250, 252));
    nk_layout_row_end(ctx);

    nk_layout_row_dynamic(ctx, 18.0f, 1);
    snprintf(value, sizeof(value), "code size: %d   stack size: %d   depth: %d   error pc: %d",
             (int)snapshot->code_size, (int)snapshot->stack_size,
             (int)snapshot->stack_depth, (int)snapshot->error_pc);
    nk_label_colored(ctx, value, NK_TEXT_LEFT, nk_rgb(148, 163, 184));

    nk_layout_row_dynamic(ctx, 18.0f, 1);
    snprintf(value, sizeof(value), "outcome: %s   instructions executed: %d",
             gui_outcome_name(model->outcome), (int)model->instructions_executed);
    nk_label_colored(ctx, value, NK_TEXT_LEFT,
                     model->outcome == GUI_OUTCOME_ERROR ? nk_rgb(248, 113, 113)
                                                         : nk_rgb(148, 163, 184));

    nk_layout_row_dynamic(ctx, 18.0f, 1);
    if (snapshot->error == 0) {
        nk_label_colored(ctx, "error state: none", NK_TEXT_LEFT, nk_rgb(74, 222, 128));
    } else {
        snprintf(value, sizeof(value), "error state: %d (%s) at pc %d",
                 (int)snapshot->error, gui_vm_error_name(snapshot->error),
                 (int)snapshot->error_pc);
        nk_label_colored(ctx, value, NK_TEXT_LEFT, nk_rgb(248, 113, 113));
    }

    if (model->error[0] != '\0') {
        nk_layout_row_dynamic(ctx, 18.0f, 1);
        nk_label_colored_wrap(ctx, model->error, nk_rgb(248, 113, 113));
    } else if (snapshot->message[0] != '\0') {
        nk_layout_row_dynamic(ctx, 18.0f, 1);
        nk_label_colored_wrap(ctx, snapshot->message, nk_rgb(251, 191, 36));
    }

    nk_layout_row_dynamic(ctx, 22.0f, 1);
    nk_label_colored(ctx, "STACK CELLS", NK_TEXT_LEFT, nk_rgb(125, 211, 252));

    nk_layout_row_begin(ctx, NK_STATIC, 18.0f, 4);
    nk_layout_row_push(ctx, 50.0f);
    nk_label_colored(ctx, "#", NK_TEXT_LEFT, nk_rgb(148, 163, 184));
    nk_layout_row_push(ctx, 110.0f);
    nk_label_colored(ctx, "TYPE", NK_TEXT_LEFT, nk_rgb(148, 163, 184));
    nk_layout_row_push(ctx, 130.0f);
    nk_label_colored(ctx, "VALUE", NK_TEXT_LEFT, nk_rgb(148, 163, 184));
    nk_layout_row_push(ctx, 240.0f);
    nk_label_colored(ctx, "HEX / FLOAT", NK_TEXT_LEFT, nk_rgb(148, 163, 184));
    nk_layout_row_end(ctx);

    int shown = snapshot->stack_depth < IGI1VM_SNAPSHOT_STACK_CELLS
                    ? (int)snapshot->stack_depth
                    : IGI1VM_SNAPSHOT_STACK_CELLS;
    if (shown <= 0) {
        nk_layout_row_dynamic(ctx, 18.0f, 1);
        nk_label_colored(ctx, "(empty)", NK_TEXT_LEFT, nk_rgb(100, 116, 139));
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
        nk_label_colored(ctx, number, NK_TEXT_LEFT, nk_rgb(100, 116, 139));
        nk_layout_row_push(ctx, 110.0f);
        nk_label_colored(ctx, gui_stack_type_name(snapshot->stack_types[cell]), NK_TEXT_LEFT,
                         nk_rgb(125, 211, 252));
        nk_layout_row_push(ctx, 130.0f);
        nk_label(ctx, cell_value, NK_TEXT_LEFT);
        nk_layout_row_push(ctx, 240.0f);
        nk_label_colored(ctx, detail, NK_TEXT_LEFT, nk_rgb(148, 163, 184));
        nk_layout_row_end(ctx);
    }

    nk_layout_row_dynamic(ctx, 20.0f, 1);
    if (model->roundtrip_ok)
        nk_label_colored(ctx, "round-trip byte-identical", NK_TEXT_LEFT,
                         nk_rgb(74, 222, 128));
    else
        nk_label_colored(ctx, "round-trip not checked yet", NK_TEXT_LEFT,
                         nk_rgb(100, 116, 139));
}

static void draw_opcode_row(struct nk_context *ctx, const GuiOpcodeRow *row,
                            struct nk_color color)
{
    char code[16];
    snprintf(code, sizeof(code), "0x%02X", row->code);
    nk_layout_row_begin(ctx, NK_STATIC, 16.0f, 7);
    nk_layout_row_push(ctx, 44.0f);
    nk_label_colored(ctx, code, NK_TEXT_LEFT, nk_rgb(100, 116, 139));
    nk_layout_row_push(ctx, 76.0f);
    nk_label_colored(ctx, row->mnemonic, NK_TEXT_LEFT, nk_rgb(56, 189, 248));
    nk_layout_row_push(ctx, 86.0f);
    nk_label(ctx, row->encoding, NK_TEXT_LEFT);
    nk_layout_row_push(ctx, 140.0f);
    nk_label(ctx, row->operand, NK_TEXT_LEFT);
    nk_layout_row_push(ctx, 150.0f);
    nk_label(ctx, row->stack, NK_TEXT_LEFT);
    nk_layout_row_push(ctx, 200.0f);
    nk_label(ctx, row->handler, NK_TEXT_LEFT);
    nk_layout_row_push(ctx, 120.0f);
    nk_label_colored(ctx, row->quake, NK_TEXT_LEFT, color);
    nk_layout_row_end(ctx);
}

static void draw_opcodes(struct nk_context *ctx, GuiApp *app, float height)
{
    const GuiOpcodeRow *table = gui_opcode_table();
    if (table == NULL)
        return;

    nk_layout_row_dynamic(ctx, 22.0f, 1);
    nk_label_colored(ctx, "OPCODE REFERENCE", NK_TEXT_LEFT, nk_rgb(125, 211, 252));
    nk_layout_row_dynamic(ctx, 16.0f, 1);
    nk_label_colored(ctx, "Project I.G.I. QVM instruction set", NK_TEXT_LEFT,
                     nk_rgb(148, 163, 184));

    nk_layout_row_begin(ctx, NK_STATIC, 26.0f, 2);
    nk_layout_row_push(ctx, 300.0f);
    nk_edit_string_zero_terminated(ctx, NK_EDIT_FIELD, app->opcode_filter,
                                   (int)sizeof(app->opcode_filter), nk_filter_default);
    nk_layout_row_push(ctx, 260.0f);
    nk_label_colored(ctx, "filter mnemonic, handler or Quake III name", NK_TEXT_LEFT,
                     nk_rgb(100, 116, 139));
    nk_layout_row_end(ctx);

    nk_layout_row_begin(ctx, NK_STATIC, 18.0f, 7);
    nk_layout_row_push(ctx, 44.0f);
    nk_label_colored(ctx, "OP", NK_TEXT_LEFT, nk_rgb(148, 163, 184));
    nk_layout_row_push(ctx, 76.0f);
    nk_label_colored(ctx, "MNEMONIC", NK_TEXT_LEFT, nk_rgb(148, 163, 184));
    nk_layout_row_push(ctx, 86.0f);
    nk_label_colored(ctx, "ENCODING", NK_TEXT_LEFT, nk_rgb(148, 163, 184));
    nk_layout_row_push(ctx, 140.0f);
    nk_label_colored(ctx, "OPERAND", NK_TEXT_LEFT, nk_rgb(148, 163, 184));
    nk_layout_row_push(ctx, 150.0f);
    nk_label_colored(ctx, "STACK", NK_TEXT_LEFT, nk_rgb(148, 163, 184));
    nk_layout_row_push(ctx, 200.0f);
    nk_label_colored(ctx, "HANDLER", NK_TEXT_LEFT, nk_rgb(148, 163, 184));
    nk_layout_row_push(ctx, 120.0f);
    nk_label_colored(ctx, "QUAKE III", NK_TEXT_LEFT, nk_rgb(148, 163, 184));
    nk_layout_row_end(ctx);

    nk_layout_row_dynamic(ctx, height - 120.0f, 1);
    if (nk_group_begin(ctx, "opcode_rows", NK_WINDOW_BORDER)) {
        for (int index = 0; index < GUI_OPCODE_ROWS; index++) {
            const GuiOpcodeRow *row = &table[index];
            char haystack[192];
            if (app->opcode_filter[0] != '\0') {
                snprintf(haystack, sizeof(haystack), "%s %s %s", row->mnemonic,
                         row->handler, row->quake);
                if (!gui_contains_ignore_case(haystack, app->opcode_filter))
                    continue;
            }
            draw_opcode_row(ctx, row, nk_rgb(148, 163, 184));
        }
        nk_group_end(ctx);
    }
}

static void draw_main(struct nk_context *ctx, GuiApp *app, float width, float height)
{
    nk_layout_row_begin(ctx, NK_STATIC, 26.0f, 4);
    nk_layout_row_push(ctx, 120.0f);
    draw_screen_tab(ctx, app, GUI_SCREEN_DISASSEMBLY, "Disassembly");
    nk_layout_row_push(ctx, 120.0f);
    draw_screen_tab(ctx, app, GUI_SCREEN_RUN, "Run");
    nk_layout_row_push(ctx, 120.0f);
    draw_screen_tab(ctx, app, GUI_SCREEN_INSPECTOR, "Inspector");
    nk_layout_row_push(ctx, 150.0f);
    draw_screen_tab(ctx, app, GUI_SCREEN_OPCODES, "Opcode Reference");
    nk_layout_row_end(ctx);

    if (app->screen == GUI_SCREEN_DISASSEMBLY)
        draw_disassembly(ctx, app, height);
    else if (app->screen == GUI_SCREEN_RUN)
        draw_run(ctx, app);
    else if (app->screen == GUI_SCREEN_INSPECTOR)
        draw_inspector(ctx, app);
    else
        draw_opcodes(ctx, app, height);
    (void)width;
}

static void draw_frame(struct nk_context *ctx, GuiApp *app, float width, float height)
{
    if (nk_begin(ctx, "IGI 1 VM",
                 nk_rect(0.0f, 0.0f, width, height),
                 NK_WINDOW_NO_SCROLLBAR | NK_WINDOW_BACKGROUND)) {
        char title[128];
        snprintf(title, sizeof(title),
                 "IGI 1 VM   Project I.G.I. (2000) QVM assembler, disassembler and VM   v%s",
                 igi1vm_version());
        nk_layout_row_dynamic(ctx, 24.0f, 1);
        nk_label_colored(ctx, title, NK_TEXT_LEFT, nk_rgb(248, 250, 252));

        nk_layout_row_begin(ctx, NK_DYNAMIC, height - 76.0f, 2);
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
    if (strcmp(name, "run") == 0)
        return GUI_SCREEN_RUN;
    if (strcmp(name, "inspector") == 0)
        return GUI_SCREEN_INSPECTOR;
    if (strcmp(name, "opcodes") == 0 || strcmp(name, "opcode") == 0)
        return GUI_SCREEN_OPCODES;
    return GUI_SCREEN_DISASSEMBLY;
}

int main(int argc, char **argv)
{
    static GuiApp app;
    int run_on_start = 0;

    memset(&app, 0, sizeof(app));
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
    }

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
    window win = window("IGI 1 VM", 1400, 880, window_flags, &err);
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
    app.window = win.native();
    struct nk_context *ctx = ui.native();
    ui.style_window_color(13, 18, 32);
    ui.style_text_color(226, 232, 240);
    ui.style_button_color(29, 78, 216, 37, 99, 235, 30, 64, 175);
    ui.style_button_text_color(241, 245, 249);
    ui.style_button_rounding(5);
    ui.style_button_padding(10, 5);
    ui.style_window_padding(10, 8);
    ui.style_window_spacing(6, 6);

    int frames_left = app.frame_limit > 0 ? app.frame_limit : 0;
    int shot_frames = app.shot_path[0] != '\0' ? (frames_left > 0 ? frames_left : 4) : 0;
    int rendered = 0;
    int running = 1;
    while (running) {
        SDL_Event event;
        ui.input_begin();
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_EVENT_QUIT)
                running = 0;
            ui.handle_event(&event);
        }
        ui.input_end();

        gui_apply_file_request(&app);

        int width = 1400;
        int height = 880;
        win.size(&width, &height, &err);
        draw.set_color(8, 15, 28, 255, &err);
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
