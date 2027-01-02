/*
 * Project IGI - VM: the GTK4 virtual machine window.
 *
 * The window loads the original recovered source in a tabbed GtkSourceView
 * script view and runs it through the game's own code: each tab owns a
 * document (open / save / compile / decompile through the public C API in
 * include/igi1vm.h), and the window adds find/replace via GtkSourceSearch, an
 * OUTPUT log, a VM inspector, the live VM Runtime screen, and a dark/light
 * theme persisted in igi1vm.ini.
 */
#include <gtk/gtk.h>
#include <gtksourceview/gtksource.h>

#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "igi1vm.h"
#include "gui_commands.h"
#include "gtk_document.h"
#include "gtk_window.h"
#include "panel_explorer.h"
#include "panel_inspector.h"
#include "panel_opcodes.h"
#include "panel_output.h"
#include "screen_panel.h"
#include "script_types.h"
#include "runtime_view.h"
#include "settings_dialog.h"

#ifndef IGI_GTK_LANGUAGE_DIR
#define IGI_GTK_LANGUAGE_DIR ""
#endif

#define IGI_PACK_MAX_MODELS 512
#define IGI_PACK_NAME_CHARS 64

typedef struct IgiGtkTab {
    struct IgiGtkWindow *window;
    IgiGtkDocument document;
    GtkSourceBuffer *buffer;
    GtkSourceView *view;
    GtkSourceSearchSettings *search_settings;
    GtkSourceSearchContext *search_context;
    GtkWidget *page;
    GtkWidget *label;
} IgiGtkTab;

struct IgiGtkWindow {
    GtkApplication *application;
    GtkWindow *window;
    GtkWidget *title_label;
    GtkWidget *theme_button;
    GtkWidget *notebook;
    GPtrArray *tabs;

    GtkWidget *search_revealer;
    GtkWidget *search_entry;
    GtkWidget *replace_entry;
    GtkWidget *search_count_label;

    GtkWidget *output_panel;
    GtkWidget *console_entry;
    GPtrArray *console_history;
    int console_history_index;
    GtkWidget *explorer_panel;
    GtkWidget *inspector_panel;
    GtkWidget *opcodes_panel;
    GtkWidget *panel_area;

    igi1vm_vm_snapshot last_snapshot;
    int has_snapshot;
    int last_instructions;
    int last_outcome;

    GtkWidget *vm_state_label;
    GtkWidget *script_type_dropdown;
    GtkWidget *runtime_mode_dropdown;
    char runtime_mode[16];
    GtkWidget *script_view_label;
    int script_type_index;
    int script_type_updating;
    char script_kind[32];
    GtkWidget *screen_panel;
    char screen_frame_path[IGI_GTK_PATH_CHARS];
    char screen_log_path[IGI_GTK_PATH_CHARS];
    char runtime_program[IGI_GTK_PATH_CHARS];
    char runtime_shadow_dir[IGI_GTK_PATH_CHARS];
    char runtime_load_folder[IGI_GTK_PATH_CHARS];
    char runtime_section[64];
    /* The open model pack: the .mtp file, its model names, the game folder
     * that holds it (a scratch copy included) and the selected model. */
    char model_pack_path[IGI_GTK_PATH_CHARS];
    char model_pack_relative[IGI_GTK_PATH_CHARS];
    char model_pack_game_dir[IGI_GTK_PATH_CHARS];
    int model_pack_count;
    char model_pack_names[IGI_PACK_MAX_MODELS][IGI_PACK_NAME_CHARS];
    char model_pack_selected[IGI_PACK_NAME_CHARS];
    GtkWidget *model_pack_panel;
    GtkWidget *model_pack_list;
    GtkWidget *model_pack_heading;
    char runtime_game_dir_override[IGI_GTK_PATH_CHARS];
    char runtime_summary[384];
    char runtime_status[256];
    int runtime_safe_mode;
    int runtime_active;
    int runtime_refresh;
    int runtime_error;
    long runtime_log_offset;
    GPid runtime_pid;
    guint runtime_poll_timer;
    GtkWindow *settings_window;

    igi1vm_vm *vm_session;
    char vm_image_path[IGI_GTK_PATH_CHARS];
    guint vm_timer;
    int vm_state;

    GtkWidget *path_label;
    GtkWidget *status_label;

    char theme[16];
};

#define IGI_VM_STATE_STOPPED 0
#define IGI_VM_STATE_RUNNING 1
#define IGI_VM_STATE_PAUSED 2

static const char *base_name(const char *path)
{
    if (path == NULL)
        return "";
    const char *slash = strrchr(path, '/');
    return slash != NULL ? slash + 1 : path;
}

static IgiGtkTab *tab_from_page(GtkWidget *page)
{
    if (page == NULL)
        return NULL;
    return (IgiGtkTab *)g_object_get_data(G_OBJECT(page), "igi-tab");
}

static IgiGtkTab *active_tab(IgiGtkWindow *self)
{
    if (self == NULL || self->notebook == NULL)
        return NULL;
    int index = gtk_notebook_get_current_page(GTK_NOTEBOOK(self->notebook));
    if (index < 0)
        return NULL;
    return tab_from_page(gtk_notebook_get_nth_page(GTK_NOTEBOOK(self->notebook), index));
}

static void log_level(IgiGtkWindow *self, IgiOutputLevel level, const char *message)
{
    if (self == NULL || self->output_panel == NULL || message == NULL)
        return;
    if (g_utf8_validate(message, -1, NULL)) {
        igi_output_panel_append(self->output_panel, level, message);
        return;
    }
    char *valid = g_utf8_make_valid(message, -1);
    igi_output_panel_append(self->output_panel, level, valid);
    g_free(valid);
}

static void log_message(IgiGtkWindow *self, const char *message)
{
    log_level(self, IGI_OUTPUT_INFO, message);
}

void igi_gtk_window_log(IgiGtkWindow *window, const char *message)
{
    log_message(window, message);
}

void igi_gtk_window_dump_output(IgiGtkWindow *window)
{
    if (window == NULL || window->output_panel == NULL)
        return;
    const IgiOutputLog *log = igi_output_panel_log(window->output_panel);
    if (log == NULL)
        return;
    printf("IGI_OUTPUT_BEGIN\n");
    for (size_t index = 0; index < log->count; index++) {
        const IgiOutputEntry *entry = &log->entries[index];
        printf("%s: %s\n", igi_output_level_name(entry->level), entry->text);
    }
    printf("IGI_OUTPUT_END\n");
    fflush(stdout);
}

static void sync_document_from_buffer(IgiGtkTab *tab)
{
    GtkTextIter start;
    GtkTextIter end;
    gtk_text_buffer_get_bounds(GTK_TEXT_BUFFER(tab->buffer), &start, &end);
    char *text = gtk_text_buffer_get_text(GTK_TEXT_BUFFER(tab->buffer), &start,
                                          &end, FALSE);
    size_t length = strlen(text);
    igi_gtk_document_update_text(&tab->document, text, length);
    g_free(text);
}

static void set_buffer_text(IgiGtkTab *tab, const char *text, size_t length)
{
    char *valid = NULL;
    if (text != NULL && !g_utf8_validate(text, (gssize)length, NULL)) {
        valid = g_utf8_make_valid(text, (gssize)length);
        text = valid;
        length = strlen(valid);
    }
    gtk_text_buffer_begin_irreversible_action(GTK_TEXT_BUFFER(tab->buffer));
    gtk_text_buffer_set_text(GTK_TEXT_BUFFER(tab->buffer),
                             text != NULL ? text : "", (int)length);
    gtk_text_buffer_end_irreversible_action(GTK_TEXT_BUFFER(tab->buffer));
    g_free(valid);
    gtk_text_buffer_set_modified(GTK_TEXT_BUFFER(tab->buffer), FALSE);
    GtkTextIter start;
    gtk_text_buffer_get_start_iter(GTK_TEXT_BUFFER(tab->buffer), &start);
    gtk_text_buffer_place_cursor(GTK_TEXT_BUFFER(tab->buffer), &start);
    gtk_text_view_scroll_to_iter(GTK_TEXT_VIEW(tab->view), &start, 0.0, FALSE, 0.0, 0.0);
}

static const char *tab_title(IgiGtkTab *tab)
{
    if (tab->document.source_path[0] != '\0')
        return base_name(tab->document.source_path);
    if (tab->document.image_path[0] != '\0')
        return base_name(tab->document.image_path);
    return "Untitled";
}

static void update_tab_label(IgiGtkTab *tab)
{
    gboolean modified = gtk_text_buffer_get_modified(GTK_TEXT_BUFFER(tab->buffer));
    char label[IGI_GTK_PATH_CHARS + 8];
    snprintf(label, sizeof(label), "%s%s", tab_title(tab), modified ? "*" : "");
    gtk_label_set_text(GTK_LABEL(tab->label), label);
}

static void update_title(IgiGtkWindow *self)
{
    IgiGtkTab *tab = active_tab(self);
    if (tab == NULL) {
        gtk_window_set_title(self->window, "Project IGI - VM");
        return;
    }
    gboolean modified = gtk_text_buffer_get_modified(GTK_TEXT_BUFFER(tab->buffer));
    (void)modified;
    gtk_window_set_title(self->window, "Project IGI - VM");
    update_tab_label(tab);
}

static void update_status(IgiGtkWindow *self)
{
    IgiGtkTab *tab = active_tab(self);
    if (tab == NULL) {
        gtk_label_set_text(GTK_LABEL(self->path_label), "No file open");
        gtk_label_set_text(GTK_LABEL(self->status_label), "");
        return;
    }
    GtkTextBuffer *buffer = GTK_TEXT_BUFFER(tab->buffer);
    GtkTextIter cursor;
    gtk_text_buffer_get_iter_at_mark(buffer, &cursor, gtk_text_buffer_get_insert(buffer));
    int line = gtk_text_iter_get_line(&cursor) + 1;
    int column = gtk_text_iter_get_line_offset(&cursor) + 1;
    int lines = gtk_text_buffer_get_line_count(buffer);

    char status[256];
    igi_gtk_status_text(status, sizeof(status), line, column,
                        igi_gtk_document_language_name(&tab->document), lines);
    gtk_label_set_text(GTK_LABEL(self->status_label), status);

    const char *path = tab->document.source_path[0] != '\0'
                           ? tab->document.source_path
                           : "No file open";
    gtk_label_set_text(GTK_LABEL(self->path_label), path);
    update_title(self);
}

static void update_vm_strip(IgiGtkWindow *self);
static void vm_cancel_timer(IgiGtkWindow *self);
static void vm_close_session(IgiGtkWindow *self);
static void vm_invalidate(IgiGtkWindow *self);
static int vm_refresh_from_session(IgiGtkWindow *self);
static int vm_ensure_session(IgiGtkWindow *self);
static void vm_refresh_preview(IgiGtkWindow *self);
static int runtime_screen_start(IgiGtkWindow *self);
static void runtime_screen_stop(IgiGtkWindow *self);
static void runtime_screen_pause(IgiGtkWindow *self);
static void runtime_screen_resume(IgiGtkWindow *self);
static void runtime_screen_status(IgiGtkWindow *self, const char *status);
static void runtime_screen_kill_child(IgiGtkWindow *self);
static void runtime_remove_shadow(IgiGtkWindow *self);
static void runtime_screen_spawn(IgiGtkWindow *self);
static gboolean runtime_poll_tick(gpointer user_data);

static void update_inspector(IgiGtkWindow *self)
{
    if (self == NULL)
        return;
    if (self->inspector_panel != NULL) {
        if (!self->has_snapshot)
            igi_inspector_panel_clear(self->inspector_panel);
        else
            igi_inspector_panel_set_snapshot(self->inspector_panel, &self->last_snapshot,
                                             self->last_instructions, self->last_outcome);
    }
    update_vm_strip(self);
}

static void update_language(IgiGtkTab *tab)
{
    GtkSourceLanguageManager *manager = gtk_source_language_manager_get_default();
    const char *language_id = tab->document.is_qsc ? "qsc" : "qvm-assembly";
    GtkSourceLanguage *language = gtk_source_language_manager_get_language(manager, language_id);
    if (language == NULL)
        language = gtk_source_language_manager_get_language(manager, "c");
    gtk_source_buffer_set_language(tab->buffer, language);
    gtk_source_buffer_set_highlight_syntax(tab->buffer, TRUE);
}

static void apply_style_scheme_to_buffer(IgiGtkWindow *self, GtkSourceBuffer *buffer)
{
    gboolean dark = g_strcmp0(self->theme, "dark") == 0;
    GtkSourceStyleSchemeManager *manager = gtk_source_style_scheme_manager_get_default();
    GtkSourceStyleScheme *scheme = gtk_source_style_scheme_manager_get_scheme(
        manager, dark ? "Adwaita-dark" : "Adwaita");
    if (scheme == NULL)
        scheme = gtk_source_style_scheme_manager_get_scheme(
            manager, dark ? "classic-dark" : "classic");
    if (scheme != NULL)
        gtk_source_buffer_set_style_scheme(buffer, scheme);
}

static void apply_style_scheme(IgiGtkWindow *self)
{
    gboolean dark = g_strcmp0(self->theme, "dark") == 0;
    for (guint index = 0; index < self->tabs->len; index++) {
        IgiGtkTab *tab = g_ptr_array_index(self->tabs, index);
        apply_style_scheme_to_buffer(self, tab->buffer);
    }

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
             theme != NULL && strcmp(theme, "dark") == 0 ? "dark" : "light");
    apply_style_scheme(window);
}

const char *igi_gtk_window_theme(IgiGtkWindow *window)
{
    return window != NULL ? window->theme : "light";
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
    IgiGtkTab *tab = active_tab(self);
    int count = tab != NULL
                    ? gtk_source_search_context_get_occurrences_count(tab->search_context)
                    : 0;
    char label[64];
    if (tab == NULL || count < 0)
        snprintf(label, sizeof(label), "0 matches");
    else
        snprintf(label, sizeof(label), "%d matches", count);
    gtk_label_set_text(GTK_LABEL(self->search_count_label), label);
}

static gboolean search_forward(IgiGtkWindow *self)
{
    IgiGtkTab *tab = active_tab(self);
    if (tab == NULL)
        return FALSE;
    GtkTextBuffer *buffer = GTK_TEXT_BUFFER(tab->buffer);
    GtkTextIter match_start;
    GtkTextIter match_end;
    gboolean wrapped = FALSE;
    GtkTextIter from;
    gtk_text_buffer_get_iter_at_mark(buffer, &from, gtk_text_buffer_get_insert(buffer));
    if (!gtk_source_search_context_forward(tab->search_context, &from, &match_start,
                                           &match_end, &wrapped)) {
        gtk_label_set_text(GTK_LABEL(self->search_count_label), "No match");
        return FALSE;
    }
    gtk_text_buffer_select_range(buffer, &match_start, &match_end);
    gtk_text_view_scroll_to_iter(GTK_TEXT_VIEW(tab->view), &match_start, 0.1, FALSE, 0.0, 0.0);
    return TRUE;
}

