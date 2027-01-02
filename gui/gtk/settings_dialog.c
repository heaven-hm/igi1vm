/*
 * igi1vm GTK4 settings dialog: lists the section kinds the VM Runtime
 * knows (so a section can be added or switched), edits igi1vm.ini key = value
 * rows and writes every change back to that same file.
 */
#include "settings_dialog.h"

#include <stdio.h>
#include <string.h>

#include "igi1vm_ini.h"
#include "gtk_document.h"
#include "runtime_view.h"

typedef struct IgiSettingsEntry {
    GtkWidget *entry;
    GtkWidget *kind_dropdown;
    char section[IGI_GTK_INI_SECTION_CHARS];
    char key[IGI_GTK_INI_KEY_CHARS];
    char original[IGI_GTK_INI_VALUE_CHARS];
} IgiSettingsEntry;

typedef struct IgiSettingsState {
    GtkWindow *window;
    GtkWidget *grid;
    GtkWidget *kinds_grid;
    GtkWidget *path_label;
    GtkWidget *safe_mode_toggle;
    GtkWidget *game_entry;
    GtkWidget *game_resolved_label;
    GtkWidget *status_label;
    int safe_mode_updating;
    IgiSettingsEntry entries[IGI_GTK_INI_MAX_ROWS];
    int entry_count;
    char path[IGI_GTK_PATH_CHARS];
    char status_message[IGI_GTK_PATH_CHARS + 96];
} IgiSettingsState;

typedef struct IgiKindButton {
    IgiSettingsState *state;
    char kind[64];
} IgiKindButton;

static void settings_load_rows(IgiSettingsState *state);
static void on_game_entry_activate(GtkEntry *entry, gpointer user_data);

/* Safe Mode: on, changed files are copied into a temporary run folder the VM
 * Runtime loads from; off, a run loads the game folder directly. */
static void on_safe_mode_toggled(GtkCheckButton *button, gpointer user_data)
{
    IgiSettingsState *state = (IgiSettingsState *)user_data;
    if (state->safe_mode_updating)
        return;
    int enabled = gtk_check_button_get_active(button) ? 1 : 0;
    if (!igi_runtime_set_safe_mode(state->path, enabled)) {
        gtk_label_set_text(GTK_LABEL(state->status_label),
                           "Cannot write igi1vm.ini");
        return;
    }
    gtk_label_set_text(GTK_LABEL(state->status_label),
                       enabled ? "Safe Mode on: runs load from a temporary run folder"
                               : "Safe Mode off: runs load the game folder directly");
}

static void settings_load_safe_mode(IgiSettingsState *state)
{
    if (state->safe_mode_toggle == NULL)
        return;
    state->safe_mode_updating = 1;
    gtk_check_button_set_active(GTK_CHECK_BUTTON(state->safe_mode_toggle),
                                igi_runtime_safe_mode(state->path) ? TRUE : FALSE);
    state->safe_mode_updating = 0;
}

static void settings_clear_grid(IgiSettingsState *state)
{
    GtkWidget *child = NULL;
    while ((child = gtk_widget_get_first_child(state->grid)) != NULL) {
        gtk_grid_remove(GTK_GRID(state->grid), child);
    }
    state->entry_count = 0;
}

static void settings_clear_kinds(IgiSettingsState *state)
{
    GtkWidget *child = NULL;
    while ((child = gtk_widget_get_first_child(state->kinds_grid)) != NULL) {
        gtk_grid_remove(GTK_GRID(state->kinds_grid), child);
    }
}

/* A dropdown listing every runtime kind; an unknown current value is kept at
 * the top so opening the dialog cannot silently change it. */
static GtkWidget *settings_kind_dropdown(const char *current)
{
    GtkStringList *kinds = gtk_string_list_new(NULL);
    int selected = 0;
    int position = 0;
    if (current != NULL && current[0] != '\0' &&
        igi_runtime_kind_find(current) == NULL) {
        gtk_string_list_append(kinds, current);
        position++;
    }
    for (int index = 0; index < igi_runtime_kind_count(); index++) {
        const char *kind = igi_runtime_kind_at(index)->kind;
        gtk_string_list_append(kinds, kind);
        if (current != NULL && strcmp(kind, current) == 0)
            selected = position;
        position++;
    }
    /* gtk_drop_down_new takes ownership of the model reference. */
    GtkWidget *dropdown = gtk_drop_down_new(G_LIST_MODEL(kinds), NULL);
    gtk_drop_down_set_selected(GTK_DROP_DOWN(dropdown), (guint)selected);
    return dropdown;
}

