/*
 * igi1vm GTK4 GUI accessors: the editor and output buffers, the open paths
 * and the status line, shared between the window shell (gui/gtk_app.c) and
 * the menu/action layer (gui/gtk_actions.c).
 */
#ifndef IGI1VM_GUI_GTK_APP_H
#define IGI1VM_GUI_GTK_APP_H

#include <gtk/gtk.h>

/* The GtkSourceBuffer behind the editor. */
GtkTextBuffer *gtk_app_editor_buffer(void);

/* The OUTPUT view's buffer. */
GtkTextBuffer *gtk_app_output_buffer(void);

/* The source file open in the editor ("" when none). */
const char *gtk_app_source_path(void);

/* The QVM image last opened or assembled ("" when none). */
const char *gtk_app_qvm_path(void);

/* Set the source and image paths; NULL leaves a path unchanged. */
void gtk_app_set_paths(const char *source_path, const char *qvm_path);

/* Replace the status bar line. */
void gtk_app_set_status(const char *text);

/* Append one line to the OUTPUT panel. */
void gtk_app_log(const char *message);

#endif
