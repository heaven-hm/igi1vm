/*
 * igi1vm GTK4 opcode reference panel: the full 49-row specification table
 * from docs/vm-spec.md with live filtering and a selected-row detail line.
 */
#ifndef IGI1VM_GTK_PANEL_OPCODES_H
#define IGI1VM_GTK_PANEL_OPCODES_H

#include <gtk/gtk.h>

GtkWidget *igi_opcodes_panel_new(void);
void igi_opcodes_panel_set_filter(GtkWidget *panel, const char *filter);

#endif