static gboolean search_backward(IgiGtkWindow *self)
{
    IgiGtkTab *tab = active_tab(self);
    if (tab == NULL)
        return FALSE;
    GtkTextBuffer *buffer = GTK_TEXT_BUFFER(tab->buffer);
    GtkTextIter match_start;
    GtkTextIter match_end;
    gboolean wrapped = FALSE;
    GtkTextIter from;
    gtk_text_buffer_get_iter_at_mark(buffer, &from, gtk_text_buffer_get_insert(buffer));
    if (!gtk_source_search_context_backward(tab->search_context, &from, &match_start,
                                            &match_end, &wrapped)) {
        gtk_label_set_text(GTK_LABEL(self->search_count_label), "No match");
        return FALSE;
    }
    gtk_text_buffer_select_range(buffer, &match_start, &match_end);
    gtk_text_view_scroll_to_iter(GTK_TEXT_VIEW(tab->view), &match_start, 0.1, FALSE, 0.0, 0.0);
    return TRUE;
}

static void sync_search_text(IgiGtkWindow *self)
{
    IgiGtkTab *tab = active_tab(self);
    if (tab == NULL)
        return;
    const char *text = gtk_editable_get_text(GTK_EDITABLE(self->search_entry));
    gtk_source_search_settings_set_search_text(tab->search_settings, text);
}

static void on_search_changed(GtkSearchEntry *entry, gpointer user_data)
{
    (void)entry;
    sync_search_text((IgiGtkWindow *)user_data);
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
    show_search_bar((IgiGtkWindow *)user_data, FALSE);
}

static void on_replace_activate(GtkEntry *entry, gpointer user_data)
{
    (void)entry;
    IgiGtkWindow *self = (IgiGtkWindow *)user_data;
    IgiGtkTab *tab = active_tab(self);
    if (tab == NULL)
        return;
    sync_search_text(self);
    GtkTextBuffer *buffer = GTK_TEXT_BUFFER(tab->buffer);
    GtkTextIter match_start;
    GtkTextIter match_end;
    gboolean wrapped = FALSE;
    GtkTextIter from;
    gtk_text_buffer_get_iter_at_mark(buffer, &from, gtk_text_buffer_get_insert(buffer));
    if (!gtk_source_search_context_forward(tab->search_context, &from, &match_start,
                                           &match_end, &wrapped))
        return;
    const char *replacement = gtk_editable_get_text(GTK_EDITABLE(self->replace_entry));
    GError *error = NULL;
    if (gtk_source_search_context_replace(tab->search_context, &match_start, &match_end,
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
    IgiGtkTab *tab = active_tab(self);
    if (tab == NULL)
        return;
    sync_search_text(self);
    const char *replacement = gtk_editable_get_text(GTK_EDITABLE(self->replace_entry));
    GError *error = NULL;
    guint replaced = gtk_source_search_context_replace_all(tab->search_context, replacement,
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
    IgiGtkTab *tab = (IgiGtkTab *)user_data;
    if (tab->window != NULL && tab == active_tab(tab->window))
        update_search_count(tab->window);
}

static void on_buffer_changed(GtkTextBuffer *buffer, gpointer user_data)
{
    (void)buffer;
    IgiGtkTab *tab = (IgiGtkTab *)user_data;
    if (tab->window != NULL && tab == active_tab(tab->window))
        update_status(tab->window);
}

static void on_modified_changed(GtkTextBuffer *buffer, gpointer user_data)
{
    (void)buffer;
    IgiGtkTab *tab = (IgiGtkTab *)user_data;
    update_tab_label(tab);
    if (tab->window != NULL && tab == active_tab(tab->window))
        update_title(tab->window);
}

static void on_cursor_position(GObject *object, GParamSpec *spec, gpointer user_data)
{
    (void)object;
    (void)spec;
    IgiGtkTab *tab = (IgiGtkTab *)user_data;
    if (tab->window != NULL && tab == active_tab(tab->window))
        update_status(tab->window);
}

static void close_tab(IgiGtkWindow *self, IgiGtkTab *tab);

static void on_tab_close_clicked(GtkButton *button, gpointer user_data)
{
    (void)button;
    IgiGtkTab *tab = (IgiGtkTab *)user_data;
    if (tab->window != NULL)
        close_tab(tab->window, tab);
}

void igi_gtk_window_set_runtime_mode(IgiGtkWindow *self, const char *mode)
{
    if (self == NULL)
        return;
    const char *value = (mode != NULL && strcmp(mode, "console") == 0) ? "console" : "game";
    snprintf(self->runtime_mode, sizeof(self->runtime_mode), "%s", value);
    if (self->runtime_mode_dropdown != NULL) {
        int selected = strcmp(value, "console") == 0 ? 1 : 0;
        if (gtk_drop_down_get_selected(GTK_DROP_DOWN(self->runtime_mode_dropdown)) !=
            (guint)selected)
            gtk_drop_down_set_selected(GTK_DROP_DOWN(self->runtime_mode_dropdown),
                                       (guint)selected);
    }
    char ini_path[IGI_GTK_PATH_CHARS];
    igi_gtk_settings_path(ini_path, sizeof(ini_path));
    igi_gtk_settings_write_value(ini_path, "viewer", "runtime_mode", value);
}

const char *igi_gtk_window_runtime_mode(IgiGtkWindow *self)
{
    if (self == NULL || self->runtime_mode[0] == '\0')
        return "game";
    return self->runtime_mode;
}

static void on_runtime_mode_changed(GtkDropDown *dropdown, GParamSpec *spec,
                                    gpointer user_data)
{
    (void)spec;
    IgiGtkWindow *self = (IgiGtkWindow *)user_data;
    guint selected = gtk_drop_down_get_selected(dropdown);
    igi_gtk_window_set_runtime_mode(self, selected == 1 ? "console" : "game");
}

static void script_type_set_selection(IgiGtkWindow *self, int index)
{
    if (self->script_type_dropdown == NULL)
        return;
    if (gtk_drop_down_get_selected(GTK_DROP_DOWN(self->script_type_dropdown)) == (guint)index)
        return;
    self->script_type_updating = 1;
    gtk_drop_down_set_selected(GTK_DROP_DOWN(self->script_type_dropdown), (guint)index);
    self->script_type_updating = 0;
}

static void script_type_apply(IgiGtkWindow *self, int index, int write_ini)
{
    const IgiScriptType *type = igi_script_type_at(index);
    if (type == NULL)
        return;
    int changed = self->script_type_index != index ||
                  strcmp(self->script_kind, type->kind) != 0;
    self->script_type_index = index;
    snprintf(self->script_kind, sizeof(self->script_kind), "%s", type->kind);
    script_type_set_selection(self, index);
    if (self->script_view_label != NULL)
        gtk_label_set_text(GTK_LABEL(self->script_view_label), type->presentation);
    if (write_ini) {
        char ini_path[IGI_GTK_PATH_CHARS];
        igi_gtk_settings_path(ini_path, sizeof(ini_path));
        igi_gtk_settings_write_value(ini_path, "viewer", "kind", type->kind);
    }
    if (self->runtime_active && changed) {
        runtime_screen_stop(self);
        runtime_screen_start(self);
    }
}

static int text_matches_ci(const char *left, const char *right)
{
    if (left == NULL || right == NULL)
        return 0;
    while (*left != '\0' && *right != '\0') {
        char a = *left >= 'A' && *left <= 'Z' ? (char)(*left + 32) : *left;
        char b = *right >= 'A' && *right <= 'Z' ? (char)(*right + 32) : *right;
        if (a != b)
            return 0;
        left++;
        right++;
    }
    return *left == '\0' && *right == '\0';
}

int igi_gtk_window_set_script_type(IgiGtkWindow *window, const char *name)
{
    if (window == NULL || name == NULL || name[0] == '\0')
        return 0;
    for (int index = 0; index < igi_script_type_count(); index++) {
        const IgiScriptType *type = igi_script_type_at(index);
        if (type == NULL)
            continue;
        if (text_matches_ci(type->kind, name) ||
            text_matches_ci(type->label, name)) {
            script_type_apply(window, index, 1);
            return 1;
        }
    }
    return 0;
}

/* The weapon image's DefineWeaponType arguments name the weapon the game's
 * WeaponType_Find / WeaponType_FindByKey look up.  Point the active viewer
 * section's weapon at that weapon so the Weapon section presents this image's
 * HUD, and report the resolved identity in OUTPUT. */
static void resolve_weapon_for_tab(IgiGtkWindow *self, IgiGtkTab *tab)
{
    if (tab == NULL || tab->document.image_path[0] == '\0')
        return;
    igi1vm_weapon_info weapon;
    char message[IGI_GTK_MESSAGE_CHARS] = "";
    if (igi1vm_resolve_weapon_id(tab->document.image_path, &weapon, message,
                                 sizeof message) != IGI1VM_OK) {
        log_message(self, message);
        return;
    }
    char ini_path[IGI_GTK_PATH_CHARS];
    igi_gtk_settings_path(ini_path, sizeof ini_path);
    char weapon_text[32];
    snprintf(weapon_text, sizeof weapon_text, "%d", (int)weapon.id);
    igi_gtk_settings_write_value(ini_path, "viewer", "weapon", weapon_text);
    char line[256];
    snprintf(line, sizeof line, "Weapon: id %d, key %s (from %s)",
             (int)weapon.id, weapon.key, base_name(tab->document.image_path));
    log_message(self, line);
}

static void script_type_follow_tab(IgiGtkWindow *self)
{
    IgiGtkTab *tab = active_tab(self);
    if (tab == NULL)
        return;
    const char *path = tab->document.origin_path[0] != '\0'
                           ? tab->document.origin_path
                           : tab->document.source_path;
    if (path[0] == '\0')
        return;
    int index = igi_script_type_for_path(path);
    script_type_apply(self, index, 1);
    if (index == 0)
        resolve_weapon_for_tab(self, tab);
}

static void on_script_type_changed(GObject *object, GParamSpec *spec, gpointer user_data)
{
    (void)object;
    (void)spec;
    IgiGtkWindow *self = (IgiGtkWindow *)user_data;
    if (self->script_type_updating)
        return;
    int index = (int)gtk_drop_down_get_selected(GTK_DROP_DOWN(object));
    if (index < 0)
        return;
    script_type_apply(self, index, 1);
    const IgiScriptType *type = igi_script_type_at(index);
    if (type != NULL) {
        char line[200];
        snprintf(line, sizeof(line), "Script type: %s (runtime kind %s)",
                 type->label, type->kind);
        log_message(self, line);
    }
}

static void on_switch_page(GtkNotebook *notebook, GtkWidget *page, guint page_number,
                           gpointer user_data)
{
    (void)notebook;
    (void)page;
    (void)page_number;
    IgiGtkWindow *self = (IgiGtkWindow *)user_data;
    sync_search_text(self);
    update_status(self);
    update_inspector(self);
    update_search_count(self);
    script_type_follow_tab(self);
}

static IgiGtkTab *create_tab(IgiGtkWindow *self)
{
    IgiGtkTab *tab = (IgiGtkTab *)g_malloc0(sizeof(IgiGtkTab));
    tab->window = self;
    igi_gtk_document_init(&tab->document);

    tab->buffer = gtk_source_buffer_new(NULL);
    gtk_source_buffer_set_highlight_matching_brackets(tab->buffer, TRUE);
    tab->view = GTK_SOURCE_VIEW(gtk_source_view_new_with_buffer(tab->buffer));
    gtk_source_view_set_show_line_numbers(tab->view, TRUE);
    gtk_source_view_set_highlight_current_line(tab->view, TRUE);
    gtk_source_view_set_auto_indent(tab->view, TRUE);
    gtk_source_view_set_insert_spaces_instead_of_tabs(tab->view, TRUE);
    gtk_source_view_set_tab_width(tab->view, 4);
    gtk_source_view_set_smart_backspace(tab->view, TRUE);
    gtk_text_view_set_monospace(GTK_TEXT_VIEW(tab->view), TRUE);
    gtk_widget_set_vexpand(GTK_WIDGET(tab->view), TRUE);
    gtk_widget_set_hexpand(GTK_WIDGET(tab->view), TRUE);

    tab->page = gtk_scrolled_window_new();
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(tab->page), GTK_WIDGET(tab->view));
    gtk_widget_set_vexpand(tab->page, TRUE);
    gtk_widget_set_hexpand(tab->page, TRUE);
    gtk_widget_set_size_request(tab->page, 640, 360);
    g_object_set_data(G_OBJECT(tab->page), "igi-tab", tab);

    GtkWidget *tab_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    tab->label = gtk_label_new("Untitled");
    gtk_box_append(GTK_BOX(tab_box), tab->label);
    GtkWidget *close_button = gtk_button_new_from_icon_name("window-close-symbolic");
    gtk_widget_set_tooltip_text(close_button, "Close the tab");
    gtk_button_set_has_frame(GTK_BUTTON(close_button), FALSE);
    g_signal_connect(close_button, "clicked", G_CALLBACK(on_tab_close_clicked), tab);
    gtk_box_append(GTK_BOX(tab_box), close_button);

    gtk_notebook_append_page(GTK_NOTEBOOK(self->notebook), tab->page, tab_box);
    g_ptr_array_add(self->tabs, tab);

    tab->search_settings = gtk_source_search_settings_new();
    gtk_source_search_settings_set_wrap_around(tab->search_settings, TRUE);
    tab->search_context = gtk_source_search_context_new(tab->buffer, tab->search_settings);
    g_signal_connect(tab->search_context, "notify::occurrences-count",
                     G_CALLBACK(on_occurrences_changed), tab);
    g_signal_connect(tab->buffer, "changed", G_CALLBACK(on_buffer_changed), tab);
    g_signal_connect(tab->buffer, "modified-changed", G_CALLBACK(on_modified_changed), tab);
    g_signal_connect(tab->view, "notify::cursor-position", G_CALLBACK(on_cursor_position), tab);

    apply_style_scheme_to_buffer(self, tab->buffer);
    update_language(tab);
    gtk_notebook_set_current_page(GTK_NOTEBOOK(self->notebook), (int)self->tabs->len - 1);
    return tab;
}

static void close_tab(IgiGtkWindow *self, IgiGtkTab *tab)
{
    int index = gtk_notebook_page_num(GTK_NOTEBOOK(self->notebook), tab->page);
    if (index >= 0)
        gtk_notebook_remove_page(GTK_NOTEBOOK(self->notebook), index);
    g_ptr_array_remove(self->tabs, tab);
    g_clear_object(&tab->search_context);
    g_clear_object(&tab->search_settings);
    igi_gtk_document_release(&tab->document);
    g_free(tab);
    if (self->tabs->len == 0)
        create_tab(self);
    update_status(self);
    update_inspector(self);
}

static int has_suffix_ci(const char *text, const char *suffix)
{
    size_t text_length = strlen(text);
    size_t suffix_length = strlen(suffix);
    if (text_length < suffix_length)
        return 0;
    for (size_t index = 0; index < suffix_length; index++) {
        char left = text[text_length - suffix_length + index];
        char right = suffix[index];
        if (left >= 'A' && left <= 'Z')
            left = (char)(left + 32);
        if (right >= 'A' && right <= 'Z')
            right = (char)(right + 32);
        if (left != right)
            return 0;
    }
    return 1;
}

static void model_pack_populate(IgiGtkWindow *self)
{
    if (self->model_pack_list == NULL)
        return;
    GtkListBox *list = GTK_LIST_BOX(self->model_pack_list);
    GtkWidget *child;
    while ((child = gtk_widget_get_first_child(GTK_WIDGET(list))) != NULL)
        gtk_list_box_remove(list, child);
    for (int index = 0; index < self->model_pack_count; index++) {
        GtkWidget *row = gtk_list_box_row_new();
        GtkWidget *label = gtk_label_new(self->model_pack_names[index]);
        gtk_label_set_xalign(GTK_LABEL(label), 0.0f);
        gtk_widget_set_margin_start(label, 6);
        gtk_widget_set_margin_end(label, 6);
        g_object_set_data_full(G_OBJECT(row), "igi-model-name",
                               g_strdup(self->model_pack_names[index]), g_free);
        gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), label);
        gtk_list_box_insert(list, row, -1);
    }
    if (self->model_pack_heading != NULL) {
        char heading[IGI_GTK_PATH_CHARS + 64];
        snprintf(heading, sizeof heading, "Model pack %s — %d models",
                 base_name(self->model_pack_path), self->model_pack_count);
        gtk_label_set_text(GTK_LABEL(self->model_pack_heading), heading);
    }
    if (self->model_pack_count > 0) {
        GtkListBoxRow *first = gtk_list_box_get_row_at_index(list, 0);
        if (first != NULL)
            gtk_list_box_select_row(list, first);
    }
}

