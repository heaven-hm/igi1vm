/*
 * igi1vm GTK4 desktop front end for the Project I.G.I. (2000) QVM toolchain.
 *
 * A GTK4 window with a GtkSourceView editor, a file explorer, an OUTPUT panel
 * and the Inspector / Opcode Reference panes.  Every action goes through the
 * public C API in include/igi1vm.h; there is no VM logic in this file.
 */
#include <gtk/gtk.h>
#include <gtksourceview/gtksource.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "igi1vm.h"
#include "gtk_actions.h"
#include "gtk_app.h"

#define GTK_PATH_CHARS 512
#define GTK_TEXT_CHARS 512

typedef struct GtkAppState {
    GtkWidget *window;
    GtkWidget *editor;
    GtkTextBuffer *output;
    GtkWidget *explorer;
    GtkWidget *inspector;
    GtkWidget *info_label;
    GtkWidget *status_label;
    GtkWidget *run_output;
    GtkSourceBuffer *source_buffer;
    GtkWidget *source_view;
    char source_path[GTK_PATH_CHARS];
    char qvm_path[GTK_PATH_CHARS];
    char explorer_root[GTK_PATH_CHARS];
    char theme[16];
} GtkAppState;

static GtkAppState app_state;

void gtk_app_log(const char *message)
{
    GtkTextIter end;
    if (app_state.output == NULL || message == NULL)
        return;
    gtk_text_buffer_get_end_iter(app_state.output, &end);
    gtk_text_buffer_insert(app_state.output, &end, message, -1);
    gtk_text_buffer_insert(app_state.output, &end, "\n", -1);
}

static void app_log(const char *message)
{
    gtk_app_log(message);
}

GtkTextBuffer *gtk_app_editor_buffer(void)
{
    return app_state.source_buffer == NULL ? NULL
                                           : GTK_TEXT_BUFFER(app_state.source_buffer);
}

GtkTextBuffer *gtk_app_output_buffer(void)
{
    return app_state.output == NULL ? NULL : GTK_TEXT_BUFFER(app_state.output);
}

const char *gtk_app_source_path(void)
{
    return app_state.source_path;
}

const char *gtk_app_qvm_path(void)
{
    return app_state.qvm_path;
}

void gtk_app_set_paths(const char *source_path, const char *qvm_path)
{
    if (source_path != NULL)
        snprintf(app_state.source_path, sizeof(app_state.source_path), "%s", source_path);
    if (qvm_path != NULL)
        snprintf(app_state.qvm_path, sizeof(app_state.qvm_path), "%s", qvm_path);
}

void gtk_app_set_status(const char *text)
{
    if (app_state.status_label == NULL)
        return;
    gtk_label_set_text(GTK_LABEL(app_state.status_label), text == NULL ? "" : text);
}

static void set_source(const char *path, const char *text)
{
    gtk_text_buffer_set_text(GTK_TEXT_BUFFER(app_state.source_buffer), text, -1);
    gtk_text_buffer_set_modified(GTK_TEXT_BUFFER(app_state.source_buffer), FALSE);
    snprintf(app_state.source_path, sizeof(app_state.source_path), "%s", path);
    char label[GTK_PATH_CHARS + 32];
    snprintf(label, sizeof(label), "%s", path);
    gtk_label_set_text(GTK_LABEL(app_state.status_label), label);
}

static int read_file(const char *path, char **out_text)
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
    size_t got = fread(magic, 1, sizeof(magic), stream);
    fclose(stream);
    return got == 4 && memcmp(magic, "LOOP", 4) == 0;
}

static void open_path(const char *path);

static void load_directory(const char *directory)
{
    gtk_list_box_remove_all(GTK_LIST_BOX(app_state.explorer));
    GDir *dir = g_dir_open(directory, 0, NULL);
    if (dir == NULL) {
        app_log("Explorer: cannot open the directory");
        return;
    }
    const char *name;
    while ((name = g_dir_read_name(dir)) != NULL) {
        if (name[0] == '.')
            continue;
        char full[GTK_PATH_CHARS];
        snprintf(full, sizeof(full), "%s/%s", directory, name);
        GtkWidget *row = gtk_label_new(name);
        gtk_label_set_xalign(GTK_LABEL(row), 0.0f);
        g_object_set_data_full(G_OBJECT(row), "path", g_strdup(full), g_free);
        gtk_list_box_append(GTK_LIST_BOX(app_state.explorer), row);
    }
    g_dir_close(dir);
}

static void on_explorer_row(GtkListBox *box, GtkListBoxRow *row)
{
    (void)box;
    if (row == NULL)
        return;
    const char *path = (const char *)g_object_get_data(G_OBJECT(row), "path");
    if (path != NULL)
        open_path(path);
}

static void open_dialog_done(GObject *source, GAsyncResult *result, gpointer user_data);

