/*
 * Menu bar, keyboard shortcuts and CLI-parity actions for the igi1vm GTK4 GUI.
 *
 * Every action calls the same public C API the `igi1vm` command line calls
 * (`gui/gui_commands.c` holds the shared operation layer), and reports through
 * the window's OUTPUT buffer and status line owned by gtk_app.c.
 */
#include <gtk/gtk.h>

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "igi1vm.h"
#include "gtk_actions.h"
#include "gtk_app.h"
#include "gui_commands.h"

#define ACTION_PATH_CHARS 1024
#define ACTION_MESSAGE_CHARS 1024
#define ACTION_LINE_CHARS 2048
#define ACTION_SUMMARY_CHARS 16384

typedef struct GtkActionsState {
    GtkApplication *application;
    GtkApplicationWindow *window;
    igi1vm_vm *session;
    char session_qvm_path[ACTION_PATH_CHARS];
    int listing_offsets;
} GtkActionsState;

static GtkActionsState action_state;

/* ---- OUTPUT panel and status line -------------------------------------- */

static void log_line(const char *text)
{
    GtkTextBuffer *output = gtk_app_output_buffer();
    if (output == NULL)
        return;
    GtkTextIter end;
    gtk_text_buffer_get_end_iter(output, &end);
    gtk_text_buffer_insert(output, &end, text, -1);
    gtk_text_buffer_insert(output, &end, "\n", -1);
}

static void log_block(const char *text)
{
    if (text == NULL || text[0] == '\0')
        return;
    GtkTextBuffer *output = gtk_app_output_buffer();
    if (output == NULL)
        return;
    size_t length = strlen(text);
    GtkTextIter end;
    gtk_text_buffer_get_end_iter(output, &end);
    gtk_text_buffer_insert(output, &end, text, -1);
    if (text[length - 1] != '\n')
        gtk_text_buffer_insert(output, &end, "\n", -1);
}

static void log_format(const char *format, ...)
{
    char line[ACTION_LINE_CHARS];
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(line, sizeof line, format, arguments);
    va_end(arguments);
    log_line(line);
}

/* ---- editor helpers ----------------------------------------------------- */

static int read_text_file(const char *path, char **out_text)
{
    FILE *stream = fopen(path, "rb");
    if (stream == NULL)
        return 0;
    fseek(stream, 0, SEEK_END);
    long size = ftell(stream);
    rewind(stream);
    if (size < 0)
        size = 0;
    char *text = (char *)malloc((size_t)size + 1);
    if (text == NULL) {
        fclose(stream);
        return 0;
    }
    size_t got = fread(text, 1, (size_t)size, stream);
    text[got] = '\0';
    fclose(stream);
    *out_text = text;
    return 1;
}

static int is_qvm_file(const char *path)
{
    FILE *stream = fopen(path, "rb");
    if (stream == NULL)
        return 0;
    char magic[4] = { 0, 0, 0, 0 };
    size_t got = fread(magic, 1, sizeof magic, stream);
    fclose(stream);
    return got == 4 && memcmp(magic, "LOOP", 4) == 0;
}

static void write_editor_to(const char *path)
{
    GtkTextBuffer *editor = gtk_app_editor_buffer();
    if (editor == NULL)
        return;
    GtkTextIter start;
    GtkTextIter end;
    gtk_text_buffer_get_bounds(editor, &start, &end);
    gchar *text = gtk_text_buffer_get_text(editor, &start, &end, FALSE);
    FILE *stream = fopen(path, "wb");
    if (stream == NULL) {
        log_format("cannot write '%s'", path);
    } else {
        fputs(text, stream);
        fclose(stream);
        gtk_text_buffer_set_modified(editor, FALSE);
    }
    g_free(text);
}

static void show_source(const char *source_path, const char *qvm_path,
                        const char *text)
{
    GtkTextBuffer *editor = gtk_app_editor_buffer();
    if (editor != NULL) {
        gtk_text_buffer_set_text(editor, text != NULL ? text : "", -1);
        gtk_text_buffer_set_modified(editor, FALSE);
    }
    gtk_app_set_paths(source_path != NULL ? source_path : "",
                      qvm_path != NULL ? qvm_path : "");
    gtk_app_set_status(source_path != NULL ? source_path : "");
}