static int model_pack_apply_selection(IgiGtkWindow *self)
{
    char ini_path[IGI_GTK_PATH_CHARS];
    igi_gtk_settings_path(ini_path, sizeof ini_path);
    return igi_runtime_model_pack_select(ini_path, "viewer",
                                         self->model_pack_path,
                                         self->model_pack_relative,
                                         self->model_pack_selected);
}

static void model_pack_select(IgiGtkWindow *self, const char *name, int start)
{
    if (name == NULL || name[0] == '\0')
        return;
    snprintf(self->model_pack_selected, sizeof(self->model_pack_selected),
             "%s", name);
    if (self->model_pack_list != NULL) {
        GtkListBox *list = GTK_LIST_BOX(self->model_pack_list);
        for (int index = 0;; index++) {
            GtkListBoxRow *row = gtk_list_box_get_row_at_index(list, index);
            if (row == NULL)
                break;
            const char *row_name = (const char *)g_object_get_data(
                G_OBJECT(row), "igi-model-name");
            if (row_name != NULL && strcmp(row_name, name) == 0)
                gtk_list_box_select_row(list, row);
        }
    }
    char line[IGI_GTK_MESSAGE_CHARS];
    snprintf(line, sizeof line, "model pack: model '%s' selected", name);
    log_message(self, line);
    if (!model_pack_apply_selection(self)) {
        log_level(self, IGI_OUTPUT_ERROR,
                  "model pack: cannot write the model run section (is the pack inside a game folder?)");
        return;
    }
    if (start)
        runtime_screen_start(self);
}

static void on_model_pack_row_activated(GtkListBox *list, GtkListBoxRow *row,
                                        gpointer user_data)
{
    (void)list;
    IgiGtkWindow *self = (IgiGtkWindow *)user_data;
    const char *name = (const char *)g_object_get_data(G_OBJECT(row),
                                                       "igi-model-name");
    if (self != NULL && name != NULL)
        model_pack_select(self, name, 1);
}

static gboolean igi_gtk_window_open_model_pack(IgiGtkWindow *self, const char *path)
{
    int count = igi_runtime_model_pack_models(
        path, (char *)self->model_pack_names, IGI_PACK_NAME_CHARS,
        IGI_PACK_MAX_MODELS);
    if (count < 0) {
        char line[IGI_GTK_MESSAGE_CHARS + 32];
        snprintf(line, sizeof line, "model pack: not a .mtp model pack: %s", path);
        log_level(self, IGI_OUTPUT_ERROR, line);
        return FALSE;
    }
    snprintf(self->model_pack_path, sizeof(self->model_pack_path), "%s", path);
    self->model_pack_count = count;
    self->model_pack_selected[0] = '\0';
    self->model_pack_relative[0] = '\0';
    self->model_pack_game_dir[0] = '\0';
    if (!igi_runtime_model_pack_game(path, self->model_pack_game_dir,
                                     sizeof(self->model_pack_game_dir),
                                     self->model_pack_relative,
                                     sizeof(self->model_pack_relative))) {
        char ini_path[IGI_GTK_PATH_CHARS];
        char message[IGI_GTK_MESSAGE_CHARS] = "";
        igi_gtk_settings_path(ini_path, sizeof ini_path);
        if (igi_runtime_game_dir(ini_path, self->model_pack_game_dir,
                                 sizeof(self->model_pack_game_dir), message,
                                 sizeof message) &&
            !igi_runtime_pack_relative(self->model_pack_game_dir, path,
                                       self->model_pack_relative,
                                       sizeof(self->model_pack_relative)))
            self->model_pack_game_dir[0] = '\0';
    }
    {
        char line[IGI_GTK_PATH_CHARS + 64];
        snprintf(line, sizeof line, "model pack: %d models in %s", count, path);
        log_message(self, line);
    }
    if (self->model_pack_game_dir[0] == '\0') {
        log_level(self, IGI_OUTPUT_WARN,
                  "model pack: the pack is outside any game folder; copy it into a game copy to draw it");
    } else {
        char line[IGI_GTK_PATH_CHARS * 2 + 64];
        snprintf(line, sizeof line, "model pack: game folder %s, container %s",
                 self->model_pack_game_dir, self->model_pack_relative);
        log_message(self, line);
    }
    model_pack_populate(self);
    if (self->panel_area != NULL && self->model_pack_panel != NULL) {
        int page = gtk_notebook_page_num(GTK_NOTEBOOK(self->panel_area),
                                         self->model_pack_panel);
        if (page >= 0)
            gtk_notebook_set_current_page(GTK_NOTEBOOK(self->panel_area), page);
    }
    script_type_apply(self, igi_script_type_for_kind("model"), 0);
    if (count > 0)
        model_pack_select(self, self->model_pack_names[0], 0);
    return TRUE;
}

static gboolean open_path_in_tab(IgiGtkWindow *self, IgiGtkTab *tab, const char *path)
{
    char message[IGI_GTK_MESSAGE_CHARS] = "";
    if (!igi_gtk_document_open(&tab->document, path, message, sizeof(message))) {
        log_message(self, message);
        return FALSE;
    }
    self->model_pack_path[0] = '\0';
    set_buffer_text(tab, tab->document.text, tab->document.text_length);
    update_language(tab);
    update_tab_label(tab);
    update_status(self);
    update_inspector(self);
    log_message(self, message);
    script_type_follow_tab(self);
    return TRUE;
}

static IgiGtkTab *find_tab_for_path(IgiGtkWindow *self, const char *path)
{
    for (guint index = 0; index < self->tabs->len; index++) {
        IgiGtkTab *tab = g_ptr_array_index(self->tabs, index);
        if (strcmp(tab->document.source_path, path) == 0 ||
            strcmp(tab->document.image_path, path) == 0)
            return tab;
    }
    return NULL;
}

gboolean igi_gtk_window_open_path(IgiGtkWindow *window, const char *path)
{
    if (window == NULL || path == NULL)
        return FALSE;
    /* A model pack (.mtp) is not a script: it opens in the model pack panel
     * with its model list, and picking a model draws it in the VM Runtime. */
    if (has_suffix_ci(path, ".mtp"))
        return igi_gtk_window_open_model_pack(window, path);
    IgiGtkTab *existing = find_tab_for_path(window, path);
    if (existing != NULL) {
        int index = gtk_notebook_page_num(GTK_NOTEBOOK(window->notebook), existing->page);
        if (index >= 0)
            gtk_notebook_set_current_page(GTK_NOTEBOOK(window->notebook), index);
        return TRUE;
    }
    char refusal[IGI_GTK_MESSAGE_CHARS] = "";
    if (igi_gtk_document_refuse_binary(path, refusal, sizeof(refusal))) {
        log_message(window, refusal);
        return FALSE;
    }
    IgiGtkTab *tab = active_tab(window);
    if (tab == NULL || tab->document.source_path[0] != '\0' ||
        gtk_text_buffer_get_char_count(GTK_TEXT_BUFFER(tab->buffer)) > 0)
        tab = create_tab(window);
    return open_path_in_tab(window, tab, path);
}

int igi_gtk_window_select_model(IgiGtkWindow *window, const char *name)
{
    if (window == NULL || name == NULL || window->model_pack_path[0] == '\0')
        return 0;
    for (int index = 0; index < window->model_pack_count; index++) {
        if (strcmp(window->model_pack_names[index], name) == 0) {
            model_pack_select(window, name, 1);
            return 1;
        }
    }
    char line[IGI_GTK_MESSAGE_CHARS + 64];
    snprintf(line, sizeof line, "model pack: model '%s' is not in %s", name,
             base_name(window->model_pack_path));
    log_level(window, IGI_OUTPUT_ERROR, line);
    return 0;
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
        igi_gtk_window_open_path((IgiGtkWindow *)user_data, path);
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
    GtkFileFilter *code_filter = gtk_file_filter_new();
    gtk_file_filter_set_name(code_filter, "QVM images and QSC sources");
    gtk_file_filter_add_pattern(code_filter, "*.qvm");
    gtk_file_filter_add_pattern(code_filter, "*.QVM");
    gtk_file_filter_add_pattern(code_filter, "*.qsc");
    gtk_file_filter_add_pattern(code_filter, "*.QSC");
    gtk_file_filter_add_pattern(code_filter, "*.qas");
    gtk_file_filter_add_pattern(code_filter, "*.QAS");
    GtkFileFilter *all_files = gtk_file_filter_new();
    gtk_file_filter_set_name(all_files, "All files");
    gtk_file_filter_add_pattern(all_files, "*");
    GListStore *filters = g_list_store_new(GTK_TYPE_FILE_FILTER);
    g_list_store_append(filters, code_filter);
    g_list_store_append(filters, all_files);
    gtk_file_dialog_set_filters(dialog, G_LIST_MODEL(filters));
    gtk_file_dialog_open(dialog, self->window, NULL, open_dialog_finished, self);
    g_object_unref(filters);
    g_object_unref(code_filter);
    g_object_unref(all_files);
    g_object_unref(dialog);
}

static void save_document(IgiGtkWindow *self, IgiGtkTab *tab, const char *path)
{
    sync_document_from_buffer(tab);
    char message[IGI_GTK_MESSAGE_CHARS] = "";
    if (!igi_gtk_document_save(&tab->document, path, message, sizeof(message))) {
        log_message(self, message);
        return;
    }
    log_message(self, message);
    update_tab_label(tab);
    update_status(self);
}

static void action_save(GSimpleAction *action, GVariant *parameter, gpointer user_data)
{
    (void)action;
    (void)parameter;
    IgiGtkWindow *self = (IgiGtkWindow *)user_data;
    IgiGtkTab *tab = active_tab(self);
    if (tab == NULL)
        return;
    if (tab->document.source_path[0] == '\0') {
        g_action_group_activate_action(G_ACTION_GROUP(self->window), "save-as", NULL);
        return;
    }
    save_document(self, tab, NULL);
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
    IgiGtkWindow *self = (IgiGtkWindow *)user_data;
    IgiGtkTab *tab = active_tab(self);
    if (path != NULL && tab != NULL)
        save_document(self, tab, path);
    g_free(path);
    g_object_unref(file);
}

static void action_save_as(GSimpleAction *action, GVariant *parameter, gpointer user_data)
{
    (void)action;
    (void)parameter;
    IgiGtkWindow *self = (IgiGtkWindow *)user_data;
    IgiGtkTab *tab = active_tab(self);
    if (tab == NULL)
        return;
    GtkFileDialog *dialog = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dialog, "Save the QSC source");
    if (tab->document.source_path[0] != '\0')
        gtk_file_dialog_set_initial_name(dialog, base_name(tab->document.source_path));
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
    IgiGtkTab *tab = active_tab(self);
    if (tab == NULL)
        return;
    vm_invalidate(self);
    sync_document_from_buffer(tab);
    char message[IGI_GTK_MESSAGE_CHARS] = "";
    igi_gtk_document_compile(&tab->document, NULL, message, sizeof(message));
    log_message(self, message);
    if (self->script_type_index == 0 && tab->document.has_image)
        resolve_weapon_for_tab(self, tab);
    update_inspector(self);
    update_status(self);
}

static void action_run(GSimpleAction *action, GVariant *parameter, gpointer user_data)
{
    (void)action;
    (void)parameter;
    IgiGtkWindow *self = (IgiGtkWindow *)user_data;
    if (self->vm_state == IGI_VM_STATE_RUNNING) {
        vm_cancel_timer(self);
        self->vm_state = IGI_VM_STATE_PAUSED;
    }
    vm_close_session(self);
    if (!runtime_screen_start(self))
        return;
    if (!vm_ensure_session(self)) {
        runtime_screen_stop(self);
        return;
    }
    self->vm_state = IGI_VM_STATE_RUNNING;
    update_vm_strip(self);
    igi1vm_vm_snapshot snapshot;
    memset(&snapshot, 0, sizeof(snapshot));
    char message[IGI_GTK_MESSAGE_CHARS] = "";
    igi1vm_status status = igi1vm_vm_run(self->vm_session, &snapshot, 20000,
                                         message, sizeof(message));
    self->last_snapshot = snapshot;
    self->last_instructions = (int)igi1vm_vm_instruction_count(self->vm_session);
    self->has_snapshot = 1;
    vm_cancel_timer(self);
    self->vm_state = IGI_VM_STATE_STOPPED;
    if (status != IGI1VM_OK) {
        self->last_outcome = IGI_OUTCOME_ERROR;
        log_level(self, IGI_OUTPUT_ERROR,
                  message[0] != '\0' ? message : "Run failed");
    } else {
        self->last_outcome = snapshot.error != 0 ? IGI_OUTCOME_ERROR
                             : (snapshot.stop != 0 ? IGI_OUTCOME_STOPPED
                                                   : IGI_OUTCOME_BUDGET);
        char line[256];
        snprintf(line, sizeof(line),
                 "Run: pc %d, sp %d, tsp %d, depth %d, error %d, instructions %d",
                 (int)snapshot.pc, (int)snapshot.sp, (int)snapshot.tsp,
                 (int)snapshot.stack_depth, (int)snapshot.error,
                 self->last_instructions);
        log_message(self, line);
        if (snapshot.message[0] != '\0')
            log_message(self, snapshot.message);
    }
    update_inspector(self);
    vm_refresh_preview(self);
}

static const char *active_image_path(IgiGtkWindow *self)
{
    IgiGtkTab *tab = active_tab(self);
    if (tab == NULL || !tab->document.has_image ||
        tab->document.image_path[0] == '\0')
        return NULL;
    return tab->document.image_path;
}

static const char *vm_state_name(int state)
{
    switch (state) {
    case IGI_VM_STATE_RUNNING:
        return "RUNNING";
    case IGI_VM_STATE_PAUSED:
        return "PAUSED";
    default:
        return "STOPPED";
    }
}

static void update_vm_strip(IgiGtkWindow *self)
{
    if (self == NULL || self->vm_state_label == NULL)
        return;
    char text[384];
    int used;
    if (self->has_snapshot) {
        used = snprintf(text, sizeof(text),
                        "VM: %s   PC %d   Instructions %d   Stack depth %d",
                        vm_state_name(self->vm_state), (int)self->last_snapshot.pc,
                        self->last_instructions,
                        (int)self->last_snapshot.stack_depth);
    } else {
        used = snprintf(text, sizeof(text), "VM: %s",
                        vm_state_name(self->vm_state));
    }
    if (used > 0 && (size_t)used < sizeof(text) && self->runtime_status[0] != '\0') {
        snprintf(text + used, sizeof(text) - (size_t)used, "   | %s",
                 self->runtime_status);
    }
    gtk_label_set_text(GTK_LABEL(self->vm_state_label), text);
}

