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
#include <ctype.h>

#include "cplus/cplus.h"
#include "stdlib/error.hp"
#include "stdlib/window.hp"
#include "stdlib/graphics.hp"
#include "stdlib/gui.hp"

#include "model.hp"
#include "theme.hp"
#include "editor.hp"
#include "syntax.hp"
#include "explorer.hp"

extern int stbi_write_png(const char *filename, int w, int h, int comp,
                          const void *data, int stride_in_bytes);

#define GUI_SCREEN_INSPECTOR 1
#define GUI_SCREEN_OPCODES 2
#define GUI_SCREEN_RUN 3
#define GUI_SCREEN_SETTINGS 4
#define GUI_ROWS_SHOWN 240
#define GUI_TAB_MAX 2
#define GUI_LOG_MAX 200
#define GUI_LOG_CHARS 220

#define GUI_LOG_ERROR 0
#define GUI_LOG_WARN 1
#define GUI_LOG_INFO 2
#define GUI_LOG_DEBUG 3

static const char *gui_log_level_names[] = { "Error", "Warning", "Information", "Debug" };

class GuiApp {
    GuiModel model;
    GuiSyntax syntax;
    GuiExplorer explorer;
    int show_explorer;
    int cplus_document;
    GuiEditor documents[GUI_TAB_MAX];
    int active_tab;
    int tab_count;
    int runtime;
    SDL_Window *window;
    int screen;
    int frame_limit;
    int quit;
    int cursor_line;
    int editing_line;
    int editor_focus;
    int listing;
    int find_open;
    int find_line;
    int find_column;
    char find_text[128];
    char replace_text[128];
    int log_count;
    int log_level;
    int log_lines[GUI_LOG_MAX];
    char log_text_lines[GUI_LOG_MAX][GUI_LOG_CHARS];
    char shot_path[GUI_PATH_CHARS];
    char opcode_filter[64];
    int opcode_selected;

    int run(int argc, char **argv);
    void draw_frame(struct nk_context *ctx, float width, float height);
    void draw_title_bar(struct nk_context *ctx);
    void draw_menu_bar(struct nk_context *ctx);
    void draw_document_tabs(struct nk_context *ctx);
    void draw_find_bar(struct nk_context *ctx);
    void handle_shortcut(unsigned key, unsigned modifiers);
    void log_event(int level, const char *message);
    void draw_log_panel(struct nk_context *ctx);
    void draw_explorer_pane(struct nk_context *ctx, float height);
    struct nk_color syntax_colour(int kind);
    int line_tokens(GuiEditor *editor, int index, GuiToken *tokens, int max_tokens);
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
    void draw_binary_inspector(struct nk_context *ctx);
    void open_chosen_file(const char *chosen);
    int compile_editor(void);
    int compile_editor_to(const char *qvm_path);
    int decompile_editor(void);
    int validate_editor(void);
    void save_editor(void);
    void draw_file_tab(struct nk_context *ctx, float width);
    GuiEditor *editor(void);
    void open_in_new_tab(const char *chosen);
    void close_tab(void);
    int open_path(const char *path);
    void apply_chosen(int target, const char *chosen);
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
    const char *tail = path + path_length - suffix_length;
    for (size_t index = 0; index < suffix_length; index++) {
        if (tolower((unsigned char)tail[index]) != tolower((unsigned char)suffix[index]))
            return 0;
    }
    return 1;
}

/* The retail tree ships QSC source under a .QVM extension (the AI scripts, for
 * one), so the extension cannot decide how a file is opened: the LOOP magic of
 * a compiled image does.  A file that does not start with it is plain text. */
static int gui_file_is_qvm(const char *path)
{
    FILE *stream = fopen(path, "rb");
    if (stream == NULL)
        return 0;
    char magic[4] = { 0, 0, 0, 0 };
    size_t got = fread(magic, 1, sizeof(magic), stream);
    fclose(stream);
    return got == sizeof(magic) && memcmp(magic, "LOOP", 4) == 0;
}

void GuiApp::open_chosen_file(const char *chosen)
{
    GuiEditor *editor = &this->documents[this->active_tab];
    if (gui_has_suffix(chosen, ".qvm")) {
        this->model.open_qvm(chosen);
        editor->open_image(chosen);
        return;
    }
    editor->open_source(chosen);
    this->model.set_paths(NULL, chosen);
}

int GuiApp::decompile_editor(void)
{
    GuiEditor *editor = &this->documents[this->active_tab];
    char qvm_path[GUI_PATH_CHARS];
    qvm_path[0] = '\0';
    if (gui_file_is_qvm(editor->path()))
        snprintf(qvm_path, sizeof(qvm_path), "%s", editor->path());
    else if (this->model.qvm_path[0] != '\0')
        snprintf(qvm_path, sizeof(qvm_path), "%s", this->model.qvm_path);
    if (qvm_path[0] == '\0') {
        editor->record("Open a .qvm image before decompiling to QSC.");
        return GUI_EDITOR_FAILED;
    }
    return editor->open_image_listing(qvm_path, this->listing);
}

int GuiApp::compile_editor_to(const char *qvm_path)
{
    GuiEditor *editor = &this->documents[this->active_tab];
    if (editor->compile_to(qvm_path) != GUI_EDITOR_OK)
        return GUI_EDITOR_FAILED;
    this->model.open_qvm(qvm_path);
    return GUI_EDITOR_OK;
}

/* Compiling never writes into the folder a file was opened from: the .qvm
 * path always comes from the Save dialog, so the user chooses where the
 * compiled image lands. */
int GuiApp::compile_editor(void)
{
    gui_ask_for_file(this->window, GUI_FILE_SAVE_QVM);
    return GUI_EDITOR_OK;
}