static const char *settings_kind_selected(GtkWidget *dropdown)
{
    GObject *item = gtk_drop_down_get_selected_item(GTK_DROP_DOWN(dropdown));
    if (item == NULL || !GTK_IS_STRING_OBJECT(item))
        return NULL;
    return gtk_string_object_get_string(GTK_STRING_OBJECT(item));
}

static const char *settings_existing_kind(const IgiGtkIniRow *rows, int count,
                                          const char *section)
{
    for (int index = 0; index < count; index++) {
        if (strcmp(rows[index].section, section) == 0 &&
            strcmp(rows[index].key, "kind") == 0)
            return rows[index].value;
    }
    return NULL;
}

/* Reload after the button's click emission has returned: the reload rebuilds
 * the kind rows and so destroys the button whose handler asked for it. */
static gboolean settings_reload_idle(gpointer user_data)
{
    GWeakRef *weak = (GWeakRef *)user_data;
    GObject *window = g_weak_ref_get(weak);
    if (window != NULL) {
        IgiSettingsState *state = g_object_get_data(window, "igi-settings-state");
        if (state != NULL) {
            settings_load_rows(state);
            gtk_label_set_text(GTK_LABEL(state->status_label), state->status_message);
        }
        g_object_unref(window);
    }
    g_weak_ref_clear(weak);
    g_free(weak);
    return G_SOURCE_REMOVE;
}

static void settings_reload_soon(IgiSettingsState *state, const char *status)
{
    snprintf(state->status_message, sizeof(state->status_message), "%s", status);
    GWeakRef *weak = g_new0(GWeakRef, 1);
    g_weak_ref_init(weak, state->window);
    g_idle_add(settings_reload_idle, weak);
}

static void on_kind_activate(GtkButton *button, gpointer user_data)
{
    (void)button;
    IgiKindButton *target = (IgiKindButton *)user_data;
    IgiSettingsState *state = target->state;
    char kind[64];
    snprintf(kind, sizeof(kind), "%s", target->kind);
    char section[IGI_GTK_INI_SECTION_CHARS] = "";
    if (!igi_runtime_section_ensure(state->path, kind, section,
                                    sizeof(section)) ||
        !igi_runtime_section_activate(state->path, section)) {
        gtk_label_set_text(GTK_LABEL(state->status_label),
                           "Cannot write igi1vm.ini");
        return;
    }
    char status[IGI_GTK_INI_SECTION_CHARS + 96];
    snprintf(status, sizeof(status), "Runtime section [%s] active (kind = %s)",
             section, kind);
    settings_reload_soon(state, status);
}

static void settings_build_kinds(IgiSettingsState *state, const IgiGtkIniRow *rows,
                                 int count)
{
    settings_clear_kinds(state);
    int grid_row = 0;
    for (int index = 0; index < igi_runtime_kind_count(); index++) {
        const IgiRuntimeKind *kind = igi_runtime_kind_at(index);
        const char *section_name = NULL;
        for (int row = 0; row < count; row++) {
            if (strcmp(rows[row].key, "kind") == 0 &&
                strcmp(rows[row].value, kind->kind) == 0) {
                section_name = rows[row].section;
                break;
            }
        }

        GtkWidget *kind_label = gtk_label_new(kind->kind);
        gtk_label_set_xalign(GTK_LABEL(kind_label), 0.0f);
        gtk_grid_attach(GTK_GRID(state->kinds_grid), kind_label, 0, grid_row, 1, 1);

        GtkWidget *detail = gtk_label_new(kind->label);
        gtk_label_set_xalign(GTK_LABEL(detail), 0.0f);
        gtk_widget_add_css_class(detail, "igi-small");
        gtk_widget_add_css_class(detail, "igi-dim");
        gtk_widget_set_hexpand(detail, TRUE);
        gtk_grid_attach(GTK_GRID(state->kinds_grid), detail, 1, grid_row, 1, 1);

        GtkWidget *button = NULL;
        if (section_name != NULL) {
            char caption[IGI_GTK_INI_SECTION_CHARS + 24];
            snprintf(caption, sizeof(caption), "Switch to [%s]", section_name);
            button = gtk_button_new_with_label(caption);
        } else {
            button = gtk_button_new_with_label("Add section");
        }
        IgiKindButton *target = g_new0(IgiKindButton, 1);
        target->state = state;
        snprintf(target->kind, sizeof(target->kind), "%s", kind->kind);
        g_signal_connect_data(button, "clicked", G_CALLBACK(on_kind_activate), target,
                              (GClosureNotify)g_free, 0);
        gtk_grid_attach(GTK_GRID(state->kinds_grid), button, 2, grid_row, 1, 1);
        grid_row++;
    }
}

