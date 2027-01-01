/*
 * igi1vm GTK4 opcode reference panel.
 */
#include "panel_opcodes.h"

#include <stdio.h>

#include "panel_common.h"
#include "panel_model.h"

#define IGI_OPCODE_COLUMN_COUNT 8

enum {
    IGI_OPCODE_COLUMN_CODE = 0,
    IGI_OPCODE_COLUMN_MNEMONIC,
    IGI_OPCODE_COLUMN_ENCODING,
    IGI_OPCODE_COLUMN_OPERAND,
    IGI_OPCODE_COLUMN_STACK,
    IGI_OPCODE_COLUMN_HANDLER,
    IGI_OPCODE_COLUMN_QUAKE,
    IGI_OPCODE_COLUMN_NOTES
};

typedef struct IgiOpcodePanel {
    GListStore *store;
    GtkSingleSelection *selection;
    GtkWidget *count_label;
    GtkWidget *detail_label;
    GtkWidget *search_entry;
} IgiOpcodePanel;

/* ---- List item object ------------------------------------------------- */

#define IGI_TYPE_OPCODE_ITEM (igi_opcode_item_get_type())
G_DECLARE_FINAL_TYPE(IgiOpcodeItem, igi_opcode_item, IGI, OPCODE_ITEM, GObject)

struct _IgiOpcodeItem {
    GObject parent_instance;
    const IgiOpcodeRow *row;
};

G_DEFINE_TYPE(IgiOpcodeItem, igi_opcode_item, G_TYPE_OBJECT)

static void igi_opcode_item_class_init(IgiOpcodeItemClass *klass)
{
    (void)klass;
}

static void igi_opcode_item_init(IgiOpcodeItem *item)
{
    item->row = NULL;
}

static IgiOpcodeItem *igi_opcode_item_new(const IgiOpcodeRow *row)
{
    IgiOpcodeItem *item =
        g_object_new(IGI_TYPE_OPCODE_ITEM, NULL);
    item->row = row;
    return item;
}

/* ---- Columns ---------------------------------------------------------- */

static const char *opcode_column_text(const IgiOpcodeRow *row, int column,
                                      char *code_text, size_t code_size)
{
    switch (column) {
    case IGI_OPCODE_COLUMN_CODE:
        snprintf(code_text, code_size, "0x%02X", (unsigned)row->code);
        return code_text;
    case IGI_OPCODE_COLUMN_MNEMONIC: return row->mnemonic;
    case IGI_OPCODE_COLUMN_ENCODING: return row->encoding;
    case IGI_OPCODE_COLUMN_OPERAND: return row->operand;
    case IGI_OPCODE_COLUMN_STACK: return row->stack;
    case IGI_OPCODE_COLUMN_HANDLER: return row->handler;
    case IGI_OPCODE_COLUMN_QUAKE: return row->quake;
    default: return row->notes;
    }
}

static void opcode_column_setup(GtkSignalListItemFactory *factory,
                                GtkListItem *list_item, gpointer user_data)
{
    int column = GPOINTER_TO_INT(user_data);
    (void)factory;
    GtkWidget *label = gtk_label_new("");
    gtk_label_set_xalign(GTK_LABEL(label), 0.0f);
    gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_END);
    gtk_widget_set_margin_start(label, 8);
    gtk_widget_set_margin_end(label, 8);
    if (column == IGI_OPCODE_COLUMN_CODE ||
        column == IGI_OPCODE_COLUMN_ENCODING ||
        column == IGI_OPCODE_COLUMN_HANDLER) {
        gtk_widget_add_css_class(label, "igi-mono");
        gtk_widget_add_css_class(label, "igi-small");
    }
    gtk_list_item_set_child(list_item, label);
}