static int editor_is_modified(void)
{
    GtkTextBuffer *editor = gtk_app_editor_buffer();
    return editor != NULL && gtk_text_buffer_get_modified(editor);
}

static void close_session(void)
{
    if (action_state.session != NULL) {
        igi1vm_vm_close(action_state.session);
        action_state.session = NULL;
    }
    action_state.session_qvm_path[0] = '\0';
}

/* Open a session on the window's current .qvm, replacing one opened on a
 * different image.  Returns 0 and logs the reason when there is nothing to
 * run. */
static int ensure_session(void)
{
    const char *qvm_path = gtk_app_qvm_path();
    char message[ACTION_MESSAGE_CHARS] = "";
    if (qvm_path == NULL || qvm_path[0] == '\0') {
        log_line("Assemble or open a .qvm image first");
        return 0;
    }
    if (action_state.session != NULL &&
        strcmp(action_state.session_qvm_path, qvm_path) != 0)
        close_session();
    if (action_state.session == NULL) {
        if (igi1vm_vm_open(qvm_path, &action_state.session, message,
                           sizeof message) != IGI1VM_OK) {
            log_line(message[0] != '\0' ? message
                                        : "could not open the VM session");
            return 0;
        }
        snprintf(action_state.session_qvm_path,
                 sizeof action_state.session_qvm_path, "%s", qvm_path);
    }
    return 1;
}

/* ---- file actions ------------------------------------------------------- */

void gtk_actions_open_path(const char *path)
{
    if (path == NULL || path[0] == '\0')
        return;
    if (is_qvm_file(path)) {
        char qsc_path[ACTION_PATH_CHARS];
        char resolved[ACTION_PATH_CHARS] = "";
        char message[ACTION_MESSAGE_CHARS] = "";
        igi1vm_gui_with_extension(path, ".qsc", qsc_path, sizeof qsc_path);
        char *temporary = g_build_filename(g_get_tmp_dir(), "igi1vm-gui-open.qsc", NULL);
        if (igi1vm_gui_decompile_qsc(path, temporary, resolved, sizeof resolved,
                                     message, sizeof message) != IGI1VM_OK) {
            log_line(message[0] != '\0' ? message : "decompile failed");
            g_free(temporary);
            return;
        }
        char *text = NULL;
        if (!read_text_file(resolved, &text)) {
            log_line("cannot read the decompiled script");
            g_free(temporary);
            return;
        }
        close_session();
        /* The editor holds the decompiled script; Save writes it next to the
         * image as a .qsc file rather than overwriting the .qvm. */
        show_source(qsc_path, path, text);
        free(text);
        g_free(temporary);
        log_format("open %s (%s)", path, qsc_path);
        return;
    }

    char *text = NULL;
    if (!read_text_file(path, &text)) {
        log_line("cannot read the file");
        return;
    }
    show_source(path, "", text);
    free(text);
    log_format("open %s", path);
}

static void open_dialog_done(GObject *source, GAsyncResult *result,
                             gpointer user_data)
{
    (void)user_data;
    GFile *file = gtk_file_dialog_open_finish(GTK_FILE_DIALOG(source), result, NULL);
    if (file == NULL)
        return;
    char *path = g_file_get_path(file);
    if (path != NULL)
        gtk_actions_open_path(path);
    g_free(path);
    g_object_unref(file);
}

