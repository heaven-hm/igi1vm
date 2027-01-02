/*
 * Project IGI - VM: script categories, automatic detection and runtime kinds.
 */
#include "script_types.h"

#include <ctype.h>
#include <string.h>

static const IgiScriptType script_types[] = {
    { "Weapon", "hud", "HUD view (weapon, ammo, health)" },
    { "Sound", "sound", "Sound view (no HUD)" },
    { "AI", "script", "Script view (AI asset)" },
    { "Model", "model", "3D view with free camera, no HUD" },
    { "Human", "human", "3PP/1PP human model view" },
    { "HUD", "hud", "HUD view (weapon/health)" },
    { "Map/Level", "map", "Map/level 3D view" },
    { "Config", "script", "Config script view" },
    { "Game", "game", "Playable mode (level boot)" },
    { "Script/misc", "script", "Script view" },
};

static const char *const script_kinds[] = {
    "model", "hud", "human", "sound", "script", "map", "game", "status",
};

int igi_script_type_count(void)
{
    return (int)(sizeof(script_types) / sizeof(script_types[0]));
}

const IgiScriptType *igi_script_type_at(int index)
{
    if (index < 0 || index >= igi_script_type_count())
        return NULL;
    return &script_types[index];
}

int igi_script_kind_count(void)
{
    return (int)(sizeof(script_kinds) / sizeof(script_kinds[0]));
}

const char *igi_script_kind_at(int index)
{
    if (index < 0 || index >= igi_script_kind_count())
        return NULL;
    return script_kinds[index];
}

int igi_script_type_for_kind(const char *kind)
{
    if (kind == NULL)
        return -1;
    for (int index = 0; index < igi_script_type_count(); index++)
        if (strcmp(script_types[index].kind, kind) == 0)
            return index;
    return -1;
}

int igi_script_weapon_id(const char *text, int *weapon_id)
{
    if (text == NULL || weapon_id == NULL)
        return 0;
    const char *cursor = text;
    while ((cursor = strstr(cursor, "DefineWeaponType")) != NULL) {
        cursor += strlen("DefineWeaponType");
        while (*cursor == ' ' || *cursor == '\t' || *cursor == '\r' || *cursor == '\n')
            cursor++;
        if (*cursor != '(')
            continue;
        cursor++;
        while (*cursor == ' ' || *cursor == '\t' || *cursor == '\r' || *cursor == '\n')
            cursor++;
        if (!isdigit((unsigned char)*cursor))
            continue;
        long value = 0;
        while (isdigit((unsigned char)*cursor)) {
            value = value * 10 + (*cursor - '0');
            cursor++;
        }
        *weapon_id = (int)value;
        return 1;
    }
    return 0;
}

static int contains_ci(const char *text, const char *needle)
{
    size_t text_length = strlen(text);
    size_t needle_length = strlen(needle);
    if (needle_length == 0 || text_length < needle_length)
        return 0;
    for (size_t start = 0; start + needle_length <= text_length; start++) {
        size_t index = 0;
        while (index < needle_length &&
               tolower((unsigned char)text[start + index]) ==
                   tolower((unsigned char)needle[index]))
            index++;
        if (index == needle_length)
            return 1;
    }
    return 0;
}

static int starts_with_ci(const char *text, const char *prefix)
{
    size_t length = strlen(prefix);
    for (size_t index = 0; index < length; index++) {
        if (text[index] == '\0' ||
            tolower((unsigned char)text[index]) !=
                tolower((unsigned char)prefix[index]))
            return 0;
    }
    return 1;
}

int igi_script_type_for_path(const char *path)
{
    if (path == NULL || path[0] == '\0')
        return igi_script_type_count() - 1;
    const char *base = strrchr(path, '/');
    base = base != NULL ? base + 1 : path;
    if (contains_ci(path, "/weapons/") || starts_with_ci(base, "weapon"))
        return 0; /* Weapon */
    if (contains_ci(path, "/sounds/") || starts_with_ci(base, "sounds"))
        return 1; /* Sound */
    if (contains_ci(path, "/ai/") || starts_with_ci(base, "ai") ||
        contains_ci(base, "ai_settings"))
        return 2; /* AI */
    if (contains_ci(path, "/missions/") || contains_ci(path, "/level") ||
        starts_with_ci(base, "mission") || starts_with_ci(base, "objects"))
        return 6; /* Map/Level */
    if (starts_with_ci(base, "human") || contains_ci(path, "/human"))
        return 4; /* Human */
    if (starts_with_ci(base, "config"))
        return 7; /* Config */
    if (starts_with_ci(base, "hud") || contains_ci(path, "/menusystem/") ||
        contains_ci(base, "ingamemenu"))
        return 5; /* HUD */
    if (contains_ci(base, "model") || contains_ci(path, "/models/"))
        return 3; /* Model */
    if (starts_with_ci(base, "game"))
        return 8; /* Game */
    return igi_script_type_count() - 1; /* Script/misc */
}