/* The keys the section's kind needs that the ini does not hold yet: shown as
 * empty rows so the value the kind needs (a human's skeleton and view, a
 * sound's asset, a status message id, a model and its container, the HUD
 * weapon, a level) can be set here and reaches the run. */
static void settings_add_kind_keys(IgiSettingsState *state,
                                   const IgiGtkIniRow *rows, int count,
                                   const char *section, const char *kind,
                                   int *grid_row)
{
    const char *const *keys = igi_runtime_kind_keys(kind);
    if (keys == NULL || section == NULL || section[0] == '\0')
        return;
    for (int key_index = 0; keys[key_index] != NULL; key_index++) {
        int present = 0;
        for (int row = 0; row < count; row++)
            if (strcmp(rows[row].section, section) == 0 &&
                strcmp(rows[row].key, keys[key_index]) == 0) {
                present = 1;
                break;
            }
        if (present || state->entry_count + 2 >= IGI_GTK_INI_MAX_ROWS)
            continue;
        GtkWidget *key_label = gtk_label_new(keys[key_index]);
        gtk_label_set_xalign(GTK_LABEL(key_label), 0.0f);
        gtk_widget_set_hexpand(key_label, FALSE);
        gtk_grid_attach(GTK_GRID(state->grid), key_label, 0, *grid_row, 1, 1);
        GtkWidget *entry = gtk_entry_new();
        gtk_widget_set_hexpand(entry, TRUE);
        gtk_grid_attach(GTK_GRID(state->grid), entry, 1, *grid_row, 1, 1);
        IgiSettingsEntry *item = &state->entries[state->entry_count++];
        item->entry = entry;
        item->kind_dropdown = NULL;
        snprintf(item->section, sizeof(item->section), "%s", section);
        snprintf(item->key, sizeof(item->key), "%s", keys[key_index]);
        item->original[0] = '\0';
        (*grid_row)++;
    }
}

static void settings_update_game_path(IgiSettingsState *state)
{
    char configured[IGI_GTK_INI_VALUE_CHARS] = "";
    if (igi1vm_settings_read_value(state->path, "runtime", "game_path",
                                   configured, sizeof(configured)) &&
        configured[0] != '\0' && strstr(configured, "${") == NULL) {
        gtk_editable_set_text(GTK_EDITABLE(state->game_entry), configured);
    } else {
        gtk_editable_set_text(GTK_EDITABLE(state->game_entry), "");
    }
    char directory[IGI_GTK_PATH_CHARS] = "";
    char message[IGI_GTK_MESSAGE_CHARS] = "";
    if (igi1vm_settings_resolve_game_path(state->path, directory,
                                          sizeof(directory), message,
                                          sizeof(message))) {
        char label[IGI_GTK_PATH_CHARS + 32];
        snprintf(label, sizeof(label), "Current game path: %s", directory);
        gtk_label_set_text(GTK_LABEL(state->game_resolved_label), label);
    } else {
        char label[IGI_GTK_MESSAGE_CHARS + 32];
        snprintf(label, sizeof(label), "Game path not resolved: %s", message);
        gtk_label_set_text(GTK_LABEL(state->game_resolved_label), label);
    }
}