static void action_open(GSimpleAction *action, GVariant *parameter,
                        gpointer user_data)
{
    (void)action;
    (void)parameter;
    (void)user_data;
    GtkFileDialog *dialog = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dialog, "Open a QSC source or QVM image");

    GtkFileFilter *source_filter = gtk_file_filter_new();
    gtk_file_filter_set_name(source_filter, "QSC / QAS source and QVM image");
    gtk_file_filter_add_pattern(source_filter, "*.qsc");
    gtk_file_filter_add_pattern(source_filter, "*.qas");
    gtk_file_filter_add_pattern(source_filter, "*.qvm");
    GListStore *filters = g_list_store_new(GTK_TYPE_FILE_FILTER);
    g_list_store_append(filters, source_filter);
    gtk_file_dialog_set_filters(dialog, G_LIST_MODEL(filters));
    gtk_file_dialog_open(dialog, GTK_WINDOW(action_state.window), NULL,
                         open_dialog_done, NULL);
}

static void save_as_done(GObject *source, GAsyncResult *result,
                         gpointer user_data)
{
    (void)user_data;
    GFile *file = gtk_file_dialog_save_finish(GTK_FILE_DIALOG(source), result, NULL);
    if (file == NULL)
        return;
    char *path = g_file_get_path(file);
    if (path != NULL) {
        write_editor_to(path);
        gtk_app_set_paths(path, gtk_app_qvm_path());
        gtk_app_set_status(path);
        log_format("save %s", path);
    }
    g_free(path);
    g_object_unref(file);
}

static void action_save_as(GSimpleAction *action, GVariant *parameter,
                           gpointer user_data)
{
    (void)action;
    (void)parameter;
    (void)user_data;
    GtkFileDialog *dialog = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dialog, "Save the script");
    const char *source_path = gtk_app_source_path();
    if (source_path != NULL && source_path[0] != '\0') {
        char *name = g_path_get_basename(source_path);
        gtk_file_dialog_set_initial_name(dialog, name);
        g_free(name);
    } else {
        gtk_file_dialog_set_initial_name(dialog, "script.qsc");
    }
    gtk_file_dialog_save(dialog, GTK_WINDOW(action_state.window), NULL,
                         save_as_done, NULL);
}

static void action_save(GSimpleAction *action, GVariant *parameter,
                        gpointer user_data)
{
    const char *source_path = gtk_app_source_path();
    if (source_path == NULL || source_path[0] == '\0') {
        action_save_as(action, parameter, user_data);
        return;
    }
    write_editor_to(source_path);
    log_format("save %s", source_path);
}

/* ---- compile / decompile actions --------------------------------------- */

static void action_assemble(GSimpleAction *action, GVariant *parameter,
                            gpointer user_data)
{
    (void)action;
    (void)parameter;
    (void)user_data;
    const char *source_path = gtk_app_source_path();
    if (source_path == NULL || source_path[0] == '\0') {
        log_line("Save the source file before assembling");
        return;
    }
    write_editor_to(source_path);
    char output_path[ACTION_PATH_CHARS] = "";
    char message[ACTION_MESSAGE_CHARS] = "";
    igi1vm_status status = igi1vm_gui_assemble(source_path, NULL, output_path,
                                               sizeof output_path, message,
                                               sizeof message);
    if (status != IGI1VM_OK) {
        log_line(message[0] != '\0' ? message : "assemble failed");
        return;
    }
    close_session();
    gtk_app_set_paths(source_path, output_path);
    log_format("assemble %s -> %s", source_path, output_path);
    igi1vm_image_info info;
    if (igi1vm_read_image_info(output_path, &info, message, sizeof message) == IGI1VM_OK)
        log_format("image: version %u.%u, %u instructions, %u identifiers, "
                   "%u strings, %u bytes",
                   (unsigned)info.version_major, (unsigned)info.version_minor,
                   (unsigned)info.instruction_count,
                   (unsigned)info.identifier_count, (unsigned)info.string_count,
                   (unsigned)info.file_size);
}

