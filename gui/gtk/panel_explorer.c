/*
 * igi1vm GTK4 file explorer panel: a directory tree backed by
 * IgiExplorerModel.  Directories sort before files, the row exposes its full
 * path as a tooltip, a directory row expands or collapses in place, and a
 * file row forwards its path to the host's open callback.
 */
#include "panel_explorer.h"

#include "panel_common.h"

typedef struct IgiExplorerPanel {
    GtkWidget *list;
    GtkWidget *root_label;
    IgiExplorerModel model;
    IgiExplorerOpenFunc on_open;
    gpointer user_data;
} IgiExplorerPanel;

static IgiExplorerPanel *explorer_panel_from_widget(GtkWidget *panel)
{
    if (panel == NULL)
        return NULL;
    return (IgiExplorerPanel *)g_object_get_data(G_OBJECT(panel),
                                                 "igi-explorer-panel");
}

static void explorer_panel_rebuild(IgiExplorerPanel *state)
{
    GtkListBox *list = GTK_LIST_BOX(state->list);
    GtkWidget *child = NULL;
    while ((child = gtk_widget_get_first_child(GTK_WIDGET(list))) != NULL)
        gtk_list_box_remove(list, child);

    if (state->model.root_path[0] == '\0') {
        gtk_label_set_text(GTK_LABEL(state->root_label), "No folder open");
        return;
    }
    gtk_label_set_text(GTK_LABEL(state->root_label), state->model.root_path);

    for (size_t index = 0; index < state->model.entry_count; index++) {
        const IgiExplorerEntry *entry = &state->model.entries[index];
        GtkWidget *row = gtk_list_box_row_new();
        gtk_widget_add_css_class(row, "igi-explorer-row");
        gtk_widget_set_tooltip_text(row, entry->path);

        GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
        gtk_widget_set_margin_start(box, 8 + entry->depth * 16);

        const char *marker_text = " ";
        if (entry->is_directory)
            marker_text = entry->expanded ? "\u25be" : "\u25b8";
        GtkWidget *marker = gtk_label_new(marker_text);
        gtk_widget_set_size_request(marker, 12, -1);
        gtk_widget_add_css_class(marker, "igi-dim");
        gtk_box_append(GTK_BOX(box), marker);

        GtkWidget *name_label = gtk_label_new(entry->name);
        gtk_label_set_xalign(GTK_LABEL(name_label), 0.0f);
        gtk_label_set_ellipsize(GTK_LABEL(name_label), PANGO_ELLIPSIZE_MIDDLE);
        gtk_widget_set_hexpand(name_label, TRUE);
        if (entry->is_directory)
            gtk_widget_add_css_class(name_label, "igi-explorer-dir");
        gtk_box_append(GTK_BOX(box), name_label);

        gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), box);
        gtk_list_box_append(list, row);
    }
}

static void explorer_panel_row_activated(GtkListBox *list, GtkListBoxRow *row,
                                         gpointer user_data)
{
    IgiExplorerPanel *state = (IgiExplorerPanel *)user_data;
    (void)list;
    int row_index = gtk_list_box_row_get_index(row);
    if (row_index < 0 ||
        (size_t)row_index >= state->model.entry_count)
        return;
    const IgiExplorerEntry *entry = &state->model.entries[row_index];
    if (entry->is_directory) {
        if (igi_explorer_model_toggle(&state->model, (size_t)row_index))
            explorer_panel_rebuild(state);
        return;
    }
    if (state->on_open != NULL)
        state->on_open(entry->path, state->user_data);
}

static void explorer_panel_refresh_clicked(GtkButton *button,
                                           gpointer user_data)
{
    (void)button;
    igi_explorer_panel_refresh(GTK_WIDGET(user_data));
}

GtkWidget *igi_explorer_panel_new(const char *root_path,
                                  IgiExplorerOpenFunc on_open,
                                  gpointer user_data)
{
    igi_panels_install_css();

    IgiExplorerPanel *state = g_new0(IgiExplorerPanel, 1);
    igi_explorer_model_init(&state->model);
    state->on_open = on_open;
    state->user_data = user_data;

    GtkWidget *panel = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(panel, "igi-panel");
    gtk_widget_add_css_class(panel, "igi-explorer-panel");
    g_object_set_data_full(G_OBJECT(panel), "igi-explorer-panel", state,
                           g_free);

    GtkWidget *header = igi_panel_header_new("EXPLORER");
    GtkWidget *refresh = gtk_button_new_with_label("Refresh");
    gtk_widget_add_css_class(refresh, "flat");
    gtk_widget_add_css_class(refresh, "igi-small");
    gtk_widget_set_valign(refresh, GTK_ALIGN_CENTER);
    g_signal_connect(refresh, "clicked",
                     G_CALLBACK(explorer_panel_refresh_clicked), panel);
    igi_panel_header_append(header, refresh);
    gtk_box_append(GTK_BOX(panel), header);

    state->root_label = gtk_label_new("No folder open");
    gtk_label_set_xalign(GTK_LABEL(state->root_label), 0.0f);
    gtk_label_set_ellipsize(GTK_LABEL(state->root_label),
                            PANGO_ELLIPSIZE_MIDDLE);
    gtk_widget_add_css_class(state->root_label, "igi-small");
    gtk_widget_add_css_class(state->root_label, "igi-dim");
    gtk_widget_add_css_class(state->root_label, "igi-explorer-root");
    gtk_widget_set_tooltip_text(state->root_label, root_path);
    gtk_box_append(GTK_BOX(panel), state->root_label);

    state->list = gtk_list_box_new();
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(state->list),
                                    GTK_SELECTION_NONE);
    gtk_list_box_set_activate_on_single_click(GTK_LIST_BOX(state->list), TRUE);
    gtk_widget_add_css_class(state->list, "igi-explorer-list");
    g_signal_connect(state->list, "row-activated",
                     G_CALLBACK(explorer_panel_row_activated), state);

    GtkWidget *empty = gtk_label_new("Folder is empty");
    gtk_widget_add_css_class(empty, "igi-dim");
    gtk_widget_add_css_class(empty, "igi-small");
    gtk_widget_set_margin_top(empty, 12);
    gtk_list_box_set_placeholder(GTK_LIST_BOX(state->list), empty);

    GtkWidget *scrolled = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scrolled),
                                   GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_widget_set_vexpand(scrolled, TRUE);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scrolled), state->list);
    gtk_box_append(GTK_BOX(panel), scrolled);

    if (root_path != NULL && root_path[0] != '\0')
        igi_explorer_model_set_root(&state->model, root_path);
    explorer_panel_rebuild(state);
    return panel;
}

void igi_explorer_panel_set_root(GtkWidget *panel, const char *root_path)
{
    IgiExplorerPanel *state = explorer_panel_from_widget(panel);
    if (state == NULL)
        return;
    igi_explorer_model_set_root(&state->model, root_path);
    gtk_widget_set_tooltip_text(state->root_label, state->model.root_path);
    explorer_panel_rebuild(state);
}

void igi_explorer_panel_refresh(GtkWidget *panel)
{
    IgiExplorerPanel *state = explorer_panel_from_widget(panel);
    if (state == NULL)
        return;
    igi_explorer_model_refresh(&state->model);
    explorer_panel_rebuild(state);
}

const IgiExplorerModel *igi_explorer_panel_model(GtkWidget *panel)
{
    IgiExplorerPanel *state = explorer_panel_from_widget(panel);
    if (state == NULL)
        return NULL;
    return &state->model;
}
