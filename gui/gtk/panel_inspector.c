/*
 * igi1vm GTK4 VM inspector panel.
 */
#include "panel_inspector.h"

#include <stdio.h>

#include "panel_common.h"

typedef struct IgiInspectorPanel {
    GtkWidget *empty_label;
    GtkWidget *content;
    GtkWidget *outcome_badge;
    GtkWidget *instructions_value;
    GtkWidget *pc_value;
    GtkWidget *sp_value;
    GtkWidget *tsp_value;
    GtkWidget *code_size_value;
    GtkWidget *stack_depth_value;
    GtkWidget *error_value;
    GtkWidget *error_pc_value;
    GtkWidget *message_value;
    GtkWidget *stack_box;
} IgiInspectorPanel;

static IgiInspectorPanel *inspector_panel_from_widget(GtkWidget *panel)
{
    if (panel == NULL)
        return NULL;
    return (IgiInspectorPanel *)g_object_get_data(G_OBJECT(panel),
                                                  "igi-inspector-panel");
}

static void inspector_set_number(GtkWidget *label, int32_t value)
{
    char text[32];
    snprintf(text, sizeof(text), "%d", (int)value);
    gtk_label_set_text(GTK_LABEL(label), text);
}

static GtkWidget *inspector_add_field(GtkGrid *grid, int row, const char *key)
{
    GtkWidget *key_label = gtk_label_new(key);
    gtk_label_set_xalign(GTK_LABEL(key_label), 0.0f);
    gtk_widget_add_css_class(key_label, "igi-key");
    gtk_grid_attach(grid, key_label, 0, row, 1, 1);

    GtkWidget *value_label = gtk_label_new("\u2014");
    gtk_label_set_xalign(GTK_LABEL(value_label), 0.0f);
    gtk_label_set_wrap(GTK_LABEL(value_label), TRUE);
    gtk_label_set_selectable(GTK_LABEL(value_label), TRUE);
    gtk_widget_set_hexpand(value_label, TRUE);
    gtk_widget_add_css_class(value_label, "igi-mono");
    gtk_grid_attach(grid, value_label, 1, row, 1, 1);
    return value_label;
}

static void inspector_clear_stack(IgiInspectorPanel *state)
{
    GtkWidget *child = NULL;
    while ((child = gtk_widget_get_first_child(state->stack_box)) != NULL)
        gtk_box_remove(GTK_BOX(state->stack_box), child);
}

static void inspector_add_stack_header(IgiInspectorPanel *state)
{
    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_widget_add_css_class(row, "igi-stack-row");

    GtkWidget *position = gtk_label_new("CELL");
    gtk_label_set_xalign(GTK_LABEL(position), 0.0f);
    gtk_widget_set_size_request(position, 64, -1);
    gtk_widget_add_css_class(position, "igi-key");

    GtkWidget *type = gtk_label_new("TYPE");
    gtk_label_set_xalign(GTK_LABEL(type), 0.0f);
    gtk_widget_set_size_request(type, 80, -1);
    gtk_widget_add_css_class(type, "igi-key");

    GtkWidget *value = gtk_label_new("VALUE");
    gtk_label_set_xalign(GTK_LABEL(value), 0.0f);
    gtk_widget_set_hexpand(value, TRUE);
    gtk_widget_add_css_class(value, "igi-key");

    gtk_box_append(GTK_BOX(row), position);
    gtk_box_append(GTK_BOX(row), type);
    gtk_box_append(GTK_BOX(row), value);
    gtk_box_append(GTK_BOX(state->stack_box), row);
}

static void inspector_set_outcome_badge(IgiInspectorPanel *state, int outcome)
{
    static const char *badges[] = { "igi-badge", "igi-badge-ok",
                                    "igi-badge-warn", "igi-badge-error" };
    for (size_t index = 0; index < G_N_ELEMENTS(badges); index++)
        gtk_widget_remove_css_class(state->outcome_badge, badges[index]);

    gtk_widget_add_css_class(state->outcome_badge, "igi-badge");
    switch (outcome) {
    case IGI_OUTCOME_STOPPED:
    case IGI_OUTCOME_LOADED:
    case IGI_OUTCOME_STEPPED:
        gtk_widget_add_css_class(state->outcome_badge, "igi-badge-ok");
        break;
    case IGI_OUTCOME_BUDGET:
        gtk_widget_add_css_class(state->outcome_badge, "igi-badge-warn");
        break;
    case IGI_OUTCOME_ERROR:
        gtk_widget_add_css_class(state->outcome_badge, "igi-badge-error");
        break;
    default:
        break;
    }
    gtk_label_set_text(GTK_LABEL(state->outcome_badge),
                       igi_outcome_name(outcome));
}

