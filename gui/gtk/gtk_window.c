/*
 * igi1vm GTK4 editor window implementation.
 *
 * The window is a GtkSourceView-based editor for QSC sources and QVM
 * assembly: it opens a source or decompiles a LOOP image into QSC, compiles
 * the buffer back to a .qvm, searches and replaces through GtkSourceSearch,
 * and keeps the cursor / dirty state visible in the status bar.  All QVM
 * logic stays in the public C API (include/igi1vm.h) and gtk_document.c.
 */
#include <gtk/gtk.h>
#include <gtksourceview/gtksource.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "igi1vm.h"
#include "gtk_document.h"
#include "gtk_window.h"

#ifndef IGI_GTK_LANGUAGE_DIR
#define IGI_GTK_LANGUAGE_DIR ""
#endif

struct IgiGtkWindow {
    GtkApplication *application;
    GtkWindow *window;
    GtkWidget *title_label;
    GtkWidget *theme_button;

    GtkSourceBuffer *buffer;
    GtkSourceView *view;
    GtkSourceSearchSettings *search_settings;
    GtkSourceSearchContext *search_context;
    GtkWidget *search_revealer;
    GtkWidget *search_entry;
    GtkWidget *replace_entry;
    GtkWidget *search_count_label;

    GtkWidget *output_view;
    GtkTextBuffer *output_buffer;

    GtkWidget *panel_area;
    GtkWidget *inspector_label;

    GtkWidget *path_label;
    GtkWidget *status_label;

    IgiGtkDocument document;
    char theme[16];
};

static const char *base_name(const char *path)
{
    if (path == NULL)
        return "";
    const char *slash = strrchr(path, '/');
    return slash != NULL ? slash + 1 : path;
}

static void log_message(IgiGtkWindow *self, const char *message)
{
    if (self == NULL || self->output_buffer == NULL || message == NULL)
        return;
    GtkTextIter end;
    gtk_text_buffer_get_end_iter(self->output_buffer, &end);
    gtk_text_buffer_insert(self->output_buffer, &end, message, -1);
    gtk_text_buffer_insert(self->output_buffer, &end, "\n", -1);
    GtkTextMark *mark = gtk_text_buffer_get_insert(self->output_buffer);
    gtk_text_buffer_place_cursor(self->output_buffer, &end);
    gtk_text_view_scroll_mark_onscreen(GTK_TEXT_VIEW(self->output_view), mark);
}

void igi_gtk_window_log(IgiGtkWindow *window, const char *message)
{
    log_message(window, message);
}

static void clear_output(IgiGtkWindow *self)
{
    gtk_text_buffer_set_text(self->output_buffer, "", 0);
}

static void sync_document_from_buffer(IgiGtkWindow *self)
{
    GtkTextIter start;
    GtkTextIter end;
    gtk_text_buffer_get_bounds(GTK_TEXT_BUFFER(self->buffer), &start, &end);
    char *text = gtk_text_buffer_get_text(GTK_TEXT_BUFFER(self->buffer), &start,
                                          &end, FALSE);
    size_t length = strlen(text);
    igi_gtk_document_update_text(&self->document, text, length);
    g_free(text);
}

static void set_buffer_text(IgiGtkWindow *self, const char *text, size_t length)
{
    gtk_text_buffer_begin_irreversible_action(GTK_TEXT_BUFFER(self->buffer));
    gtk_text_buffer_set_text(GTK_TEXT_BUFFER(self->buffer),
                             text != NULL ? text : "", (int)length);
    gtk_text_buffer_end_irreversible_action(GTK_TEXT_BUFFER(self->buffer));
    gtk_text_buffer_set_modified(GTK_TEXT_BUFFER(self->buffer), FALSE);
    GtkTextIter start;
    gtk_text_buffer_get_start_iter(GTK_TEXT_BUFFER(self->buffer), &start);
    gtk_text_buffer_place_cursor(GTK_TEXT_BUFFER(self->buffer), &start);
    gtk_text_view_scroll_to_iter(GTK_TEXT_VIEW(self->view), &start, 0.0, FALSE, 0.0, 0.0);
}

static void update_title(IgiGtkWindow *self)
{
    const char *name = self->document.source_path[0] != '\0'
                           ? base_name(self->document.source_path)
                           : "Untitled";
    gboolean modified = gtk_text_buffer_get_modified(GTK_TEXT_BUFFER(self->buffer));
    char title[IGI_GTK_PATH_CHARS + 64];
    snprintf(title, sizeof(title), "%s%s - IGI 1 VM", name, modified ? "*" : "");
    gtk_window_set_title(self->window, title);
    if (self->title_label != NULL)
        gtk_label_set_text(GTK_LABEL(self->title_label), "IGI 1 VM");
}

static void update_status(IgiGtkWindow *self)
{
    GtkTextBuffer *buffer = GTK_TEXT_BUFFER(self->buffer);
    GtkTextIter cursor;
    gtk_text_buffer_get_iter_at_mark(buffer, &cursor, gtk_text_buffer_get_insert(buffer));
    int line = gtk_text_iter_get_line(&cursor) + 1;
    int column = gtk_text_iter_get_line_offset(&cursor) + 1;
    int lines = gtk_text_buffer_get_line_count(buffer);

    char status[256];
    igi_gtk_status_text(status, sizeof(status), line, column,
                        igi_gtk_document_language_name(&self->document), lines);
    gtk_label_set_text(GTK_LABEL(self->status_label), status);

    const char *path = self->document.source_path[0] != '\0'
                           ? self->document.source_path
                           : "No file open";
    gtk_label_set_text(GTK_LABEL(self->path_label), path);
    update_title(self);
}

