/*
 * igi1vm GTK4 mini screen preview: a compact thumbnail of the VM/runtime
 * screen (a captured PNG/JPG frame), refreshed on every run and openable in a
 * larger viewer.  The frame file is chosen by the user; no VM logic lives
 * here.
 */
#ifndef IGI1VM_GTK_PREVIEW_PANEL_H
#define IGI1VM_GTK_PREVIEW_PANEL_H

#include <gtk/gtk.h>

typedef void (*IgiPreviewFrameChosen)(const char *path, gpointer user_data);

GtkWidget *igi_preview_panel_new(void);

/* Show `path` as the thumbnail ("" clears it). */
void igi_preview_panel_set_frame(GtkWidget *panel, const char *path);

/* Reload the frame from disk (called after each run/session tick). */
void igi_preview_panel_refresh(GtkWidget *panel);

/* Called with the file the user picked from the Choose dialog. */
void igi_preview_panel_set_frame_handler(GtkWidget *panel,
                                         IgiPreviewFrameChosen handler,
                                         gpointer user_data);

#endif
