/* VM Runtime viewer: the casing / shell model the weapon definition names.
 *
 * A WEAPONS/<name>/WEAPON.QVM DefineWeaponType call carries the weapon's
 * casing model key (script arg 0x1e, `WeaponType.casing` at 0x62C): the
 * dynamic model `Gun_FireHandler` ejects as a shell through `GunCasing_New`
 * (`Level_GetDynamic(..., weapon_type->casing)` -> `VirModel_Find(model)`).
 * The `casing` section shows that model the way the `model` section shows an
 * asset: the definition names the model, not the section.
 *
 *     [casing]
 *     kind       = casing
 *     weapon     = <game weapon id or model key>; left out, the weapon of the
 *                  WEAPONS/<name>/WEAPON.QVM script being run
 *     model_dir  = the resource directory holding the casing model
 *     model_file = the .mtp container that holds it
 *
 * The definition comes from the game's own `WeaponType_LoadAll` and
 * `WeaponType_Find` / `WeaponType_FindByKey` (viewer_weapon.c); the model is
 * loaded by viewer_model_init through `VirModel_Add` / `ModelFile_Load` /
 * `VirModel_Find`, so the selected model is the game's own.  The log names the
 * definition and the casing key, so an edited casing key in the shadow
 * WEAPON.QVM shows up as the selected model.
 */
#include "runtime.h"
#include "viewer.h"
#include "viewer_weapon.h"
#include "igi.h"
#include "us_guest_types.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static char g_casing_model[0x10];

static void viewer_casing_log(const char *format, ...)
{
    va_list arguments;
    va_start(arguments, format);
    fputs("viewer-casing: ", stdout);
    vfprintf(stdout, format, arguments);
    va_end(arguments);
    fputc('\n', stdout);
    fflush(stdout);
}

const char *viewer_casing_resolve(void)
{
    const ViewerConfig *config = viewer_config();
    g_casing_model[0] = '\0';
    if (!config || !config->presentation || !config->presentation->shows_casing)
        return g_casing_model;

    viewer_weapon_load_all();
    uint32_t weapon_type = 0u;
    if (config->casing_weapon && config->casing_weapon[0]) {
        weapon_type = viewer_weapon_find(config->casing_weapon);
        if (weapon_type == 0u)
            viewer_casing_log("no weapon definition for '%s' (weapon id or model key)",
                              config->casing_weapon);
    } else {
        char folder[128] = "";
        viewer_weapon_folder_from_path(config->script, folder, sizeof(folder));
        if (!folder[0])
            viewer_weapon_folder_from_shadow(folder, sizeof(folder));
        if (folder[0]) {
            weapon_type = viewer_weapon_from_folder(folder);
            if (weapon_type == 0u)
                viewer_casing_log("no weapon definition loaded for the folder '%s' being run", folder);
        } else {
            viewer_casing_log("no weapon named: the section names none and no weapon script is being run");
        }
    }
    if (weapon_type == 0u)
        return g_casing_model;

    const GuestWeaponType *type = (const GuestWeaponType *)igi_ptr((uintptr_t)weapon_type);
    memcpy(g_casing_model, type->casing, sizeof(g_casing_model));
    g_casing_model[sizeof(g_casing_model) - 1] = '\0';
    viewer_casing_log("weapon %d '%s' (%s) casing model '%s'",
                      type->id, type->displayName, type->name, g_casing_model);
    if (g_casing_model[0] == '\0')
        viewer_casing_log("weapon %d names no casing model", type->id);
    return g_casing_model;
}
