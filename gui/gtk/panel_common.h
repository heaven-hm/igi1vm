/*
 * Shared helpers for the igi1vm GTK4 panels: the panel stylesheet and the
 * common panel header row.
 */
#ifndef IGI1VM_GTK_PANEL_COMMON_H
#define IGI1VM_GTK_PANEL_COMMON_H

#include <gtk/gtk.h>

/* Install the panel CSS on the default display.  Safe to call more than
 * once; the app (or the demo) calls it once before creating panels. */
void igi_panels_install_css(void);

/* A panel header: an uppercase title on the left, room for trailing controls
 * on the right.  Use igi_panel_header_append() to add a control. */
GtkWidget *igi_panel_header_new(const char *title);
void igi_panel_header_append(GtkWidget *header, GtkWidget *widget);

#endif