static void open_path(const char *path)
{
    if (is_qvm_file(path)) {
        char message[512] = { 0 };
        snprintf(app_state.qvm_path, sizeof(app_state.qvm_path), "%s", path);
        if (igi1vm_decompile_qsc(path, "/tmp/igi1vm-gtk-open.qsc", message,
                                 sizeof(message)) != IGI1VM_OK) {
            app_log(message[0] != '\0' ? message : "Decompile failed");
            return;
        }
        char *text = NULL;
        if (read_file("/tmp/igi1vm-gtk-open.qsc", &text)) {
            set_source(path, text);
            free(text);
        }
        app_log("Opened a QVM image and decompiled it to QSC");
        return;
    }
    char *text = NULL;
    if (!read_file(path, &text)) {
        app_log("Cannot open the file");
        return;
    }
    set_source(path, text);
    free(text);
    app_log("Opened a QSC source");
}

static void open_dialog_done(GObject *source, GAsyncResult *result, gpointer user_data)
{
    (void)user_data;
    GFile *file = gtk_file_dialog_open_finish(GTK_FILE_DIALOG(source), result, NULL);
    if (file == NULL)
        return;
    char *path = g_file_get_path(file);
    if (path != NULL)
        open_path(path);
    g_free(path);
    g_object_unref(file);
}

static void apply_source_scheme(void)
{
    gboolean dark = FALSE;
    g_object_get(gtk_settings_get_default(), "gtk-application-prefer-dark-theme", &dark, NULL);
    GtkSourceStyleSchemeManager *schemes = gtk_source_style_scheme_manager_get_default();
    GtkSourceStyleScheme *scheme = gtk_source_style_scheme_manager_get_scheme(
        schemes, dark ? "oblivion" : "classic");
    if (scheme != NULL && app_state.source_buffer != NULL)
        gtk_source_buffer_set_style_scheme(app_state.source_buffer, scheme);
}

static void on_dark_theme_changed(GObject *settings, GParamSpec *spec, gpointer data)
{
    (void)settings;
    (void)spec;
    (void)data;
    apply_source_scheme();
}

static void set_paned_position(GtkWidget *widget, gpointer data)
{
    gtk_paned_set_position(GTK_PANED(widget), GPOINTER_TO_INT(data));
}

static void on_toolbar_button(GtkButton *button, gpointer user_data)
{
    const char *action = (const char *)user_data;
    GActionGroup *group = G_ACTION_GROUP(app_state.window);
    if (group != NULL && g_action_group_has_action(group, action))
        g_action_group_activate_action(group, action, NULL);
}

static GtkWidget *toolbar_button(GtkWidget *bar, const char *label, const char *action)
{
    GtkWidget *button = gtk_button_new_with_label(label);
    gtk_widget_set_tooltip_text(button, label);
    g_signal_connect(button, "clicked", G_CALLBACK(on_toolbar_button), (gpointer)action);
    gtk_box_append(GTK_BOX(bar), button);
    return button;
}