static void vm_cancel_timer(IgiGtkWindow *self)
{
    if (self->vm_timer != 0) {
        g_source_remove(self->vm_timer);
        self->vm_timer = 0;
    }
}

static void vm_close_session(IgiGtkWindow *self)
{
    vm_cancel_timer(self);
    if (self->vm_session != NULL) {
        igi1vm_vm_close(self->vm_session);
        self->vm_session = NULL;
    }
    self->vm_image_path[0] = '\0';
    self->vm_state = IGI_VM_STATE_STOPPED;
}

/* Any command that resets the guest heap invalidates a live VM session. */
static void vm_invalidate(IgiGtkWindow *self)
{
    runtime_screen_stop(self);
    if (self->vm_session != NULL || self->vm_timer != 0) {
        vm_close_session(self);
        update_vm_strip(self);
    }
}

static int vm_refresh_from_session(IgiGtkWindow *self)
{
    if (self->vm_session == NULL)
        return 0;
    igi1vm_vm_snapshot snapshot;
    memset(&snapshot, 0, sizeof(snapshot));
    char message[IGI_GTK_MESSAGE_CHARS] = "";
    if (igi1vm_vm_read_snapshot(self->vm_session, &snapshot, message,
                                sizeof(message)) != IGI1VM_OK)
        return 0;
    self->last_snapshot = snapshot;
    self->last_instructions = (int)igi1vm_vm_instruction_count(self->vm_session);
    self->has_snapshot = 1;
    return 1;
}

static int vm_ensure_session(IgiGtkWindow *self)
{
    if (self->vm_session != NULL)
        return 1;
    const char *image_path = active_image_path(self);
    if (image_path == NULL) {
        log_level(self, IGI_OUTPUT_WARN,
                  "Open a .qvm image or compile the source before starting the VM");
        return 0;
    }
    igi1vm_vm *session = NULL;
    char message[IGI_GTK_MESSAGE_CHARS] = "";
    if (igi1vm_vm_open(image_path, &session, message, sizeof(message)) != IGI1VM_OK) {
        log_level(self, IGI_OUTPUT_ERROR,
                  message[0] != '\0' ? message : "Cannot open the VM session");
        return 0;
    }
    self->vm_session = session;
    snprintf(self->vm_image_path, sizeof(self->vm_image_path), "%s", image_path);
    self->vm_state = IGI_VM_STATE_PAUSED;
    self->last_outcome = IGI_OUTCOME_LOADED;
    self->last_instructions = 0;
    vm_refresh_from_session(self);
    update_inspector(self);
    return 1;
}

static void vm_refresh_preview(IgiGtkWindow *self)
{
    if (self->screen_panel != NULL && self->screen_frame_path[0] != '\0' &&
        access(self->screen_frame_path, R_OK) == 0)
        igi_screen_panel_show_file(self->screen_panel, self->screen_frame_path);
}

/* ---- VM Runtime live screen ------------------------------------------- */

static int runtime_line_is_error(const char *line)
{
    return strstr(line, "ERROR") != NULL || strstr(line, "error") != NULL ||
           strstr(line, "Error") != NULL || strstr(line, "failed") != NULL ||
           strstr(line, "Failed") != NULL || strstr(line, "refused") != NULL ||
           strstr(line, "fatal") != NULL || strstr(line, "not found") != NULL;
}

static void runtime_screen_status(IgiGtkWindow *self, const char *status)
{
    snprintf(self->runtime_status, sizeof(self->runtime_status), "%s",
             status != NULL ? status : "");
    if (self->screen_panel != NULL)
        igi_screen_panel_set_status(self->screen_panel, self->runtime_status);
    update_vm_strip(self);
}

static void runtime_screen_kill_child(IgiGtkWindow *self)
{
    runtime_remove_shadow(self);
    if (self->runtime_poll_timer != 0) {
        g_source_remove(self->runtime_poll_timer);
        self->runtime_poll_timer = 0;
    }
    if (self->runtime_pid > 0) {
        kill(self->runtime_pid, SIGTERM);
        for (int attempt = 0; attempt < 20; attempt++) {
            int status = 0;
            pid_t done = waitpid(self->runtime_pid, &status, WNOHANG);
            if (done == self->runtime_pid || done < 0)
                break;
            g_usleep(20000);
        }
        int status = 0;
        if (waitpid(self->runtime_pid, &status, WNOHANG) == 0) {
            kill(self->runtime_pid, SIGKILL);
            waitpid(self->runtime_pid, &status, 0);
        }
        self->runtime_pid = 0;
    }
}

/* The Safe Mode line names the folder the run loads from: keep it in the VM
 * strip so the run shows whether it was Safe Mode and what folder it read. */
static void runtime_note_load_folder(IgiGtkWindow *self, const char *line)
{
    const char *folder = strstr(line, "loading from ");
    if (folder == NULL)
        return;
    folder += strlen("loading from ");
    size_t length = strcspn(folder, " (");
    if (length >= sizeof(self->runtime_load_folder))
        length = sizeof(self->runtime_load_folder) - 1;
    memcpy(self->runtime_load_folder, folder, length);
    self->runtime_load_folder[length] = '\0';
    if (!self->runtime_active)
        return;
    char status[512];
    snprintf(status, sizeof(status),
             "VM: RUNNING   runtime: %s   %s   Safe Mode: %s   loading from %s",
             strcmp(self->runtime_mode, "console") == 0 ? "Console" : "Game",
             self->runtime_summary, self->runtime_safe_mode ? "on" : "off",
             self->runtime_load_folder);
    runtime_screen_status(self, status);
}

/* Remove the staged copy of the changed files once the run has ended. */
static void runtime_remove_shadow(IgiGtkWindow *self)
{
    if (self->runtime_shadow_dir[0] == '\0')
        return;
    igi_runtime_remove_shadow(self->runtime_shadow_dir);
    self->runtime_shadow_dir[0] = '\0';
}

/* Stream the viewer's log into OUTPUT as it runs: each complete line is read
 * once from the log file's current offset, labelled with the runtime source,
 * and the lines stay in OUTPUT after the run ends. */
static int runtime_stream_log(IgiGtkWindow *self)
{
    if (self->screen_log_path[0] == '\0')
        return 0;
    FILE *stream = fopen(self->screen_log_path, "rb");
    if (stream == NULL)
        return 0;
    if (fseek(stream, self->runtime_log_offset, SEEK_SET) != 0) {
        fclose(stream);
        return 0;
    }
    int had_error = 0;
    char line[2048];
    size_t used = 0;
    long consumed = 0;
    int byte = 0;
    while ((byte = fgetc(stream)) != EOF) {
        consumed++;
        if (byte == '\r')
            continue;
        if (byte == '\n') {
            line[used] = '\0';
            self->runtime_log_offset += consumed;
            consumed = 0;
            used = 0;
            if (line[0] == '\0')
                continue;
            int is_error = runtime_line_is_error(line);
            int informative = strncmp(line, "viewer", 6) == 0 ||
                              strncmp(line, "runtime", 7) == 0 ||
                              strncmp(line, "shadow", 6) == 0 ||
                              strncmp(line, "script", 6) == 0 ||
                              strncmp(line, "capture", 7) == 0 ||
                              strncmp(line, "hud", 3) == 0 ||
                              strncmp(line, "safe-mode", 9) == 0;
            if (!is_error && (line[0] == '[' || !informative))
                continue;
            if (strncmp(line, "safe-mode:", 10) == 0)
                runtime_note_load_folder(self, line);
            char message[IGI_GTK_MESSAGE_CHARS + 32];
            snprintf(message, sizeof(message), "runtime: %s", line);
            if (is_error) {
                had_error = 1;
                log_level(self, IGI_OUTPUT_ERROR, message);
            } else {
                log_message(self, message);
            }
            continue;
        }
        if (used + 1 < sizeof(line))
            line[used++] = (char)byte;
    }
    fclose(stream);
    return had_error;
}

static int runtime_program_path(IgiGtkWindow *self, char *path, size_t size)
{
    const char *configured = getenv("IGI1VM_RUNTIME");
    if (configured != NULL && configured[0] != '\0' && access(configured, X_OK) == 0) {
        snprintf(path, size, "%s", configured);
        return 1;
    }
    if (self->runtime_program[0] != '\0') {
        snprintf(path, size, "%s", self->runtime_program);
        if (strlen(path) > 10) {
            char *tail = strstr(path, "igi1vm-gui");
            if (tail != NULL && strcmp(tail, "igi1vm-gui") == 0)
                snprintf(tail, size - (size_t)(tail - path), "igi1vm");
        }
        if (access(path, X_OK) == 0)
            return 1;
    }
    snprintf(path, size, "igi1vm");
    return 1;
}