static void action_decompile(GSimpleAction *action, GVariant *parameter,
                             gpointer user_data)
{
    (void)action;
    (void)parameter;
    (void)user_data;
    const char *qvm_path = gtk_app_qvm_path();
    if (qvm_path == NULL || qvm_path[0] == '\0') {
        log_line("Assemble or open a .qvm image before decompiling");
        return;
    }
    char output_path[ACTION_PATH_CHARS] = "";
    char derived[ACTION_PATH_CHARS];
    const char *source_path = gtk_app_source_path();
    igi1vm_gui_with_extension(qvm_path, ".qas", derived, sizeof derived);
    /* The CLI overwrites <image>.qas on disassembly; in the editor that is
     * usually the source the image was assembled from, so write the
     * disassembly beside it instead of clobbering the open script. */
    if (source_path != NULL && source_path[0] != '\0' &&
        strcmp(derived, source_path) == 0)
        igi1vm_gui_with_extension(qvm_path, ".disasm.qas", output_path,
                                  sizeof output_path);
    char message[ACTION_MESSAGE_CHARS] = "";
    if (igi1vm_gui_decompile(qvm_path, output_path[0] != '\0' ? output_path : NULL,
                             action_state.listing_offsets, output_path,
                             sizeof output_path, message,
                             sizeof message) != IGI1VM_OK) {
        log_line(message[0] != '\0' ? message : "decompile failed");
        return;
    }
    log_format("decompile %s -> %s%s", qvm_path, output_path,
               action_state.listing_offsets ? " (with byte offsets)" : "");
}

static void action_decompile_qsc(GSimpleAction *action, GVariant *parameter,
                                 gpointer user_data)
{
    (void)action;
    (void)parameter;
    (void)user_data;
    const char *qvm_path = gtk_app_qvm_path();
    if (qvm_path == NULL || qvm_path[0] == '\0') {
        log_line("Assemble or open a .qvm image before decompiling");
        return;
    }
    if (editor_is_modified()) {
        log_line("The editor has unsaved changes; save them before decompiling "
                 "into the editor");
        return;
    }
    char output_path[ACTION_PATH_CHARS] = "";
    char message[ACTION_MESSAGE_CHARS] = "";
    if (igi1vm_gui_decompile_qsc(qvm_path, NULL, output_path,
                                 sizeof output_path, message,
                                 sizeof message) != IGI1VM_OK) {
        log_line(message[0] != '\0' ? message : "decompile failed");
        return;
    }
    char *text = NULL;
    if (!read_text_file(output_path, &text)) {
        log_line("cannot read the decompiled script");
        return;
    }
    show_source(output_path, qvm_path, text);
    free(text);
    log_format("decompile-qsc %s -> %s", qvm_path, output_path);
}

/* ---- VM actions --------------------------------------------------------- */

static void action_run(GSimpleAction *action, GVariant *parameter,
                       gpointer user_data)
{
    (void)action;
    (void)parameter;
    (void)user_data;
    if (!ensure_session())
        return;
    char message[ACTION_MESSAGE_CHARS] = "";
    igi1vm_vm_snapshot snapshot;
    memset(&snapshot, 0, sizeof snapshot);
    if (igi1vm_vm_run(action_state.session, &snapshot, 20000, message,
                      sizeof message) != IGI1VM_OK) {
        log_line(message[0] != '\0' ? message : "VM run failed");
        return;
    }
    log_format("run: pc %d, sp %d, tsp %d, depth %d, error %d, instructions %d, "
               "stop %d",
               (int)snapshot.pc, (int)snapshot.sp, (int)snapshot.tsp,
               (int)snapshot.stack_depth, (int)snapshot.error,
               (int)igi1vm_vm_instruction_count(action_state.session),
               (int)snapshot.stop);
}

static void action_step(GSimpleAction *action, GVariant *parameter,
                        gpointer user_data)
{
    (void)action;
    (void)parameter;
    (void)user_data;
    if (!ensure_session())
        return;
    char message[ACTION_MESSAGE_CHARS] = "";
    igi1vm_vm_snapshot snapshot;
    memset(&snapshot, 0, sizeof snapshot);
    igi1vm_status status = igi1vm_vm_step(action_state.session, &snapshot,
                                          message, sizeof message);
    log_format("step: pc %d, sp %d, tsp %d, depth %d, stop %d, instructions %d",
               (int)snapshot.pc, (int)snapshot.sp, (int)snapshot.tsp,
               (int)snapshot.stack_depth, (int)snapshot.stop,
               (int)igi1vm_vm_instruction_count(action_state.session));
    if (status != IGI1VM_OK)
        log_line(message[0] != '\0' ? message : "VM step failed");
}