static void update_inspector(IgiGtkWindow *self)
{
    if (self->inspector_label == NULL)
        return;
    if (!self->document.has_image || self->document.image_path[0] == '\0') {
        gtk_label_set_text(GTK_LABEL(self->inspector_label),
                           "Open a .qvm image or compile the source to inspect it.");
        return;
    }
    igi1vm_image_info info;
    char message[IGI_GTK_MESSAGE_CHARS] = "";
    if (igi1vm_read_image_info(self->document.image_path, &info, message,
                               sizeof(message)) != IGI1VM_OK) {
        gtk_label_set_text(GTK_LABEL(self->inspector_label),
                           message[0] != '\0' ? message : "Cannot read the image header");
        return;
    }
    char text[1024];
    snprintf(text, sizeof(text),
             "QVM IMAGE\n\nPath: %s\nQVM version: %u.%u\nCode: %u bytes at offset %u\n"
             "Instructions: %u\nIdentifiers: %u\nStrings: %u\nFile size: %u bytes",
             self->document.image_path, (unsigned)info.version_major,
             (unsigned)info.version_minor, (unsigned)info.code_size,
             (unsigned)info.code_offset, (unsigned)info.instruction_count,
             (unsigned)info.identifier_count, (unsigned)info.string_count,
             (unsigned)info.file_size);
    gtk_label_set_text(GTK_LABEL(self->inspector_label), text);
}

static void update_language(IgiGtkWindow *self)
{
    GtkSourceLanguageManager *manager = gtk_source_language_manager_get_default();
    const char *language_id = self->document.is_qsc ? "qsc" : "qvm-assembly";
    GtkSourceLanguage *language = gtk_source_language_manager_get_language(manager, language_id);
    if (language == NULL)
        language = gtk_source_language_manager_get_language(manager, "c");
    gtk_source_buffer_set_language(self->buffer, language);
    gtk_source_buffer_set_highlight_syntax(self->buffer, TRUE);
}

static gboolean open_path(IgiGtkWindow *self, const char *path)
{
    char message[IGI_GTK_MESSAGE_CHARS] = "";
    if (!igi_gtk_document_open(&self->document, path, message, sizeof(message))) {
        log_message(self, message);
        return FALSE;
    }
    set_buffer_text(self, self->document.text, self->document.text_length);
    update_language(self);
    update_inspector(self);
    update_status(self);
    log_message(self, message);
    return TRUE;
}

gboolean igi_gtk_window_open_path(IgiGtkWindow *window, const char *path)
{
    if (window == NULL)
        return FALSE;
    return open_path(window, path);
}

static void apply_style_scheme(IgiGtkWindow *self)
{
    gboolean dark = g_strcmp0(self->theme, "light") != 0;
    GtkSourceStyleSchemeManager *manager = gtk_source_style_scheme_manager_get_default();
    GtkSourceStyleScheme *scheme = gtk_source_style_scheme_manager_get_scheme(
        manager, dark ? "Adwaita-dark" : "Adwaita");
    if (scheme == NULL)
        scheme = gtk_source_style_scheme_manager_get_scheme(
            manager, dark ? "classic-dark" : "classic");
    if (scheme != NULL)
        gtk_source_buffer_set_style_scheme(self->buffer, scheme);

    GtkSettings *settings = gtk_settings_get_default();
    if (settings != NULL) {
#if GTK_CHECK_VERSION(4, 20, 0)
        g_object_set(settings, "gtk-interface-color-scheme",
                     dark ? GTK_INTERFACE_COLOR_SCHEME_DARK
                          : GTK_INTERFACE_COLOR_SCHEME_LIGHT, NULL);
#else
        g_object_set(settings, "gtk-application-prefer-dark-theme", dark, NULL);
#endif
    }

    if (self->theme_button != NULL)
        gtk_button_set_label(GTK_BUTTON(self->theme_button),
                             dark ? "Light theme" : "Dark theme");
}

void igi_gtk_window_set_theme(IgiGtkWindow *window, const char *theme)
{
    if (window == NULL)
        return;
    snprintf(window->theme, sizeof(window->theme), "%s",
             theme != NULL && strcmp(theme, "light") == 0 ? "light" : "dark");
    apply_style_scheme(window);
}

const char *igi_gtk_window_theme(IgiGtkWindow *window)
{
    return window != NULL ? window->theme : "dark";
}

static void show_search_bar(IgiGtkWindow *self, gboolean show)
{
    gtk_revealer_set_reveal_child(GTK_REVEALER(self->search_revealer), show);
    if (show)
        gtk_widget_grab_focus(self->search_entry);
}

static void update_search_count(IgiGtkWindow *self)
{
    if (self->search_count_label == NULL)
        return;
    int count = gtk_source_search_context_get_occurrences_count(self->search_context);
    char label[64];
    if (count < 0)
        snprintf(label, sizeof(label), "0 matches");
    else
        snprintf(label, sizeof(label), "%d matches", count);
    gtk_label_set_text(GTK_LABEL(self->search_count_label), label);
}

