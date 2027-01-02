/*
 * Project IGI - VM: the GTK4 virtual machine window over the public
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

/* The GUI executable path; its sibling igi1vm binary is the VM Runtime. */
void igi_gtk_window_set_program_path(IgiGtkWindow *window, const char *path);

/* Release the window; the widget is destroyed by its own close. */
void igi_gtk_window_destroy(IgiGtkWindow *window);

GtkWindow *igi_gtk_window_widget(IgiGtkWindow *window);

/* Open a .qsc/.qas source or a .qvm image into the editor.  A .mtp model pack
 * opens in the model pack panel with its model list instead. */
gboolean igi_gtk_window_open_path(IgiGtkWindow *window, const char *path);

/* Pick a model from the open model pack and draw it in the VM Runtime (the
 * same as clicking its row in the list).  Returns 1 when the pack has it. */
int igi_gtk_window_select_model(IgiGtkWindow *window, const char *name);

/* Select the Script Type by kind (e.g. "human") or label (e.g. "Human"):
 * applies it and writes the kind into the active [viewer] section.  Returns 1
 * when a script type matched. */
int igi_gtk_window_set_script_type(IgiGtkWindow *window, const char *name);

/* Apply and persist the dark/light theme. */
void igi_gtk_window_set_theme(IgiGtkWindow *window, const char *theme);
const char *igi_gtk_window_theme(IgiGtkWindow *window);

/* Append a line to the OUTPUT panel. */
void igi_gtk_window_log(IgiGtkWindow *window, const char *message);

/* Print the OUTPUT panel's lines to stdout between IGI_OUTPUT_BEGIN/END
 * markers (used by --dump-output-at checks). */
void igi_gtk_window_dump_output(IgiGtkWindow *window);

/* Run one console command as if typed into the bottom prompt. */
void igi_gtk_window_console_command(IgiGtkWindow *window, const char *command);

/* Select the VM Runtime mode: "game" (game window) or "console" (logs only). */
void igi_gtk_window_set_runtime_mode(IgiGtkWindow *window, const char *mode);
const char *igi_gtk_window_runtime_mode(IgiGtkWindow *window);

/* Column where panels (explorer, inspector, opcode reference) attach. */
GtkWidget *igi_gtk_window_panel_area(IgiGtkWindow *window);

/* Render the window's current frame to a PNG (used by --shot). */
int igi_gtk_window_save_screenshot(IgiGtkWindow *window, const char *path);

/* Write the OUTPUT panel lines to `path` (used by --output / --shot). */
int igi_gtk_window_write_output(IgiGtkWindow *window, const char *path);

/* Install the keyboard accelerators on the application. */
void igi_gtk_window_install_accelerators(GtkApplication *application);

#endif
