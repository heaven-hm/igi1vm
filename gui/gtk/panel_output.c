/*
 * igi1vm GTK4 output panel: a read-only, colour-tagged message log backed by
 * IgiOutputLog.  Each line carries its sequence number so a message stays
 * referable after the level tag colour alone would not identify it.
 */
#include "panel_output.h"

#include "panel_common.h"

typedef struct IgiOutputPanel {
    GtkWidget *view;
    GtkTextBuffer *buffer;
    GtkTextTag *level_tags[4];
    IgiOutputLog log;
} IgiOutputPanel;

static IgiOutputPanel *output_panel_from_widget(GtkWidget *panel)
{
    if (panel == NULL)
        return NULL;
    return (IgiOutputPanel *)g_object_get_data(G_OBJECT(panel),
                                               "igi-output-panel");
}

static void output_panel_scroll_to_end(IgiOutputPanel *state)
{
    GtkTextIter end;
    gtk_text_buffer_get_end_iter(state->buffer, &end);
    GtkTextMark *mark = gtk_text_buffer_get_mark(state->buffer, "output-end");
    if (mark == NULL)
        mark = gtk_text_buffer_create_mark(state->buffer, "output-end", &end,
                                           FALSE);
    else
        gtk_text_buffer_move_mark(state->buffer, mark, &end);
    gtk_text_view_scroll_to_mark(GTK_TEXT_VIEW(state->view), mark, 0.0, FALSE,
                                 0.0, 0.0);
}

static void output_panel_append_line(IgiOutputPanel *state,
                                     const IgiOutputEntry *entry)
{
    char line[IGI_OUTPUT_TEXT_CHARS + 32];
    int length = snprintf(line, sizeof(line), "#%04llu  %s\n",
                          (unsigned long long)entry->sequence, entry->text);
    if (length < 0)
        return;
    GtkTextIter end;
    gtk_text_buffer_get_end_iter(state->buffer, &end);
    int tag_index = (int)entry->level;
    if (tag_index < 0 || tag_index > 3)
        tag_index = 0;
    if (state->level_tags[tag_index] != NULL)
        gtk_text_buffer_insert_with_tags(state->buffer, &end, line, length,
                                         state->level_tags[tag_index], NULL);
    else
        gtk_text_buffer_insert(state->buffer, &end, line, length);
    output_panel_scroll_to_end(state);
}

static void output_panel_clear_clicked(GtkButton *button, gpointer user_data)
{
    (void)button;
    igi_output_panel_clear(GTK_WIDGET(user_data));
}

GtkWidget *igi_output_panel_new(void)
{
    igi_panels_install_css();

    IgiOutputPanel *state = g_new0(IgiOutputPanel, 1);
    igi_output_log_init(&state->log);

    GtkWidget *panel = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(panel, "igi-panel");
    gtk_widget_add_css_class(panel, "igi-output-panel");
    g_object_set_data_full(G_OBJECT(panel), "igi-output-panel", state, g_free);

    GtkWidget *header = igi_panel_header_new("OUTPUT");
    GtkWidget *clear = gtk_button_new_with_label("Clear");
    gtk_widget_add_css_class(clear, "flat");
    gtk_widget_add_css_class(clear, "igi-small");
    gtk_widget_set_valign(clear, GTK_ALIGN_CENTER);
    g_signal_connect(clear, "clicked", G_CALLBACK(output_panel_clear_clicked),
                     panel);
    igi_panel_header_append(header, clear);
    gtk_box_append(GTK_BOX(panel), header);

    state->view = gtk_text_view_new();
    gtk_text_view_set_editable(GTK_TEXT_VIEW(state->view), FALSE);
    gtk_text_view_set_cursor_visible(GTK_TEXT_VIEW(state->view), FALSE);
    gtk_text_view_set_monospace(GTK_TEXT_VIEW(state->view), TRUE);
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(state->view), GTK_WRAP_WORD_CHAR);
    gtk_text_view_set_left_margin(GTK_TEXT_VIEW(state->view), 12);
    gtk_text_view_set_right_margin(GTK_TEXT_VIEW(state->view), 12);
    gtk_text_view_set_top_margin(GTK_TEXT_VIEW(state->view), 8);
    gtk_text_view_set_bottom_margin(GTK_TEXT_VIEW(state->view), 8);
    gtk_widget_set_vexpand(state->view, TRUE);
    state->buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(state->view));

    static const char *level_colours[4] = {
        NULL, "#2e8b57", "#b58a00", "#d9534f"
    };
    static const char *level_names[4] = {
        "output-info", "output-success", "output-warn", "output-error"
    };
    for (int index = 0; index < 4; index++) {
        state->level_tags[index] = NULL;
        if (level_colours[index] == NULL)
            continue;
        GdkRGBA colour;
        if (gdk_rgba_parse(&colour, level_colours[index])) {
            state->level_tags[index] =
                gtk_text_buffer_create_tag(state->buffer, level_names[index],
                                           "foreground-rgba", &colour, NULL);
        }
    }

    GtkWidget *scrolled = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scrolled),
                                   GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scrolled), state->view);
    gtk_box_append(GTK_BOX(panel), scrolled);

    return panel;
}

void igi_output_panel_append(GtkWidget *panel, IgiOutputLevel level,
                             const char *text)
{
    IgiOutputPanel *state = output_panel_from_widget(panel);
    if (state == NULL || text == NULL)
        return;
    size_t before = state->log.count;
    igi_output_log_append(&state->log, level, text);
    if (before == IGI_OUTPUT_MAX_ENTRIES) {
        /* The oldest line was dropped from the fixed log; keep the view in
         * step by removing its first line as well. */
        GtkTextIter line_start;
        GtkTextIter line_end;
        gtk_text_buffer_get_start_iter(state->buffer, &line_start);
        line_end = line_start;
        if (gtk_text_iter_forward_line(&line_end))
            gtk_text_buffer_delete(state->buffer, &line_start, &line_end);
    }
    if (state->log.count > 0)
        output_panel_append_line(state, &state->log.entries[state->log.count - 1]);
}

void igi_output_panel_clear(GtkWidget *panel)
{
    IgiOutputPanel *state = output_panel_from_widget(panel);
    if (state == NULL)
        return;
    igi_output_log_clear(&state->log);
    gtk_text_buffer_set_text(state->buffer, "", 0);
}

const IgiOutputLog *igi_output_panel_log(GtkWidget *panel)
{
    IgiOutputPanel *state = output_panel_from_widget(panel);
    if (state == NULL)
        return NULL;
    return &state->log;
}
