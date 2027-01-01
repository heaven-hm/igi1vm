/*
 * igi1vm GTK4 settings dialog: a key = value editor for igi1vm.ini.
 */
#include "settings_dialog.h"

#include <stdio.h>
#include <string.h>

#include "gtk_document.h"
#include "script_types.h"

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
    GtkWidget *path_label;
    GtkWidget *status_label;
    IgiSettingsEntry entries[IGI_GTK_INI_MAX_ROWS];
    int entry_count;
    char path[IGI_GTK_PATH_CHARS];
} IgiSettingsState;

static void settings_clear_grid(IgiSettingsState *state)
{
    GtkWidget *child = NULL;
    while ((child = gtk_widget_get_first_child(state->grid)) != NULL) {
        gtk_grid_remove(GTK_GRID(state->grid), child);
    }
    state->entry_count = 0;
}

static GtkWidget *settings_kind_dropdown(const char *current)
{
    const char *kinds[16];
    int count = igi_script_kind_count();
    if (count > 16)
        count = 16;
    for (int index = 0; index < count; index++)
        kinds[index] = igi_script_kind_at(index);
    GtkWidget *dropdown = gtk_drop_down_new_from_strings(kinds);
    int selected = 0;
    for (int index = 0; index < count; index++) {
        if (current != NULL && strcmp(kinds[index], current) == 0) {
            selected = index;
            break;
        }
    }
    gtk_drop_down_set_selected(GTK_DROP_DOWN(dropdown), (guint)selected);
    return dropdown;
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

static void settings_load_rows(IgiSettingsState *state)
{
    settings_clear_grid(state);
    igi_gtk_settings_path(state->path, sizeof(state->path));
    gtk_label_set_text(GTK_LABEL(state->path_label), state->path);

    IgiGtkIniRow rows[IGI_GTK_INI_MAX_ROWS];
    int count = igi_gtk_settings_read_rows(state->path, rows, IGI_GTK_INI_MAX_ROWS);
    if (count <= 0) {
        gtk_label_set_text(GTK_LABEL(state->status_label),
                           "No settings in igi1vm.ini yet. Save adds the section.");
        return;
    }

    char previous_section[IGI_GTK_INI_SECTION_CHARS] = "";
    int grid_row = 0;
    for (int index = 0; index < count; index++) {
        if (strcmp(rows[index].section, previous_section) != 0) {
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
            kind_item->kind_dropdown = dropdown;
            snprintf(kind_item->section, sizeof(kind_item->section), "%s",
                     rows[index].section);
            snprintf(kind_item->key, sizeof(kind_item->key), "kind");
            const char *selected_kind = current_kind;
            if (selected_kind == NULL)
                selected_kind = igi_script_kind_at(
                    (int)gtk_drop_down_get_selected(GTK_DROP_DOWN(dropdown)));
            snprintf(kind_item->original, sizeof(kind_item->original), "%s",
                     selected_kind != NULL ? selected_kind : "");
            grid_row++;
        }
        if (strcmp(rows[index].key, "kind") == 0)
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
        snprintf(item->section, sizeof(item->section), "%s", rows[index].section);
        snprintf(item->key, sizeof(item->key), "%s", rows[index].key);
        snprintf(item->original, sizeof(item->original), "%s", rows[index].value);
        grid_row++;
    }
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
        if (item->kind_dropdown != NULL) {
            int selected = (int)gtk_drop_down_get_selected(GTK_DROP_DOWN(item->kind_dropdown));
            value = igi_script_kind_at(selected);
            if (value == NULL)
                continue;
        } else {
            value = gtk_editable_get_text(GTK_EDITABLE(item->entry));
        }
        if (strcmp(value, item->original) == 0)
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
    gtk_window_set_default_size(state->window, 720, 560);
    if (parent != NULL)
        gtk_window_set_transient_for(state->window, parent);
    gtk_window_set_modal(state->window, TRUE);
    g_signal_connect(state->window, "destroy", G_CALLBACK(on_settings_window_destroy),
                     state);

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

    GtkWidget *scroller = gtk_scrolled_window_new();
    gtk_widget_set_vexpand(scroller, TRUE);
    state->grid = gtk_grid_new();
    gtk_grid_set_column_spacing(GTK_GRID(state->grid), 12);
    gtk_grid_set_row_spacing(GTK_GRID(state->grid), 4);
    gtk_widget_set_margin_start(state->grid, 4);
    gtk_widget_set_margin_end(state->grid, 4);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroller), state->grid);
    gtk_box_append(GTK_BOX(root), scroller);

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
