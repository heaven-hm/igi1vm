/*
 * Shared helpers for the igi1vm GTK4 panels.
 */
#include "panel_common.h"

static const char *PANEL_CSS =
    /* Panel chrome */
    ".igi-panel { min-width: 0; }\n"
    ".igi-panel-header {\n"
    "  padding: 10px 12px 8px 12px;\n"
    "  border-bottom: 1px solid rgba(128, 128, 128, 0.22);\n"
    "}\n"
    ".igi-panel-title {\n"
    "  font-size: 11px;\n"
    "  font-weight: 700;\n"
    "  letter-spacing: 0.08em;\n"
    "}\n"
    ".igi-dim { opacity: 0.62; }\n"
    ".igi-mono {\n"
    "  font-family: monospace;\n"
    "  font-size: 0.94em;\n"
    "}\n"
    ".igi-small { font-size: 11px; }\n"
    /* Explorer */
    ".igi-explorer-row { padding: 0; min-height: 26px; }\n"
    ".igi-explorer-row box { padding: 1px 6px; }\n"
    ".igi-explorer-dir { font-weight: 600; }\n"
    ".igi-explorer-root { padding: 6px 12px; }\n"
    /* Inspector */
    ".igi-section-title {\n"
    "  padding: 10px 12px 4px 12px;\n"
    "  font-size: 11px;\n"
    "  font-weight: 700;\n"
    "  letter-spacing: 0.06em;\n"
    "}\n"
    ".igi-key {\n"
    "  font-size: 11px;\n"
    "  opacity: 0.62;\n"
    "}\n"
    ".igi-inspector-content { padding: 4px 12px 12px 12px; }\n"
    ".igi-stack-row {\n"
    "  padding: 2px 0;\n"
    "  border-bottom: 1px solid rgba(128, 128, 128, 0.12);\n"
    "}\n"
    ".igi-badge {\n"
    "  padding: 1px 8px;\n"
    "  border-radius: 999px;\n"
    "  font-size: 11px;\n"
    "  font-weight: 600;\n"
    "  background: rgba(128, 128, 128, 0.18);\n"
    "}\n"
    ".igi-badge-ok { background: rgba(46, 139, 87, 0.24); }\n"
    ".igi-badge-warn { background: rgba(180, 138, 0, 0.26); }\n"
    ".igi-badge-error { background: rgba(217, 83, 79, 0.26); }\n"
    /* Opcode reference */
    ".igi-opcode-search { padding: 6px 12px 6px 12px; }\n"
    ".igi-opcode-detail {\n"
    "  padding: 8px 12px 10px 12px;\n"
    "  border-top: 1px solid rgba(128, 128, 128, 0.22);\n"
    "}\n"
    ".igi-opcode-detail-title { font-weight: 700; }\n"
    ".igi-opcode-empty { padding: 24px 12px; }\n";

void igi_panels_install_css(void)
{
    static int installed = 0;
    if (installed)
        return;
    GdkDisplay *display = gdk_display_get_default();
    if (display == NULL)
        return;
    GtkCssProvider *provider = gtk_css_provider_new();
    gtk_css_provider_load_from_string(provider, PANEL_CSS);
    gtk_style_context_add_provider_for_display(
        display, GTK_STYLE_PROVIDER(provider),
        GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(provider);
    installed = 1;
}

GtkWidget *igi_panel_header_new(const char *title)
{
    GtkWidget *header = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_add_css_class(header, "igi-panel-header");

    GtkWidget *title_label = gtk_label_new(title);
    gtk_label_set_xalign(GTK_LABEL(title_label), 0.0f);
    gtk_widget_set_hexpand(title_label, TRUE);
    gtk_widget_add_css_class(title_label, "igi-panel-title");
    gtk_box_append(GTK_BOX(header), title_label);
    return header;
}

void igi_panel_header_append(GtkWidget *header, GtkWidget *widget)
{
    gtk_box_append(GTK_BOX(header), widget);
}