static gboolean search_forward(IgiGtkWindow *self)
{
    GtkTextBuffer *buffer = GTK_TEXT_BUFFER(self->buffer);
    GtkTextIter match_start;
    GtkTextIter match_end;
    gboolean wrapped = FALSE;
    GtkTextIter from;
    gtk_text_buffer_get_iter_at_mark(buffer, &from, gtk_text_buffer_get_insert(buffer));
    if (!gtk_source_search_context_forward(self->search_context, &from, &match_start,
                                           &match_end, &wrapped)) {
        gtk_label_set_text(GTK_LABEL(self->search_count_label), "No match");
        return FALSE;
    }
    gtk_text_buffer_select_range(buffer, &match_start, &match_end);
    gtk_text_view_scroll_to_iter(GTK_TEXT_VIEW(self->view), &match_start, 0.1, FALSE, 0.0, 0.0);
    return TRUE;
}

static gboolean search_backward(IgiGtkWindow *self)
{
    GtkTextBuffer *buffer = GTK_TEXT_BUFFER(self->buffer);
    GtkTextIter match_start;
    GtkTextIter match_end;
    gboolean wrapped = FALSE;
    GtkTextIter from;
    gtk_text_buffer_get_iter_at_mark(buffer, &from, gtk_text_buffer_get_insert(buffer));
    if (!gtk_source_search_context_backward(self->search_context, &from, &match_start,
                                            &match_end, &wrapped)) {
        gtk_label_set_text(GTK_LABEL(self->search_count_label), "No match");
        return FALSE;
    }
    gtk_text_buffer_select_range(buffer, &match_start, &match_end);
    gtk_text_view_scroll_to_iter(GTK_TEXT_VIEW(self->view), &match_start, 0.1, FALSE, 0.0, 0.0);
    return TRUE;
}

static void sync_search_text(IgiGtkWindow *self)
{
    const char *text = gtk_editable_get_text(GTK_EDITABLE(self->search_entry));
    gtk_source_search_settings_set_search_text(self->search_settings, text);
}

static void on_search_changed(GtkSearchEntry *entry, gpointer user_data)
{
    (void)entry;
    IgiGtkWindow *self = (IgiGtkWindow *)user_data;
    sync_search_text(self);
}

static void on_search_activate(GtkSearchEntry *entry, gpointer user_data)
{
    (void)entry;
    IgiGtkWindow *self = (IgiGtkWindow *)user_data;
    sync_search_text(self);
    search_forward(self);
}

static void on_search_stop(GtkSearchEntry *entry, gpointer user_data)
{
    (void)entry;
    IgiGtkWindow *self = (IgiGtkWindow *)user_data;
    show_search_bar(self, FALSE);
}

static void on_replace_activate(GtkEntry *entry, gpointer user_data)
{
    (void)entry;
    IgiGtkWindow *self = (IgiGtkWindow *)user_data;
    sync_search_text(self);
    GtkTextBuffer *buffer = GTK_TEXT_BUFFER(self->buffer);
    GtkTextIter match_start;
    GtkTextIter match_end;
    gboolean wrapped = FALSE;
    GtkTextIter from;
    gtk_text_buffer_get_iter_at_mark(buffer, &from, gtk_text_buffer_get_insert(buffer));
    if (!gtk_source_search_context_forward(self->search_context, &from, &match_start,
                                           &match_end, &wrapped))
        return;
    const char *replacement = gtk_editable_get_text(GTK_EDITABLE(self->replace_entry));
    GError *error = NULL;
    if (gtk_source_search_context_replace(self->search_context, &match_start, &match_end,
                                          replacement, -1, &error)) {
        search_forward(self);
    } else if (error != NULL) {
        g_error_free(error);
    }
}

static void on_replace_all_clicked(GtkButton *button, gpointer user_data)
{
    (void)button;
    IgiGtkWindow *self = (IgiGtkWindow *)user_data;
    sync_search_text(self);
    const char *replacement = gtk_editable_get_text(GTK_EDITABLE(self->replace_entry));
    GError *error = NULL;
    guint replaced = gtk_source_search_context_replace_all(self->search_context, replacement,
                                                           -1, &error);
    char message[64];
    if (error != NULL) {
        snprintf(message, sizeof(message), "Replace failed");
        g_error_free(error);
    } else {
        snprintf(message, sizeof(message), "Replaced %u matches", replaced);
    }
    log_message(self, message);
}

static void on_next_clicked(GtkButton *button, gpointer user_data)
{
    (void)button;
    IgiGtkWindow *self = (IgiGtkWindow *)user_data;
    sync_search_text(self);
    search_forward(self);
}

static void on_previous_clicked(GtkButton *button, gpointer user_data)
{
    (void)button;
    IgiGtkWindow *self = (IgiGtkWindow *)user_data;
    sync_search_text(self);
    search_backward(self);
}

static void on_occurrences_changed(GtkSourceSearchContext *context, GParamSpec *spec,
                                   gpointer user_data)
{
    (void)context;
    (void)spec;
    update_search_count((IgiGtkWindow *)user_data);
}

