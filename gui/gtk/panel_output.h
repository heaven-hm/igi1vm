/*
 * igi1vm GTK4 output panel: the levelled toolchain message log.
 */
#ifndef IGI1VM_GTK_PANEL_OUTPUT_H
#define IGI1VM_GTK_PANEL_OUTPUT_H

#include <gtk/gtk.h>

#include "panel_model.h"

GtkWidget *igi_output_panel_new(void);
void igi_output_panel_append(GtkWidget *panel, IgiOutputLevel level,
                             const char *text);
void igi_output_panel_clear(GtkWidget *panel);
const IgiOutputLog *igi_output_panel_log(GtkWidget *panel);

#endif