static int settings_apply_game_path(IgiSettingsState *state, const char *path)
{
    char message[IGI_GTK_PATH_CHARS] = "";
    if (!igi1vm_settings_set_game_path(state->path, path, message,
                                       sizeof(message))) {
        char status[IGI_GTK_PATH_CHARS + 128];
        snprintf(status, sizeof(status), "Game path not saved: %s", message);
        gtk_label_set_text(GTK_LABEL(state->status_label), status);
        return 0;
    }
    char saved[IGI_GTK_INI_VALUE_CHARS] = "";
    if (igi1vm_settings_read_value(state->path, "runtime", "game_path", saved,
                                   sizeof(saved)))
        gtk_editable_set_text(GTK_EDITABLE(state->game_entry), saved);
    settings_update_game_path(state);
    char status[IGI_GTK_PATH_CHARS + 64];
    snprintf(status, sizeof(status), "Game path saved to %s", state->path);
    gtk_label_set_text(GTK_LABEL(state->status_label), status);
    return 1;
}

static void on_game_apply(GtkButton *button, gpointer user_data)
{
    (void)button;
    IgiSettingsState *state = (IgiSettingsState *)user_data;
    const char *path = gtk_editable_get_text(GTK_EDITABLE(state->game_entry));
    if (path == NULL || path[0] == '\0') {
        gtk_label_set_text(GTK_LABEL(state->status_label),
                           "Game path not saved: enter or browse to the IGI folder");
        return;
    }
    settings_apply_game_path(state, path);
}

static void on_game_entry_activate(GtkEntry *entry, gpointer user_data)
{
    (void)entry;
    IgiSettingsState *state = (IgiSettingsState *)user_data;
    const char *path = gtk_editable_get_text(GTK_EDITABLE(state->game_entry));
    if (path == NULL || path[0] == '\0') {
        gtk_label_set_text(GTK_LABEL(state->status_label),
                           "Game path not saved: enter or browse to the IGI folder");
        return;
    }
    settings_apply_game_path(state, path);
}

static void on_game_folder_chosen(GObject *source, GAsyncResult *result,
                                  gpointer user_data)
{
    IgiSettingsState *state = (IgiSettingsState *)user_data;
    GError *error = NULL;
    GFile *folder = gtk_file_dialog_select_folder_finish(GTK_FILE_DIALOG(source),
                                                         result, &error);
    if (folder != NULL) {
        char *path = g_file_get_path(folder);
        if (path != NULL) {
            settings_apply_game_path(state, path);
            g_free(path);
        }
        g_object_unref(folder);
    } else if (error != NULL &&
               !g_error_matches(error, GTK_DIALOG_ERROR,
                                GTK_DIALOG_ERROR_DISMISSED)) {
        char status[IGI_GTK_MESSAGE_CHARS + 64];
        snprintf(status, sizeof(status), "Game path not saved: %s",
                 error->message);
        gtk_label_set_text(GTK_LABEL(state->status_label), status);
    }
    if (error != NULL)
        g_error_free(error);
}

static void on_game_browse(GtkButton *button, gpointer user_data)
{
    (void)button;
    IgiSettingsState *state = (IgiSettingsState *)user_data;
    GtkFileDialog *dialog = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dialog, "Select the Project I.G.I. install folder");
    gtk_file_dialog_select_folder(dialog, state->window, NULL,
                                  on_game_folder_chosen, state);
    g_object_unref(dialog);
}