int GuiApp::validate_editor(void)
{
    GuiEditor *editor = &this->documents[this->active_tab];
    return editor->validate();
}

/* Saving a buffer that came from an image (or from a source that ships under
 * a .qvm name) goes through the Save dialog; only a file opened as source is
 * written back in place. */
void GuiApp::save_editor(void)
{
    GuiEditor *editor = &this->documents[this->active_tab];
    const char *path = editor->path();
    if (path[0] == '\0' || gui_has_suffix(path, ".qvm")) {
        gui_ask_for_file(this->window, GUI_FILE_SAVE_SOURCE);
        return;
    }
    editor->save_source();
}

static void gui_apply_file_request(GuiApp *app)
{
    if (SDL_GetAtomicInt(&gui_file_request.ready) == 0)
        return;
    SDL_SetAtomicInt(&gui_file_request.ready, 0);
    char chosen[GUI_PATH_CHARS];
    snprintf(chosen, sizeof(chosen), "%s", gui_file_request.path);
    int target = SDL_GetAtomicInt(&gui_file_request.target);
    app->apply_chosen(target, chosen);
}

void GuiApp::apply_chosen(int target, const char *chosen)
{
    GuiEditor *editor = &this->documents[this->active_tab];
    if (target == GUI_FILE_SAVE_SOURCE)
        editor->save_source_as(chosen);
    else if (target == GUI_FILE_SAVE_QVM)
        this->compile_editor_to(chosen);
    else
        this->open_path(chosen);
}

GuiEditor *GuiApp::editor(void)
{
    return &this->documents[this->active_tab];
}

/* Open a path in the current tab when it is still empty, otherwise in a new
 * tab (up to GUI_TAB_MAX documents open at once). */
int GuiApp::open_path(const char *path)
{
    GuiEditor *editor = &this->documents[this->active_tab];
    GuiEditor *current = this->editor();
    if (current->is_empty() && current->path()[0] == '\0') {
        this->open_chosen_file(path);
        return GUI_EDITOR_OK;
    }
    if (this->tab_count >= GUI_TAB_MAX) {
        current->record("Both tabs are in use: close one before opening another file.");
        return GUI_EDITOR_FAILED;
    }
    this->tab_count++;
    this->active_tab = this->tab_count - 1;
    editor->init();
    this->open_chosen_file(path);
    return GUI_EDITOR_OK;
}

void GuiApp::close_tab(void)
{
    GuiEditor *editor = &this->documents[this->active_tab];
    editor->init();
    if (this->tab_count > 1 && this->active_tab == this->tab_count - 1) {
        this->tab_count--;
        this->active_tab = this->tab_count - 1;
    }
    this->editing_line = -1;
}

void GuiApp::handle_shortcut(unsigned key, unsigned modifiers)
{
    (void)modifiers;
    if (key == SDLK_O)
        gui_ask_for_file(this->window, GUI_FILE_OPEN);
    else if (key == SDLK_S)
        this->save_editor();
    else if (key == SDLK_F)
        this->find_open = !this->find_open;
    else if (key == SDLK_W)
        this->close_tab();
    else if (key == SDLK_Q)
        this->quit = 1;
    else if (key == SDLK_E)
        this->editor_focus = !this->editor_focus;
    else if (key == SDLK_Z)
        this->documents[this->active_tab].undo();
    else if (key == SDLK_Y)
        this->documents[this->active_tab].redo();
}

struct nk_color GuiApp::syntax_colour(int kind)
{
    if (kind == GUI_SYNTAX_KEYWORD)
        return GUI_COLOR(accent);
    if (kind == GUI_SYNTAX_TYPE || kind == GUI_SYNTAX_BUILTIN_TYPE)
        return GUI_COLOR(success);
    if (kind == GUI_SYNTAX_FUNCTION_CALL)
        return GUI_COLOR(accent_strong);
    if (kind == GUI_SYNTAX_CONSTANT || kind == GUI_SYNTAX_NUMBER)
        return GUI_COLOR(warning);
    if (kind == GUI_SYNTAX_STRING || kind == GUI_SYNTAX_CHAR_LITERAL)
        return GUI_COLOR(success);
    if (kind == GUI_SYNTAX_LINE_COMMENT || kind == GUI_SYNTAX_BLOCK_COMMENT)
        return GUI_COLOR(text_dim);
    if (kind == GUI_SYNTAX_PREPROCESSOR)
        return GUI_COLOR(accent_strong);
    if (kind == GUI_SYNTAX_OPERATOR || kind == GUI_SYNTAX_PUNCTUATION)
        return GUI_COLOR(text_muted);
    return GUI_COLOR(text);
}

/* Pick the tokenizer for the open document: C-Plus sources (.cp/.hp) use the
 * C+ lexer, QSC/QAS/QVM text uses the QSC tokenizer. */
int GuiApp::line_tokens(GuiEditor *editor, int index, GuiToken *tokens, int max_tokens)
{
    const char *path = editor->path();
    int length = (int)strlen(path);
    int is_cplus = 0;
    if (length > 3) {
        const char *tail = path + length - 3;
        is_cplus = (tail[0] == '.' && (tail[1] == 'c' || tail[1] == 'h') && tail[2] == 'p');
    }
    if (!is_cplus)
        return this->syntax.tokenize_qsc(editor->line_text(index), tokens, max_tokens);
    GuiSyntaxToken cplus_tokens[GUI_SYNTAX_TOKEN_MAX];
    int state = GUI_SYNTAX_STATE_NORMAL;
    for (int line_index = 0; line_index < index; line_index++) {
        this->syntax.tokenize(editor->line_text(line_index), &state, cplus_tokens,
                              GUI_SYNTAX_TOKEN_MAX);
    }
    int count = this->syntax.tokenize(editor->line_text(index), &state, cplus_tokens,
                                      GUI_SYNTAX_TOKEN_MAX);
    if (count > max_tokens)
        count = max_tokens;
    for (int token_index = 0; token_index < count; token_index++) {
        tokens[token_index].start = cplus_tokens[token_index].start;
        tokens[token_index].length = cplus_tokens[token_index].length;
        tokens[token_index].kind = cplus_tokens[token_index].kind;
    }
    return count;
}

