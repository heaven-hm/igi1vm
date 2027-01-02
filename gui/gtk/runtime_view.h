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
/* 1 for the playable kind (the real game: the game's own loop runs until the
 * window is closed or the VM is stopped). */
int igi_runtime_kind_is_playable(const char *kind);

/* The section keys `kind` needs for the runtime to show it (asset/model_dir/
 * model_file for model and human, view/anim for human, weapon/ammo/mag/health
 * for hud, asset for sound and status, script for script, level for game),
 * NULL-terminated; NULL for a kind the runtime does not dispatch. */
const char *const *igi_runtime_kind_keys(const char *kind);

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

/* Fill the run's viewer `section` from the compiled image: its `kind`, the
 * `script` at the game-relative path (LOCAL:<relative_script>, left empty for
 * a `hud` run whose weapon definitions the HUD loads itself) and the `weapon`
 * the image's DefineWeaponType call declares (cleared when it declares none,
 * so no previous or ini default decides the run).  Returns 1 when the image
 * declares a weapon and writes its id into `weapon`. */
int igi_runtime_section_prepare_run(const char *ini_path, const char *section,
                                    const char *kind, const char *relative_script,
                                    const char *compiled_image, char *weapon,
                                    size_t weapon_size);

/* Prepare the run's viewer `section` for `kind`, writing the keys the kind
 * needs: the script path, the HUD weapon the compiled image declares, and the
 * per-kind identity the file names (a human skeleton and view, a sound, a
 * status message id, a model and its container, a mission level).  A value
 * the file does not name keeps the section's own value.  Returns 1 when
 * `kind` is a kind the runtime dispatches. */
int igi_runtime_section_prepare_kind(const char *ini_path, const char *section,
                                     const char *kind,
                                     const char *relative_script,
                                     const char *compiled_image,
                                     const char *file_path,
                                     const char *script_text,
                                     char *weapon, size_t weapon_size,
                                     char *summary, size_t summary_size);

#endif