static void open_dialog_finished(GObject *source, GAsyncResult *result, gpointer user_data)
{
    GError *error = NULL;
    GFile *file = gtk_file_dialog_open_finish(GTK_FILE_DIALOG(source), result, &error);
    if (file == NULL) {
        if (error != NULL)
            g_error_free(error);
        return;
    }
    char *path = g_file_get_path(file);
    if (path != NULL)
        open_path((IgiGtkWindow *)user_data, path);
    g_free(path);
    g_object_unref(file);
}

static void action_open(GSimpleAction *action, GVariant *parameter, gpointer user_data)
{
    (void)action;
    (void)parameter;
    IgiGtkWindow *self = (IgiGtkWindow *)user_data;
    GtkFileDialog *dialog = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dialog, "Open a QSC source or QVM image");
    GtkFileFilter *all_filter = gtk_file_filter_new();
    gtk_file_filter_set_name(all_filter, "QVM images and QSC sources");
    gtk_file_filter_add_pattern(all_filter, "*.qvm");
    gtk_file_filter_add_pattern(all_filter, "*.QVM");
    gtk_file_filter_add_pattern(all_filter, "*.qsc");
    gtk_file_filter_add_pattern(all_filter, "*.QSC");
    gtk_file_filter_add_pattern(all_filter, "*.qas");
    gtk_file_filter_add_pattern(all_filter, "*.QAS");
    GtkFileFilter *all_files = gtk_file_filter_new();
    gtk_file_filter_set_name(all_files, "All files");
    gtk_file_filter_add_pattern(all_files, "*");
    GListStore *filters = g_list_store_new(GTK_TYPE_FILE_FILTER);
    g_list_store_append(filters, all_filter);
    g_list_store_append(filters, all_files);
    gtk_file_dialog_set_filters(dialog, G_LIST_MODEL(filters));
    gtk_file_dialog_open(dialog, self->window, NULL, open_dialog_finished, self);
    g_object_unref(filters);
    g_object_unref(all_filter);
    g_object_unref(all_files);
    g_object_unref(dialog);
}

static void save_document(IgiGtkWindow *self, const char *path)
{
    sync_document_from_buffer(self);
    char message[IGI_GTK_MESSAGE_CHARS] = "";
    if (!igi_gtk_document_save(&self->document, path, message, sizeof(message))) {
        log_message(self, message);
        return;
    }
    log_message(self, message);
    update_status(self);
}

static void action_save(GSimpleAction *action, GVariant *parameter, gpointer user_data)
{
    (void)action;
    (void)parameter;
    IgiGtkWindow *self = (IgiGtkWindow *)user_data;
    if (self->document.source_path[0] == '\0') {
        g_action_group_activate_action(G_ACTION_GROUP(self->window), "save-as", NULL);
        return;
    }
    save_document(self, NULL);
}

static void save_dialog_finished(GObject *source, GAsyncResult *result, gpointer user_data)
{
    GError *error = NULL;
    GFile *file = gtk_file_dialog_save_finish(GTK_FILE_DIALOG(source), result, &error);
    if (file == NULL) {
        if (error != NULL)
            g_error_free(error);
        return;
    }
    char *path = g_file_get_path(file);
    if (path != NULL)
        save_document((IgiGtkWindow *)user_data, path);
    g_free(path);
    g_object_unref(file);
}

static void action_save_as(GSimpleAction *action, GVariant *parameter, gpointer user_data)
{
    (void)action;
    (void)parameter;
    IgiGtkWindow *self = (IgiGtkWindow *)user_data;
    GtkFileDialog *dialog = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dialog, "Save the QSC source");
    if (self->document.source_path[0] != '\0')
        gtk_file_dialog_set_initial_name(dialog, base_name(self->document.source_path));
    else
        gtk_file_dialog_set_initial_name(dialog, "script.qsc");
    gtk_file_dialog_save(dialog, self->window, NULL, save_dialog_finished, self);
    g_object_unref(dialog);
}

static void action_compile(GSimpleAction *action, GVariant *parameter, gpointer user_data)
{
    (void)action;
    (void)parameter;
    IgiGtkWindow *self = (IgiGtkWindow *)user_data;
    sync_document_from_buffer(self);
    char message[IGI_GTK_MESSAGE_CHARS] = "";
    int compiled = igi_gtk_document_compile(&self->document, NULL, message,
                                            sizeof(message));
    log_message(self, message);
    update_inspector(self);
    update_status(self);
    (void)compiled;
}

static void action_find(GSimpleAction *action, GVariant *parameter, gpointer user_data)
{
    (void)action;
    (void)parameter;
    IgiGtkWindow *self = (IgiGtkWindow *)user_data;
    show_search_bar(self, TRUE);
    GtkTextIter start;
    GtkTextIter end;
    if (gtk_text_buffer_get_selection_bounds(GTK_TEXT_BUFFER(self->buffer), &start, &end)) {
        char *selection = gtk_text_buffer_get_text(GTK_TEXT_BUFFER(self->buffer), &start,
                                                   &end, FALSE);
        gtk_editable_set_text(GTK_EDITABLE(self->search_entry), selection);
        g_free(selection);
    }
    sync_search_text(self);
}