static void runtime_screen_spawn(IgiGtkWindow *self)
{
    if (self->runtime_pid > 0 || self->runtime_section[0] == '\0')
        return;
    char program[IGI_GTK_PATH_CHARS];
    runtime_program_path(self, program, sizeof(program));

    char ini_path[IGI_GTK_PATH_CHARS];
    igi_gtk_settings_path(ini_path, sizeof(ini_path));
    char game_dir[IGI_GTK_PATH_CHARS];
    char message[IGI_GTK_MESSAGE_CHARS] = "";
    if (self->runtime_game_dir_override[0] != '\0') {
        snprintf(game_dir, sizeof game_dir, "%s", self->runtime_game_dir_override);
    } else if (!igi_runtime_game_dir(ini_path, game_dir, sizeof(game_dir), message,
                                     sizeof(message))) {
        log_level(self, IGI_OUTPUT_WARN, message);
        runtime_screen_status(self, "runtime: no game folder");
        self->runtime_error = 1;
        return;
    }
    if (self->screen_frame_path[0] == '\0' || self->screen_log_path[0] == '\0') {
        const char *temp = getenv("TMPDIR");
        if (temp == NULL || temp[0] == '\0')
            temp = "/tmp";
        snprintf(self->screen_frame_path, sizeof(self->screen_frame_path),
                 "%s/igi1vm-screen-%ld.png", temp, (long)getpid());
        snprintf(self->screen_log_path, sizeof(self->screen_log_path),
                 "%s/igi1vm-runtime-%ld.log", temp, (long)getpid());
    }

    int console_mode = strcmp(self->runtime_mode, "console") == 0;
    int playable = igi_runtime_kind_is_playable(self->script_kind);
    const char *argv[26];
    int count = 0;
    argv[count++] = program;
    argv[count++] = "--viewer";
    argv[count++] = self->runtime_section;
    argv[count++] = "--mode";
    argv[count++] = console_mode ? "console" : "game";
    argv[count++] = "--ini";
    argv[count++] = ini_path;
    argv[count++] = "--game-dir";
    argv[count++] = game_dir;
    if (self->runtime_shadow_dir[0] != '\0') {
        argv[count++] = "--shadow";
        argv[count++] = self->runtime_shadow_dir;
    }
    /* The playable kind is the real game's own loop: it gets no frame budget
     * and no capture, so it stays up until the person presses Stop or closes
     * the window.  A viewer section is a bounded capture run, and a Console
     * run has no capture path either. */
    char viewer_frames[16];
    snprintf(viewer_frames, sizeof(viewer_frames), "%d",
             igi_runtime_viewer_frames_for_kind(self->script_kind));
    if (!playable && !console_mode) {
        argv[count++] = "--frames";
        argv[count++] = viewer_frames;
        argv[count++] = "--capture";
        argv[count++] = self->screen_frame_path;
    }
    argv[count++] = "--logs";
    argv[count] = NULL;
    char **spawn_env = NULL;
    if (console_mode) {
        spawn_env = g_environ_setenv(g_get_environ(), "IGI_HEADLESS", "1", TRUE);
    }

    self->runtime_log_offset = 0;
    int log_fd = open(self->screen_log_path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (log_fd < 0) {
        log_level(self, IGI_OUTPUT_ERROR, "runtime: cannot create the runtime log file");
        self->runtime_error = 1;
        return;
    }
    GPid pid = 0;
    GError *error = NULL;
    gboolean spawned = g_spawn_async_with_fds(NULL, (char **)argv, spawn_env,
                                              G_SPAWN_DO_NOT_REAP_CHILD, NULL, NULL,
                                              &pid, -1, log_fd, log_fd, &error);
    close(log_fd);
    if (spawn_env != NULL)
        g_strfreev(spawn_env);
    if (!spawned) {
        log_level(self, IGI_OUTPUT_ERROR,
                  error != NULL ? error->message : "runtime: cannot start the VM Runtime");
        if (error != NULL)
            g_error_free(error);
        self->runtime_error = 1;
        runtime_screen_status(self, "VM: ERROR   runtime could not start");
        return;
    }
    self->runtime_pid = pid;
    if (self->runtime_poll_timer == 0)
        self->runtime_poll_timer = g_timeout_add(120, runtime_poll_tick, self);
}

static gboolean runtime_poll_tick(gpointer user_data)
{
    IgiGtkWindow *self = (IgiGtkWindow *)user_data;
    if (self->runtime_pid <= 0) {
        self->runtime_poll_timer = 0;
        return G_SOURCE_REMOVE;
    }
    int streamed_error = runtime_stream_log(self);
    if (streamed_error) {
        self->runtime_error = 1;
        runtime_screen_status(self, "VM: ERROR   runtime reported an error - see OUTPUT");
    }
    int status = 0;
    pid_t done = waitpid(self->runtime_pid, &status, WNOHANG);
    if (done == 0)
        return G_SOURCE_CONTINUE;
    self->runtime_pid = 0;
    int had_error = runtime_stream_log(self) || streamed_error;
    int exit_ok = WIFEXITED(status) && WEXITSTATUS(status) == 0;
    if (!exit_ok) {
        char line[160];
        if (WIFSIGNALED(status))
            snprintf(line, sizeof(line), "runtime: viewer killed by signal %d",
                     WTERMSIG(status));
        else
            snprintf(line, sizeof(line), "runtime: viewer exited with status %d",
                     WIFEXITED(status) ? WEXITSTATUS(status) : -1);
        log_level(self, IGI_OUTPUT_ERROR, line);
        had_error = 1;
    }
    if (had_error || !exit_ok) {
        self->runtime_error = 1;
        self->runtime_refresh = 0;
        runtime_remove_shadow(self);
        runtime_screen_status(self, "VM: ERROR   runtime failed - see OUTPUT");
        self->runtime_poll_timer = 0;
        return G_SOURCE_REMOVE;
    }
    if (igi_runtime_kind_is_playable(self->script_kind)) {
        /* The game's own loop ended: the person closed the game window. */
        self->runtime_active = 0;
        self->runtime_refresh = 0;
        runtime_remove_shadow(self);
        runtime_screen_status(self, "VM: STOPPED   playable game closed");
        self->runtime_poll_timer = 0;
        return G_SOURCE_REMOVE;
    }
    if (strcmp(self->runtime_mode, "console") != 0 &&
        igi_screen_panel_show_file(self->screen_panel, self->screen_frame_path))
        vm_refresh_preview(self);
    if (self->runtime_refresh && self->runtime_active &&
        self->vm_state == IGI_VM_STATE_RUNNING && !self->runtime_error) {
        runtime_screen_spawn(self);
        return G_SOURCE_CONTINUE;
    }
    runtime_remove_shadow(self);
    {
        char finished[512];
        snprintf(finished, sizeof(finished), "%s   Safe Mode: %s%s%s",
                 strcmp(self->runtime_mode, "console") == 0
                     ? "runtime: Console run finished"
                     : "runtime: screen shown",
                 self->runtime_safe_mode ? "on" : "off",
                 self->runtime_load_folder[0] != '\0' ? "   loaded from " : "",
                 self->runtime_load_folder);
        runtime_screen_status(self, finished);
    }
    self->runtime_poll_timer = 0;
    return G_SOURCE_REMOVE;
}

/* Run a model from the open model pack: the section names the model picked
 * from the pack's list and the pack file itself, and the run is pointed at
 * the game folder that holds the pack (a scratch copy works the same). */
static int runtime_model_pack_start(IgiGtkWindow *self)
{
    char ini_path[IGI_GTK_PATH_CHARS];
    igi_gtk_settings_path(ini_path, sizeof ini_path);
    runtime_screen_kill_child(self);
    self->runtime_active = 0;
    self->runtime_refresh = 0;
    self->runtime_error = 0;
    self->runtime_shadow_dir[0] = '\0';
    snprintf(self->runtime_section, sizeof self->runtime_section, "%s", "viewer");
    snprintf(self->script_kind, sizeof self->script_kind, "%s", "model");
    if (self->model_pack_game_dir[0] == '\0' ||
        self->model_pack_relative[0] == '\0') {
        log_level(self, IGI_OUTPUT_ERROR,
                  "runtime: the model pack is not inside a game folder; no run");
        runtime_screen_status(self, "VM: ERROR   model pack is outside a game folder");
        return 0;
    }
    if (!model_pack_apply_selection(self)) {
        log_level(self, IGI_OUTPUT_ERROR,
                  "runtime: cannot prepare the model run section from the pack");
        runtime_screen_status(self, "VM: ERROR   cannot prepare the model run section");
        return 0;
    }
    snprintf(self->runtime_game_dir_override,
             sizeof self->runtime_game_dir_override, "%s",
             self->model_pack_game_dir);
    snprintf(self->runtime_summary, sizeof self->runtime_summary,
             "[%s] model   asset %s   model_dir LOCAL:%s",
             self->runtime_section, self->model_pack_selected,
             self->model_pack_relative);
    {
        char line[IGI_GTK_MESSAGE_CHARS + 32];
        snprintf(line, sizeof line, "runtime: running %s", self->runtime_summary);
        log_message(self, line);
    }
    int console_mode = strcmp(self->runtime_mode, "console") == 0;
    self->runtime_active = 1;
    self->runtime_refresh = console_mode ? 0 : 1;
    self->runtime_error = 0;
    self->runtime_log_offset = 0;
    self->runtime_pid = 0;
    {
        char status[512];
        snprintf(status, sizeof status, "VM: RUNNING   runtime: %s   %s",
                 console_mode ? "Console" : "Game", self->runtime_summary);
        runtime_screen_status(self, status);
    }
    runtime_screen_spawn(self);
    return 1;
}

static int runtime_screen_start(IgiGtkWindow *self)
{
    IgiGtkTab *tab = active_tab(self);
    char ini_path[IGI_GTK_PATH_CHARS];
    igi_gtk_settings_path(ini_path, sizeof(ini_path));
    if (self->model_pack_path[0] != '\0' && self->model_pack_selected[0] != '\0')
        return runtime_model_pack_start(self);
    self->runtime_game_dir_override[0] = '\0';
    if (tab == NULL || tab->document.text == NULL) {
        log_level(self, IGI_OUTPUT_WARN, "Open a script or an image before starting the VM");
        return 0;
    }
    runtime_screen_kill_child(self);
    self->runtime_active = 0;
    self->runtime_refresh = 0;
    self->runtime_error = 0;

    sync_document_from_buffer(tab);
    char compile_message[IGI_GTK_MESSAGE_CHARS] = "";
    if (!igi_gtk_document_compile(&tab->document, NULL, compile_message,
                                  sizeof(compile_message))) {
        char line[IGI_GTK_MESSAGE_CHARS + 32];
        snprintf(line, sizeof(line), "runtime: %s",
                 compile_message[0] != '\0' ? compile_message : "Compile failed");
        log_level(self, IGI_OUTPUT_ERROR, line);
        runtime_screen_status(self, "VM: ERROR   compile failed - see OUTPUT");
        return 0;
    }

    snprintf(self->runtime_section, sizeof(self->runtime_section), "%s", "viewer");
    if (self->script_kind[0] == '\0') {
        /* The file decides the kind, never a hardcoded default. */
        const char *path = tab->document.origin_path[0] != '\0'
                               ? tab->document.origin_path
                               : tab->document.source_path;
        const IgiScriptType *type = igi_script_type_at(igi_script_type_for_path(path));
        if (type != NULL)
            snprintf(self->script_kind, sizeof(self->script_kind), "%s", type->kind);
    }

    char game_dir[IGI_GTK_PATH_CHARS];
    char message[IGI_GTK_MESSAGE_CHARS] = "";
    if (!igi_runtime_game_dir(ini_path, game_dir, sizeof(game_dir), message,
                              sizeof(message))) {
        log_level(self, IGI_OUTPUT_WARN, message);
        runtime_screen_status(self, "runtime: no game folder");
        return 1;
    }
    {
        char line[IGI_GTK_PATH_CHARS + 32];
        snprintf(line, sizeof(line), "runtime: game path %s", game_dir);
        log_message(self, line);
    }
    /* Safe Mode: on, the changed file is staged into a temporary run folder the
     * VM Runtime loads from (the game folder is never written); off, the run
     * loads the game folder directly. */
    self->runtime_safe_mode = igi_runtime_safe_mode(ini_path);
    self->runtime_load_folder[0] = '\0';
    if (self->runtime_safe_mode) {
        if (!igi_runtime_make_shadow(self->runtime_shadow_dir,
                                     sizeof(self->runtime_shadow_dir))) {
            self->runtime_shadow_dir[0] = '\0';
        }
    } else {
        self->runtime_shadow_dir[0] = '\0';
    }
    char relative[IGI_GTK_PATH_CHARS] = "";
    if (self->runtime_shadow_dir[0] != '\0') {
        if (!igi_runtime_prepare_shadow(game_dir, tab->document.origin_path,
                                        tab->document.image_path,
                                        self->runtime_shadow_dir, relative,
                                        sizeof(relative), message, sizeof(message))) {
            log_level(self, IGI_OUTPUT_WARN, message);
        } else {
            char line[IGI_GTK_MESSAGE_CHARS];
            snprintf(line, sizeof(line),
                     "runtime: Safe Mode on: staged %s in %s for the temporary run folder",
                     relative, self->runtime_shadow_dir);
            log_message(self, line);
        }
    } else if (!self->runtime_safe_mode) {
        log_message(self, "runtime: Safe Mode off: the run loads the game folder directly");
    }

    /* The run's section comes from the compiled script, never from an ini
     * default: the script the person compiled is the one that runs, its kind
     * follows the file, and the weapon it defines is the weapon the HUD
     * draws.  Kinds beyond the weapon definition take their asset/model/level
     * identity from the file as well. */
    char identity[IGI_GTK_INI_VALUE_CHARS] = "";
    if (!igi_runtime_section_prepare_identity(
            ini_path, self->runtime_section, self->script_kind, relative,
            tab->document.origin_path, tab->document.text, identity,
            sizeof(identity))) {
        char line[IGI_GTK_MESSAGE_CHARS];
        snprintf(line, sizeof(line), "runtime: cannot prepare the run section for kind %s",
                 self->script_kind[0] != '\0' ? self->script_kind : "(none)");
        log_level(self, IGI_OUTPUT_ERROR, line);
        runtime_screen_status(self, "VM: ERROR   runtime: unknown section kind");
        return 0;
    }
    char weapon[16] = "";
    if (strcmp(self->script_kind, "hud") == 0)
        igi_runtime_section_prepare_run(ini_path, self->runtime_section,
                                        self->script_kind, relative,
                                        tab->document.image_path, weapon,
                                        sizeof(weapon));
    if (weapon[0] != '\0')
        snprintf(self->runtime_summary, sizeof(self->runtime_summary),
                 "[%s] %s   weapon %s   %s", self->runtime_section,
                 self->script_kind, weapon, identity);
    else
        snprintf(self->runtime_summary, sizeof(self->runtime_summary),
                 "[%s] %s   %s", self->runtime_section, self->script_kind,
                 identity);
    {
        char line[IGI_GTK_MESSAGE_CHARS];
        snprintf(line, sizeof(line), "runtime: running %s", self->runtime_summary);
        log_message(self, line);
    }

    /* The playable kind runs the real game: the section needs a mission
     * (`level`) and no frame or time budget, so the game's own loop stays up
     * until the person presses Stop or closes the window. */
    if (igi_runtime_kind_is_playable(self->script_kind)) {
        char level_value[32] = "";
        if (!igi_gtk_settings_read_value(ini_path, "viewer", "level", level_value,
                                         sizeof(level_value)) ||
            atoi(level_value) <= 0)
            igi_gtk_settings_write_value(ini_path, "viewer", "level", "1");
        igi_gtk_settings_write_value(ini_path, "viewer", "frames", "0");
        igi_gtk_settings_write_value(ini_path, "viewer", "seconds", "0");
        igi_gtk_settings_write_value(ini_path, "viewer", "capture", "");
    }

    self->runtime_active = 1;
    int playable = igi_runtime_kind_is_playable(self->script_kind);
    int console_mode = strcmp(self->runtime_mode, "console") == 0;
    self->runtime_refresh = (playable || console_mode) ? 0 : 1;
    self->runtime_error = 0;
    self->runtime_log_offset = 0;
    self->runtime_pid = 0;
    {
        char status[512];
        snprintf(status, sizeof(status), "VM: RUNNING   runtime: %s   %s   Safe Mode: %s",
                 console_mode ? "Console" : "Game", self->runtime_summary,
                 self->runtime_safe_mode ? "on" : "off");
        runtime_screen_status(self, status);
    }
    runtime_screen_spawn(self);
    return 1;
}

static void runtime_screen_stop(IgiGtkWindow *self)
{
    runtime_screen_kill_child(self);
    self->runtime_active = 0;
    self->runtime_refresh = 0;
    self->runtime_error = 0;
    self->runtime_summary[0] = '\0';
    self->runtime_load_folder[0] = '\0';
    if (self->runtime_status[0] == '\0' ||
        strncmp(self->runtime_status, "VM: ERROR", 9) == 0)
        runtime_screen_status(self, "");
}

static void runtime_screen_pause(IgiGtkWindow *self)
{
    runtime_screen_kill_child(self);
    self->runtime_refresh = 0;
    if (self->runtime_active)
        runtime_screen_status(self, "runtime: paused");
}

static void runtime_screen_resume(IgiGtkWindow *self)
{
    if (!self->runtime_active || self->runtime_error)
        return;
    self->runtime_refresh = igi_runtime_kind_is_playable(self->script_kind) ? 0 : 1;
    if (igi_runtime_kind_is_playable(self->script_kind)) {
        runtime_screen_status(self, "VM: RUNNING   runtime: playable mode");
    } else {
        char status[400];
        snprintf(status, sizeof(status), "VM: RUNNING   %s",
                 self->runtime_summary[0] != '\0' ? self->runtime_summary
                                                   : "runtime: viewer screen");
        runtime_screen_status(self, status);
    }
    runtime_screen_spawn(self);
}

static gboolean vm_tick(gpointer user_data)
{
    IgiGtkWindow *self = (IgiGtkWindow *)user_data;
    if (self->vm_session == NULL || self->vm_state != IGI_VM_STATE_RUNNING) {
        self->vm_timer = 0;
        return G_SOURCE_REMOVE;
    }
    igi1vm_vm_snapshot snapshot;
    memset(&snapshot, 0, sizeof(snapshot));
    char message[IGI_GTK_MESSAGE_CHARS] = "";
    igi1vm_status status = IGI1VM_OK;
    for (int step = 0; step < 500; step++) {
        status = igi1vm_vm_step(self->vm_session, &snapshot, message, sizeof(message));
        if (status != IGI1VM_OK || snapshot.stop != 0 || snapshot.error != 0)
            break;
    }
    self->last_snapshot = snapshot;
    self->last_instructions = (int)igi1vm_vm_instruction_count(self->vm_session);
    self->has_snapshot = 1;
    if (status != IGI1VM_OK || snapshot.stop != 0 || snapshot.error != 0) {
        vm_cancel_timer(self);
        self->vm_state = IGI_VM_STATE_STOPPED;
        if (status == IGI1VM_ERROR_ARGUMENT) {
            vm_refresh_from_session(self);
            self->last_outcome = self->last_snapshot.error != 0 ? IGI_OUTCOME_ERROR
                                                                : IGI_OUTCOME_STOPPED;
        } else if (status != IGI1VM_OK) {
            self->last_outcome = IGI_OUTCOME_ERROR;
            log_level(self, IGI_OUTPUT_ERROR,
                      message[0] != '\0' ? message : "VM run failed");
        } else if (snapshot.error != 0) {
            self->last_outcome = IGI_OUTCOME_ERROR;
            log_level(self, IGI_OUTPUT_ERROR,
                      snapshot.message[0] != '\0' ? snapshot.message
                                                   : "VM stopped with an error");
        } else {
            self->last_outcome = IGI_OUTCOME_STOPPED;
            char line[160];
            snprintf(line, sizeof(line),
                     "VM stopped at BRK: pc %d, instructions %d, depth %d",
                     (int)snapshot.pc, self->last_instructions,
                     (int)snapshot.stack_depth);
            log_message(self, line);
        }
        update_inspector(self);
        vm_refresh_preview(self);
        return G_SOURCE_REMOVE;
    }
    update_inspector(self);
    return G_SOURCE_CONTINUE;
}

static void vm_start_timer(IgiGtkWindow *self)
{
    self->vm_state = IGI_VM_STATE_RUNNING;
    vm_cancel_timer(self);
    self->vm_timer = g_timeout_add(16, vm_tick, self);
}

static void action_vm_start(GSimpleAction *action, GVariant *parameter,
                            gpointer user_data)
{
    (void)action;
    (void)parameter;
    IgiGtkWindow *self = (IgiGtkWindow *)user_data;
    if (self->vm_state == IGI_VM_STATE_RUNNING)
        return;
    if (self->vm_state != IGI_VM_STATE_PAUSED || self->vm_session == NULL) {
        vm_close_session(self);
        if (!runtime_screen_start(self))
            return;
        if (!vm_ensure_session(self)) {
            runtime_screen_stop(self);
            return;
        }
    } else {
        runtime_screen_resume(self);
    }
    vm_start_timer(self);
    update_vm_strip(self);
    log_message(self, "VM started");
}

static void action_vm_pause(GSimpleAction *action, GVariant *parameter,
                            gpointer user_data)
{
    (void)action;
    (void)parameter;
    IgiGtkWindow *self = (IgiGtkWindow *)user_data;
    if (self->vm_state != IGI_VM_STATE_RUNNING)
        return;
    vm_cancel_timer(self);
    self->vm_state = IGI_VM_STATE_PAUSED;
    runtime_screen_pause(self);
    vm_refresh_from_session(self);
    update_inspector(self);
    log_message(self, "VM paused");
}

static void action_vm_resume(GSimpleAction *action, GVariant *parameter,
                             gpointer user_data)
{
    (void)action;
    (void)parameter;
    IgiGtkWindow *self = (IgiGtkWindow *)user_data;
    if (self->vm_state != IGI_VM_STATE_PAUSED || self->vm_session == NULL)
        return;
    vm_start_timer(self);
    runtime_screen_resume(self);
    update_vm_strip(self);
    log_message(self, "VM resumed");
}

static void action_vm_stop(GSimpleAction *action, GVariant *parameter,
                           gpointer user_data)
{
    (void)action;
    (void)parameter;
    IgiGtkWindow *self = (IgiGtkWindow *)user_data;
    runtime_screen_stop(self);
    if (self->vm_session != NULL) {
        vm_refresh_from_session(self);
        vm_close_session(self);
        self->last_outcome = IGI_OUTCOME_STOPPED;
        update_inspector(self);
        log_message(self, "VM stopped");
    }
    update_vm_strip(self);
}

static void action_vm_reset(GSimpleAction *action, GVariant *parameter,
                            gpointer user_data)
{
    (void)action;
    (void)parameter;
    IgiGtkWindow *self = (IgiGtkWindow *)user_data;
    runtime_screen_stop(self);
    if (self->screen_panel != NULL)
        igi_screen_panel_clear(self->screen_panel);
    vm_close_session(self);
    self->has_snapshot = 0;
    update_inspector(self);
    log_message(self, "VM reset");
}

static void action_vm_step(GSimpleAction *action, GVariant *parameter,
                           gpointer user_data)
{
    (void)action;
    (void)parameter;
    IgiGtkWindow *self = (IgiGtkWindow *)user_data;
    if (self->vm_state == IGI_VM_STATE_RUNNING) {
        vm_cancel_timer(self);
        self->vm_state = IGI_VM_STATE_PAUSED;
    }
    if (!vm_ensure_session(self))
        return;
    igi1vm_vm_snapshot snapshot;
    memset(&snapshot, 0, sizeof(snapshot));
    char message[IGI_GTK_MESSAGE_CHARS] = "";
    igi1vm_status status = igi1vm_vm_step(self->vm_session, &snapshot,
                                          message, sizeof(message));
    self->last_snapshot = snapshot;
    self->last_instructions = (int)igi1vm_vm_instruction_count(self->vm_session);
    self->has_snapshot = 1;
    if (status == IGI1VM_ERROR_ARGUMENT) {
        self->vm_state = IGI_VM_STATE_STOPPED;
        self->last_outcome = IGI_OUTCOME_STOPPED;
        log_message(self, "VM already stopped");
    } else if (status != IGI1VM_OK) {
        self->vm_state = IGI_VM_STATE_STOPPED;
        self->last_outcome = IGI_OUTCOME_ERROR;
        log_level(self, IGI_OUTPUT_ERROR,
                  message[0] != '\0' ? message : "VM step failed");
    } else {
        self->vm_state = snapshot.stop != 0 ? IGI_VM_STATE_STOPPED : IGI_VM_STATE_PAUSED;
        self->last_outcome = snapshot.error != 0 ? IGI_OUTCOME_ERROR
                                                 : (snapshot.stop != 0 ? IGI_OUTCOME_STOPPED
                                                                       : IGI_OUTCOME_STEPPED);
        char line[160];
        snprintf(line, sizeof(line),
                 "Step: pc %d, sp %d, tsp %d, depth %d, error %d, instructions %d",
                 (int)snapshot.pc, (int)snapshot.sp, (int)snapshot.tsp,
                 (int)snapshot.stack_depth, (int)snapshot.error,
                 self->last_instructions);
        log_message(self, line);
    }
    update_inspector(self);
    vm_refresh_preview(self);
}

/* Decompile the active image into a fresh tab.  The text lands in the temp
 * directory, never beside the opened image. */
static void decompile_to_tab(IgiGtkWindow *self, int to_qsc)
{
    const char *image_path = active_image_path(self);
    if (image_path == NULL) {
        log_level(self, IGI_OUTPUT_WARN,
                  "Open or compile a .qvm image before decompiling it");
        return;
    }
    vm_invalidate(self);
    const char *temp_dir = getenv("TMPDIR");
    if (temp_dir == NULL || temp_dir[0] == '\0')
        temp_dir = "/tmp";
    char scratch[IGI_GTK_PATH_CHARS];
    snprintf(scratch, sizeof(scratch), "%s/igi1vm-gui-XXXXXX%s", temp_dir,
             to_qsc ? ".qsc" : ".qas");
    int descriptor = mkstemps(scratch, 4);
    if (descriptor < 0) {
        log_level(self, IGI_OUTPUT_ERROR, "Cannot create a scratch file for the output");
        return;
    }
    close(descriptor);
    char resolved[IGI_GTK_PATH_CHARS] = "";
    char message[IGI_GTK_MESSAGE_CHARS] = "";
    igi1vm_status status;
    if (to_qsc)
        status = igi1vm_gui_decompile_qsc(image_path, scratch, NULL, 0, message,
                                          sizeof(message));
    else
        status = igi1vm_gui_decompile(image_path, scratch, 0, resolved, sizeof(resolved),
                                      message, sizeof(message));
    if (status != IGI1VM_OK) {
        log_level(self, IGI_OUTPUT_ERROR,
                  message[0] != '\0' ? message : "Decompilation failed");
        return;
    }
    log_level(self, IGI_OUTPUT_SUCCESS, message);
    igi_gtk_window_open_path(self, scratch);
}

static void save_image_finished(GObject *source, GAsyncResult *result, gpointer user_data)
{
    GError *error = NULL;
    GFile *destination = gtk_file_dialog_save_finish(GTK_FILE_DIALOG(source), result, &error);
    if (destination == NULL) {
        if (error != NULL)
            g_free(error);
        return;
    }
    IgiGtkWindow *self = (IgiGtkWindow *)user_data;
    const char *image_path = active_image_path(self);
    char *target = g_file_get_path(destination);
    if (image_path != NULL && target != NULL) {
        GFile *origin = g_file_new_for_path(image_path);
        GError *copy_error = NULL;
        if (g_file_copy(origin, destination, G_FILE_COPY_OVERWRITE, NULL, NULL, NULL,
                        &copy_error))
            log_level(self, IGI_OUTPUT_SUCCESS, "Saved the QVM image");
        else
            log_level(self, IGI_OUTPUT_ERROR,
                      copy_error != NULL ? copy_error->message : "Cannot write the image");
        g_clear_error(&copy_error);
        g_object_unref(origin);
    }
    g_free(target);
    g_object_unref(destination);
}

static void action_save_image(GSimpleAction *action, GVariant *parameter,
                              gpointer user_data)
{
    (void)action;
    (void)parameter;
    IgiGtkWindow *self = (IgiGtkWindow *)user_data;
    const char *image_path = active_image_path(self);
    if (image_path == NULL) {
        log_level(self, IGI_OUTPUT_WARN, "Compile or open a .qvm image before saving it");
        return;
    }
    GtkFileDialog *dialog = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dialog, "Save the compiled QVM image");
    gtk_file_dialog_set_initial_name(dialog, "compiled.qvm");
    gtk_file_dialog_save(dialog, self->window, NULL, save_image_finished, self);
    g_object_unref(dialog);
}