void GuiApp::draw_explorer_pane(struct nk_context *ctx, float height)
{
    GuiExplorer *explorer = &this->explorer;
    nk_layout_row_begin(ctx, NK_DYNAMIC, 22.0f, 2);
    nk_layout_row_push(ctx, 0.7f);
    nk_label_colored(ctx, "FILES", NK_TEXT_LEFT, GUI_COLOR(accent));
    nk_layout_row_push(ctx, 0.3f);
    if (nk_button_label(ctx, "Refresh"))
        explorer->refresh();
    nk_layout_row_end(ctx);

    nk_layout_row_dynamic(ctx, height - 30.0f, 1);
    if (nk_group_begin(ctx, "explorer_list", NK_WINDOW_BORDER)) {
        for (int index = 0; index < explorer->count(); index++) {
            nk_layout_row_dynamic(ctx, 18.0f, 1);
            char label[GUI_PATH_CHARS];
            const char *name = explorer->name(index);
            if (explorer->is_directory(index))
                snprintf(label, sizeof(label), "%s %s/",
                         explorer->is_expanded(explorer->path(index)) ? "v" : ">", name);
            else
                snprintf(label, sizeof(label), "   %s", name);
            nk_bool selected = 0;
            if (nk_selectable_label(ctx, label, NK_TEXT_LEFT, &selected)) {
                if (explorer->is_directory(index)) {
                    explorer->toggle(index);
                } else {
                    this->open_path(explorer->path(index));
                    this->log_event(GUI_LOG_INFO, "Opened from the explorer");
                }
            }
        }
        nk_group_end(ctx);
    }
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
        nk_label_colored(ctx, "No image path set.  Open a .qvm image.", NK_TEXT_LEFT,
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

    this->draw_binary_inspector(ctx);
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
    nk_layout_row_begin(ctx, NK_DYNAMIC, 34.0f, 11);
    nk_layout_row_push(ctx, 0.12f);
    nk_label_colored(ctx, "IGI 1 \u00b7 QVM 8.5", NK_TEXT_LEFT, GUI_COLOR(accent));
    nk_layout_row_push(ctx, 0.09f);
    if (nk_button_label(ctx, "Assemble"))
        this->compile_editor();
    nk_layout_row_push(ctx, 0.09f);
    if (nk_button_label(ctx, "Compile"))
        this->validate_editor();
    nk_layout_row_push(ctx, 0.10f);
    if (nk_button_label(ctx, "Decompile"))
        this->decompile_editor();
    nk_layout_row_push(ctx, 0.09f);
    if (nk_button_label(ctx, "Run")) {
        this->screen = GUI_SCREEN_RUN;
        this->log_event(GUI_LOG_INFO, "Run: executing the loaded image");
        this->model.run();
    }
    nk_layout_row_push(ctx, 0.09f);
    if (nk_button_label(ctx, "Step")) {
        this->screen = GUI_SCREEN_RUN;
        this->model.step();
    }
    nk_layout_row_push(ctx, 0.09f);
    if (nk_button_label(ctx, "Reset"))
        this->model.reset_vm();
    nk_layout_row_push(ctx, 0.05f);
    nk_label(ctx, "", NK_TEXT_LEFT);
    nk_layout_row_push(ctx, 0.09f);
    if (nk_button_label(ctx, "Find"))
        this->find_open = !this->find_open;
    nk_layout_row_push(ctx, 0.15f);
    if (nk_button_label(ctx, this->editor_focus ? "Stop editing" : "Edit text"))
        this->editor_focus = !this->editor_focus;
    nk_layout_row_end(ctx);
}

void GuiApp::log_event(int level, const char *message)
{
    if (level > this->log_level)
        return;
    if (this->log_count >= GUI_LOG_MAX) {
        for (int index = 0; index < GUI_LOG_MAX - 1; index++) {
            this->log_lines[index] = this->log_lines[index + 1];
            snprintf(this->log_text_lines[index], GUI_LOG_CHARS, "%s",
                     this->log_text_lines[index + 1]);
        }
        this->log_count = GUI_LOG_MAX - 1;
    }
    this->log_lines[this->log_count] = level;
    snprintf(this->log_text_lines[this->log_count], GUI_LOG_CHARS, "%s", message);
    this->log_count++;
}

void GuiApp::draw_log_panel(struct nk_context *ctx)
{
    nk_layout_row_dynamic(ctx, 20.0f, 1);
    nk_label_colored(ctx, "LOG", NK_TEXT_LEFT, GUI_COLOR(accent));
    nk_layout_row_begin(ctx, NK_STATIC, 26.0f, 3);
    nk_layout_row_push(ctx, 120.0f);
    nk_label_colored(ctx, "Log level", NK_TEXT_LEFT, GUI_COLOR(text_muted));
    nk_layout_row_push(ctx, 200.0f);
    this->log_level = nk_combo(ctx, gui_log_level_names, 4, this->log_level, 24,
                               nk_vec2(180.0f, 120.0f));
    nk_layout_row_push(ctx, 100.0f);
    if (nk_button_label(ctx, "Clear"))
        this->log_count = 0;
    nk_layout_row_end(ctx);

    nk_layout_row_dynamic(ctx, 160.0f, 1);
    if (nk_group_begin(ctx, "log_panel", NK_WINDOW_BORDER)) {
        for (int index = 0; index < this->log_count; index++) {
            nk_layout_row_dynamic(ctx, 16.0f, 1);
            int level = this->log_lines[index];
            struct nk_color colour = GUI_COLOR(text_muted);
            if (level == GUI_LOG_ERROR)
                colour = GUI_COLOR(error);
            else if (level == GUI_LOG_WARN)
                colour = GUI_COLOR(warning);
            else if (level == GUI_LOG_INFO)
                colour = GUI_COLOR(text);
            nk_label_colored_wrap(ctx, this->log_text_lines[index], colour);
        }
        nk_group_end(ctx);
    }
}

void GuiApp::draw_menu_bar(struct nk_context *ctx)
{
    GuiEditor *editor = &this->documents[this->active_tab];
    nk_menubar_begin(ctx);
    nk_layout_row_begin(ctx, NK_STATIC, 22.0f, 6);
    nk_layout_row_push(ctx, 60.0f);
    if (nk_menu_begin_label(ctx, "File", NK_TEXT_LEFT, nk_vec2(240.0f, 210.0f))) {
        nk_layout_row_dynamic(ctx, 22.0f, 1);
        if (nk_menu_item_label(ctx, "Open...            Ctrl+O", NK_TEXT_LEFT))
            gui_ask_for_file(this->window, GUI_FILE_OPEN);
        if (nk_menu_item_label(ctx, "Save               Ctrl+S", NK_TEXT_LEFT))
            this->save_editor();
        if (nk_menu_item_label(ctx, "Save As...", NK_TEXT_LEFT))
            gui_ask_for_file(this->window, GUI_FILE_SAVE_SOURCE);
        if (nk_menu_item_label(ctx, "Close tab          Ctrl+W", NK_TEXT_LEFT))
            this->close_tab();
        if (nk_menu_item_label(ctx, "Assemble to QVM...", NK_TEXT_LEFT))
            this->compile_editor();
        if (nk_menu_item_label(ctx, "Decompile to QSC", NK_TEXT_LEFT))
            this->decompile_editor();
        if (nk_menu_item_label(ctx, "Verify round-trip", NK_TEXT_LEFT)) {
            this->log_event(GUI_LOG_INFO, "Verifying the disassembly round-trip");
            if (this->model.verify_roundtrip() == GUI_OK)
                this->log_event(GUI_LOG_INFO, "Round-trip verified: reassembled byte-identically");
            else
                this->log_event(GUI_LOG_ERROR, this->model.error);
        }
        if (nk_menu_item_label(ctx, "Quit               Ctrl+Q", NK_TEXT_LEFT))
            this->quit = 1;
        nk_menu_end(ctx);
    }
    nk_layout_row_push(ctx, 60.0f);
    if (nk_menu_begin_label(ctx, "Edit", NK_TEXT_LEFT, nk_vec2(240.0f, 140.0f))) {
        nk_layout_row_dynamic(ctx, 22.0f, 1);
        if (nk_menu_item_label(ctx, "Undo               Ctrl+Z", NK_TEXT_LEFT))
            this->documents[this->active_tab].undo();
        if (nk_menu_item_label(ctx, "Redo               Ctrl+Y", NK_TEXT_LEFT))
            this->documents[this->active_tab].redo();
        if (nk_menu_item_label(ctx, "Go to Line         Ctrl+G", NK_TEXT_LEFT)) {
            int target_line = atoi(this->find_text);
            if (target_line > 0) {
                this->documents[this->active_tab].caret_at(target_line - 1, 0);
                this->editor_focus = 1;
            }
        }
        if (nk_menu_item_label(ctx, "Find...            Ctrl+F", NK_TEXT_LEFT))
            this->find_open = 1;
        if (nk_menu_item_label(ctx, "Find next          F3", NK_TEXT_LEFT)) {
            int line = 0;
            int column = 0;
            if (editor->find_next(this->find_text, this->find_line + 1, &line, &column)) {
                this->cursor_line = line;
                this->find_line = line;
                this->find_column = column;
            }
        }
        if (nk_menu_item_label(ctx, "Replace all", NK_TEXT_LEFT))
            editor->replace_all(this->find_text, this->replace_text);
        nk_menu_end(ctx);
    }
    nk_layout_row_push(ctx, 60.0f);
    if (nk_menu_begin_label(ctx, "Run", NK_TEXT_LEFT, nk_vec2(200.0f, 130.0f))) {
        nk_layout_row_dynamic(ctx, 22.0f, 1);
        if (nk_menu_item_label(ctx, "Run                F5", NK_TEXT_LEFT)) {
            this->screen = GUI_SCREEN_RUN;
            this->model.run();
        }
        if (nk_menu_item_label(ctx, "Step               F10", NK_TEXT_LEFT)) {
            this->screen = GUI_SCREEN_RUN;
            this->model.step();
        }
        if (nk_menu_item_label(ctx, "Reset", NK_TEXT_LEFT))
            this->model.reset_vm();
        nk_menu_end(ctx);
    }
    nk_layout_row_push(ctx, 70.0f);
    if (nk_menu_begin_label(ctx, "View", NK_TEXT_LEFT, nk_vec2(220.0f, 180.0f))) {
        nk_layout_row_dynamic(ctx, 22.0f, 1);
        if (nk_menu_item_label(ctx, "Run pane", NK_TEXT_LEFT))
            this->screen = GUI_SCREEN_RUN;
        if (nk_menu_item_label(ctx, "Inspector", NK_TEXT_LEFT))
            this->screen = GUI_SCREEN_INSPECTOR;
        if (nk_menu_item_label(ctx, "Opcodes", NK_TEXT_LEFT))
            this->screen = GUI_SCREEN_OPCODES;
        if (nk_menu_item_label(ctx, "Settings", NK_TEXT_LEFT))
            this->screen = GUI_SCREEN_SETTINGS;
        if (nk_menu_item_label(ctx, "Line numbers", NK_TEXT_LEFT))
            editor->toggle_line_numbers();
        if (nk_menu_item_label(ctx, "Opcode column", NK_TEXT_LEFT))
            editor->toggle_opcodes();
        nk_menu_end(ctx);
    }
    nk_layout_row_push(ctx, 70.0f);
    if (nk_menu_begin_label(ctx, "Settings", NK_TEXT_LEFT, nk_vec2(210.0f, 110.0f))) {
        nk_layout_row_dynamic(ctx, 22.0f, 1);
        if (nk_menu_item_label(ctx, "Theme: Dark", NK_TEXT_LEFT)) {
            this->model.set_theme(GUI_THEME_DARK);
            gui_theme_select(GUI_THEME_DARK);
        }
        if (nk_menu_item_label(ctx, "Theme: Light", NK_TEXT_LEFT)) {
            this->model.set_theme(GUI_THEME_LIGHT);
            gui_theme_select(GUI_THEME_LIGHT);
        }
        if (nk_menu_item_label(ctx, "Settings pane", NK_TEXT_LEFT))
            this->screen = GUI_SCREEN_SETTINGS;
        nk_menu_end(ctx);
    }
    nk_layout_row_push(ctx, 60.0f);
    if (nk_menu_begin_label(ctx, "Help", NK_TEXT_LEFT, nk_vec2(200.0f, 60.0f))) {
        nk_layout_row_dynamic(ctx, 22.0f, 1);
        if (nk_menu_item_label(ctx, "About", NK_TEXT_LEFT))
            this->screen = GUI_SCREEN_SETTINGS;
        nk_menu_end(ctx);
    }
    nk_layout_row_end(ctx);
    nk_menubar_end(ctx);
}

void GuiApp::draw_document_tabs(struct nk_context *ctx)
{
    nk_layout_row_begin(ctx, NK_STATIC, 24.0f, GUI_TAB_MAX + 1);
    for (int index = 0; index < GUI_TAB_MAX; index++) {
        nk_layout_row_push(ctx, 190.0f);
        if (index >= this->tab_count) {
            nk_label(ctx, "", NK_TEXT_LEFT);
            continue;
        }
        GuiEditor *document = &this->documents[index];
        const char *base = document->path();
        for (const char *cursor = document->path(); *cursor != '\0'; cursor++) {
            if (*cursor == '/' || *cursor == '\\')
                base = cursor + 1;
        }
        char label[96];
        snprintf(label, sizeof(label), "%s%s", base[0] != '\0' ? base : "untitled",
                 document->is_dirty() ? " *" : "");
        nk_bool selected = this->active_tab == index ? 1 : 0;
        if (nk_selectable_label(ctx, label, NK_TEXT_LEFT, &selected))
            this->active_tab = index;
    }
    nk_layout_row_push(ctx, 110.0f);
    if (nk_button_label(ctx, "Open file"))
        gui_ask_for_file(this->window, GUI_FILE_OPEN);
    nk_layout_row_end(ctx);
}

void GuiApp::draw_find_bar(struct nk_context *ctx)
{
    GuiEditor *editor = &this->documents[this->active_tab];
    nk_layout_row_begin(ctx, NK_DYNAMIC, 26.0f, 6);
    nk_layout_row_push(ctx, 0.26f);
    nk_edit_string_zero_terminated(ctx, NK_EDIT_FIELD, this->find_text,
                                   (int)sizeof(this->find_text), nk_filter_default);
    nk_layout_row_push(ctx, 0.26f);
    nk_edit_string_zero_terminated(ctx, NK_EDIT_FIELD, this->replace_text,
                                   (int)sizeof(this->replace_text), nk_filter_default);
    nk_layout_row_push(ctx, 0.10f);
    if (nk_button_label(ctx, "Find next")) {
        int line = 0;
        int column = 0;
        if (editor->find_next(this->find_text, this->find_line + 1, &line, &column)) {
            this->cursor_line = line;
            this->find_line = line;
            this->find_column = column;
        } else {
            this->find_line = -1;
        }
    }
    nk_layout_row_push(ctx, 0.10f);
    if (nk_button_label(ctx, "Replace")) {
        int line = editor->replace_next(this->find_text, this->replace_text,
                                                this->find_line + 1);
        if (line >= 0)
            this->find_line = line;
    }
    nk_layout_row_push(ctx, 0.12f);
    if (nk_button_label(ctx, "Replace all"))
        editor->replace_all(this->find_text, this->replace_text);
    nk_layout_row_push(ctx, 0.08f);
    if (nk_button_label(ctx, "Close"))
        this->find_open = 0;
    nk_layout_row_end(ctx);
}

void GuiApp::draw_editor_pane(struct nk_context *ctx, float width, float height)
{
    GuiEditor *editor = this->editor();
    char text[GUI_TEXT_CHARS];

    const char *base_name = editor->path();
    for (const char *cursor = editor->path(); *cursor != '\0'; cursor++) {
        if (*cursor == '/' || *cursor == '\\')
            base_name = cursor + 1;
    }
    nk_layout_row_begin(ctx, NK_DYNAMIC, 24.0f, 3);
    nk_layout_row_push(ctx, 0.45f);
    nk_label_colored(ctx, base_name[0] != '\0' ? base_name : "untitled.qsc", NK_TEXT_LEFT,
                     GUI_COLOR(text_bright));
    nk_layout_row_push(ctx, 0.25f);
    nk_label_colored(ctx, editor->is_dirty() ? "modified" : "saved", NK_TEXT_LEFT,
                     GUI_COLOR(text_dim));
    nk_layout_row_push(ctx, 0.30f);
    nk_label_colored(ctx, this->editor_focus ? "editing" : "read-only", NK_TEXT_RIGHT,
                     GUI_COLOR(text_dim));
    nk_layout_row_end(ctx);

    if (this->find_open) {
        this->draw_find_bar(ctx);
        height -= 30.0f;
    }

    float rows_height = height - 64.0f;
    if (rows_height < 100.0f)
        rows_height = 100.0f;
    nk_layout_row_begin(ctx, NK_DYNAMIC, rows_height, 1);
    nk_layout_row_push(ctx, 1.0f);
    if (nk_group_begin(ctx, "qsc-rows", NK_WINDOW_BORDER)) {
        struct nk_rect code_area = nk_window_get_content_region(ctx);
        if (nk_input_is_mouse_click_in_rect(&ctx->input, NK_BUTTON_LEFT, code_area)) {
            int picked_line = (int)((ctx->input.mouse.pos.y - code_area.y) / 20.0f);
            int picked_column = (int)((ctx->input.mouse.pos.x - code_area.x - 46.0f) / 6.6f);
            editor->caret_at(picked_line, picked_column);
            this->editor_focus = 1;
        }
        if (editor->is_empty()) {
            nk_layout_row_dynamic(ctx, 24.0f, 1);
            nk_label_colored(ctx, "Open a .qvm image or a .qsc source to begin.", NK_TEXT_LEFT,
                             GUI_COLOR(text_muted));
            nk_layout_row_dynamic(ctx, 20.0f, 1);
            nk_label_colored(ctx, "Open loads a .qsc/.qas source or a .qvm image; a .qvm is "
                                   "disassembled into this buffer. Compile assembles it back.",
                             NK_TEXT_LEFT, GUI_COLOR(text_dim));
        } else {
            float row_width = width - 230.0f;
            if (row_width < 160.0f)
                row_width = 160.0f;
            int visible_lines = editor->line_total();
            if (visible_lines > GUI_ROWS_SHOWN)
                visible_lines = GUI_ROWS_SHOWN;
            for (int index = 0; index < visible_lines; index++) {
                char *buffer = editor->line(index);
                char before[GUI_EDITOR_LINE_CHARS];
                snprintf(before, sizeof(before), "%s", buffer);
                int length = (int)strlen(buffer);
                GuiToken tokens[GUI_TOKEN_MAX];
                int token_count = this->line_tokens(editor, index, tokens, GUI_TOKEN_MAX);
                int caret_here = this->editor_focus && editor->caret_line_index() == index;
                int columns = 2 + (caret_here ? 1 : 0) + (token_count > 0 ? token_count : 1);
                nk_layout_row_begin(ctx, NK_STATIC, 20.0f, columns);
                if (editor->line_numbers_visible()) {
                    nk_layout_row_push(ctx, 40.0f);
                    char number_text[16];
                    snprintf(number_text, sizeof(number_text), "%d", index + 1);
                    nk_bool picked = this->editing_line == index ? 1 : 0;
                    if (nk_selectable_label(ctx, number_text, NK_TEXT_RIGHT, &picked)) {
                        this->editor_focus = 1;
                        editor->caret_at(index, 0);
                    }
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
                int caret_column = editor->caret_column();
                int caret_drawn = 0;
                if (token_count == 0) {
                    nk_layout_row_push(ctx, row_width);
                    if (caret_here) {
                        nk_label_colored(ctx, "|", NK_TEXT_LEFT, GUI_COLOR(accent));
                        nk_layout_row_push(ctx, 4.0f);
                        nk_label(ctx, "", NK_TEXT_LEFT);
                        caret_drawn = 1;
                    } else {
                        nk_label(ctx, "", NK_TEXT_LEFT);
                    }
                } else {
                    float token_total = 0.0f;
                    for (int token_index = 0; token_index < token_count; token_index++)
                        token_total += (float)tokens[token_index].length * 6.6f + 2.0f;
                    for (int token_index = 0; token_index < token_count; token_index++) {
                        GuiToken *token = &tokens[token_index];
                        if (caret_here && caret_drawn == 0 && caret_column <= token->start) {
                            nk_layout_row_push(ctx, 8.0f);
                            nk_label_colored(ctx, "|", NK_TEXT_LEFT, GUI_COLOR(accent));
                            caret_drawn = 1;
                        }
                        float token_width = (float)token->length * 6.6f + 2.0f;
                        if (token_index == token_count - 1 && token_total < row_width)
                            token_width += row_width - token_total;
                        nk_layout_row_push(ctx, token_width);
                        char piece[GUI_EDITOR_LINE_CHARS];
                        int copy = token->length;
                        if (copy > GUI_EDITOR_LINE_CHARS - 1)
                            copy = GUI_EDITOR_LINE_CHARS - 1;
                        memcpy(piece, buffer + token->start, (size_t)copy);
                        piece[copy] = '\0';
                        struct nk_color colour = GUI_COLOR(text);
                        if (this->cplus_document)
                            colour = this->syntax_colour(token->kind);
                        else if (token->kind == GUI_TOKEN_OPCODE)
                            colour = GUI_COLOR(accent);
                        else if (token->kind == GUI_TOKEN_IDENTIFIER)
                            colour = GUI_COLOR(text_bright);
                        else if (token->kind == GUI_TOKEN_NUMBER)
                            colour = GUI_COLOR(warning);
                        else if (token->kind == GUI_TOKEN_STRING)
                            colour = GUI_COLOR(success);
                        else if (token->kind == GUI_TOKEN_COMMENT)
                            colour = GUI_COLOR(text_dim);
                        else if (token->kind == GUI_TOKEN_ADDRESS)
                            colour = GUI_COLOR(accent_strong);
                        nk_text_colored(ctx, piece, (int)strlen(piece), NK_TEXT_LEFT, colour);
                    }
                    if (caret_here && caret_drawn == 0) {
                        nk_layout_row_push(ctx, 8.0f);
                        nk_label_colored(ctx, "|", NK_TEXT_LEFT, GUI_COLOR(accent));
                    }
                }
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
    GuiEditor *editor = this->editor();
    char text[GUI_TEXT_CHARS];
    snprintf(text, sizeof(text), "Ln %d, Col %d   UTF-8 \u00b7 QSC \u00b7 %d line%s%s",
             editor->caret_line_index() + 1, editor->caret_column() + 1, editor->line_total(),
             editor->line_total() == 1 ? "" : "s",
             editor->is_dirty() ? "   (modified)" : "");
    nk_layout_row_dynamic(ctx, 20.0f, 1);
    nk_label_colored(ctx, text, NK_TEXT_LEFT, GUI_COLOR(text_muted));
}

void GuiApp::draw_output_pane(struct nk_context *ctx, float height)
{
    GuiEditor *editor = this->editor();
    nk_layout_row_begin(ctx, NK_STATIC, 20.0f, 2);
    nk_layout_row_push(ctx, 70.0f);
    nk_label_colored(ctx, "OUTPUT", NK_TEXT_LEFT, GUI_COLOR(text_bright));
    nk_layout_row_push(ctx, 220.0f);
    nk_label_colored(ctx, "assembler, decompiler and VM messages", NK_TEXT_LEFT, GUI_COLOR(text_muted));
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
        for (int index = 0; index < this->log_count; index++) {
            nk_layout_row_dynamic(ctx, 18.0f, 1);
            nk_label_colored_wrap(ctx, this->log_text_lines[index], GUI_COLOR(text));
        }
        if (editor->log_total() == 0 && this->log_count == 0 &&
            this->model.error[0] == '\0') {
            nk_layout_row_dynamic(ctx, 18.0f, 1);
            nk_label_colored(ctx, this->model.status, NK_TEXT_LEFT, GUI_COLOR(text_dim));
        }
        nk_group_end(ctx);
    }
    nk_layout_row_end(ctx);
}

void GuiApp::draw_binary_inspector(struct nk_context *ctx)
{
    char text[GUI_TEXT_CHARS];
    nk_layout_row_dynamic(ctx, 16.0f, 1);
    nk_label_colored(ctx, "QVM IMAGE", NK_TEXT_LEFT, GUI_COLOR(accent));
    if (!this->model.has_image) {
        nk_layout_row_dynamic(ctx, 18.0f, 1);
        nk_label_colored_wrap(ctx, "Open a .qvm image to inspect its header.",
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
    if (nk_button_label(ctx, "Decompile"))
        this->decompile_editor();
    nk_layout_row_dynamic(ctx, 28.0f, 1);
    if (nk_button_label(ctx, "Save compiled QVM"))
        this->compile_editor();
}

void GuiApp::draw_title_bar(struct nk_context *ctx)
{
    nk_layout_row_begin(ctx, NK_DYNAMIC, 40.0f, 4);
    nk_layout_row_push(ctx, 0.08f);
    nk_label_colored(ctx, "QVM", NK_TEXT_LEFT, GUI_COLOR(accent));
    nk_layout_row_push(ctx, 0.62f);
    nk_label_colored(ctx, "IGI QVM - Q-Virtual Machine", NK_TEXT_LEFT, GUI_COLOR(text_bright));
    nk_layout_row_push(ctx, 0.18f);
    nk_label_colored(ctx, "Project I.G.I. (2000)", NK_TEXT_RIGHT, GUI_COLOR(text_dim));
    nk_layout_row_push(ctx, 0.12f);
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
                             ? "Light theme: pale green-grey panels with a dark green accent."
                             : "Dark theme: deep green-black panels with a lime accent.",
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
                 "IGI QVM - Q-Virtual Machine v%s - C-Plus stdlib GUI (SDL3 + Nuklear)",
                 igi1vm_version());
        nk_layout_row_dynamic(ctx, 16.0f, 1);
        nk_label_colored(ctx, about, NK_TEXT_LEFT, GUI_COLOR(text_muted));
        nk_layout_row_dynamic(ctx, 16.0f, 1);
        nk_label_colored(ctx, "Opcode reference generated from docs/vm-spec.md.",
                         NK_TEXT_LEFT, GUI_COLOR(text_dim));
        nk_group_end(ctx);
    }
    this->draw_log_panel(ctx);
}

void GuiApp::draw_frame(struct nk_context *ctx, float width, float height)
{
    if (nk_begin(ctx, "IGI QVM - Q-Virtual Machine",
                 nk_rect(0.0f, 0.0f, width, height),
                 NK_WINDOW_NO_SCROLLBAR | NK_WINDOW_BACKGROUND)) {
        this->draw_menu_bar(ctx);
        this->draw_title_bar(ctx);
        this->draw_toolbar(ctx);
        this->draw_document_tabs(ctx);

        float body_height = height - 220.0f;
        if (body_height < 200.0f)
            body_height = 200.0f;
        float editor_ratio = this->show_explorer ? 0.56f : 0.72f;
        float side_ratio = this->show_explorer ? 0.26f : 0.28f;
        nk_layout_row_begin(ctx, NK_DYNAMIC, body_height, this->show_explorer ? 3 : 2);
        if (this->show_explorer) {
            nk_layout_row_push(ctx, 0.18f);
            if (nk_group_begin(ctx, "explorer-column", NK_WINDOW_BORDER)) {
                this->draw_explorer_pane(ctx, body_height);
                nk_group_end(ctx);
            }
        }
        nk_layout_row_push(ctx, editor_ratio);
        if (nk_group_begin(ctx, "editor-column", NK_WINDOW_BORDER)) {
            this->draw_editor_pane(ctx, width * editor_ratio, body_height - 180.0f);
            this->draw_output_pane(ctx, 70.0f);
            this->draw_status_bar(ctx);
            nk_group_end(ctx);
        }
        nk_layout_row_push(ctx, side_ratio);
        if (nk_group_begin(ctx, "side-column", NK_WINDOW_BORDER)) {
            this->draw_main(ctx, width * side_ratio, body_height);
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
    this->editing_line = -1;
    this->find_line = -1;
    this->tab_count = 1;
    this->active_tab = 0;
    this->log_level = GUI_LOG_INFO;
    this->editor_focus = 1;
    this->model.init();
    for (int index = 0; index < GUI_TAB_MAX; index++)
        this->documents[index].init();
    this->syntax = GuiSyntax();
    this->explorer = GuiExplorer();
    this->explorer.init();
    this->show_explorer = 1;
    const char *game_root = getenv("IGI_GAME_PATH");
    char fallback_root[GUI_PATH_CHARS];
    if (game_root == NULL || game_root[0] == '\0') {
        const char *home = getenv("HOME");
        if (home != NULL && home[0] != '\0') {
            snprintf(fallback_root, sizeof(fallback_root), "%s/Downloads/IGI", home);
            game_root = fallback_root;
        }
    }
    if (game_root != NULL && game_root[0] != '\0')
        this->explorer.set_root(game_root);
    GuiEditor *editor = &this->documents[this->active_tab];
    for (int index = 1; index < argc; index++) {
        if (strcmp(argv[index], "--qvm") == 0 && index + 1 < argc)
            this->model.set_paths(argv[++index], NULL);
        else if ((strcmp(argv[index], "--qas") == 0 || strcmp(argv[index], "--qsc") == 0) &&
                 index + 1 < argc) {
            this->model.set_paths(NULL, argv[++index]);
            editor->open_source(argv[index]);
        }
        else if (strcmp(argv[index], "--screen") == 0 && index + 1 < argc)
            this->screen = parse_screen_name(argv[++index]);
        else if (strcmp(argv[index], "--shot") == 0 && index + 1 < argc)
            snprintf(this->shot_path, sizeof(this->shot_path), "%s", argv[++index]);
        else if (strcmp(argv[index], "--frames") == 0 && index + 1 < argc)
            this->frame_limit = atoi(argv[++index]);
        else if (strcmp(argv[index], "--run") == 0)
            run_on_start = 1;
        else if (strcmp(argv[index], "--edit") == 0)
            this->editor_focus = 1;
        else if (strcmp(argv[index], "--find") == 0)
            this->find_open = 1;
        else if (strcmp(argv[index], "--theme") == 0 && index + 1 < argc)
            this->model.theme = strcmp(argv[++index], "light") == 0 ? GUI_THEME_LIGHT
                                                                   : GUI_THEME_DARK;
    }
    gui_theme_select(this->model.theme);

    if (this->model.qvm_path[0] != '\0') {
        if (gui_file_is_qvm(this->model.qvm_path)) {
            this->model.open_qvm(this->model.qvm_path);
            if (editor->is_empty())
                editor->open_image(this->model.qvm_path);
        } else {
            editor->open_source(this->model.qvm_path);
            this->model.qvm_path[0] = '\0';
        }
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
    window win = window("IGI QVM - Q-Virtual Machine", 1400, 880, window_flags, &err);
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
            if (event.type == SDL_EVENT_DROP_FILE && event.drop.data != NULL)
                this->open_path(event.drop.data);
            if (event.type == SDL_EVENT_TEXT_INPUT && this->editor_focus)
                this->documents[this->active_tab].insert_text(event.text.text);
            if (event.type == SDL_EVENT_KEY_DOWN && this->editor_focus) {
                GuiEditor *focused = &this->documents[this->active_tab];
                switch (event.key.key) {
                case SDLK_BACKSPACE: focused->delete_backward(); break;
                case SDLK_DELETE: focused->delete_forward(); break;
                case SDLK_RETURN: focused->insert_text("\n"); break;
                case SDLK_TAB: focused->insert_text("    "); break;
                case SDLK_LEFT: focused->caret_left(); break;
                case SDLK_RIGHT: focused->caret_right(); break;
                case SDLK_UP: focused->caret_up(); break;
                case SDLK_DOWN: focused->caret_down(); break;
                case SDLK_HOME: focused->caret_home(); break;
                case SDLK_END: focused->caret_end(); break;
                default: break;
                }
            }
            if (event.type == SDL_EVENT_KEY_DOWN && (event.key.mod & SDL_KMOD_CTRL) != 0)
                this->handle_shortcut(event.key.key, event.key.mod);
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
    GuiApp *app = (GuiApp *)calloc(1, sizeof(GuiApp));
    if (app == NULL)
        return 1;
    return app->run(argc, argv);
}
