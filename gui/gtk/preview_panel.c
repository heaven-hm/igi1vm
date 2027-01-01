/*
 * igi1vm GTK4 mini screen preview panel.
 */
#include "preview_panel.h"

#include <stdio.h>
#include <string.h>

#define PREVIEW_PATH_CHARS 1024

typedef struct IgiPreviewState {
    GtkWidget *panel;
    GtkWidget *picture;
    GtkWidget *placeholder;
    GtkWidget *path_label;
    GdkTexture *texture;
    char path[PREVIEW_PATH_CHARS];
    IgiPreviewFrameChosen frame_handler;
    gpointer frame_user_data;
} IgiPreviewState;

static IgiPreviewState *preview_from_widget(GtkWidget *panel)
{
    if (panel == NULL)
        return NULL;
    return (IgiPreviewState *)g_object_get_data(G_OBJECT(panel), "igi-preview");
}

static void preview_update_placeholder(IgiPreviewState *state, const char *text)
{
    gtk_label_set_text(GTK_LABEL(state->placeholder), text);
    gtk_widget_set_visible(state->placeholder, TRUE);
    gtk_widget_set_visible(state->picture, FALSE);
}

void igi_preview_panel_refresh(GtkWidget *panel)
{
    IgiPreviewState *state = preview_from_widget(panel);
    if (state == NULL)
        return;
    g_clear_object(&state->texture);
    if (state->path[0] == '\0') {
        preview_update_placeholder(state,
                                   "No frame selected.\nChoose a PNG/JPG capture to show it here.");
        gtk_label_set_text(GTK_LABEL(state->path_label), "no frame");
        return;
    }
    GFile *file = g_file_new_for_path(state->path);
    GError *error = NULL;
    GdkTexture *texture = gdk_texture_new_from_file(file, &error);
    g_object_unref(file);
    if (texture == NULL) {
        preview_update_placeholder(state, "Cannot load the frame image.");
        gtk_label_set_text(GTK_LABEL(state->path_label), state->path);
        if (error != NULL)
            g_error_free(error);
        return;
    }
    state->texture = texture;
    gtk_picture_set_paintable(GTK_PICTURE(state->picture), GDK_PAINTABLE(texture));
    gtk_widget_set_visible(state->placeholder, FALSE);
    gtk_widget_set_visible(state->picture, TRUE);
    gtk_label_set_text(GTK_LABEL(state->path_label), state->path);
}

void igi_preview_panel_set_frame(GtkWidget *panel, const char *path)
{
    IgiPreviewState *state = preview_from_widget(panel);
    if (state == NULL)
        return;
    snprintf(state->path, sizeof(state->path), "%s", path != NULL ? path : "");
    igi_preview_panel_refresh(panel);
}

void igi_preview_panel_set_frame_handler(GtkWidget *panel,
                                         IgiPreviewFrameChosen handler,
                                         gpointer user_data)
{
    IgiPreviewState *state = preview_from_widget(panel);
    if (state == NULL)
        return;
    state->frame_handler = handler;
    state->frame_user_data = user_data;
}

static void on_choose_finished(GObject *source, GAsyncResult *result,
                               gpointer user_data)
{
    IgiPreviewState *state = (IgiPreviewState *)user_data;
    GError *error = NULL;
    GFile *file = gtk_file_dialog_open_finish(GTK_FILE_DIALOG(source), result, &error);
    if (file == NULL) {
        if (error != NULL)
            g_error_free(error);
        return;
    }
    char *path = g_file_get_path(file);
    if (path != NULL) {
        igi_preview_panel_set_frame(state->panel, path);
        if (state->frame_handler != NULL)
            state->frame_handler(path, state->frame_user_data);
    }
    g_free(path);
    g_object_unref(file);
}

static void on_choose_clicked(GtkButton *button, gpointer user_data)
{
    (void)button;
    IgiPreviewState *state = (IgiPreviewState *)user_data;
    GtkFileDialog *dialog = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dialog, "Choose a captured frame (PNG/JPG)");
    GtkFileFilter *images = gtk_file_filter_new();
    gtk_file_filter_set_name(images, "Images (PNG, JPG)");
    gtk_file_filter_add_pattern(images, "*.png");
    gtk_file_filter_add_pattern(images, "*.PNG");
    gtk_file_filter_add_pattern(images, "*.jpg");
    gtk_file_filter_add_pattern(images, "*.JPG");
    gtk_file_filter_add_pattern(images, "*.jpeg");
    GtkFileFilter *all_files = gtk_file_filter_new();
    gtk_file_filter_set_name(all_files, "All files");
    gtk_file_filter_add_pattern(all_files, "*");
    GListStore *filters = g_list_store_new(GTK_TYPE_FILE_FILTER);
    g_list_store_append(filters, images);
    g_list_store_append(filters, all_files);
    gtk_file_dialog_set_filters(dialog, G_LIST_MODEL(filters));
    GtkRoot *root = gtk_widget_get_root(state->panel);
    gtk_file_dialog_open(dialog, GTK_IS_WINDOW(root) ? GTK_WINDOW(root) : NULL,
                         NULL, on_choose_finished, state);
    g_object_unref(filters);
    g_object_unref(images);
    g_object_unref(all_files);
    g_object_unref(dialog);
}