GtkWidget *igi_inspector_panel_new(void)
{
    igi_panels_install_css();

    IgiInspectorPanel *state = g_new0(IgiInspectorPanel, 1);

    GtkWidget *panel = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(panel, "igi-panel");
    gtk_widget_add_css_class(panel, "igi-inspector-panel");
    g_object_set_data_full(G_OBJECT(panel), "igi-inspector-panel", state,
                           g_free);

    GtkWidget *header = igi_panel_header_new("INSPECTOR");
    state->outcome_badge = gtk_label_new(igi_outcome_name(IGI_OUTCOME_NONE));
    gtk_widget_add_css_class(state->outcome_badge, "igi-badge");
    gtk_widget_set_valign(state->outcome_badge, GTK_ALIGN_CENTER);
    igi_panel_header_append(header, state->outcome_badge);
    gtk_box_append(GTK_BOX(panel), header);

    state->empty_label = gtk_label_new(
        "No VM session.\nOpen a .qvm from the explorer, then press Step or Run.");
    gtk_label_set_justify(GTK_LABEL(state->empty_label), GTK_JUSTIFY_CENTER);
    gtk_label_set_wrap(GTK_LABEL(state->empty_label), TRUE);
    gtk_widget_add_css_class(state->empty_label, "igi-dim");
    gtk_widget_add_css_class(state->empty_label, "igi-small");
    gtk_widget_set_vexpand(state->empty_label, TRUE);
    gtk_widget_set_valign(state->empty_label, GTK_ALIGN_CENTER);
    gtk_box_append(GTK_BOX(panel), state->empty_label);

    state->content = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_vexpand(state->content, TRUE);
    gtk_box_append(GTK_BOX(panel), state->content);

    GtkWidget *scrolled = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scrolled),
                                   GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_widget_set_vexpand(scrolled, TRUE);

    GtkWidget *body = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(body, "igi-inspector-content");

    GtkWidget *grid = gtk_grid_new();
    gtk_grid_set_column_spacing(GTK_GRID(grid), 12);
    gtk_grid_set_row_spacing(GTK_GRID(grid), 3);
    int row = 0;
    state->instructions_value = inspector_add_field(GTK_GRID(grid), row++,
                                                    "Instructions");
    state->pc_value = inspector_add_field(GTK_GRID(grid), row++, "PC");
    state->sp_value = inspector_add_field(GTK_GRID(grid), row++, "SP");
    state->tsp_value = inspector_add_field(GTK_GRID(grid), row++, "TSP");
    state->code_size_value = inspector_add_field(GTK_GRID(grid), row++,
                                                 "Code size");
    state->stack_depth_value = inspector_add_field(GTK_GRID(grid), row++,
                                                   "Stack depth");
    state->error_value = inspector_add_field(GTK_GRID(grid), row++, "Error");
    state->error_pc_value = inspector_add_field(GTK_GRID(grid), row++,
                                                "Error PC");
    state->message_value = inspector_add_field(GTK_GRID(grid), row++, "Message");
    gtk_box_append(GTK_BOX(body), grid);

    GtkWidget *stack_title = gtk_label_new("OPERAND STACK");
    gtk_label_set_xalign(GTK_LABEL(stack_title), 0.0f);
    gtk_widget_add_css_class(stack_title, "igi-section-title");
    gtk_box_append(GTK_BOX(body), stack_title);

    state->stack_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_box_append(GTK_BOX(body), state->stack_box);

    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scrolled), body);
    gtk_box_append(GTK_BOX(state->content), scrolled);

    gtk_widget_set_visible(state->content, FALSE);
    return panel;
}