static void action_find_next(GSimpleAction *action, GVariant *parameter, gpointer user_data)
{
    (void)action;
    (void)parameter;
    IgiGtkWindow *self = (IgiGtkWindow *)user_data;
    show_search_bar(self, TRUE);
    sync_search_text(self);
    search_forward(self);
}

static void action_find_previous(GSimpleAction *action, GVariant *parameter,
                                 gpointer user_data)
{
    (void)action;
    (void)parameter;
    IgiGtkWindow *self = (IgiGtkWindow *)user_data;
    show_search_bar(self, TRUE);
    sync_search_text(self);
    search_backward(self);
}

static void action_undo(GSimpleAction *action, GVariant *parameter, gpointer user_data)
{
    (void)action;
    (void)parameter;
    IgiGtkWindow *self = (IgiGtkWindow *)user_data;
    if (gtk_text_buffer_get_can_undo(GTK_TEXT_BUFFER(self->buffer)))
        gtk_text_buffer_undo(GTK_TEXT_BUFFER(self->buffer));
}

static void action_redo(GSimpleAction *action, GVariant *parameter, gpointer user_data)
{
    (void)action;
    (void)parameter;
    IgiGtkWindow *self = (IgiGtkWindow *)user_data;
    if (gtk_text_buffer_get_can_redo(GTK_TEXT_BUFFER(self->buffer)))
        gtk_text_buffer_redo(GTK_TEXT_BUFFER(self->buffer));
}

static void set_theme_from_action(IgiGtkWindow *self, const char *theme)
{
    igi_gtk_window_set_theme(self, theme);
    igi_gtk_settings_save_theme(theme);
    char message[64];
    snprintf(message, sizeof(message), "Theme set to %s", self->theme);
    log_message(self, message);
}

static void action_theme_dark(GSimpleAction *action, GVariant *parameter, gpointer user_data)
{
    (void)action;
    (void)parameter;
    set_theme_from_action((IgiGtkWindow *)user_data, "dark");
}

static void action_theme_light(GSimpleAction *action, GVariant *parameter, gpointer user_data)
{
    (void)action;
    (void)parameter;
    set_theme_from_action((IgiGtkWindow *)user_data, "light");
}

static void action_toggle_theme(GSimpleAction *action, GVariant *parameter, gpointer user_data)
{
    (void)action;
    (void)parameter;
    IgiGtkWindow *self = (IgiGtkWindow *)user_data;
    set_theme_from_action(self, strcmp(self->theme, "light") == 0 ? "dark" : "light");
}

static void action_about(GSimpleAction *action, GVariant *parameter, gpointer user_data)
{
    (void)action;
    (void)parameter;
    IgiGtkWindow *self = (IgiGtkWindow *)user_data;
    GtkWidget *dialog = gtk_about_dialog_new();
    gtk_about_dialog_set_program_name(GTK_ABOUT_DIALOG(dialog), "IGI 1 VM");
    gtk_about_dialog_set_version(GTK_ABOUT_DIALOG(dialog), igi1vm_version());
    gtk_about_dialog_set_comments(GTK_ABOUT_DIALOG(dialog),
                                  "QSC and QVM editor for Project I.G.I. (2000)");
    gtk_window_set_transient_for(GTK_WINDOW(dialog), self->window);
    gtk_window_set_modal(GTK_WINDOW(dialog), TRUE);
    gtk_window_present(GTK_WINDOW(dialog));
}

static void action_quit(GSimpleAction *action, GVariant *parameter, gpointer user_data)
{
    (void)action;
    (void)parameter;
    IgiGtkWindow *self = (IgiGtkWindow *)user_data;
    gtk_window_destroy(self->window);
}

static const GActionEntry window_actions[] = {
    { "open", action_open, NULL, NULL, NULL },
    { "save", action_save, NULL, NULL, NULL },
    { "save-as", action_save_as, NULL, NULL, NULL },
    { "compile", action_compile, NULL, NULL, NULL },
    { "find", action_find, NULL, NULL, NULL },
    { "find-next", action_find_next, NULL, NULL, NULL },
    { "find-previous", action_find_previous, NULL, NULL, NULL },
    { "undo", action_undo, NULL, NULL, NULL },
    { "redo", action_redo, NULL, NULL, NULL },
    { "theme-dark", action_theme_dark, NULL, NULL, NULL },
    { "theme-light", action_theme_light, NULL, NULL, NULL },
    { "toggle-theme", action_toggle_theme, NULL, NULL, NULL },
    { "about", action_about, NULL, NULL, NULL },
    { "quit", action_quit, NULL, NULL, NULL },
};

static void on_buffer_changed(GtkTextBuffer *buffer, gpointer user_data)
{
    (void)buffer;
    update_status((IgiGtkWindow *)user_data);
}

static void on_modified_changed(GtkTextBuffer *buffer, gpointer user_data)
{
    (void)buffer;
    update_title((IgiGtkWindow *)user_data);
}

static void on_cursor_position(GObject *object, GParamSpec *spec, gpointer user_data)
{
    (void)object;
    (void)spec;
    update_status((IgiGtkWindow *)user_data);
}

static GtkWidget *build_toolbar_button(GtkWidget *header, const char *label,
                                       const char *action_name, const char *tooltip)
{
    GtkWidget *button = gtk_button_new_with_label(label);
    gtk_widget_set_tooltip_text(button, tooltip);
    gtk_actionable_set_action_name(GTK_ACTIONABLE(button), action_name);
    gtk_header_bar_pack_start(GTK_HEADER_BAR(header), button);
    return button;
}

