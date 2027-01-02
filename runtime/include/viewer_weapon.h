/* VM Runtime viewer: the weapon definition a section selects.
 *
 * Both weapon kinds read the game's own weapon definitions:
 *
 *   hud     shows the definition's name, icon and magazine in the HUD
 *   casing  draws the definition's casing / shell model
 *   weapon  plays the definition's own sounds (fire/loop and end)
 *
 * The definition is the one `WeaponType_LoadAll` loaded, so the weapon script
 * the run shadows (WEAPONS/<name>/WEAPON.QVM) is the definition that decides
 * what the run shows and plays.  The section names the weapon by game id
 * (`WeaponType_Find`) or model key (`WeaponType_FindByKey`); a section that
 * names none takes the definition of the WEAPONS/<name> script the run names,
 * or the weapon script staged in the shadow directory.
 */
#ifndef IGI_VIEWER_WEAPON_H
#define IGI_VIEWER_WEAPON_H

#include <stddef.h>
#include <stdint.h>

/* WeaponType_LoadAll: read every WEAPONS/<name>/WEAPON.QVM definition (the
 * menu flow loads them; a level-less viewer run has no flow). */
void viewer_weapon_load_all(void);

/* One recovered native through the guest call path (the viewer's own dispatch:
 * an active C11 native and a recompiled guest body both work). */
uint32_t viewer_weapon_call(const char *symbol_name, int argument_count,
                            const uint32_t *arguments);

/* The weapon definition named by `weapon_name`: a numeric value is the game
 * weapon id (`WeaponType_Find`), anything else the weapon's model key
 * (`WeaponType_FindByKey`).  0 = no loaded definition matches. */
uint32_t viewer_weapon_find(const char *weapon_name);

/* The WEAPONS/<name> folder of a script path ("" when the path names no weapon
 * script). */
void viewer_weapon_folder_from_path(const char *script_path, char *folder, size_t folder_size);

/* The WEAPONS/<name> folder of the weapon script staged in the shadow
 * directory ("" when the shadow holds none). */
void viewer_weapon_folder_from_shadow(char *folder, size_t folder_size);

/* The loaded weapon definition a folder names: its DefineWeaponType registers
 * `name = "WEAPON_ID_<folder>"`.  0 = none loaded. */
uint32_t viewer_weapon_from_folder(const char *folder);

#endif