static void action_reset(GSimpleAction *action, GVariant *parameter,
                         gpointer user_data)
{
    (void)action;
    (void)parameter;
    (void)user_data;
    close_session();
    log_line("reset: VM session closed");
}

static void action_inspect(GSimpleAction *action, GVariant *parameter,
                           gpointer user_data)
{
    (void)action;
    (void)parameter;
    (void)user_data;
    const char *qvm_path = gtk_app_qvm_path();
    if (qvm_path == NULL || qvm_path[0] == '\0') {
        log_line("Assemble or open a .qvm image before inspecting");
        return;
    }
    char *summary = (char *)malloc(ACTION_SUMMARY_CHARS);
    if (summary == NULL)
        return;
    char message[ACTION_MESSAGE_CHARS] = "";
    if (igi1vm_gui_inspect(qvm_path, summary, ACTION_SUMMARY_CHARS, message,
                           sizeof message) != IGI1VM_OK) {
        log_line(message[0] != '\0' ? message : "inspect failed");
        free(summary);
        return;
    }
    log_block(summary);
    free(summary);
}

static void action_list_sections(GSimpleAction *action, GVariant *parameter,
                                 gpointer user_data)
{
    (void)action;
    (void)parameter;
    (void)user_data;
    char *summary = (char *)malloc(ACTION_SUMMARY_CHARS);
    if (summary == NULL)
        return;
    char message[ACTION_MESSAGE_CHARS] = "";
    int count = igi1vm_gui_list_sections(NULL, summary, ACTION_SUMMARY_CHARS,
                                         message, sizeof message);
    if (count < 0) {
        log_line(message[0] != '\0' ? message : "no configuration file to list");
        free(summary);
        return;
    }
    log_block(summary);
    log_format("%d sections", count);
    free(summary);
}

/* ---- view and help actions --------------------------------------------- */

static void action_clear_output(GSimpleAction *action, GVariant *parameter,
                                gpointer user_data)
{
    (void)action;
    (void)parameter;
    (void)user_data;
    GtkTextBuffer *output = gtk_app_output_buffer();
    if (output != NULL)
        gtk_text_buffer_set_text(output, "", -1);
}

static void on_theme_change_state(GSimpleAction *action, GVariant *value,
                                  gpointer user_data)
{
    (void)user_data;
    gboolean dark = g_variant_get_boolean(value);
    GtkSettings *settings = gtk_settings_get_default();
    if (settings != NULL)
        g_object_set(settings, "gtk-application-prefer-dark-theme", dark, NULL);
    g_simple_action_set_state(action, value);
    log_format("theme: %s", dark ? "dark" : "light");
}

static void on_listing_change_state(GSimpleAction *action, GVariant *value,
                                    gpointer user_data)
{
    (void)user_data;
    action_state.listing_offsets = g_variant_get_boolean(value) ? 1 : 0;
    g_simple_action_set_state(action, value);
    log_format("byte offsets in disassembly: %s",
               action_state.listing_offsets ? "on" : "off");
}

static void action_version(GSimpleAction *action, GVariant *parameter,
                           gpointer user_data)
{
    (void)action;
    (void)parameter;
    (void)user_data;
    log_format("igi1vm %s", igi1vm_version());
    log_line(igi1vm_banner());
    log_line(igi1vm_description());

    GtkWidget *about = gtk_about_dialog_new();
    gtk_about_dialog_set_program_name(GTK_ABOUT_DIALOG(about), "igi1vm");
    gtk_about_dialog_set_version(GTK_ABOUT_DIALOG(about), igi1vm_version());
    gtk_about_dialog_set_comments(GTK_ABOUT_DIALOG(about), igi1vm_banner());
    gtk_window_set_transient_for(GTK_WINDOW(about), GTK_WINDOW(action_state.window));
    g_signal_connect(about, "response", G_CALLBACK(gtk_window_destroy), NULL);
    gtk_window_present(GTK_WINDOW(about));
}

