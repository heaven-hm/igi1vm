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

/* The [runtime] game_path setting: first-class GUI/CLI configuration. */

/* Is `directory` a Project I.G.I. install (IGI.EXE and the game folders)?
 * Returns 1 when it is; otherwise fills `message` with what is missing. */
int igi1vm_game_dir_valid(const char *directory, char *message,
                          size_t message_size);

/* Read one key from an ini file without replacing the loaded configuration.
 * Returns 1 when the key exists and writes its value into `value`. */
int igi1vm_settings_read_value(const char *ini_path, const char *section,
                               const char *key, char *value, size_t value_size);

/* Rewrite one key in an ini file, keeping every other line, comment and
 * section.  A missing key is added to its section; a missing section is
 * appended.  Returns 1 on success. */
int igi1vm_settings_write_value(const char *ini_path, const char *section,
                                const char *key, const char *value);

/* Validate `directory` and save it as [runtime] game_path in `ini_path`.
 * Returns 1 on success, otherwise fills `message` and changes nothing. */
int igi1vm_settings_set_game_path(const char *ini_path, const char *directory,
                                  char *message, size_t message_size);

/* The effective game folder: the [runtime] game_path setting first, then
 * IGI_GAME_PATH, then ~/Downloads/IGI.  A configured folder that is not an
 * IGI install is reported instead of silently falling back.  Returns 1 and
 * writes the folder into `directory`, or 0 with a clear `message`. */
int igi1vm_settings_resolve_game_path(const char *ini_path, char *directory,
                                      size_t directory_size, char *message,
                                      size_t message_size);

#endif
