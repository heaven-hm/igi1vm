/*
 * Safe Mode: a VM Runtime run never writes the game folder.
 *
 * On (the default), the files the user changed are copied into a temporary run
 * folder under the system temp directory, laid out like the game folder, and
 * the VM Runtime loads from there; the run folder is removed when the run
 * ends.  Off, a run loads the game folder directly.  The setting is the
 * [runtime] `safe_mode` key of igi1vm.ini.
 */
#ifndef IGI1VM_SAFE_MODE_H
#define IGI1VM_SAFE_MODE_H

#include <stddef.h>

/* "true|on|1|yes" -> 1, "false|off|0|no" -> 0, anything else -> -1.  The
 * comparison ignores surrounding spaces and ASCII case. */
int igi1vm_safe_mode_parse(const char *value);

/* The [runtime] safe_mode setting of `ini_path`; on (1) when the key or the
 * file is absent. */
int igi1vm_safe_mode_read(const char *ini_path);

/* "on" or "off". */
const char *igi1vm_safe_mode_text(int safe_mode);

/* Create a fresh per-run temp folder under the system temp directory
 * (TMPDIR/igi1vm-run-XXXXXX).  Returns 1 on success. */
int igi1vm_safe_run_folder_create(char *folder, size_t folder_size);

/* Copy every file under `changed_folder` (laid out like the game folder) into
 * `folder`, keeping the same relative layout.  Returns the number of files
 * copied, or -1 when a folder cannot be read or a file cannot be copied. */
int igi1vm_safe_run_folder_copy_tree(const char *folder,
                                     const char *changed_folder);

/* Copy `source` into `folder/<relative>`, creating the parent folders.
 * Returns 1 on success. */
int igi1vm_safe_run_folder_copy_file(const char *folder, const char *relative,
                                     const char *source);

/* Remove a run folder and everything under it.  An empty or NULL path is
 * ignored. */
void igi1vm_safe_run_folder_remove(const char *folder);

#endif