static void action_quit(GSimpleAction *action, GVariant *parameter,
                        gpointer user_data)
{
    (void)action;
    (void)parameter;
    (void)user_data;
    g_application_quit(G_APPLICATION(action_state.application));
}

/* ---- command line parity ------------------------------------------------ */

static gint on_handle_local_options(GApplication *application,
                                    GVariantDict *options, gpointer user_data)
{
    (void)application;
    (void)user_data;
    gboolean version = FALSE;
    if (g_variant_dict_lookup(options, "version", "b", &version) && version) {
        /* The same text `igi1vm -v` prints. */
        printf("%s\n\n%s\n", igi1vm_banner(), igi1vm_description());
        return 0;
    }
    return -1;
}

static void on_open_files(GApplication *application, GFile **files,
                          gint file_count, const gchar *hint, gpointer user_data)
{
    (void)hint;
    (void)user_data;
    if (gtk_app_output_buffer() == NULL)
        g_application_activate(application);
    if (file_count > 0) {
        char *path = g_file_get_path(files[0]);
        if (path != NULL)
            gtk_actions_open_path(path);
        g_free(path);
    }
}

void gtk_actions_prepare(GtkApplication *application)
{
    g_application_add_main_option(G_APPLICATION(application), "version", 0,
                                  G_OPTION_FLAG_NONE, G_OPTION_ARG_NONE,
                                  "Print the igi1vm version and exit", NULL);
    g_signal_connect(application, "handle-local-options",
                     G_CALLBACK(on_handle_local_options), NULL);
    g_signal_connect(application, "open", G_CALLBACK(on_open_files), NULL);
}

/* ---- menu and action table ---------------------------------------------- */

static const GActionEntry window_actions[] = {
    { "open", action_open, NULL, NULL, NULL },
    { "save", action_save, NULL, NULL, NULL },
    { "save-as", action_save_as, NULL, NULL, NULL },
    { "assemble", action_assemble, NULL, NULL, NULL },
    { "decompile", action_decompile, NULL, NULL, NULL },
    { "decompile-qsc", action_decompile_qsc, NULL, NULL, NULL },
    { "run", action_run, NULL, NULL, NULL },
    { "step", action_step, NULL, NULL, NULL },
    { "reset", action_reset, NULL, NULL, NULL },
    { "inspect", action_inspect, NULL, NULL, NULL },
    { "list-sections", action_list_sections, NULL, NULL, NULL },
    { "clear-output", action_clear_output, NULL, NULL, NULL },
    { "version", action_version, NULL, NULL, NULL },
    { "quit", action_quit, NULL, NULL, NULL },
};

static GMenuModel *build_menu(void)
{
    GMenu *menu = g_menu_new();

    GMenu *file = g_menu_new();
    g_menu_append(file, "Open...", "win.open");
    g_menu_append(file, "Save", "win.save");
    g_menu_append(file, "Save As...", "win.save-as");
    GMenu *file_build = g_menu_new();
    g_menu_append(file_build, "Assemble / Compile", "win.assemble");
    g_menu_append(file_build, "Decompile to QAS", "win.decompile");
    g_menu_append(file_build, "Decompile to QSC", "win.decompile-qsc");
    g_menu_append_section(file, NULL, G_MENU_MODEL(file_build));
    GMenu *file_quit = g_menu_new();
    g_menu_append(file_quit, "Quit", "win.quit");
    g_menu_append_section(file, NULL, G_MENU_MODEL(file_quit));
    g_menu_append_submenu(menu, "File", G_MENU_MODEL(file));

    GMenu *view = g_menu_new();
    g_menu_append(view, "Dark Theme", "win.theme");
    g_menu_append(view, "Byte Offsets in Disassembly", "win.listing");
    g_menu_append(view, "Clear Output", "win.clear-output");
    g_menu_append_submenu(menu, "View", G_MENU_MODEL(view));

    GMenu *vm = g_menu_new();
    g_menu_append(vm, "Run", "win.run");
    g_menu_append(vm, "Step", "win.step");
    g_menu_append(vm, "Reset", "win.reset");
    GMenu *vm_inspect = g_menu_new();
    g_menu_append(vm_inspect, "Inspect Image", "win.inspect");
    g_menu_append(vm_inspect, "List Sections", "win.list-sections");
    g_menu_append_section(vm, NULL, G_MENU_MODEL(vm_inspect));
    g_menu_append_submenu(menu, "VM", G_MENU_MODEL(vm));

    GMenu *help = g_menu_new();
    g_menu_append(help, "Version / About", "win.version");
    g_menu_append_submenu(menu, "Help", G_MENU_MODEL(help));

    return G_MENU_MODEL(menu);
}

