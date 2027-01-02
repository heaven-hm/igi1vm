/*
 * igi1vm GTK4 Game Runtime bridge: resolves the runtime section and game
 * folder from igi1vm.ini, and stages the edited script image into a shadow
 * directory so the runtime reads the edited QVM instead of the game copy.
 */
#ifndef IGI1VM_GTK_RUNTIME_VIEW_H
#define IGI1VM_GTK_RUNTIME_VIEW_H

#include <stddef.h>

/* One viewer section kind the runtime dispatches on, with the label the
 * Settings dialog lists it under. */
typedef struct IgiRuntimeKind {
    const char *kind;
    const char *label;
} IgiRuntimeKind;

/* Every section kind the runtime knows, in menu order. */
int igi_runtime_kind_count(void);
const IgiRuntimeKind *igi_runtime_kind_at(int index);
/* The catalog entry for `kind`, or NULL when the runtime does not know it. */
const IgiRuntimeKind *igi_runtime_kind_find(const char *kind);

/* The first section whose `kind` key equals `kind` (e.g. "hud"). */
int igi_runtime_find_section_kind(const char *ini_path, const char *kind,
                                  char *section, size_t section_size);

/* The section that carries `kind`, or a new `[<kind>]` (renamed when that
 * name is taken) appended with `kind = <kind>`.  Every other key and section
 * of the ini is kept.  Returns 1 and writes the section name into `section`. */
int igi_runtime_section_ensure(const char *ini_path, const char *kind,
                               char *section, size_t section_size);

/* Write `kind` into `section` (adding the key or the section when missing),
 * keeping the section's other keys and every other section of the ini. */
int igi_runtime_section_switch(const char *ini_path, const char *section,
                               const char *kind);

/* Make `section` the [runtime] active section, keeping the other keys. */
int igi_runtime_section_activate(const char *ini_path, const char *section);

/* The game folder: IGI_GAME_PATH, else [runtime] game_path with
 * ${IGI_GAME_PATH} expanded, else ~/Downloads/IGI when it exists. */
int igi_runtime_game_dir(const char *ini_path, char *directory,
                         size_t directory_size, char *message,
                         size_t message_size);

/* Point the model view of `section` at the compiled script: its model key
 * becomes the asset (or the script's base name when no key is referenced)
 * and the .mtp container beside the compiled file gives model_dir and
 * model_file.  Returns 1 when model identity values were written. */
int igi_runtime_apply_model_identity(const char *ini_path, const char *section,
                                     const char *image_path,
                                     const char *origin_path,
                                     const char *game_dir);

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