void igi_inspector_panel_set_snapshot(GtkWidget *panel,
                                      const igi1vm_vm_snapshot *snapshot,
                                      int32_t instructions_executed,
                                      int outcome)
{
    IgiInspectorPanel *state = inspector_panel_from_widget(panel);
    if (state == NULL)
        return;
    if (snapshot == NULL) {
        igi_inspector_panel_clear(panel);
        return;
    }

    gtk_widget_set_visible(state->empty_label, FALSE);
    gtk_widget_set_visible(state->content, TRUE);

    inspector_set_outcome_badge(state, outcome);
    inspector_set_number(state->instructions_value, instructions_executed);
    inspector_set_number(state->pc_value, snapshot->pc);
    inspector_set_number(state->sp_value, snapshot->sp);
    inspector_set_number(state->tsp_value, snapshot->tsp);
    inspector_set_number(state->code_size_value, snapshot->code_size);
    inspector_set_number(state->stack_depth_value, snapshot->stack_depth);

    char error_text[96];
    snprintf(error_text, sizeof(error_text), "%d \u00b7 %s",
             (int)snapshot->error, igi_vm_error_name(snapshot->error));
    gtk_label_set_text(GTK_LABEL(state->error_value), error_text);
    if (snapshot->error != 0)
        gtk_widget_add_css_class(state->error_value, "igi-badge-error");
    else
        gtk_widget_remove_css_class(state->error_value, "igi-badge-error");
    inspector_set_number(state->error_pc_value, snapshot->error_pc);
    gtk_label_set_text(GTK_LABEL(state->message_value),
                       snapshot->message[0] != '\0' ? snapshot->message
                                                    : "\u2014");

    inspector_clear_stack(state);
    inspector_add_stack_header(state);
    int depth = snapshot->stack_depth;
    if (depth < 0)
        depth = 0;
    if (depth > IGI1VM_SNAPSHOT_STACK_CELLS)
        depth = IGI1VM_SNAPSHOT_STACK_CELLS;
    if (depth == 0) {
        GtkWidget *empty = gtk_label_new("Stack is empty");
        gtk_label_set_xalign(GTK_LABEL(empty), 0.0f);
        gtk_widget_add_css_class(empty, "igi-dim");
        gtk_widget_add_css_class(empty, "igi-small");
        gtk_box_append(GTK_BOX(state->stack_box), empty);
        return;
    }
    for (int index = 0; index < depth; index++) {
        int32_t type_tag = snapshot->stack_types[index];
        int32_t value = snapshot->stack_values[index];
        char value_text[64];
        igi_stack_cell_format(type_tag, value, value_text, sizeof(value_text));

        GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
        gtk_widget_add_css_class(row, "igi-stack-row");

        char position_text[32];
        if (index == 0)
            snprintf(position_text, sizeof(position_text), "TOS");
        else
            snprintf(position_text, sizeof(position_text), "TOS-%d", index);
        GtkWidget *position = gtk_label_new(position_text);
        gtk_label_set_xalign(GTK_LABEL(position), 0.0f);
        gtk_widget_set_size_request(position, 64, -1);
        gtk_widget_add_css_class(position, "igi-small");
        gtk_widget_add_css_class(position, "igi-dim");

        GtkWidget *type = gtk_label_new(igi_stack_type_name(type_tag));
        gtk_label_set_xalign(GTK_LABEL(type), 0.0f);
        gtk_widget_set_size_request(type, 80, -1);
        gtk_widget_add_css_class(type, "igi-mono");
        gtk_widget_add_css_class(type, "igi-small");

        GtkWidget *value_label = gtk_label_new(value_text);
        gtk_label_set_xalign(GTK_LABEL(value_label), 0.0f);
        gtk_label_set_selectable(GTK_LABEL(value_label), TRUE);
        gtk_widget_set_hexpand(value_label, TRUE);
        gtk_widget_add_css_class(value_label, "igi-mono");

        gtk_box_append(GTK_BOX(row), position);
        gtk_box_append(GTK_BOX(row), type);
        gtk_box_append(GTK_BOX(row), value_label);
        gtk_box_append(GTK_BOX(state->stack_box), row);
    }
}

void igi_inspector_panel_clear(GtkWidget *panel)
{
    IgiInspectorPanel *state = inspector_panel_from_widget(panel);
    if (state == NULL)
        return;
    gtk_widget_set_visible(state->content, FALSE);
    gtk_widget_set_visible(state->empty_label, TRUE);
    inspector_set_outcome_badge(state, IGI_OUTCOME_NONE);
}