static void set_accelerator(GtkApplication *application, const char *action_name,
                            const char *accelerator)
{
    const char *accelerators[2] = { accelerator, NULL };
    gtk_application_set_accels_for_action(application, action_name, accelerators);
}

static void install_accelerators(GtkApplication *application)
{
    set_accelerator(application, "win.open", "<Control>o");
    set_accelerator(application, "win.save", "<Control>s");
    set_accelerator(application, "win.save-as", "<Control><Shift>s");
    set_accelerator(application, "win.assemble", "<Control>b");
    set_accelerator(application, "win.decompile", "<Control>d");
    set_accelerator(application, "win.decompile-qsc", "<Control><Shift>d");
    set_accelerator(application, "win.run", "F5");
    set_accelerator(application, "win.step", "F6");
    set_accelerator(application, "win.reset", "F7");
    set_accelerator(application, "win.inspect", "<Control>i");
    set_accelerator(application, "win.list-sections", "<Control>l");
    set_accelerator(application, "win.theme", "<Control>t");
    set_accelerator(application, "win.clear-output", "<Control>k");
    set_accelerator(application, "win.version", "F1");
    set_accelerator(application, "win.quit", "<Control>q");
}

GtkWidget *gtk_actions_install(GtkApplication *application,
                               GtkApplicationWindow *window)
{
    memset(&action_state, 0, sizeof action_state);
    action_state.application = application;
    action_state.window = window;

    g_action_map_add_action_entries(G_ACTION_MAP(window), window_actions,
                                    G_N_ELEMENTS(window_actions), &action_state);

    gboolean dark = TRUE;
    GtkSettings *settings = gtk_settings_get_default();
    if (settings != NULL)
        g_object_get(settings, "gtk-application-prefer-dark-theme", &dark, NULL);
    GSimpleAction *theme_action = g_simple_action_new_stateful(
        "theme", NULL, g_variant_new_boolean(dark));
    g_signal_connect(theme_action, "change-state",
                     G_CALLBACK(on_theme_change_state), &action_state);
    g_action_map_add_action(G_ACTION_MAP(window), G_ACTION(theme_action));
    g_object_unref(theme_action);

    GSimpleAction *listing_action = g_simple_action_new_stateful(
        "listing", NULL, g_variant_new_boolean(FALSE));
    g_signal_connect(listing_action, "change-state",
                     G_CALLBACK(on_listing_change_state), &action_state);
    g_action_map_add_action(G_ACTION_MAP(window), G_ACTION(listing_action));
    g_object_unref(listing_action);

    install_accelerators(application);

    GMenuModel *menu_model = build_menu();
    GtkWidget *menubar = gtk_popover_menu_bar_new_from_model(menu_model);
    g_object_unref(menu_model);

    GtkWidget *root = gtk_window_get_child(GTK_WINDOW(window));
    if (root != NULL && GTK_IS_BOX(root)) {
        gtk_box_prepend(GTK_BOX(root), menubar);
    } else if (root != NULL) {
        g_object_ref(root);
        gtk_window_set_child(GTK_WINDOW(window), NULL);
        GtkWidget *container = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
        gtk_box_append(GTK_BOX(container), menubar);
        gtk_box_append(GTK_BOX(container), root);
        gtk_window_set_child(GTK_WINDOW(window), container);
        g_object_unref(root);
    }
    return menubar;
}
