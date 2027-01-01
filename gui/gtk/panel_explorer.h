/*
 * igi1vm GTK4 file explorer panel.
 */
#ifndef IGI1VM_GTK_PANEL_EXPLORER_H
#define IGI1VM_GTK_PANEL_EXPLORER_H

#include <gtk/gtk.h>

#include "panel_model.h"

/* Called when the user clicks a file row.  The path is the model's full
 * path; `user_data` is what was passed to igi_explorer_panel_new. */
typedef void (*IgiExplorerOpenFunc)(const char *path, gpointer user_data);

GtkWidget *igi_explorer_panel_new(const char *root_path,
                                  IgiExplorerOpenFunc on_open,
                                  gpointer user_data);
void igi_explorer_panel_set_root(GtkWidget *panel, const char *root_path);
void igi_explorer_panel_refresh(GtkWidget *panel);
const IgiExplorerModel *igi_explorer_panel_model(GtkWidget *panel);

#endif
