/*
 * Single-file runtime configuration: igi1vm.ini.
 *
 * One section per environment/subsystem (weapon, player, ui, ...).  Every
 * section carries the script it drives, the VM mode it runs in and a short
 * description, so the same file drives both the CLI configuration
 * (`igi1vm -r --section <name>`) and the per-section test runs.
 */
#ifndef IGI1VM_INI_H
#define IGI1VM_INI_H

#include <stddef.h>

/* Load a configuration file.  Returns 1 on success, 0 when the file cannot be
 * read.  Loading a second file replaces the first. */
int igi1vm_ini_load(const char *path);

/* Value of `key` in `section`, or NULL.  Later assignments win. */
const char *igi1vm_ini_get(const char *section, const char *key);

/* Does the file define `section`? */
int igi1vm_ini_has_section(const char *section);

/* Path of the loaded file, or "". */
const char *igi1vm_ini_path(void);

/* Section names in file order, for --list-sections. */
int igi1vm_ini_section_count(void);
const char *igi1vm_ini_section_name(int index);

/* Expand ${NAME} references from the environment.  `game_path` from the
 * [runtime] section backs ${IGI_GAME_PATH} when the environment leaves it
 * unset.  Returns `buffer`. */
char *igi1vm_ini_expand(const char *value, const char *game_path, char *buffer,
                        size_t size);

/* Rewrite `key = value` under `section`, keeping every other line, comment
 * and section untouched; a missing key is added to its section and a missing
 * section is appended. */
int igi1vm_ini_write_value(const char *path, const char *section,
                           const char *key, const char *value);

#endif
