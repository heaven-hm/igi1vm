/*
 * Menu bar, keyboard shortcuts and the CLI-parity actions of the GTK4 front
 * end.  Every action the `igi1vm` command line offers is available from the
 * menu and through a `win.<name>` GAlias:
 *
 *   File  Open (Ctrl+O), Save (Ctrl+S), Save As (Ctrl+Shift+S),
 *         Assemble / Compile (Ctrl+B), Decompile to QAS (Ctrl+D),
 *         Decompile to QSC (Ctrl+Shift+D), Quit (Ctrl+Q)
 *   View  Dark Theme (Ctrl+T), Byte Offsets in Disassembly, Clear Output
 *   VM    Run (F5), Step (F6), Reset (F7), Inspect Image (Ctrl+I),
 *         List Sections (Ctrl+L)
 *   Help  Version / About (F1)
 */
#ifndef IGI1VM_GTK_ACTIONS_H
#define IGI1VM_GTK_ACTIONS_H

#include <gtk/gtk.h>

/* Prepare the application before g_application_run: register the CLI-parity
 * `--version` option and the handler for file arguments
 * (`igi1vm-gui script.qsc`), matching `igi1vm -v` and
 * `igi1vm -i <file>`.  Requires G_APPLICATION_HANDLES_OPEN for the file
 * argument to reach the application. */
void gtk_actions_prepare(GtkApplication *application);

/* Register the actions on `window`, install their accelerators on
 * `application`, and insert the menu bar at the top of the window.  Returns
 * the menu bar widget. */
GtkWidget *gtk_actions_install(GtkApplication *application,
                               GtkApplicationWindow *window);

/* Open a .qsc/.qas source or a .qvm image by path: a .qvm is decompiled into
 * the editor, a source is loaded as text.  Used by File -> Open, the explorer
 * list and the command line argument. */
void gtk_actions_open_path(const char *path);

#endif