static GMenuModel *build_menu_model(void)
{
    GMenu *menu = g_menu_new();

    GMenu *file = g_menu_new();
    g_menu_append(file, "Open...", "win.open");
    g_menu_append(file, "Save", "win.save");
    g_menu_append(file, "Save As...", "win.save-as");
    g_menu_append(file, "Compile QVM", "win.compile");
    g_menu_append(file, "Quit", "win.quit");
    g_menu_append_submenu(menu, "File", G_MENU_MODEL(file));
    g_object_unref(file);

    GMenu *edit = g_menu_new();
    g_menu_append(edit, "Undo", "win.undo");
    g_menu_append(edit, "Redo", "win.redo");
    g_menu_append(edit, "Find", "win.find");
    g_menu_append(edit, "Find Next", "win.find-next");
    g_menu_append(edit, "Find Previous", "win.find-previous");
    g_menu_append_submenu(menu, "Edit", G_MENU_MODEL(edit));
    g_object_unref(edit);

    GMenu *view = g_menu_new();
    g_menu_append(view, "Dark Theme", "win.theme-dark");
    g_menu_append(view, "Light Theme", "win.theme-light");
    g_menu_append_submenu(menu, "View", G_MENU_MODEL(view));
    g_object_unref(view);

    GMenu *help = g_menu_new();
    g_menu_append(help, "About IGI 1 VM", "win.about");
    g_menu_append_submenu(menu, "Help", G_MENU_MODEL(help));
    g_object_unref(help);

    return G_MENU_MODEL(menu);
}

static GtkWidget *build_search_bar(IgiGtkWindow *self)
{
    self->search_revealer = gtk_revealer_new();
    gtk_revealer_set_transition_type(GTK_REVEALER(self->search_revealer),
                                     GTK_REVEALER_TRANSITION_TYPE_SLIDE_DOWN);
    gtk_revealer_set_reveal_child(GTK_REVEALER(self->search_revealer), FALSE);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_set_margin_top(box, 4);
    gtk_widget_set_margin_bottom(box, 4);

    self->search_entry = gtk_search_entry_new();
    gtk_widget_set_hexpand(self->search_entry, TRUE);
    gtk_search_entry_set_placeholder_text(GTK_SEARCH_ENTRY(self->search_entry), "Find");
    g_signal_connect(self->search_entry, "search-changed", G_CALLBACK(on_search_changed), self);
    g_signal_connect(self->search_entry, "activate", G_CALLBACK(on_search_activate), self);
    g_signal_connect(self->search_entry, "stop-search", G_CALLBACK(on_search_stop), self);
    gtk_box_append(GTK_BOX(box), self->search_entry);

    GtkWidget *previous = gtk_button_new_with_label("Previous");
    g_signal_connect(previous, "clicked", G_CALLBACK(on_previous_clicked), self);
    gtk_box_append(GTK_BOX(box), previous);

    GtkWidget *next = gtk_button_new_with_label("Next");
    g_signal_connect(next, "clicked", G_CALLBACK(on_next_clicked), self);
    gtk_box_append(GTK_BOX(box), next);

    self->replace_entry = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(self->replace_entry), "Replace with");
    g_signal_connect(self->replace_entry, "activate", G_CALLBACK(on_replace_activate), self);
    gtk_box_append(GTK_BOX(box), self->replace_entry);

    GtkWidget *replace_all = gtk_button_new_with_label("Replace All");
    g_signal_connect(replace_all, "clicked", G_CALLBACK(on_replace_all_clicked), self);
    gtk_box_append(GTK_BOX(box), replace_all);

    self->search_count_label = gtk_label_new("0 matches");
    gtk_box_append(GTK_BOX(box), self->search_count_label);

    gtk_revealer_set_child(GTK_REVEALER(self->search_revealer), box);
    return self->search_revealer;
}

static void install_language_directory(void)
{
    const char *directory = getenv("IGI1VM_LANGUAGE_DIR");
    if (directory == NULL || directory[0] == '\0')
        directory = IGI_GTK_LANGUAGE_DIR;
    if (directory == NULL || directory[0] == '\0')
        return;
    GtkSourceLanguageManager *manager = gtk_source_language_manager_get_default();
    gtk_source_language_manager_append_search_path(manager, directory);
}