static void settings_load_rows(IgiSettingsState *state)
{
    settings_clear_grid(state);
    igi_gtk_settings_path(state->path, sizeof(state->path));
    gtk_label_set_text(GTK_LABEL(state->path_label), state->path);
    settings_update_game_path(state);
    settings_load_safe_mode(state);

    IgiGtkIniRow rows[IGI_GTK_INI_MAX_ROWS];
    int count = igi_gtk_settings_read_rows(state->path, rows, IGI_GTK_INI_MAX_ROWS);
    settings_build_kinds(state, rows, count > 0 ? count : 0);
    if (count <= 0) {
        gtk_label_set_text(GTK_LABEL(state->status_label),
                           "No settings in igi1vm.ini yet. Save adds the section.");
        return;
    }

    char previous_section[IGI_GTK_INI_SECTION_CHARS] = "";
    int grid_row = 0;
    for (int index = 0; index < count; index++) {
        if (strcmp(rows[index].section, previous_section) != 0) {
            if (previous_section[0] != '\0')
                settings_add_kind_keys(
                    state, rows, count, previous_section,
                    settings_existing_kind(rows, count, previous_section),
                    &grid_row);
            char heading[128];
            snprintf(heading, sizeof(heading), "[%s]", rows[index].section);
            GtkWidget *title = gtk_label_new(heading);
            gtk_label_set_xalign(GTK_LABEL(title), 0.0f);
            gtk_widget_add_css_class(title, "igi-section-title");
            gtk_grid_attach(GTK_GRID(state->grid), title, 0, grid_row, 2, 1);
            grid_row++;
            snprintf(previous_section, sizeof(previous_section), "%s",
                     rows[index].section);

            GtkWidget *kind_label = gtk_label_new("kind");
            gtk_label_set_xalign(GTK_LABEL(kind_label), 0.0f);
            gtk_grid_attach(GTK_GRID(state->grid), kind_label, 0, grid_row, 1, 1);
            const char *current_kind = settings_existing_kind(rows, count,
                                                              rows[index].section);
            GtkWidget *dropdown = settings_kind_dropdown(current_kind);
            gtk_widget_set_hexpand(dropdown, TRUE);
            gtk_grid_attach(GTK_GRID(state->grid), dropdown, 1, grid_row, 1, 1);
            IgiSettingsEntry *kind_item = &state->entries[state->entry_count++];
            kind_item->entry = NULL;
            kind_item->kind_dropdown = dropdown;
            snprintf(kind_item->section, sizeof(kind_item->section), "%s",
                     rows[index].section);
            snprintf(kind_item->key, sizeof(kind_item->key), "kind");
            const char *selected_kind = current_kind;
            if (selected_kind == NULL)
                selected_kind = settings_kind_selected(dropdown);
            snprintf(kind_item->original, sizeof(kind_item->original), "%s",
                     selected_kind != NULL ? selected_kind : "");
            grid_row++;
        }
        if (strcmp(rows[index].key, "kind") == 0)
            continue;
        if (strcmp(rows[index].section, "runtime") == 0 &&
            strcmp(rows[index].key, "game_path") == 0)
            continue;
        GtkWidget *key_label = gtk_label_new(rows[index].key);
        gtk_label_set_xalign(GTK_LABEL(key_label), 0.0f);
        gtk_widget_set_hexpand(key_label, FALSE);
        gtk_grid_attach(GTK_GRID(state->grid), key_label, 0, grid_row, 1, 1);

        GtkWidget *entry = gtk_entry_new();
        gtk_editable_set_text(GTK_EDITABLE(entry), rows[index].value);
        gtk_widget_set_hexpand(entry, TRUE);
        gtk_grid_attach(GTK_GRID(state->grid), entry, 1, grid_row, 1, 1);

        IgiSettingsEntry *item = &state->entries[state->entry_count++];
        item->entry = entry;
        item->kind_dropdown = NULL;
        snprintf(item->section, sizeof(item->section), "%s", rows[index].section);
        snprintf(item->key, sizeof(item->key), "%s", rows[index].key);
        snprintf(item->original, sizeof(item->original), "%s", rows[index].value);
        grid_row++;
    }
    if (previous_section[0] != '\0')
        settings_add_kind_keys(
            state, rows, count, previous_section,
            settings_existing_kind(rows, count, previous_section), &grid_row);
    gtk_label_set_text(GTK_LABEL(state->status_label), "");
}

static void on_settings_save(GtkButton *button, gpointer user_data)
{
    (void)button;
    IgiSettingsState *state = (IgiSettingsState *)user_data;
    int changed = 0;
    int failed = 0;
    for (int index = 0; index < state->entry_count; index++) {
        IgiSettingsEntry *item = &state->entries[index];
        const char *value = NULL;
        if (item->kind_dropdown != NULL)
            value = settings_kind_selected(item->kind_dropdown);
        else
            value = gtk_editable_get_text(GTK_EDITABLE(item->entry));
        if (value == NULL || strcmp(value, item->original) == 0)
            continue;
        changed++;
        if (!igi_gtk_settings_write_value(state->path, item->section, item->key,
                                          value))
            failed++;
    }
    if (failed > 0) {
        gtk_label_set_text(GTK_LABEL(state->status_label),
                           "Cannot write igi1vm.ini");
        return;
    }
    char status[IGI_GTK_PATH_CHARS + 64];
    snprintf(status, sizeof(status), "Saved %d change%s to %s", changed,
             changed == 1 ? "" : "s", state->path);
    gtk_label_set_text(GTK_LABEL(state->status_label), status);
    settings_load_rows(state);
    gtk_label_set_text(GTK_LABEL(state->status_label), status);
}

