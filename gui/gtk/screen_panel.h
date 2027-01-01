/*
 * igi1vm GTK4 live VM screen: the frames the Game Runtime draws for the
 * running VM session, refreshed while the session runs, with the VM status.
 */
#ifndef IGI1VM_GTK_SCREEN_PANEL_H
#define IGI1VM_GTK_SCREEN_PANEL_H

#include <gtk/gtk.h>

GtkWidget *igi_screen_panel_new(void);

/* Show the latest runtime frame from `path` ("" shows the placeholder). */
int igi_screen_panel_show_file(GtkWidget *panel, const char *path);

/* Show the VM / runtime status line above the picture. */
void igi_screen_panel_set_status(GtkWidget *panel, const char *status);

/* Drop the shown frame and status (VM reset). */
void igi_screen_panel_clear(GtkWidget *panel);

#endif
