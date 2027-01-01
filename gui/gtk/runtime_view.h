/*
 * igi1vm GTK4 Game Runtime bridge: resolves the runtime section and game
 * folder from igi1vm.ini, and stages the edited script image into a shadow
 * directory so the runtime reads the edited QVM instead of the game copy.
 */
#ifndef IGI1VM_GTK_RUNTIME_VIEW_H
#define IGI1VM_GTK_RUNTIME_VIEW_H

#include <stddef.h>

/* The first section whose `kind` key equals `kind` (e.g. "hud"). */
int igi_runtime_find_section_kind(const char *ini_path, const char *kind,
                                  char *section, size_t section_size);

/* The game folder: IGI_GAME_PATH, else [runtime] game_path with
 * ${IGI_GAME_PATH} expanded, else ~/Downloads/IGI when it exists. */
int igi_runtime_game_dir(const char *ini_path, char *directory,
                         size_t directory_size, char *message,
                         size_t message_size);

/* Create a fresh scratch shadow directory (TMPDIR/igi1vm-shadow-XXXXXX). */
int igi_runtime_make_shadow(char *directory, size_t directory_size);

/* Copy `compiled_image` to `shadow_dir/<origin relative to game_dir>` (a
 * .qsc/.qas origin maps to its .qvm name).  Returns 1 on success and writes
 * the relative path into `relative`. */
int igi_runtime_prepare_shadow(const char *game_dir, const char *origin_path,
                               const char *compiled_image,
                               const char *shadow_dir, char *relative,
                               size_t relative_size, char *message,
                               size_t message_size);

#endif