static void action_decompile(GSimpleAction *action, GVariant *parameter, gpointer user_data)
{
    (void)action;
    (void)parameter;
    decompile_to_tab((IgiGtkWindow *)user_data, 0);
}

static void action_decompile_qsc(GSimpleAction *action, GVariant *parameter,
                                 gpointer user_data)
{
    (void)action;
    (void)parameter;
    decompile_to_tab((IgiGtkWindow *)user_data, 1);
}

static void action_inspect(GSimpleAction *action, GVariant *parameter, gpointer user_data)
{
    (void)action;
    (void)parameter;
    IgiGtkWindow *self = (IgiGtkWindow *)user_data;
    const char *image_path = active_image_path(self);
    if (image_path == NULL) {
        log_level(self, IGI_OUTPUT_WARN,
                  "Open or compile a .qvm image before inspecting it");
        return;
    }
    vm_invalidate(self);
    char summary[8192];
    summary[0] = '\0';
    char message[IGI_GTK_MESSAGE_CHARS] = "";
    if (igi1vm_gui_inspect(image_path, summary, sizeof(summary), message,
                           sizeof(message)) != IGI1VM_OK) {
        log_level(self, IGI_OUTPUT_ERROR,
                  message[0] != '\0' ? message : "Inspect failed");
        return;
    }
    log_message(self, summary);
}

static void action_list_sections(GSimpleAction *action, GVariant *parameter,
                                 gpointer user_data)
{
    (void)action;
    (void)parameter;
    IgiGtkWindow *self = (IgiGtkWindow *)user_data;
    char summary[4096];
    summary[0] = '\0';
    char message[IGI_GTK_MESSAGE_CHARS] = "";
    if (igi1vm_gui_list_sections(NULL, summary, sizeof(summary), message,
                                 sizeof(message)) < 0) {
        log_level(self, IGI_OUTPUT_WARN,
                  message[0] != '\0' ? message : "No configuration file found");
        return;
    }
    log_message(self, summary);
}

static void action_show_screen(GSimpleAction *action, GVariant *parameter,
                               gpointer user_data)
{
    (void)action;
    (void)parameter;
    IgiGtkWindow *self = (IgiGtkWindow *)user_data;
    if (self->panel_area != NULL)
        gtk_notebook_set_current_page(GTK_NOTEBOOK(self->panel_area), 2);
}

static void action_clear_output(GSimpleAction *action, GVariant *parameter,
                                gpointer user_data)
{
    (void)action;
    (void)parameter;
    IgiGtkWindow *self = (IgiGtkWindow *)user_data;
    if (self->output_panel != NULL)
        igi_output_panel_clear(self->output_panel);
}

static void action_version(GSimpleAction *action, GVariant *parameter, gpointer user_data)
{
    (void)action;
    (void)parameter;
    IgiGtkWindow *self = (IgiGtkWindow *)user_data;
    char line[128];
    snprintf(line, sizeof(line), "igi1vm %s - QVM toolchain for Project I.G.I.",
             igi1vm_version());
    log_message(self, line);
}

static void action_close_tab(GSimpleAction *action, GVariant *parameter, gpointer user_data)
{
    (void)action;
    (void)parameter;
    IgiGtkWindow *self = (IgiGtkWindow *)user_data;
    IgiGtkTab *tab = active_tab(self);
    if (tab != NULL)
        close_tab(self, tab);
}