static void on_settings_reload(GtkButton *button, gpointer user_data)
{
    (void)button;
    IgiSettingsState *state = (IgiSettingsState *)user_data;
    settings_load_rows(state);
    gtk_label_set_text(GTK_LABEL(state->status_label),
                       "Reloaded igi1vm.ini from disk");
}

static void on_settings_close(GtkButton *button, gpointer user_data)
{
    (void)button;
    IgiSettingsState *state = (IgiSettingsState *)user_data;
    gtk_window_destroy(state->window);
}

static void on_settings_window_destroy(GtkWidget *window, gpointer user_data)
{
    (void)window;
    g_free(user_data);
}

GtkWindow *igi_settings_dialog_new(GtkWindow *parent)
{
    IgiSettingsState *state = g_new0(IgiSettingsState, 1);
    state->window = GTK_WINDOW(gtk_window_new());
    gtk_window_set_title(state->window, "Settings - igi1vm.ini");
    gtk_window_set_default_size(state->window, 720, 620);
    if (parent != NULL)
        gtk_window_set_transient_for(state->window, parent);
    gtk_window_set_modal(state->window, TRUE);
    g_signal_connect(state->window, "destroy", G_CALLBACK(on_settings_window_destroy),
                     state);
    g_object_set_data(G_OBJECT(state->window), "igi-settings-state", state);

    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_margin_top(root, 10);
    gtk_widget_set_margin_bottom(root, 10);
    gtk_widget_set_margin_start(root, 10);
    gtk_widget_set_margin_end(root, 10);
    gtk_window_set_child(state->window, root);

    GtkWidget *heading = gtk_label_new("Settings");
    gtk_label_set_xalign(GTK_LABEL(heading), 0.0f);
    gtk_widget_add_css_class(heading, "igi-section-title");
    gtk_box_append(GTK_BOX(root), heading);

    state->path_label = gtk_label_new("");
    gtk_label_set_xalign(GTK_LABEL(state->path_label), 0.0f);
    gtk_label_set_selectable(GTK_LABEL(state->path_label), TRUE);
    gtk_widget_add_css_class(state->path_label, "igi-small");
    gtk_widget_add_css_class(state->path_label, "igi-dim");
    gtk_box_append(GTK_BOX(root), state->path_label);

    GtkWidget *safe_mode_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    state->safe_mode_toggle = gtk_check_button_new_with_label("Safe Mode");
    gtk_widget_set_tooltip_text(state->safe_mode_toggle,
                                "Copy the changed files into a temporary run folder; "
                                "the game folder is never written");
    g_signal_connect(state->safe_mode_toggle, "toggled",
                     G_CALLBACK(on_safe_mode_toggled), state);
    gtk_box_append(GTK_BOX(safe_mode_box), state->safe_mode_toggle);
    GtkWidget *safe_mode_hint =
        gtk_label_new("Runs load the changed files from a temporary folder; off, the game folder directly");
    gtk_label_set_xalign(GTK_LABEL(safe_mode_hint), 0.0f);
    gtk_widget_add_css_class(safe_mode_hint, "igi-small");
    gtk_widget_add_css_class(safe_mode_hint, "igi-dim");
    gtk_widget_set_hexpand(safe_mode_hint, TRUE);
    gtk_box_append(GTK_BOX(safe_mode_box), safe_mode_hint);
    gtk_box_append(GTK_BOX(root), safe_mode_box);

    GtkWidget *scroller = gtk_scrolled_window_new();
    gtk_widget_set_vexpand(scroller, TRUE);
    GtkWidget *content = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_margin_start(content, 4);
    gtk_widget_set_margin_end(content, 4);
    gtk_box_append(GTK_BOX(root), scroller);

    GtkWidget *game_heading = gtk_label_new("GAME PATH");
    gtk_label_set_xalign(GTK_LABEL(game_heading), 0.0f);
    gtk_widget_add_css_class(game_heading, "igi-section-title");
    gtk_box_append(GTK_BOX(content), game_heading);

    GtkWidget *game_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    GtkWidget *game_caption = gtk_label_new("Game folder");
    gtk_box_append(GTK_BOX(game_row), game_caption);
    state->game_entry = gtk_entry_new();
    gtk_widget_set_hexpand(state->game_entry, TRUE);
    gtk_entry_set_placeholder_text(GTK_ENTRY(state->game_entry),
                                   "/path/to/Project IGI install");
    g_signal_connect(state->game_entry, "activate",
                     G_CALLBACK(on_game_entry_activate), state);
    gtk_box_append(GTK_BOX(game_row), state->game_entry);
    GtkWidget *browse = gtk_button_new_with_label("Browse...");
    g_signal_connect(browse, "clicked", G_CALLBACK(on_game_browse), state);
    gtk_box_append(GTK_BOX(game_row), browse);
    GtkWidget *set_button = gtk_button_new_with_label("Set");
    g_signal_connect(set_button, "clicked", G_CALLBACK(on_game_apply), state);
    gtk_box_append(GTK_BOX(game_row), set_button);
    gtk_box_append(GTK_BOX(content), game_row);

    state->game_resolved_label = gtk_label_new("");
    gtk_label_set_xalign(GTK_LABEL(state->game_resolved_label), 0.0f);
    gtk_label_set_wrap(GTK_LABEL(state->game_resolved_label), TRUE);
    gtk_label_set_selectable(GTK_LABEL(state->game_resolved_label), TRUE);
    gtk_widget_add_css_class(state->game_resolved_label, "igi-small");
    gtk_widget_add_css_class(state->game_resolved_label, "igi-dim");
    gtk_box_append(GTK_BOX(content), state->game_resolved_label);

    GtkWidget *game_separator = gtk_separator_new(GTK_ORIENTATION_HORIZONTAL);
    gtk_box_append(GTK_BOX(content), game_separator);

    GtkWidget *kinds_heading = gtk_label_new("SECTION KINDS");
    gtk_label_set_xalign(GTK_LABEL(kinds_heading), 0.0f);
    gtk_widget_add_css_class(kinds_heading, "igi-section-title");
    gtk_box_append(GTK_BOX(content), kinds_heading);
    state->kinds_grid = gtk_grid_new();
    gtk_grid_set_column_spacing(GTK_GRID(state->kinds_grid), 12);
    gtk_grid_set_row_spacing(GTK_GRID(state->kinds_grid), 4);
    gtk_box_append(GTK_BOX(content), state->kinds_grid);

    GtkWidget *separator = gtk_separator_new(GTK_ORIENTATION_HORIZONTAL);
    gtk_box_append(GTK_BOX(content), separator);

    state->grid = gtk_grid_new();
    gtk_grid_set_column_spacing(GTK_GRID(state->grid), 12);
    gtk_grid_set_row_spacing(GTK_GRID(state->grid), 4);
    gtk_box_append(GTK_BOX(content), state->grid);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroller), content);

    state->status_label = gtk_label_new("");
    gtk_label_set_xalign(GTK_LABEL(state->status_label), 0.0f);
    gtk_widget_add_css_class(state->status_label, "igi-small");
    gtk_box_append(GTK_BOX(root), state->status_label);

    GtkWidget *buttons = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_set_halign(buttons, GTK_ALIGN_END);
    GtkWidget *reload = gtk_button_new_with_label("Reload");
    g_signal_connect(reload, "clicked", G_CALLBACK(on_settings_reload), state);
    gtk_box_append(GTK_BOX(buttons), reload);
    GtkWidget *save = gtk_button_new_with_label("Save");
    g_signal_connect(save, "clicked", G_CALLBACK(on_settings_save), state);
    gtk_box_append(GTK_BOX(buttons), save);
    GtkWidget *close = gtk_button_new_with_label("Close");
    g_signal_connect(close, "clicked", G_CALLBACK(on_settings_close), state);
    gtk_box_append(GTK_BOX(buttons), close);
    gtk_box_append(GTK_BOX(root), buttons);

    settings_load_rows(state);
    return state->window;
}
