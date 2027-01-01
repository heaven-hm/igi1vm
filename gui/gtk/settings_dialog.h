/*
 * igi1vm GTK4 settings dialog: edits the igi1vm.ini file in the current
 * folder.  The file is read fresh every time the dialog opens or Reload is
 * pressed, and Save writes the edited values back to that same file.
 */
#ifndef IGI1VM_GTK_SETTINGS_DIALOG_H
#define IGI1VM_GTK_SETTINGS_DIALOG_H

#include <gtk/gtk.h>

/* Create the settings window for `parent`; the caller presents it. */
GtkWindow *igi_settings_dialog_new(GtkWindow *parent);

#endif
