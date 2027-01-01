/*
 * igi1vm GTK4 VM inspector panel: the machine state after the last load,
 * step or run, plus the typed operand stack cells.
 */
#ifndef IGI1VM_GTK_PANEL_INSPECTOR_H
#define IGI1VM_GTK_PANEL_INSPECTOR_H

#include <gtk/gtk.h>

#include "panel_model.h"

GtkWidget *igi_inspector_panel_new(void);
/* Show `snapshot` (from igi1vm_vm_read_snapshot / igi1vm_vm_step / ...),
 * the session's executed instruction count and the run outcome
 * (IGI_OUTCOME_*).  Passing NULL clears the panel back to its empty state. */
void igi_inspector_panel_set_snapshot(GtkWidget *panel,
                                      const igi1vm_vm_snapshot *snapshot,
                                      int32_t instructions_executed,
                                      int outcome);
void igi_inspector_panel_clear(GtkWidget *panel);

#endif
