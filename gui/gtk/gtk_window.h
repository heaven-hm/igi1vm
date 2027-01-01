/*
 * igi1vm GTK4 editor window: a GtkSourceView source editor over the public
 * igi1vm C API.  The window owns the document, the QSC/QVM toolchain actions,
 * the find/replace bar, the status bar and the OUTPUT log; an optional panel
 * column is exposed for the explorer / inspector / opcode panels.
 */
#ifndef IGI1VM_GTK_WINDOW_H
#define IGI1VM_GTK_WINDOW_H

#include <gtk/gtk.h>

typedef struct IgiGtkWindow IgiGtkWindow;

/* Create the window and its actions on the given application. */
IgiGtkWindow *igi_gtk_window_new(GtkApplication *application);

/* Release the window; the widget is destroyed by its own close. */
void igi_gtk_window_destroy(IgiGtkWindow *window);

GtkWindow *igi_gtk_window_widget(IgiGtkWindow *window);

/* Open a .qsc/.qas source or a .qvm image into the editor. */
gboolean igi_gtk_window_open_path(IgiGtkWindow *window, const char *path);

/* Apply and persist the dark/light theme. */
void igi_gtk_window_set_theme(IgiGtkWindow *window, const char *theme);
const char *igi_gtk_window_theme(IgiGtkWindow *window);

/* Append a line to the OUTPUT panel. */
void igi_gtk_window_log(IgiGtkWindow *window, const char *message);

/* Column where panels (explorer, inspector, opcode reference) attach. */
GtkWidget *igi_gtk_window_panel_area(IgiGtkWindow *window);

/* Render the window's current frame to a PNG (used by --shot). */
int igi_gtk_window_save_screenshot(IgiGtkWindow *window, const char *path);

/* Write the OUTPUT panel lines to `path` (used by --output / --shot). */
int igi_gtk_window_write_output(IgiGtkWindow *window, const char *path);

/* Install the keyboard accelerators on the application. */
void igi_gtk_window_install_accelerators(GtkApplication *application);

#endif