static void action_find(GSimpleAction *action, GVariant *parameter, gpointer user_data)
{
    (void)action;
    (void)parameter;
    IgiGtkWindow *self = (IgiGtkWindow *)user_data;
    IgiGtkTab *tab = active_tab(self);
    show_search_bar(self, TRUE);
    if (tab != NULL) {
        GtkTextIter start;
        GtkTextIter end;
        if (gtk_text_buffer_get_selection_bounds(GTK_TEXT_BUFFER(tab->buffer), &start, &end)) {
            char *selection = gtk_text_buffer_get_text(GTK_TEXT_BUFFER(tab->buffer), &start,
                                                       &end, FALSE);
            gtk_editable_set_text(GTK_EDITABLE(self->search_entry), selection);
            g_free(selection);
        }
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
    IgiGtkTab *tab = active_tab(self);
    if (tab != NULL && gtk_text_buffer_get_can_undo(GTK_TEXT_BUFFER(tab->buffer)))
        gtk_text_buffer_undo(GTK_TEXT_BUFFER(tab->buffer));
}

static void action_redo(GSimpleAction *action, GVariant *parameter, gpointer user_data)
{
    (void)action;
    (void)parameter;
    IgiGtkWindow *self = (IgiGtkWindow *)user_data;
    IgiGtkTab *tab = active_tab(self);
    if (tab != NULL && gtk_text_buffer_get_can_redo(GTK_TEXT_BUFFER(tab->buffer)))
        gtk_text_buffer_redo(GTK_TEXT_BUFFER(tab->buffer));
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
    gtk_about_dialog_set_program_name(GTK_ABOUT_DIALOG(dialog),
                                   "Project IGI - VM");
    gtk_about_dialog_set_version(GTK_ABOUT_DIALOG(dialog), igi1vm_version());
    gtk_about_dialog_set_comments(GTK_ABOUT_DIALOG(dialog),
        "The IGI virtual machine for Project I.G.I. (2000): loads and runs the "
        "original recovered source through the game's own code.\n"
        "Written in the C-Plus language (C+) with the C-Plus 0.5.0 compiler, "
        "and a GTK 4 + GtkSourceView GUI.\n"
        "The IGI VM is built from the original recovered source by HeavenHM.");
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

static void action_settings(GSimpleAction *action, GVariant *parameter,
                            gpointer user_data)
{
    (void)action;
    (void)parameter;
    IgiGtkWindow *self = (IgiGtkWindow *)user_data;
    if (self->settings_window != NULL) {
        gtk_window_present(self->settings_window);
        return;
    }
    GtkWindow *dialog = igi_settings_dialog_new(self->window);
    if (dialog == NULL)
        return;
    self->settings_window = dialog;
    g_object_add_weak_pointer(G_OBJECT(dialog), (gpointer *)&self->settings_window);
    gtk_window_present(dialog);
}

static const GActionEntry window_actions[] = {
    { "open", action_open, NULL, NULL, NULL },
    { "assemble", action_compile, NULL, NULL, NULL },
    { "save-image", action_save_image, NULL, NULL, NULL },
    { "decompile", action_decompile, NULL, NULL, NULL },
    { "decompile-qsc", action_decompile_qsc, NULL, NULL, NULL },
    { "inspect", action_inspect, NULL, NULL, NULL },
    { "list-sections", action_list_sections, NULL, NULL, NULL },
    { "clear-output", action_clear_output, NULL, NULL, NULL },
    { "show-screen", action_show_screen, NULL, NULL, NULL },
    { "version", action_version, NULL, NULL, NULL },
    { "save", action_save, NULL, NULL, NULL },
    { "save-as", action_save_as, NULL, NULL, NULL },
    { "compile", action_compile, NULL, NULL, NULL },
    { "run", action_run, NULL, NULL, NULL },
    { "vm-start", action_vm_start, NULL, NULL, NULL },
    { "vm-pause", action_vm_pause, NULL, NULL, NULL },
    { "vm-resume", action_vm_resume, NULL, NULL, NULL },
    { "vm-stop", action_vm_stop, NULL, NULL, NULL },
    { "vm-step", action_vm_step, NULL, NULL, NULL },
    { "vm-reset", action_vm_reset, NULL, NULL, NULL },
    { "settings", action_settings, NULL, NULL, NULL },
    { "close-tab", action_close_tab, NULL, NULL, NULL },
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
    g_menu_append(file, "Close Tab", "win.close-tab");
    g_menu_append(file, "Compile QVM", "win.compile");
    g_menu_append(file, "Assemble QVM", "win.assemble");
    g_menu_append(file, "Decompile to QAS", "win.decompile");
    g_menu_append(file, "Decompile to QSC", "win.decompile-qsc");
    g_menu_append(file, "Save Compiled QVM...", "win.save-image");
    g_menu_append(file, "Run", "win.run");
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
    g_menu_append(view, "VM Screen", "win.show-screen");
    g_menu_append(view, "Clear Output", "win.clear-output");
    g_menu_append(view, "Inspect Image", "win.inspect");
    g_menu_append(view, "List Sections", "win.list-sections");
    g_menu_append(view, "Version", "win.version");
    g_menu_append_submenu(menu, "View", G_MENU_MODEL(view));
    g_object_unref(view);

    GMenu *vm = g_menu_new();
    g_menu_append(vm, "Start VM", "win.vm-start");
    g_menu_append(vm, "Pause VM", "win.vm-pause");
    g_menu_append(vm, "Resume VM", "win.vm-resume");
    g_menu_append(vm, "Stop VM", "win.vm-stop");
    g_menu_append(vm, "Step Instruction", "win.vm-step");
    g_menu_append(vm, "Reset VM", "win.vm-reset");
    g_menu_append(vm, "Run to End", "win.run");
    g_menu_append_submenu(menu, "VM", G_MENU_MODEL(vm));
    g_object_unref(vm);

    GMenu *settings = g_menu_new();
    g_menu_append(settings, "Settings...", "win.settings");
    g_menu_append_submenu(menu, "Settings", G_MENU_MODEL(settings));
    g_object_unref(settings);

    GMenu *help = g_menu_new();
    g_menu_append(help, "About Project IGI - VM", "win.about");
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

static void on_explorer_open(const char *path, gpointer user_data)
{
    igi_gtk_window_open_path((IgiGtkWindow *)user_data, path);
}

/* ---- console panel ------------------------------------------------------- */

static void console_history_add(IgiGtkWindow *self, const char *command)
{
    if (self->console_history == NULL)
        return;
    if (self->console_history->len > 0) {
        const char *last = g_ptr_array_index(self->console_history,
                                             self->console_history->len - 1);
        if (strcmp(last, command) == 0) {
            self->console_history_index = (int)self->console_history->len;
            return;
        }
    }
    g_ptr_array_add(self->console_history, g_strdup(command));
    self->console_history_index = (int)self->console_history->len;
}

static gboolean on_console_key(GtkEventControllerKey *controller, guint keyval,
                               guint keycode, GdkModifierType state, gpointer user_data)
{
    (void)controller;
    (void)keycode;
    (void)state;
    IgiGtkWindow *self = (IgiGtkWindow *)user_data;
    if (self->console_history == NULL || self->console_history->len == 0)
        return FALSE;
    if (keyval == GDK_KEY_Up) {
        if (self->console_history_index > 0)
            self->console_history_index--;
        const char *text = g_ptr_array_index(self->console_history,
                                             self->console_history_index);
        gtk_editable_set_text(GTK_EDITABLE(self->console_entry), text);
        return TRUE;
    }
    if (keyval == GDK_KEY_Down) {
        if (self->console_history_index < (int)self->console_history->len - 1) {
            self->console_history_index++;
            const char *text = g_ptr_array_index(self->console_history,
                                                 self->console_history_index);
            gtk_editable_set_text(GTK_EDITABLE(self->console_entry), text);
        } else {
            self->console_history_index = (int)self->console_history->len;
            gtk_editable_set_text(GTK_EDITABLE(self->console_entry), "");
        }
        return TRUE;
    }
    return FALSE;
}

static void console_log(IgiGtkWindow *self, IgiOutputLevel level, const char *prefix,
                        const char *text)
{
    char line[IGI_GTK_MESSAGE_CHARS + 256];
    snprintf(line, sizeof(line), "console%s%s", prefix != NULL ? " " : "",
             prefix != NULL ? prefix : "");
    if (text != NULL && text[0] != '\0') {
        size_t used = strlen(line);
        snprintf(line + used, sizeof(line) - used, ": %s", text);
    }
    log_level(self, level, line);
}

static void console_run_command(IgiGtkWindow *self, const char *command)
{
    int argc = 0;
    char **argv = NULL;
    GError *error = NULL;
    if (!g_shell_parse_argv(command, &argc, &argv, &error)) {
        console_log(self, IGI_OUTPUT_ERROR, "error",
                    error != NULL ? error->message : "cannot parse the command");
        if (error != NULL)
            g_error_free(error);
        return;
    }
    if (argc == 0) {
        g_strfreev(argv);
        return;
    }
    const char *verb = argv[0];
    char message[IGI_GTK_MESSAGE_CHARS] = "";
    if (strcmp(verb, "help") == 0) {
        console_log(self, IGI_OUTPUT_INFO, "help",
                    "compile [file] [out] | decompile [qvm] [out] | qsc [qvm] [out] | "
                    "run [qvm] | inspect [qvm] | list-sections [ini] | "
                    "start runtime [--mode game|console] | stop | ps | pause | resume | "
                    "viewer list | viewer <section> | clear | version");
    } else if (strcmp(verb, "clear") == 0) {
        igi_output_panel_clear(self->output_panel);
    } else if (strcmp(verb, "version") == 0) {
        console_log(self, IGI_OUTPUT_INFO, "version", igi1vm_banner());
    } else if (strcmp(verb, "start") == 0) {
        if (argc >= 2 && strcmp(argv[1], "runtime") == 0) {
            for (int index = 2; index < argc; index++) {
                if (strcmp(argv[index], "--mode") == 0 && index + 1 < argc) {
                    igi_gtk_window_set_runtime_mode(self, argv[++index]);
                } else if (strcmp(argv[index], "game") == 0 ||
                           strcmp(argv[index], "console") == 0) {
                    igi_gtk_window_set_runtime_mode(self, argv[index]);
                }
            }
        }
        action_vm_start(NULL, NULL, self);
    } else if (strcmp(verb, "stop") == 0) {
        action_vm_stop(NULL, NULL, self);
    } else if (strcmp(verb, "pause") == 0) {
        action_vm_pause(NULL, NULL, self);
    } else if (strcmp(verb, "resume") == 0) {
        action_vm_resume(NULL, NULL, self);
    } else if (strcmp(verb, "ps") == 0 ||
               (strcmp(verb, "runtime") == 0 && argc >= 2 && strcmp(argv[1], "ps") == 0)) {
        char program[IGI_GTK_PATH_CHARS];
        runtime_program_path(self, program, sizeof(program));
        char *ps_argv[] = { program, "ps", NULL };
        char *ps_out = NULL;
        char *ps_err = NULL;
        int ps_status = 0;
        GError *ps_error = NULL;
        if (g_spawn_sync(NULL, ps_argv, NULL, G_SPAWN_DEFAULT, NULL, NULL,
                         &ps_out, &ps_err, &ps_status, &ps_error)) {
            char *text = ps_out != NULL && ps_out[0] != '\0' ? ps_out : ps_err;
            if (text != NULL && text[0] != '\0') {
                size_t length = strlen(text);
                while (length > 0 && (text[length - 1] == '\n' || text[length - 1] == '\r'))
                    text[--length] = '\0';
                log_message(self, text);
            } else {
                console_log(self, IGI_OUTPUT_INFO, "ps", "no runtimes");
            }
        } else {
            console_log(self, IGI_OUTPUT_ERROR, "ps",
                        ps_error != NULL ? ps_error->message : "failed");
        }
        if (ps_error != NULL)
            g_error_free(ps_error);
        g_free(ps_out);
        g_free(ps_err);
    } else if (strcmp(verb, "compile") == 0) {
        if (argc < 2) {
            action_compile(NULL, NULL, self);
        } else {
            const char *out = argc >= 3 ? argv[2] : NULL;
            char resolved[IGI_GTK_PATH_CHARS] = "";
            igi1vm_status status = igi1vm_gui_assemble(argv[1], out, resolved,
                                                       sizeof(resolved), message,
                                                       sizeof(message));
            console_log(self, status == IGI1VM_OK ? IGI_OUTPUT_INFO : IGI_OUTPUT_ERROR,
                        "compile", message[0] != '\0' ? message : (status == IGI1VM_OK ? resolved : "failed"));
        }
    } else if (strcmp(verb, "decompile") == 0) {
        const char *input = argc >= 2 ? argv[1] : active_image_path(self);
        if (input == NULL) {
            console_log(self, IGI_OUTPUT_WARN, "decompile", "no image given");
        } else {
            char output[IGI_GTK_PATH_CHARS];
            if (argc >= 3)
                snprintf(output, sizeof(output), "%s", argv[2]);
            else
                igi1vm_gui_with_extension(input, ".qas", output, sizeof(output));
            char resolved[IGI_GTK_PATH_CHARS] = "";
            igi1vm_status status = igi1vm_gui_decompile(input, output, 0, resolved,
                                                        sizeof(resolved), message,
                                                        sizeof(message));
            console_log(self, status == IGI1VM_OK ? IGI_OUTPUT_INFO : IGI_OUTPUT_ERROR,
                        "decompile", message[0] != '\0' ? message : resolved);
        }
    } else if (strcmp(verb, "qsc") == 0) {
        const char *input = argc >= 2 ? argv[1] : active_image_path(self);
        if (input == NULL) {
            console_log(self, IGI_OUTPUT_WARN, "qsc", "no image given");
        } else {
            char output[IGI_GTK_PATH_CHARS];
            if (argc >= 3)
                snprintf(output, sizeof(output), "%s", argv[2]);
            else
                igi1vm_gui_with_extension(input, ".qsc", output, sizeof(output));
            char resolved[IGI_GTK_PATH_CHARS] = "";
            igi1vm_status status = igi1vm_gui_decompile_qsc(input, output, resolved,
                                                            sizeof(resolved), message,
                                                            sizeof(message));
            console_log(self, status == IGI1VM_OK ? IGI_OUTPUT_INFO : IGI_OUTPUT_ERROR,
                        "qsc", message[0] != '\0' ? message : resolved);
        }
    } else if (strcmp(verb, "run") == 0) {
        if (argc < 2) {
            action_run(NULL, NULL, self);
        } else {
            igi1vm_status status = igi1vm_run(argv[1], message, sizeof(message));
            console_log(self, status == IGI1VM_OK ? IGI_OUTPUT_INFO : IGI_OUTPUT_ERROR,
                        "run", message[0] != '\0' ? message
                                                    : (status == IGI1VM_OK ? "ok" : "failed"));
        }
    } else if (strcmp(verb, "inspect") == 0) {
        const char *input = argc >= 2 ? argv[1] : active_image_path(self);
        if (input == NULL) {
            console_log(self, IGI_OUTPUT_WARN, "inspect", "no image given");
        } else {
            char *summary = g_malloc(8192);
            igi1vm_status status = igi1vm_gui_inspect(input, summary, 8192, message,
                                                      sizeof(message));
            if (status == IGI1VM_OK)
                log_message(self, summary);
            else
                console_log(self, IGI_OUTPUT_ERROR, "inspect",
                            message[0] != '\0' ? message : "failed");
            g_free(summary);
        }
    } else if (strcmp(verb, "list-sections") == 0 || strcmp(verb, "sections") == 0) {
        char *summary = g_malloc(8192);
        int count = igi1vm_gui_list_sections(argc >= 2 ? argv[1] : NULL, summary, 8192,
                                             message, sizeof(message));
        if (count >= 0)
            log_message(self, summary);
        else
            console_log(self, IGI_OUTPUT_ERROR, "list-sections",
                        message[0] != '\0' ? message : "failed");
        g_free(summary);
    } else if (strcmp(verb, "viewer") == 0) {
        if (argc >= 2 && strcmp(argv[1], "list") == 0) {
            char *summary = g_malloc(8192);
            int count = igi1vm_gui_list_sections(NULL, summary, 8192, message,
                                                 sizeof(message));
            if (count >= 0)
                log_message(self, summary);
            else
                console_log(self, IGI_OUTPUT_ERROR, "viewer",
                            message[0] != '\0' ? message : "no sections");
            g_free(summary);
        } else if (argc >= 2) {
            snprintf(self->runtime_section, sizeof(self->runtime_section), "%s", argv[1]);
            runtime_screen_kill_child(self);
            self->runtime_active = 1;
            self->runtime_refresh = 0;
            self->runtime_error = 0;
            self->runtime_pid = 0;
            runtime_screen_spawn(self);
            console_log(self, IGI_OUTPUT_INFO, "viewer", argv[1]);
        } else {
            console_log(self, IGI_OUTPUT_WARN, "viewer", "use: viewer list | viewer <section>");
        }
    } else {
        console_log(self, IGI_OUTPUT_ERROR, "unknown command", verb);
    }
    g_strfreev(argv);
}

void igi_gtk_window_console_command(IgiGtkWindow *self, const char *command)
{
    if (self == NULL || command == NULL)
        return;
    char *trimmed = g_strstrip(g_strdup(command));
    if (trimmed[0] != '\0') {
        char prompt[IGI_GTK_MESSAGE_CHARS];
        snprintf(prompt, sizeof(prompt), "igi1vm> %s", trimmed);
        log_message(self, prompt);
        console_history_add(self, trimmed);
        console_run_command(self, trimmed);
    }
    g_free(trimmed);
}

static void on_console_activate(GtkEntry *entry, gpointer user_data)
{
    IgiGtkWindow *self = (IgiGtkWindow *)user_data;
    const char *text = gtk_editable_get_text(GTK_EDITABLE(entry));
    igi_gtk_window_console_command(self, text);
    gtk_editable_set_text(GTK_EDITABLE(entry), "");
}

IgiGtkWindow *igi_gtk_window_new(GtkApplication *application)
{
    install_language_directory();
    IgiGtkWindow *self = (IgiGtkWindow *)g_malloc0(sizeof(IgiGtkWindow));
    self->application = application;
    self->tabs = g_ptr_array_new();
    self->window = GTK_WINDOW(gtk_application_window_new(application));
    gtk_window_set_default_size(self->window, 1440, 900);

    g_action_map_add_action_entries(G_ACTION_MAP(self->window), window_actions,
                                    G_N_ELEMENTS(window_actions), self);

    GtkWidget *header = gtk_header_bar_new();
    self->title_label = gtk_label_new("Project IGI - VM");
    gtk_header_bar_set_title_widget(GTK_HEADER_BAR(header), self->title_label);
    /* Three primary controls in the header; every other command lives in the
     * menu button and keeps its keyboard accelerator. */
    build_toolbar_button(header, "Open", "win.open", "Open a source or image");
    build_toolbar_button(header, "Save", "win.save", "Save the active buffer");
    build_toolbar_button(header, "Compile", "win.compile",
                         "Compile the buffer to a QVM image");
    build_toolbar_button(header, "Run", "win.run", "Run the compiled QVM image");
    GtkWidget *vm_button = gtk_menu_button_new();
    gtk_menu_button_set_label(GTK_MENU_BUTTON(vm_button), "VM");
    gtk_widget_set_tooltip_text(vm_button, "VM session controls");
    GMenu *vm_menu = g_menu_new();
    g_menu_append(vm_menu, "Start", "win.vm-start");
    g_menu_append(vm_menu, "Pause", "win.vm-pause");
    g_menu_append(vm_menu, "Resume", "win.vm-resume");
    g_menu_append(vm_menu, "Stop", "win.vm-stop");
    g_menu_append(vm_menu, "Step", "win.vm-step");
    g_menu_append(vm_menu, "Reset", "win.vm-reset");
    g_menu_append(vm_menu, "Run to End", "win.run");
    g_menu_append(vm_menu, "Settings...", "win.settings");
    gtk_menu_button_set_menu_model(GTK_MENU_BUTTON(vm_button), G_MENU_MODEL(vm_menu));
    gtk_header_bar_pack_start(GTK_HEADER_BAR(header), vm_button);
    GtkWidget *menu_button = gtk_menu_button_new();
    gtk_menu_button_set_icon_name(GTK_MENU_BUTTON(menu_button), "open-menu-symbolic");
    GMenuModel *menu_model = build_menu_model();
    gtk_menu_button_set_menu_model(GTK_MENU_BUTTON(menu_button), menu_model);
    gtk_header_bar_pack_end(GTK_HEADER_BAR(header), menu_button);
    gtk_window_set_titlebar(self->window, header);

    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_window_set_child(self->window, root);

    snprintf(self->runtime_mode, sizeof(self->runtime_mode), "%s", "game");
    {
        char ini_path[IGI_GTK_PATH_CHARS];
        char saved_mode[16] = "";
        igi_gtk_settings_path(ini_path, sizeof(ini_path));
        if (igi_gtk_settings_read_value(ini_path, "viewer", "runtime_mode", saved_mode,
                                        sizeof(saved_mode)) == 1 &&
            strcmp(saved_mode, "console") == 0)
            snprintf(self->runtime_mode, sizeof(self->runtime_mode), "%s", "console");
    }
    GtkWidget *type_bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_set_margin_start(type_bar, 8);
    gtk_widget_set_margin_end(type_bar, 8);
    gtk_widget_set_margin_top(type_bar, 4);
    gtk_widget_set_margin_bottom(type_bar, 4);
    GtkWidget *type_caption = gtk_label_new("Script type");
    gtk_box_append(GTK_BOX(type_bar), type_caption);
    const char *type_labels[17];
    int type_count = igi_script_type_count();
    if (type_count > 16)
        type_count = 16;
    for (int index = 0; index < type_count; index++)
        type_labels[index] = igi_script_type_at(index)->label;
    type_labels[type_count] = NULL;
    GtkStringList *type_model = gtk_string_list_new(type_labels);
    self->script_type_dropdown = gtk_drop_down_new(G_LIST_MODEL(type_model), NULL);
    g_signal_connect(self->script_type_dropdown, "notify::selected",
                     G_CALLBACK(on_script_type_changed), self);
    gtk_box_append(GTK_BOX(type_bar), self->script_type_dropdown);
    GtkWidget *mode_caption = gtk_label_new("VM Runtime");
    gtk_widget_set_margin_start(mode_caption, 16);
    gtk_box_append(GTK_BOX(type_bar), mode_caption);
    const char *mode_labels[] = { "Game", "Console", NULL };
    GtkStringList *mode_model = gtk_string_list_new(mode_labels);
    self->runtime_mode_dropdown = gtk_drop_down_new(G_LIST_MODEL(mode_model), NULL);
    g_signal_connect(self->runtime_mode_dropdown, "notify::selected",
                     G_CALLBACK(on_runtime_mode_changed), self);
    if (strcmp(self->runtime_mode, "console") == 0)
        gtk_drop_down_set_selected(GTK_DROP_DOWN(self->runtime_mode_dropdown), 1);
    gtk_box_append(GTK_BOX(type_bar), self->runtime_mode_dropdown);
    self->script_view_label = gtk_label_new("");
    gtk_label_set_xalign(GTK_LABEL(self->script_view_label), 0.0f);
    gtk_widget_add_css_class(self->script_view_label, "igi-dim");
    gtk_widget_set_hexpand(self->script_view_label, TRUE);
    gtk_label_set_ellipsize(GTK_LABEL(self->script_view_label), PANGO_ELLIPSIZE_END);
    gtk_box_append(GTK_BOX(type_bar), self->script_view_label);
    gtk_box_append(GTK_BOX(root), type_bar);
    self->script_type_index = -1;

    GtkWidget *paned = gtk_paned_new(GTK_ORIENTATION_HORIZONTAL);
    gtk_widget_set_vexpand(paned, TRUE);
    gtk_box_append(GTK_BOX(root), paned);

    const char *explorer_root = getenv("HOME");
    if (explorer_root == NULL || explorer_root[0] == '\0')
        explorer_root = ".";
    self->explorer_panel = igi_explorer_panel_new(explorer_root, on_explorer_open, self);
    gtk_widget_set_size_request(self->explorer_panel, 240, -1);
    gtk_paned_set_start_child(GTK_PANED(paned), self->explorer_panel);
    gtk_paned_set_resize_start_child(GTK_PANED(paned), FALSE);
    gtk_paned_set_shrink_start_child(GTK_PANED(paned), FALSE);

    GtkWidget *workspace = gtk_paned_new(GTK_ORIENTATION_HORIZONTAL);
    gtk_paned_set_end_child(GTK_PANED(paned), workspace);
    gtk_paned_set_resize_end_child(GTK_PANED(paned), TRUE);

    GtkWidget *editor_paned = gtk_paned_new(GTK_ORIENTATION_VERTICAL);
    gtk_paned_set_start_child(GTK_PANED(workspace), editor_paned);
    gtk_paned_set_resize_start_child(GTK_PANED(workspace), TRUE);

    self->notebook = gtk_notebook_new();
    gtk_notebook_set_scrollable(GTK_NOTEBOOK(self->notebook), TRUE);
    gtk_widget_set_vexpand(self->notebook, TRUE);
    gtk_widget_set_hexpand(self->notebook, TRUE);
    gtk_widget_set_size_request(self->notebook, 520, 320);
    g_signal_connect(self->notebook, "switch-page", G_CALLBACK(on_switch_page), self);
    gtk_paned_set_start_child(GTK_PANED(editor_paned), self->notebook);
    gtk_paned_set_resize_start_child(GTK_PANED(editor_paned), TRUE);
    gtk_paned_set_shrink_start_child(GTK_PANED(editor_paned), FALSE);

    GtkWidget *search_bar = build_search_bar(self);
    gtk_box_append(GTK_BOX(root), search_bar);

    GtkWidget *console_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    self->output_panel = igi_output_panel_new();
    gtk_widget_set_size_request(self->output_panel, -1, 140);
    gtk_widget_set_vexpand(self->output_panel, TRUE);
    gtk_box_append(GTK_BOX(console_box), self->output_panel);
    GtkWidget *prompt_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_set_margin_start(prompt_row, 8);
    gtk_widget_set_margin_end(prompt_row, 8);
    gtk_widget_set_margin_top(prompt_row, 4);
    gtk_widget_set_margin_bottom(prompt_row, 4);
    GtkWidget *prompt_label = gtk_label_new("igi1vm>");
    gtk_widget_add_css_class(prompt_label, "igi-dim");
    gtk_box_append(GTK_BOX(prompt_row), prompt_label);
    self->console_entry = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(self->console_entry),
                                   "Type a command (help)");
    gtk_widget_set_hexpand(self->console_entry, TRUE);
    g_signal_connect(self->console_entry, "activate", G_CALLBACK(on_console_activate), self);
    GtkEventController *console_keys = gtk_event_controller_key_new();
    g_signal_connect(console_keys, "key-pressed", G_CALLBACK(on_console_key), self);
    gtk_widget_add_controller(self->console_entry, console_keys);
    gtk_box_append(GTK_BOX(prompt_row), self->console_entry);
    gtk_box_append(GTK_BOX(console_box), prompt_row);
    gtk_paned_set_end_child(GTK_PANED(editor_paned), console_box);
    gtk_paned_set_resize_end_child(GTK_PANED(editor_paned), FALSE);
    self->console_history = g_ptr_array_new_with_free_func(g_free);
    self->console_history_index = 0;

    self->panel_area = gtk_notebook_new();
    gtk_widget_set_size_request(self->panel_area, 320, -1);
    self->inspector_panel = igi_inspector_panel_new();
    GtkWidget *inspector_scroller = gtk_scrolled_window_new();
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(inspector_scroller),
                                  self->inspector_panel);
    gtk_notebook_append_page(GTK_NOTEBOOK(self->panel_area), inspector_scroller,
                             gtk_label_new("Inspector"));
    self->opcodes_panel = igi_opcodes_panel_new();
    gtk_notebook_append_page(GTK_NOTEBOOK(self->panel_area), self->opcodes_panel,
                             gtk_label_new("Opcodes"));
    self->screen_panel = igi_screen_panel_new();
    gtk_notebook_append_page(GTK_NOTEBOOK(self->panel_area), self->screen_panel,
                             gtk_label_new("Screen"));
    {
        /* The model pack panel: the model list of the opened .mtp pack; a
         * model picked from the list is the model the VM Runtime draws. */
        GtkWidget *pack_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
        self->model_pack_heading = gtk_label_new("No model pack open");
        gtk_label_set_xalign(GTK_LABEL(self->model_pack_heading), 0.0f);
        gtk_widget_set_margin_start(self->model_pack_heading, 6);
        gtk_widget_set_margin_end(self->model_pack_heading, 6);
        gtk_widget_set_margin_top(self->model_pack_heading, 6);
        gtk_box_append(GTK_BOX(pack_box), self->model_pack_heading);
        self->model_pack_list = gtk_list_box_new();
        g_signal_connect(self->model_pack_list, "row-activated",
                         G_CALLBACK(on_model_pack_row_activated), self);
        gtk_box_append(GTK_BOX(pack_box), self->model_pack_list);
        GtkWidget *pack_scroller = gtk_scrolled_window_new();
        gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(pack_scroller), pack_box);
        self->model_pack_panel = pack_scroller;
        gtk_notebook_append_page(GTK_NOTEBOOK(self->panel_area), pack_scroller,
                                 gtk_label_new("Model pack"));
    }
    gtk_paned_set_end_child(GTK_PANED(workspace), self->panel_area);
    gtk_paned_set_resize_end_child(GTK_PANED(workspace), FALSE);
    gtk_paned_set_position(GTK_PANED(paned), 240);
    gtk_paned_set_position(GTK_PANED(workspace), 760);
    gtk_paned_set_position(GTK_PANED(editor_paned), 520);

    GtkWidget *status_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_margin_start(status_box, 8);
    gtk_widget_set_margin_end(status_box, 8);
    gtk_widget_set_margin_top(status_box, 4);
    gtk_widget_set_margin_bottom(status_box, 4);
    self->vm_state_label = gtk_label_new("VM: STOPPED");
    gtk_box_append(GTK_BOX(status_box), self->vm_state_label);
    self->path_label = gtk_label_new("No file open");
    gtk_label_set_xalign(GTK_LABEL(self->path_label), 0.0f);
    gtk_label_set_ellipsize(GTK_LABEL(self->path_label), PANGO_ELLIPSIZE_MIDDLE);
    gtk_widget_set_hexpand(self->path_label, TRUE);
    gtk_box_append(GTK_BOX(status_box), self->path_label);
    self->status_label = gtk_label_new("");
    gtk_box_append(GTK_BOX(status_box), self->status_label);
    gtk_box_append(GTK_BOX(root), status_box);

    snprintf(self->theme, sizeof(self->theme), "%s", igi_gtk_settings_load_theme());
    apply_style_scheme(self);
    create_tab(self);
    update_status(self);
    update_inspector(self);
    IgiGtkTab *first_tab = active_tab(self);
    if (first_tab != NULL) {
        const char *first_path = first_tab->document.origin_path[0] != '\0'
                                     ? first_tab->document.origin_path
                                     : first_tab->document.source_path;
        int first_type = igi_script_type_for_path(first_path);
        script_type_apply(self, first_type, first_path[0] != '\0');
    } else {
        script_type_apply(self, igi_script_type_count() - 1, 0);
    }
    log_message(self, "Ready. Open a script (.qsc, .qas) or an image (.qvm), then press Start.");

    gtk_window_present(self->window);
    return self;
}

