/*
 * igi1vm GTK4 VM Runtime bridge: resolves the runtime section and game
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

/* 1 for kinds that run as a live session without a frame/time budget (the
 * playable game mode), 0 for captured viewer frames. */
int igi_runtime_kind_is_playable(const char *kind);

/* The frame budget a captured viewer run needs for its thing to be on the
 * last frame: the status message fades in and wraps its text over the first
 * frames of the game's status screen, while the other kinds draw on the first
 * frame. */
int igi_runtime_viewer_frames_for_kind(const char *kind);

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

/* Safe Mode: the [runtime] safe_mode setting of igi1vm.ini, on when the key
 * is absent.  On, a run copies the changed files into a temporary run folder
 * and the VM Runtime loads from there; off, it loads the game folder. */
int igi_runtime_safe_mode(const char *ini_path);
int igi_runtime_set_safe_mode(const char *ini_path, int safe_mode);

/* Remove a staged shadow / temporary run folder and everything under it. */
void igi_runtime_remove_shadow(const char *directory);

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

/* The first string / numeric argument of `call(...)` in a script's text (for
 * example DefineSound("ak47_loop", ...) -> "ak47_loop"). */
int igi_runtime_string_argument_from_script(const char *script_text,
                                            const char *call, char *value,
                                            size_t value_size);
int igi_runtime_number_argument_from_script(const char *script_text,
                                            const char *call, char *value,
                                            size_t value_size);

/* The identity a model pack (.mtp container or .res resource) carries: the
 * model it names, its directory and its container name, all from the file. */
int igi_runtime_model_pack_identity(const char *file_path,
                                    const char *relative_path, char *asset,
                                    size_t asset_size, char *model_dir,
                                    size_t model_dir_size, char *model_file,
                                    size_t model_file_size);

/* Every model name in a .mtp model pack's MODS chunk, copied into `names`
 * (each slot `stride` bytes).  Returns the count, or -1 when the file is not a
 * .mtp pack. */
int igi_runtime_model_pack_models(const char *file_path, char *names,
                                  size_t stride, int max_models);

/* The pack's path inside `game_dir` ("MISSIONS/location0/COMMON/x.mtp"), or
 * 0 when the pack is not under that folder. */
int igi_runtime_pack_relative(const char *game_dir, const char *pack_path,
                              char *relative, size_t relative_size);

/* The game folder holding `pack_path` (the closest ancestor with a MISSIONS
 * folder or the retail IGI.EXE) and the pack's relative path inside it.  This
 * is how a pack opened from a scratch copy of the game runs against that
 * copy's files.  Returns 1 when the folder was found. */
int igi_runtime_model_pack_game(const char *pack_path, char *game_dir,
                                size_t game_dir_size, char *relative,
                                size_t relative_size);

/* Write the model run section for a pack and the model picked from its list:
 * kind=model, asset, model_dir and model_file from the pack path, and the
 * other kinds' keys cleared.  Returns 1 on success. */
int igi_runtime_model_pack_select(const char *ini_path, const char *section,
                                  const char *file_path,
                                  const char *relative_path,
                                  const char *model_name);

/* Fill the run's viewer `section` identity from the file it runs for kinds
 * beyond the weapon definition: a sound script's first DefineSound asset, a
 * model pack's first model and container, a mission's DefineMission level.
 * Every identity key the file does not supply (asset, model_dir, model_file,
 * level) is cleared, so no previous run or ini default decides the run. */
int igi_runtime_section_prepare_identity(const char *ini_path,
                                         const char *section, const char *kind,
                                         const char *relative_script,
                                         const char *file_path,
                                         const char *script_text, char *summary,
                                         size_t summary_size);

#endif