static void opcode_column_bind(GtkSignalListItemFactory *factory,
                               GtkListItem *list_item, gpointer user_data)
{
    int column = GPOINTER_TO_INT(user_data);
    (void)factory;
    GtkWidget *label = gtk_list_item_get_child(list_item);
    IgiOpcodeItem *item = gtk_list_item_get_item(list_item);
    if (item == NULL || item->row == NULL) {
        gtk_label_set_text(GTK_LABEL(label), "");
        return;
    }
    char code_text[16];
    const char *text = opcode_column_text(item->row, column, code_text,
                                          sizeof(code_text));
    gtk_label_set_text(GTK_LABEL(label), text != NULL ? text : "");
}

static GtkListItemFactory *opcode_column_factory(int column)
{
    GtkListItemFactory *factory = gtk_signal_list_item_factory_new();
    g_signal_connect(factory, "setup", G_CALLBACK(opcode_column_setup),
                     GINT_TO_POINTER(column));
    g_signal_connect(factory, "bind", G_CALLBACK(opcode_column_bind),
                     GINT_TO_POINTER(column));
    return factory;
}

/* ---- Detail line ------------------------------------------------------ */

static void opcode_panel_update_detail(IgiOpcodePanel *state)
{
    IgiOpcodeItem *item = IGI_OPCODE_ITEM(
        gtk_single_selection_get_selected_item(state->selection));
    if (item == NULL || item->row == NULL) {
        gtk_label_set_text(GTK_LABEL(state->detail_label),
                           "No opcode selected.");
        return;
    }
    const IgiOpcodeRow *row = item->row;
    char detail[1024];
    snprintf(detail, sizeof(detail),
             "0x%02X  %s\n"
             "Encoding %s  \u00b7  Operand %s  \u00b7  Stack %s\n"
             "Handler %s  \u00b7  Quake III %s\n"
             "%s",
             (unsigned)row->code, row->mnemonic, row->encoding, row->operand,
             row->stack, row->handler, row->quake, row->notes);
    gtk_label_set_text(GTK_LABEL(state->detail_label), detail);
}

static void opcode_selection_changed(GObject *selection, GParamSpec *spec,
                                     gpointer user_data)
{
    (void)selection;
    (void)spec;
    opcode_panel_update_detail((IgiOpcodePanel *)user_data);
}

/* ---- Filtering -------------------------------------------------------- */

static IgiOpcodePanel *opcode_panel_from_widget(GtkWidget *panel)
{
    if (panel == NULL)
        return NULL;
    return (IgiOpcodePanel *)g_object_get_data(G_OBJECT(panel),
                                               "igi-opcode-panel");
}

static void opcode_panel_apply_filter(IgiOpcodePanel *state, const char *filter)
{
    g_list_store_remove_all(state->store);

    size_t total = 0;
    const IgiOpcodeRow *rows = igi_opcode_table(&total);
    size_t shown = 0;
    for (size_t index = 0; index < total; index++) {
        if (!igi_opcode_row_matches(&rows[index], filter))
            continue;
        IgiOpcodeItem *item = igi_opcode_item_new(&rows[index]);
        g_list_store_append(state->store, item);
        g_object_unref(item);
        shown++;
    }

    char count_text[64];
    snprintf(count_text, sizeof(count_text), "%zu of %zu opcodes", shown,
             total);
    gtk_label_set_text(GTK_LABEL(state->count_label), count_text);
    opcode_panel_update_detail(state);
}

static void opcode_search_changed(GtkSearchEntry *entry, gpointer user_data)
{
    IgiOpcodePanel *state = (IgiOpcodePanel *)user_data;
    const char *filter = gtk_editable_get_text(GTK_EDITABLE(entry));
    opcode_panel_apply_filter(state, filter);
}

/* ---- Panel ------------------------------------------------------------ */