static void on_activate(GtkApplication *application, gpointer user_data)
{
    (void)user_data;
    app_state.window = gtk_application_window_new(application);
    gtk_window_set_title(GTK_WINDOW(app_state.window), "IGI QVM - Q-Virtual Machine");
    gtk_window_set_default_size(GTK_WINDOW(app_state.window), 1400, 880);

    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_margin_top(root, 8);
    gtk_widget_set_margin_bottom(root, 8);
    gtk_widget_set_margin_start(root, 8);
    gtk_widget_set_margin_end(root, 8);
    gtk_window_set_child(GTK_WINDOW(app_state.window), root);
    gtk_actions_install(application, GTK_APPLICATION_WINDOW(app_state.window));

    GtkWidget *toolbar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_box_append(GTK_BOX(root), toolbar);
    toolbar_button(toolbar, "Open", "win.open");
    toolbar_button(toolbar, "Save", "win.save");
    toolbar_button(toolbar, "Assemble", "win.assemble");
    toolbar_button(toolbar, "Decompile", "win.decompile");
    toolbar_button(toolbar, "Inspect", "win.inspect");
    toolbar_button(toolbar, "Run", "win.run");
    toolbar_button(toolbar, "Step", "win.step");
    toolbar_button(toolbar, "Reset", "win.reset");

    GtkWidget *paned = gtk_paned_new(GTK_ORIENTATION_HORIZONTAL);
    gtk_widget_set_vexpand(paned, TRUE);
    gtk_box_append(GTK_BOX(root), paned);

    app_state.explorer = gtk_list_box_new();
    gtk_widget_set_size_request(app_state.explorer, 240, -1);
    g_signal_connect(app_state.explorer, "row-activated", G_CALLBACK(on_explorer_row), NULL);
    GtkWidget *explorer_scroller = gtk_scrolled_window_new();
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(explorer_scroller), app_state.explorer);
    gtk_paned_set_start_child(GTK_PANED(paned), explorer_scroller);

    GtkWidget *workspace = gtk_paned_new(GTK_ORIENTATION_HORIZONTAL);
    gtk_paned_set_end_child(GTK_PANED(paned), workspace);

    GtkWidget *center = gtk_paned_new(GTK_ORIENTATION_VERTICAL);
    gtk_paned_set_start_child(GTK_PANED(workspace), center);

    app_state.source_buffer = gtk_source_buffer_new(NULL);
    GtkSourceLanguageManager *languages = gtk_source_language_manager_get_default();
    GtkSourceLanguage *language = gtk_source_language_manager_get_language(languages, "c");
    if (language != NULL)
        gtk_source_buffer_set_language(app_state.source_buffer, language);
    gtk_source_buffer_set_highlight_syntax(app_state.source_buffer, TRUE);
    gtk_source_buffer_set_highlight_matching_brackets(app_state.source_buffer, TRUE);
    apply_source_scheme();
    g_signal_connect(gtk_settings_get_default(), "notify::gtk-application-prefer-dark-theme",
                     G_CALLBACK(on_dark_theme_changed), NULL);
    app_state.source_view = gtk_source_view_new_with_buffer(app_state.source_buffer);
    gtk_source_view_set_show_line_numbers(GTK_SOURCE_VIEW(app_state.source_view), TRUE);
    gtk_source_view_set_tab_width(GTK_SOURCE_VIEW(app_state.source_view), 4);
    GtkWidget *scroller = gtk_scrolled_window_new();
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroller), app_state.source_view);
    gtk_paned_set_start_child(GTK_PANED(center), scroller);

    app_state.output = gtk_text_buffer_new(NULL);
    GtkWidget *output_view = gtk_text_view_new_with_buffer(app_state.output);
    gtk_text_view_set_editable(GTK_TEXT_VIEW(output_view), FALSE);
    gtk_text_view_set_monospace(GTK_TEXT_VIEW(output_view), TRUE);
    GtkWidget *output_scroller = gtk_scrolled_window_new();
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(output_scroller), output_view);
    gtk_widget_set_size_request(output_scroller, -1, 160);
    gtk_paned_set_end_child(GTK_PANED(center), output_scroller);

    GtkWidget *notebook = gtk_notebook_new();
    gtk_widget_set_size_request(notebook, 320, -1);
    app_state.inspector = gtk_label_new("Open a .qvm image to inspect its header.");
    gtk_label_set_xalign(GTK_LABEL(app_state.inspector), 0.0f);
    gtk_label_set_yalign(GTK_LABEL(app_state.inspector), 0.0f);
    gtk_notebook_append_page(GTK_NOTEBOOK(notebook), app_state.inspector,
                             gtk_label_new("Inspector"));
    GtkWidget *opcodes = gtk_label_new("Opcode reference: see docs/vm-spec.md");
    gtk_notebook_append_page(GTK_NOTEBOOK(notebook), opcodes, gtk_label_new("Opcodes"));
    gtk_paned_set_end_child(GTK_PANED(workspace), notebook);

    app_state.status_label = gtk_label_new("no file open");
    gtk_label_set_xalign(GTK_LABEL(app_state.status_label), 0.0f);
    gtk_box_append(GTK_BOX(root), app_state.status_label);

    g_signal_connect(paned, "map", G_CALLBACK(set_paned_position), GINT_TO_POINTER(260));
    g_signal_connect(workspace, "map", G_CALLBACK(set_paned_position), GINT_TO_POINTER(760));
    g_signal_connect(center, "map", G_CALLBACK(set_paned_position), GINT_TO_POINTER(520));

    snprintf(app_state.theme, sizeof(app_state.theme), "dark");
    g_object_set(gtk_settings_get_default(), "gtk-application-prefer-dark-theme", TRUE, NULL);

    const char *home = getenv("HOME");
    if (home != NULL) {
        snprintf(app_state.explorer_root, sizeof(app_state.explorer_root), "%s", home);
        load_directory(app_state.explorer_root);
    }
    app_log("Ready. Open a .qsc source or a .qvm image.");
    gtk_window_present(GTK_WINDOW(app_state.window));
}

int main(int argc, char **argv)
{
    igi1vm_init();
    memset(&app_state, 0, sizeof(app_state));
    GtkApplication *application = gtk_application_new(
        "org.igi1vm.editor",
        G_APPLICATION_DEFAULT_FLAGS | G_APPLICATION_HANDLES_OPEN);
    gtk_actions_prepare(application);
    g_signal_connect(application, "activate", G_CALLBACK(on_activate), NULL);
    int status = g_application_run(G_APPLICATION(application), argc, argv);
    g_object_unref(application);
    return status;
}