IgiGtkWindow *igi_gtk_window_new(GtkApplication *application)
{
    install_language_directory();
    IgiGtkWindow *self = (IgiGtkWindow *)g_malloc0(sizeof(IgiGtkWindow));
    self->application = application;
    igi_gtk_document_init(&self->document);
    self->window = GTK_WINDOW(gtk_application_window_new(application));
    gtk_window_set_default_size(self->window, 1280, 800);

    g_action_map_add_action_entries(G_ACTION_MAP(self->window), window_actions,
                                    G_N_ELEMENTS(window_actions), self);

    GtkWidget *header = gtk_header_bar_new();
    self->title_label = gtk_label_new("IGI 1 VM");
    gtk_header_bar_set_title_widget(GTK_HEADER_BAR(header), self->title_label);
    build_toolbar_button(header, "Open", "win.open", "Open a QSC source or QVM image");
    build_toolbar_button(header, "Save", "win.save", "Save the source");
    build_toolbar_button(header, "Compile", "win.compile", "Compile the buffer to a QVM image");
    build_toolbar_button(header, "Find", "win.find", "Find and replace in the source");
    self->theme_button = gtk_button_new_with_label("Light theme");
    gtk_widget_set_tooltip_text(self->theme_button, "Switch the dark/light theme");
    gtk_actionable_set_action_name(GTK_ACTIONABLE(self->theme_button), "win.toggle-theme");
    gtk_header_bar_pack_end(GTK_HEADER_BAR(header), self->theme_button);
    GtkWidget *menu_button = gtk_menu_button_new();
    gtk_menu_button_set_icon_name(GTK_MENU_BUTTON(menu_button), "open-menu-symbolic");
    GMenuModel *menu_model = build_menu_model();
    gtk_menu_button_set_menu_model(GTK_MENU_BUTTON(menu_button), menu_model);
    gtk_header_bar_pack_end(GTK_HEADER_BAR(header), menu_button);
    gtk_window_set_titlebar(self->window, header);

    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_window_set_child(self->window, root);

    GtkWidget *paned = gtk_paned_new(GTK_ORIENTATION_HORIZONTAL);
    gtk_widget_set_vexpand(paned, TRUE);
    gtk_box_append(GTK_BOX(root), paned);

    GtkWidget *editor_paned = gtk_paned_new(GTK_ORIENTATION_VERTICAL);
    gtk_paned_set_start_child(GTK_PANED(paned), editor_paned);
    gtk_paned_set_resize_start_child(GTK_PANED(paned), TRUE);

    self->buffer = gtk_source_buffer_new(NULL);
    gtk_source_buffer_set_highlight_matching_brackets(self->buffer, TRUE);
    self->view = GTK_SOURCE_VIEW(gtk_source_view_new_with_buffer(self->buffer));
    gtk_source_view_set_show_line_numbers(self->view, TRUE);
    gtk_source_view_set_highlight_current_line(self->view, TRUE);
    gtk_source_view_set_auto_indent(self->view, TRUE);
    gtk_source_view_set_insert_spaces_instead_of_tabs(self->view, TRUE);
    gtk_source_view_set_tab_width(self->view, 4);
    gtk_source_view_set_smart_backspace(self->view, TRUE);
    gtk_text_view_set_monospace(GTK_TEXT_VIEW(self->view), TRUE);
    gtk_widget_set_vexpand(GTK_WIDGET(self->view), TRUE);
    gtk_widget_set_hexpand(GTK_WIDGET(self->view), TRUE);

    GtkWidget *editor_scroller = gtk_scrolled_window_new();
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(editor_scroller),
                                  GTK_WIDGET(self->view));
    gtk_widget_set_vexpand(editor_scroller, TRUE);
    gtk_widget_set_hexpand(editor_scroller, TRUE);
    gtk_widget_set_size_request(editor_scroller, 640, 360);
    gtk_paned_set_start_child(GTK_PANED(editor_paned), editor_scroller);
    gtk_paned_set_resize_start_child(GTK_PANED(editor_paned), TRUE);
    gtk_paned_set_shrink_start_child(GTK_PANED(editor_paned), FALSE);

    GtkWidget *search_bar = build_search_bar(self);
    gtk_box_append(GTK_BOX(root), search_bar);

    GtkWidget *output_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    GtkWidget *output_title = gtk_label_new("OUTPUT");
    gtk_label_set_xalign(GTK_LABEL(output_title), 0.0f);
    gtk_box_append(GTK_BOX(output_box), output_title);
    self->output_buffer = gtk_text_buffer_new(NULL);
    self->output_view = gtk_text_view_new_with_buffer(self->output_buffer);
    gtk_text_view_set_editable(GTK_TEXT_VIEW(self->output_view), FALSE);
    gtk_text_view_set_monospace(GTK_TEXT_VIEW(self->output_view), TRUE);
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(self->output_view), GTK_WRAP_WORD_CHAR);
    GtkWidget *output_scroller = gtk_scrolled_window_new();
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(output_scroller), self->output_view);
    gtk_widget_set_size_request(output_scroller, -1, 140);
    gtk_box_append(GTK_BOX(output_box), output_scroller);
    gtk_paned_set_end_child(GTK_PANED(editor_paned), output_box);
    gtk_paned_set_resize_end_child(GTK_PANED(editor_paned), FALSE);

    self->panel_area = gtk_notebook_new();
    gtk_widget_set_size_request(self->panel_area, 300, -1);
    self->inspector_label = gtk_label_new("Open a .qvm image or compile the source to inspect it.");
    gtk_label_set_xalign(GTK_LABEL(self->inspector_label), 0.0f);
    gtk_label_set_yalign(GTK_LABEL(self->inspector_label), 0.0f);
    gtk_label_set_wrap(GTK_LABEL(self->inspector_label), TRUE);
    gtk_label_set_selectable(GTK_LABEL(self->inspector_label), TRUE);
    GtkWidget *inspector_scroller = gtk_scrolled_window_new();
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(inspector_scroller), self->inspector_label);
    gtk_notebook_append_page(GTK_NOTEBOOK(self->panel_area), inspector_scroller,
                             gtk_label_new("Inspector"));
    gtk_paned_set_end_child(GTK_PANED(paned), self->panel_area);
    gtk_paned_set_position(GTK_PANED(paned), 940);
    gtk_paned_set_position(GTK_PANED(editor_paned), 560);

    GtkWidget *status_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_margin_start(status_box, 8);
    gtk_widget_set_margin_end(status_box, 8);
    gtk_widget_set_margin_top(status_box, 4);
    gtk_widget_set_margin_bottom(status_box, 4);
    self->path_label = gtk_label_new("No file open");
    gtk_label_set_xalign(GTK_LABEL(self->path_label), 0.0f);
    gtk_label_set_ellipsize(GTK_LABEL(self->path_label), PANGO_ELLIPSIZE_MIDDLE);
    gtk_widget_set_hexpand(self->path_label, TRUE);
    gtk_box_append(GTK_BOX(status_box), self->path_label);
    self->status_label = gtk_label_new("");
    gtk_box_append(GTK_BOX(status_box), self->status_label);
    gtk_box_append(GTK_BOX(root), status_box);

    self->search_settings = gtk_source_search_settings_new();
    gtk_source_search_settings_set_wrap_around(self->search_settings, TRUE);
    self->search_context = gtk_source_search_context_new(self->buffer, self->search_settings);
    g_signal_connect(self->search_context, "notify::occurrences-count",
                     G_CALLBACK(on_occurrences_changed), self);
    g_signal_connect(self->buffer, "changed", G_CALLBACK(on_buffer_changed), self);
    g_signal_connect(self->buffer, "modified-changed", G_CALLBACK(on_modified_changed), self);
    g_signal_connect(self->view, "notify::cursor-position", G_CALLBACK(on_cursor_position), self);

    snprintf(self->theme, sizeof(self->theme), "%s", igi_gtk_settings_load_theme());
    apply_style_scheme(self);
    update_language(self);
    update_status(self);
    log_message(self, "Ready. Open a .qsc source or a .qvm image.");

    gtk_window_present(self->window);
    return self;
}

