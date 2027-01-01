/*
 * igi1vm GTK4 live VM screen: the Game Runtime's frames for the running VM
 * session, refreshed while the session runs.
 */
#include "screen_panel.h"

#include <stdio.h>
#include <string.h>

#define SCREEN_PATH_CHARS 1024

typedef struct IgiScreenState {
    GtkWidget *panel;
    GtkWidget *picture;
    GtkWidget *placeholder;
    GtkWidget *status_label;
    GtkWidget *larger_button;
    GdkTexture *texture;
    char path[SCREEN_PATH_CHARS];
} IgiScreenState;

static IgiScreenState *screen_from_widget(GtkWidget *panel)
{
    if (panel == NULL)
        return NULL;
    return (IgiScreenState *)g_object_get_data(G_OBJECT(panel), "igi-screen");
}

static void screen_update_placeholder(IgiScreenState *state, const char *text)
{
    gtk_label_set_text(GTK_LABEL(state->placeholder), text);
    gtk_widget_set_visible(state->placeholder, TRUE);
    gtk_widget_set_visible(state->picture, FALSE);
    gtk_widget_set_sensitive(state->larger_button, FALSE);
}

int igi_screen_panel_show_file(GtkWidget *panel, const char *path)
{
    IgiScreenState *state = screen_from_widget(panel);
    if (state == NULL)
        return 0;
    if (path == NULL || path[0] == '\0') {
        state->path[0] = '\0';
        g_clear_object(&state->texture);
        gtk_picture_set_paintable(GTK_PICTURE(state->picture), NULL);
        screen_update_placeholder(state,
                                  "Start the VM to show the Game Runtime screen.");
        return 0;
    }
    GFile *file = g_file_new_for_path(path);
    GError *error = NULL;
    GdkTexture *texture = gdk_texture_new_from_file(file, &error);
    g_object_unref(file);
    if (texture == NULL) {
        g_clear_object(&state->texture);
        screen_update_placeholder(state, "Cannot load the runtime frame.");
        if (error != NULL)
            g_error_free(error);
        return 0;
    }
    g_clear_object(&state->texture);
    state->texture = texture;
    snprintf(state->path, sizeof(state->path), "%s", path);
    gtk_picture_set_paintable(GTK_PICTURE(state->picture), GDK_PAINTABLE(texture));
    gtk_widget_set_visible(state->placeholder, FALSE);
    gtk_widget_set_visible(state->picture, TRUE);
    gtk_widget_set_sensitive(state->larger_button, TRUE);
    return 1;
}

void igi_screen_panel_set_status(GtkWidget *panel, const char *status)
{
    IgiScreenState *state = screen_from_widget(panel);
    if (state == NULL)
        return;
    gtk_label_set_text(GTK_LABEL(state->status_label),
                       status != NULL ? status : "");
}

void igi_screen_panel_clear(GtkWidget *panel)
{
    IgiScreenState *state = screen_from_widget(panel);
    if (state == NULL)
        return;
    state->path[0] = '\0';
    g_clear_object(&state->texture);
    gtk_picture_set_paintable(GTK_PICTURE(state->picture), NULL);
    screen_update_placeholder(state,
                              "Start the VM to show the Game Runtime screen.");
    igi_screen_panel_set_status(panel, "VM: STOPPED");
}

static void on_larger_destroy(GtkWidget *window, gpointer user_data)
{
    (void)window;
    g_clear_object((GdkTexture **)user_data);
}

static void on_larger_clicked(GtkButton *button, gpointer user_data)
{
    (void)button;
    IgiScreenState *state = (IgiScreenState *)user_data;
    if (state->path[0] == '\0' || state->texture == NULL)
        return;
    GtkWidget *window = gtk_window_new();
    gtk_window_set_title(GTK_WINDOW(window), "Project IGI - VM: runtime screen");
    gtk_window_set_default_size(GTK_WINDOW(window), 960, 720);
    GtkWidget *picture = gtk_picture_new_for_paintable(GDK_PAINTABLE(state->texture));
    gtk_picture_set_can_shrink(GTK_PICTURE(picture), TRUE);
    gtk_picture_set_content_fit(GTK_PICTURE(picture), GTK_CONTENT_FIT_CONTAIN);
    gtk_window_set_child(GTK_WINDOW(window), picture);
    g_object_ref(state->texture);
    g_signal_connect(window, "destroy", G_CALLBACK(on_larger_destroy), &state->texture);
    gtk_window_present(GTK_WINDOW(window));
}

GtkWidget *igi_screen_panel_new(void)
{
    IgiScreenState *state = g_malloc0(sizeof(IgiScreenState));
    state->panel = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_margin_start(state->panel, 8);
    gtk_widget_set_margin_end(state->panel, 8);
    gtk_widget_set_margin_top(state->panel, 8);
    gtk_widget_set_margin_bottom(state->panel, 8);
    g_object_set_data_full(G_OBJECT(state->panel), "igi-screen", state, g_free);

    GtkWidget *header = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    GtkWidget *title = gtk_label_new("VM SCREEN");
    gtk_label_set_xalign(GTK_LABEL(title), 0.0f);
    gtk_widget_set_hexpand(title, TRUE);
    gtk_box_append(GTK_BOX(header), title);
    state->larger_button = gtk_button_new_with_label("Open larger");
    gtk_widget_set_sensitive(state->larger_button, FALSE);
    g_signal_connect(state->larger_button, "clicked", G_CALLBACK(on_larger_clicked),
                     state);
    gtk_box_append(GTK_BOX(header), state->larger_button);
    gtk_box_append(GTK_BOX(state->panel), header);

    state->status_label = gtk_label_new("VM: STOPPED");
    gtk_label_set_xalign(GTK_LABEL(state->status_label), 0.0f);
    gtk_label_set_ellipsize(GTK_LABEL(state->status_label), PANGO_ELLIPSIZE_MIDDLE);
    gtk_box_append(GTK_BOX(state->panel), state->status_label);

    state->picture = gtk_picture_new();
    gtk_picture_set_can_shrink(GTK_PICTURE(state->picture), TRUE);
    gtk_picture_set_content_fit(GTK_PICTURE(state->picture), GTK_CONTENT_FIT_CONTAIN);
    gtk_widget_set_vexpand(state->picture, TRUE);
    gtk_widget_set_size_request(state->picture, 200, 150);
    gtk_box_append(GTK_BOX(state->panel), state->picture);

    state->placeholder = gtk_label_new("Start the VM to show the Game Runtime screen.");
    gtk_label_set_wrap(GTK_LABEL(state->placeholder), TRUE);
    gtk_label_set_justify(GTK_LABEL(state->placeholder), GTK_JUSTIFY_CENTER);
    gtk_widget_set_vexpand(state->placeholder, TRUE);
    gtk_box_append(GTK_BOX(state->panel), state->placeholder);

    gtk_widget_set_visible(state->picture, FALSE);
    return state->panel;
}