void igi_gtk_window_set_program_path(IgiGtkWindow *window, const char *path)
{
    if (window == NULL)
        return;
    snprintf(window->runtime_program, sizeof(window->runtime_program), "%s",
             path != NULL ? path : "");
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
    if (window->settings_window != NULL)
        widget = GTK_WIDGET(window->settings_window);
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

int igi_gtk_window_write_output(IgiGtkWindow *window, const char *path)
{
    if (window == NULL || path == NULL || window->output_panel == NULL)
        return 0;
    const IgiOutputLog *log = igi_output_panel_log(window->output_panel);
    if (log == NULL)
        return 0;
    FILE *stream = fopen(path, "w");
    if (stream == NULL)
        return 0;
    for (size_t index = 0; index < log->count; index++) {
        const IgiOutputEntry *entry = &log->entries[index];
        fprintf(stream, "#%04llu  %s\n", (unsigned long long)entry->sequence,
                entry->text);
    }
    fclose(stream);
    return 1;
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
    gtk_application_set_accels_for_action(application, "win.assemble",
                                          (const char *[]){ "<Control><Shift>b", NULL });
    gtk_application_set_accels_for_action(application, "win.decompile",
                                          (const char *[]){ "<Control>d", NULL });
    gtk_application_set_accels_for_action(application, "win.decompile-qsc",
                                          (const char *[]){ "<Control><Shift>d", NULL });
    gtk_application_set_accels_for_action(application, "win.inspect",
                                          (const char *[]){ "<Control>i", NULL });
    gtk_application_set_accels_for_action(application, "win.list-sections",
                                          (const char *[]){ "<Control>l", NULL });
    gtk_application_set_accels_for_action(application, "win.clear-output",
                                          (const char *[]){ "<Control>k", NULL });
    gtk_application_set_accels_for_action(application, "win.version",
                                          (const char *[]){ "F1", NULL });
    gtk_application_set_accels_for_action(application, "win.run",
                                          (const char *[]){ "<Control>r", NULL });
    gtk_application_set_accels_for_action(application, "win.vm-start",
                                          (const char *[]){ "F5", NULL });
    gtk_application_set_accels_for_action(application, "win.vm-pause",
                                          (const char *[]){ "F6", NULL });
    gtk_application_set_accels_for_action(application, "win.vm-resume",
                                          (const char *[]){ "F7", NULL });
    gtk_application_set_accels_for_action(application, "win.vm-stop",
                                          (const char *[]){ "F8", NULL });
    gtk_application_set_accels_for_action(application, "win.vm-reset",
                                          (const char *[]){ "F9", NULL });
    gtk_application_set_accels_for_action(application, "win.vm-step",
                                          (const char *[]){ "F10", NULL });
    gtk_application_set_accels_for_action(application, "win.settings",
                                          (const char *[]){ "<Control>comma", NULL });
    gtk_application_set_accels_for_action(application, "win.close-tab",
                                          (const char *[]){ "<Control>w", NULL });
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
    runtime_screen_kill_child(window);
    if (window->console_history != NULL)
        g_ptr_array_free(window->console_history, TRUE);
    vm_close_session(window);
    if (window->settings_window != NULL) {
        g_object_remove_weak_pointer(G_OBJECT(window->settings_window),
                                     (gpointer *)&window->settings_window);
        gtk_window_destroy(window->settings_window);
        window->settings_window = NULL;
    }
    for (guint index = 0; index < window->tabs->len; index++) {
        IgiGtkTab *tab = g_ptr_array_index(window->tabs, index);
        g_clear_object(&tab->search_context);
        g_clear_object(&tab->search_settings);
        igi_gtk_document_release(&tab->document);
        g_free(tab);
    }
    g_ptr_array_free(window->tabs, TRUE);
    g_free(window);
}