GtkWidget *igi_opcodes_panel_new(void)
{
    igi_panels_install_css();

    IgiOpcodePanel *state = g_new0(IgiOpcodePanel, 1);

    GtkWidget *panel = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(panel, "igi-panel");
    gtk_widget_add_css_class(panel, "igi-opcodes-panel");
    g_object_set_data_full(G_OBJECT(panel), "igi-opcode-panel", state,
                           g_free);

    GtkWidget *header = igi_panel_header_new("OPCODE REFERENCE");
    state->count_label = gtk_label_new("");
    gtk_widget_add_css_class(state->count_label, "igi-small");
    gtk_widget_add_css_class(state->count_label, "igi-dim");
    gtk_widget_set_valign(state->count_label, GTK_ALIGN_CENTER);
    igi_panel_header_append(header, state->count_label);
    gtk_box_append(GTK_BOX(panel), header);

    GtkWidget *search_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(search_box, "igi-opcode-search");
    state->search_entry = gtk_search_entry_new();
    gtk_search_entry_set_placeholder_text(GTK_SEARCH_ENTRY(state->search_entry),
                                          "Filter opcodes, operands or handler addresses");
    gtk_widget_set_hexpand(state->search_entry, TRUE);
    g_signal_connect(state->search_entry, "search-changed",
                     G_CALLBACK(opcode_search_changed), state);
    gtk_box_append(GTK_BOX(search_box), state->search_entry);
    gtk_box_append(GTK_BOX(panel), search_box);

    state->store = g_list_store_new(IGI_TYPE_OPCODE_ITEM);
    state->selection = gtk_single_selection_new(G_LIST_MODEL(state->store));
    gtk_single_selection_set_autoselect(state->selection, TRUE);
    gtk_single_selection_set_can_unselect(state->selection, FALSE);
    g_signal_connect(state->selection, "notify::selected",
                     G_CALLBACK(opcode_selection_changed), state);

    GtkWidget *view = gtk_column_view_new(GTK_SELECTION_MODEL(state->selection));
    gtk_column_view_set_show_row_separators(GTK_COLUMN_VIEW(view), TRUE);
    gtk_column_view_set_show_column_separators(GTK_COLUMN_VIEW(view), TRUE);

    static const char *column_titles[IGI_OPCODE_COLUMN_COUNT] = {
        "OPCODE", "MNEMONIC", "ENCODING", "OPERAND",
        "STACK", "HANDLER", "QUAKE III", "NOTES"
    };
    static const int column_widths[IGI_OPCODE_COLUMN_COUNT] = {
        72, 108, 80, 152, 172, 248, 196, 320
    };
    for (int column = 0; column < IGI_OPCODE_COLUMN_COUNT; column++) {
        GtkListItemFactory *factory = opcode_column_factory(column);
        GtkColumnViewColumn *view_column =
            gtk_column_view_column_new(column_titles[column], factory);
        gtk_column_view_column_set_fixed_width(view_column,
                                               column_widths[column]);
        gtk_column_view_column_set_resizable(view_column, TRUE);
        if (column == IGI_OPCODE_COLUMN_NOTES)
            gtk_column_view_column_set_expand(view_column, TRUE);
        gtk_column_view_append_column(GTK_COLUMN_VIEW(view), view_column);
        g_object_unref(view_column);
        /* gtk_column_view_column_new takes ownership of the factory. */
    }

    GtkWidget *scrolled = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scrolled),
                                   GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_widget_set_vexpand(scrolled, TRUE);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scrolled), view);
    gtk_box_append(GTK_BOX(panel), scrolled);

    GtkWidget *detail_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(detail_box, "igi-opcode-detail");
    state->detail_label = gtk_label_new("");
    gtk_label_set_xalign(GTK_LABEL(state->detail_label), 0.0f);
    gtk_label_set_wrap(GTK_LABEL(state->detail_label), TRUE);
    gtk_label_set_selectable(GTK_LABEL(state->detail_label), TRUE);
    gtk_widget_add_css_class(state->detail_label, "igi-small");
    gtk_box_append(GTK_BOX(detail_box), state->detail_label);
    gtk_box_append(GTK_BOX(panel), detail_box);

    opcode_panel_apply_filter(state, "");
    return panel;
}

void igi_opcodes_panel_set_filter(GtkWidget *panel, const char *filter)
{
    IgiOpcodePanel *state = opcode_panel_from_widget(panel);
    if (state == NULL)
        return;
    gtk_editable_set_text(GTK_EDITABLE(state->search_entry),
                          filter != NULL ? filter : "");
}