static void on_larger_destroy(GtkWidget *window, gpointer user_data)
{
    (void)window;
    g_clear_object((GdkTexture **)user_data);
}

static void on_larger_clicked(GtkButton *button, gpointer user_data)
{
    (void)button;
    IgiPreviewState *state = (IgiPreviewState *)user_data;
    if (state->path[0] == '\0') {
        preview_update_placeholder(state, "Choose a frame before opening it larger.");
        return;
    }
    GFile *file = g_file_new_for_path(state->path);
    GError *error = NULL;
    GdkTexture *texture = gdk_texture_new_from_file(file, &error);
    g_object_unref(file);
    if (texture == NULL) {
        preview_update_placeholder(state, "Cannot load the frame image.");
        if (error != NULL)
            g_error_free(error);
        return;
    }
    GtkWidget *viewer = gtk_window_new();
    gtk_window_set_title(GTK_WINDOW(viewer), "VM screen");
    gtk_window_set_default_size(GTK_WINDOW(viewer), 960, 600);
    GtkRoot *root = gtk_widget_get_root(state->panel);
    if (GTK_IS_WINDOW(root))
        gtk_window_set_transient_for(GTK_WINDOW(viewer), GTK_WINDOW(root));
    GtkWidget *picture = gtk_picture_new_for_paintable(GDK_PAINTABLE(texture));
    gtk_picture_set_content_fit(GTK_PICTURE(picture), GTK_CONTENT_FIT_CONTAIN);
    gtk_picture_set_can_shrink(GTK_PICTURE(picture), TRUE);
    gtk_window_set_child(GTK_WINDOW(viewer), picture);
    g_object_unref(texture);
    gtk_window_present(GTK_WINDOW(viewer));
}

GtkWidget *igi_preview_panel_new(void)
{
    IgiPreviewState *state = g_new0(IgiPreviewState, 1);
    GtkWidget *panel = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_margin_start(panel, 8);
    gtk_widget_set_margin_end(panel, 8);
    gtk_widget_set_margin_top(panel, 8);
    gtk_widget_set_margin_bottom(panel, 8);
    state->panel = panel;
    g_object_set_data_full(G_OBJECT(panel), "igi-preview", state, g_free);

    state->picture = gtk_picture_new();
    gtk_picture_set_content_fit(GTK_PICTURE(state->picture), GTK_CONTENT_FIT_CONTAIN);
    gtk_picture_set_can_shrink(GTK_PICTURE(state->picture), TRUE);
    gtk_widget_set_size_request(state->picture, 280, 160);
    gtk_widget_set_vexpand(state->picture, TRUE);
    gtk_box_append(GTK_BOX(panel), state->picture);

    state->placeholder = gtk_label_new("No frame selected.");
    gtk_label_set_wrap(GTK_LABEL(state->placeholder), TRUE);
    gtk_label_set_justify(GTK_LABEL(state->placeholder), GTK_JUSTIFY_CENTER);
    gtk_widget_add_css_class(state->placeholder, "igi-dim");
    gtk_box_append(GTK_BOX(panel), state->placeholder);

    state->path_label = gtk_label_new("no frame");
    gtk_label_set_ellipsize(GTK_LABEL(state->path_label), PANGO_ELLIPSIZE_MIDDLE);
    gtk_label_set_xalign(GTK_LABEL(state->path_label), 0.0f);
    gtk_widget_add_css_class(state->path_label, "igi-small");
    gtk_widget_add_css_class(state->path_label, "igi-dim");
    gtk_box_append(GTK_BOX(panel), state->path_label);

    GtkWidget *buttons = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    GtkWidget *choose = gtk_button_new_with_label("Choose frame...");
    g_signal_connect(choose, "clicked", G_CALLBACK(on_choose_clicked), state);
    gtk_box_append(GTK_BOX(buttons), choose);
    GtkWidget *larger = gtk_button_new_with_label("Open larger");
    g_signal_connect(larger, "clicked", G_CALLBACK(on_larger_clicked), state);
    gtk_box_append(GTK_BOX(buttons), larger);
    gtk_box_append(GTK_BOX(panel), buttons);

    igi_preview_panel_refresh(panel);
    return panel;
}