GtkWindow *igi_gtk_window_widget(IgiGtkWindow *window)
{
    return window != NULL ? window->window : NULL;
}

GtkWidget *igi_gtk_window_panel_area(IgiGtkWindow *window)
{
    return window != NULL ? window->panel_area : NULL;
}

int igi_gtk_window_save_screenshot(IgiGtkWindow *window, const char *path)
{
    if (window == NULL || path == NULL)
        return 0;
    GtkWidget *widget = GTK_WIDGET(window->window);
    int width = gtk_widget_get_width(widget);
    int height = gtk_widget_get_height(widget);
    if (width <= 0 || height <= 0)
        return 0;
    GdkPaintable *paintable = gtk_widget_paintable_new(widget);
    GtkSnapshot *snapshot = gtk_snapshot_new();
    gdk_paintable_snapshot(paintable, snapshot, width, height);
    GskRenderNode *node = gtk_snapshot_free_to_node(snapshot);
    g_object_unref(paintable);
    if (node == NULL)
        return 0;
    GtkNative *native = gtk_widget_get_native(widget);
    GskRenderer *renderer = gtk_native_get_renderer(native);
    if (renderer == NULL) {
        gsk_render_node_unref(node);
        return 0;
    }
    GdkTexture *texture = gsk_renderer_render_texture(renderer, node,
                                                     &GRAPHENE_RECT_INIT(0, 0, width, height));
    gsk_render_node_unref(node);
    if (texture == NULL)
        return 0;
    int saved = gdk_texture_save_to_png(texture, path);
    g_object_unref(texture);
    return saved;
}

void igi_gtk_window_install_accelerators(GtkApplication *application)
{
    gtk_application_set_accels_for_action(application, "win.open",
                                          (const char *[]){ "<Control>o", NULL });
    gtk_application_set_accels_for_action(application, "win.save",
                                          (const char *[]){ "<Control>s", NULL });
    gtk_application_set_accels_for_action(application, "win.save-as",
                                          (const char *[]){ "<Control><Shift>s", NULL });
    gtk_application_set_accels_for_action(application, "win.compile",
                                          (const char *[]){ "<Control>b", NULL });
    gtk_application_set_accels_for_action(application, "win.find",
                                          (const char *[]){ "<Control>f", NULL });
    gtk_application_set_accels_for_action(application, "win.find-next",
                                          (const char *[]){ "F3", NULL });
    gtk_application_set_accels_for_action(application, "win.find-previous",
                                          (const char *[]){ "<Shift>F3", NULL });
    gtk_application_set_accels_for_action(application, "win.undo",
                                          (const char *[]){ "<Control>z", NULL });
    gtk_application_set_accels_for_action(application, "win.redo",
                                          (const char *[]){ "<Control><Shift>z",
                                                            "<Control>y", NULL });
    gtk_application_set_accels_for_action(application, "win.quit",
                                          (const char *[]){ "<Control>q", NULL });
}

void igi_gtk_window_destroy(IgiGtkWindow *window)
{
    if (window == NULL)
        return;
    g_clear_object(&window->search_context);
    g_clear_object(&window->search_settings);
    igi_gtk_document_release(&window->document);
    g_free(window);
}
