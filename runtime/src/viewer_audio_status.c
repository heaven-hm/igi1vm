/* VM Runtime viewer: the audio and on-screen text half.
 *
 * The `[viewer]` section's `sound` plays through the game's sound system, the
 * `kind = weapon` section plays the named weapon definition's own fire/loop
 * and end sound names through the same sound path, and its `message` draws the
 * status message resource through the game's own status screen and
 * status-message natives.
 *
 * A normal run has a level, and `LevelStart` is what loads the sound tables
 * and the status resources. The viewer has no level, so it loads those
 * resources itself before the first use, and drives the sound controller and
 * the status message from the frame hook, because the viewer's frame loop runs
 * no game task loop.
 */
#include "runtime.h"
#include "viewer.h"
#include "viewer_weapon.h"
#include "globals.h"
#include "typed_globals.h"
#include "igi.h"
#include "us_guest_types.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

/* The game-root task manager pointer: Game + 0x44 (the owner the status
 * message task is parented to when there is no level task to parent it to). */
#define GAME_ROOT_OFFSET 0x44u

/* The status screen's scene offset. */
#define STATUS_SCREEN_SCENE_FIELD 0x20u

/* The in-game menu resource whose MenuManager holds the status-message fonts
 * (font1.fnt / font4.fnt). */
#define GAME_MENU_RESOURCE "LOCAL:menusystem/ingamemenu.res"

/* The sound directory the sound definitions and the sound list are loaded
 * from, as LevelStart loads them: the game's own strings "LOCAL:common/sounds"
 * and "LOCAL:common/sounds/" in its data segment (LevelStart's arguments to
 * SoundLoad and SoundSys_LoadDefs). */
#define GAME_SOUND_LIST_DIR 0x00539738u
#define GAME_SOUND_DEF_DIR 0x005396C8u

static uint32_t viewer_message_screen;
static uint32_t viewer_status_screen;

static void viewer_feature_log(const char *format, ...)
{
    va_list arguments;
    va_start(arguments, format);
    fputs("viewer-audio: ", stdout);
    vfprintf(stdout, format, arguments);
    va_end(arguments);
    fputc('\n', stdout);
    fflush(stdout);
}

/* One recovered native through the guest call path: the same dispatch the
 * game's own calls take, so an active C11 native and a guest body both work. */
static uint32_t viewer_call(const char *symbol_name, int argument_count, const uint32_t *arguments)
{
    Ctx *context = rt_current_ctx();
    uint32_t address = src_symbol_address(symbol_name);
    if (!context || address == 0u) {
        viewer_feature_log("no recovered symbol named %s", symbol_name ? symbol_name : "(null)");
        return 0u;
    }
    return guest_call(context, address, argument_count, arguments);
}

static uint32_t viewer_game(void)
{
    return viewer_call("Game_Get", 0, NULL);
}

static uint32_t viewer_game_root(void)
{
    uint32_t game = viewer_game();
    if (game == 0u)
        return 0u;
    return *(uint32_t *)igi_ptr((uintptr_t)(game + GAME_ROOT_OFFSET));
}

/* ---- sound -------------------------------------------------------------- */

/* LevelStart's two sound loads: the list of sound files, then the sound
 * definitions the lookup by name needs. Both are skipped in a level-less run,
 * so the viewer runs them before it plays anything. */
static void viewer_sound_load(void)
{
    uint32_t owner = viewer_game_root();
    uint32_t list_directory = GAME_SOUND_LIST_DIR;
    uint32_t def_directory = GAME_SOUND_DEF_DIR;

    viewer_call("SoundLoad", 1, &list_directory);
    uint32_t def_arguments[2] = { owner, def_directory };
    uint32_t defs = viewer_call("SoundSys_LoadDefs", 2, def_arguments);
    viewer_feature_log("sound defs task %08X, sound system ready %u", defs,
                       viewer_call("Sound_IsReady", 0, NULL));
}

/* The sound definition task list at the game's recovered symbol gSoundDefs
 * (retail 0x00A5E610): count then the registered definition task pointers,
 * and the definition Find-handler table bound to the recovered
 * globalData_00a96ae0 symbol, keyed by Sound_GetFindEvent() and the task's
 * type id, as Sound_Play and Sound_PlayDefined dispatch it. */
typedef struct GuestSoundDefinitionList {
    int32_t count;
    int32_t capacity;
    uint32_t definitions[];
} GuestSoundDefinitionList;

typedef struct GuestSoundTaskHeader {
    uint8_t prefix[0x1C];
    uint16_t type_id;               /* 0x1C: task type id */
} GuestSoundTaskHeader;

/* SoundDefSound definition layout (0x130), the fields SoundDefSound_Create
 * fills and SoundDefSound_Find compares: definition name (+0xDF), sample name
 * (+0xFF) and the sample's Sound hashes (+0x128 bucket, +0x12C name). */
typedef struct GuestSoundDefinitionRecord {
    uint8_t prefix0[0x1C];
    uint16_t type_id;               /* 0x1C: task type id */
    uint8_t prefix1E[0xDF - 0x1E];
    char name[0x20];                /* 0xDF */
    char sample[0x20];              /* 0xFF */
    uint8_t unk120[0x128 - 0x11F];
    uint32_t sample_bucket;         /* 0x128 */
    uint32_t sample_hash;           /* 0x12C */
} GuestSoundDefinitionRecord;
_Static_assert(sizeof(GuestSoundDefinitionRecord) == 0x130, "GuestSoundDefinitionRecord");
_Static_assert(offsetof(GuestSoundDefinitionRecord, name) == 0xDF, "GuestSoundDefinitionRecord.name");
_Static_assert(offsetof(GuestSoundDefinitionRecord, sample) == 0xFF, "GuestSoundDefinitionRecord.sample");
_Static_assert(offsetof(GuestSoundDefinitionRecord, sample_bucket) == 0x128, "GuestSoundDefinitionRecord.sample_bucket");
_Static_assert(offsetof(GuestSoundDefinitionRecord, sample_hash) == 0x12C, "GuestSoundDefinitionRecord.sample_hash");

/* Resolve a sound definition name the way Sound_PlayDefined does: run every
 * registered definition's Find handler against the name and return the found
 * definition task (0 when no definition has that name). */
static uint32_t viewer_sound_definition_task(const char *sound_name)
{
    uint32_t list_address = (uint32_t)(uintptr_t)gSoundDefs;
    if (list_address == 0u)
        return 0u;
    const GuestSoundDefinitionList *list =
        (const GuestSoundDefinitionList *)igi_ptr((uintptr_t)list_address);
    GuestSoundFindArg *find_arg =
        (GuestSoundFindArg *)igi_ptr((uintptr_t)scratch_alloc(sizeof(GuestSoundFindArg), 4u));
    find_arg->name = scratch_strdup_permanent(sound_name);
    find_arg->found = 0u;
    const uint32_t *handler_table = (const uint32_t *)&globalData_00a96ae0;
    uint32_t find_event = viewer_call("Sound_GetFindEvent", 0, NULL) & 0xffu;
    for (int32_t index = 0; index < list->count; index++) {
        uint32_t task = list->definitions[index];
        if (task == 0u)
            continue;
        const GuestSoundTaskHeader *header =
            (const GuestSoundTaskHeader *)igi_ptr((uintptr_t)task);
        uint32_t handler = handler_table[find_event * 0x180u + header->type_id];
        if (handler == 0u)
            continue;
        uint32_t handler_arguments[2] = { task, (uint32_t)igi_guest_addr(find_arg) };
        (void)igi_call_guest(handler, 2u, handler_arguments);
        if (find_arg->found != 0u)
            return find_arg->found;
    }
    return 0u;
}

/* One named sound through the game's sound path: resolve the sound definition
 * by name, then queue the play of the definition's sample through
 * Sound_PlayName (the pair the game's Sound_PlayDefined performs, and the
 * sample Sound_Play plays for the definition). `role` names the sound in the
 * log ("sound", "weapon fire/loop sound", ...). A name that is not a
 * definition but names a loaded sound file plays that sample, as before.
 * Returns 1 when a play was requested; a name the game has neither a
 * definition nor a sound file for requests nothing and is reported as the
 * miss it is. */
static int viewer_sound_play(const char *role, const char *sound_name)
{
    if (!sound_name || !sound_name[0]) {
        viewer_feature_log("%s: the name is empty; no play requested", role);
        return 0;
    }
    uint32_t definition_task = viewer_sound_definition_task(sound_name);
    uint16_t sound_definition_type = (uint16_t)viewer_call("SoundDefSound_GetType", 0, NULL);
    int is_sound_definition = 0;
    char sample_name[0x20] = "";
    if (definition_task != 0u) {
        const GuestSoundDefinitionRecord *definition =
            (const GuestSoundDefinitionRecord *)igi_ptr((uintptr_t)definition_task);
        if (definition->type_id == sound_definition_type) {
            snprintf(sample_name, sizeof(sample_name), "%s", definition->sample);
            is_sound_definition = 1;
        }
    }
    const char *play_name = is_sound_definition ? sample_name : sound_name;
    uint32_t name_address = scratch_strdup_permanent(play_name);
    uint32_t hash_bucket = viewer_call("Sound_HashBucket", 1, &name_address);
    /* Sound_HashName folds lowercase letters to uppercase in place; hash a
     * fresh copy so the definition's sample string is never modified. */
    uint32_t hash_address = scratch_strdup_permanent(play_name);
    uint32_t hash_name = (uint32_t)viewer_call("Sound_HashName", 1, &hash_address);
    uint32_t find_arguments[2] = { hash_bucket, hash_name };
    uint32_t loaded_sound = viewer_call("Sound_Find", 2, find_arguments);
    if (is_sound_definition) {
        viewer_feature_log("%s '%s' definition sample '%s' bucket %u name %u, loaded sound %08X",
                           role, sound_name, sample_name, hash_bucket, hash_name, loaded_sound);
    } else {
        viewer_feature_log("%s '%s' bucket %u name %u, loaded sound %08X", role, sound_name,
                           hash_bucket, hash_name, loaded_sound);
    }
    if (definition_task == 0u && loaded_sound == 0u) {
        viewer_feature_log("%s '%s' not found in the game sound data; no play requested",
                           role, sound_name);
        return 0;
    }

    uint32_t started;
    if (definition_task != 0u && !is_sound_definition) {
        /* A group, graph or trigger-once definition: the game's Sound_PlayDefined
         * resolves the definition and queues its children. */
        uint32_t defined_arguments[3] = { scratch_strdup_permanent(sound_name), 0u, 0u };
        (void)viewer_call("Sound_PlayDefined", 3, defined_arguments);
        started = 1u;
    } else {
        uint32_t play_arguments[3] = { name_address, 0u, 0u };
        started = viewer_call("Sound_PlayName", 3, play_arguments);
    }
    viewer_feature_log("%s '%s' play request -> %u", role, sound_name, started);
    return started != 0u;
}

static void viewer_sound_start(const char *sound_name)
{
    viewer_sound_load();
    viewer_sound_play("sound", sound_name);
}

static void viewer_sound_frame(void)
{
    static int last_voice_count = -1;
    /* The sound controller is what turns a queued SoundInst into a voice and
     * keeps it alive; nothing else in the viewer advances it. */
    viewer_call("SoundSysController_Run", 0, NULL);
    int voices = (int)viewer_call("Sound_GetVoiceCount", 0, NULL);
    if (voices != last_voice_count) {
        last_voice_count = voices;
        viewer_feature_log("sound voices playing: %d", voices);
    }
}

/* ---- weapon sounds ------------------------------------------------------ */

/* The weapon definition's own sounds, the two names `Gun_FireHandler` plays
 * from the definition the game loaded: `sound` is the fire name (the sustained
 * loop while an automatic weapon fires) and `sound2` the end name (the release
 * the fire handler plays when the trigger is let go). `ak47_loop` and
 * `ak47_loop_e` in WEAPONS/AK47/WEAPON.QSC are this pair.
 *
 * The definition is the one `WeaponType_LoadAll` reads, so when the run's
 * shadow directory holds an edited WEAPONS/<name>/WEAPON.QVM its sound names
 * are the ones played. A section that runs the edited script itself
 * (`script = WEAPONS/<name>/WEAPON.QVM`) has already registered the same
 * define.
 *
 * The fire/loop sound starts with the first frame; the end sound follows once
 * the loop has held for WEAPON_LOOP_HOLD_FRAMES (a third of a second at the
 * game's 30 FPS), or on the last frame of a shorter run, so a bounded run
 * always plays both halves of the weapon's own sounds. */
#define WEAPON_LOOP_HOLD_FRAMES 10

static uint32_t g_weapon_type;
static int g_weapon_fire_playing;
static int g_weapon_end_played;
static int g_weapon_frames;

static void viewer_weapon_start(void)
{
    const ViewerConfig *config = viewer_config();
    if (!config)
        return;
    viewer_sound_load();
    /* The definitions the weapon is resolved from: the menu flow loads them,
     * the viewer has no flow, so it loads them itself (the shadow copy of a
     * weapon script wins over the install's, as it does for the game). A
     * section whose script already registered a definition (the
     * WEAPONS/<name>/WEAPON.QVM it runs) keeps that one: loading every
     * definition again would register the same id twice. */
    if (viewer_call("WeaponType_GetCount", 0, NULL) == 0u)
        viewer_call("WeaponType_LoadAll", 0, NULL);

    uint32_t weapon_type = 0u;
    if (config->weapon && config->weapon[0]) {
        weapon_type = viewer_weapon_find(config->weapon);
        if (weapon_type == 0u)
            viewer_feature_log("no weapon definition for '%s' (weapon id or model key)",
                               config->weapon);
    } else {
        char folder[128] = "";
        viewer_weapon_folder_from_path(config->script, folder, sizeof(folder));
        if (!folder[0])
            viewer_weapon_folder_from_shadow(folder, sizeof(folder));
        if (folder[0]) {
            weapon_type = viewer_weapon_from_folder(folder);
            if (weapon_type == 0u)
                viewer_feature_log("no weapon definition loaded for the folder '%s' being run",
                                   folder);
        } else {
            viewer_feature_log("no weapon named: the section names none and no weapon script is being run");
        }
    }
    if (weapon_type == 0u)
        return;

    g_weapon_type = weapon_type;
    const GuestWeaponType *type = (const GuestWeaponType *)igi_ptr((uintptr_t)weapon_type);
    viewer_feature_log("weapon %d '%s' ('%s'): fire/loop sound '%s', end sound '%s'",
                       type->id, type->name, type->displayName, type->sound, type->sound2);
    g_weapon_fire_playing = viewer_sound_play("weapon fire/loop sound", type->sound);
    g_weapon_end_played = 0;
    g_weapon_frames = 0;
}

static void viewer_weapon_frame(void)
{
    const ViewerConfig *config = viewer_config();
    int run_frames = config && config->frames > 0 ? config->frames : WEAPON_LOOP_HOLD_FRAMES;
    if (g_weapon_type == 0u)
        return;
    viewer_sound_frame();
    if (!g_weapon_fire_playing || g_weapon_end_played)
        return;
    g_weapon_frames++;
    if (g_weapon_frames < WEAPON_LOOP_HOLD_FRAMES && g_weapon_frames < run_frames)
        return;
    g_weapon_end_played = 1;
    const GuestWeaponType *type = (const GuestWeaponType *)igi_ptr((uintptr_t)g_weapon_type);
    viewer_sound_play("weapon end sound", type->sound2);
}

/* ---- status message ----------------------------------------------------- */

/* The status message's font comes from the LevelFlow's MenuManager
 * (StatusMessageScreen_GetFont). A viewer run has no LevelFlow and no Game
 * object, so it creates the game's own MenuManager from the in-game menu
 * resource and a LevelFlow block that holds it. */
static uint32_t viewer_level_flow(void)
{
    uint32_t level_flow = us_guest_read_u32_global(US_LEVEL_FLOW_PTR_ADDR);
    if (level_flow != 0u)
        return level_flow;

    uint32_t menu_type = (uint32_t)viewer_call("MenuManager_GetType", 0, NULL);
    uint32_t task_arguments[3] = { 0u, menu_type, 0u };
    uint32_t menu_manager = (uint32_t)viewer_call("Task_New", 3, task_arguments);
    if (menu_manager == 0u)
        return 0u;
    GuestMenuManager *menu_view = (GuestMenuManager *)igi_ptr((uintptr_t)menu_manager);
    snprintf(menu_view->resourcePath, sizeof menu_view->resourcePath, "%s",
             GAME_MENU_RESOURCE);
    viewer_call("MenuManager_LoadResources", 1, &menu_manager);
    uint32_t font_name = scratch_strdup_permanent("font1.fnt");
    uint32_t font_arguments[2] = { menu_manager, font_name };
    uint32_t font = (uint32_t)viewer_call("MenuManager_FindFont", 2, font_arguments);
    viewer_feature_log("menu manager %08X font1 %08X", menu_manager, font);

    uint32_t alloc_arguments[2] = { (uint32_t)sizeof(GuestLevelFlow), 4u };
    level_flow = (uint32_t)viewer_call("Mem_Alloc", 2, alloc_arguments);
    GuestLevelFlow *flow = (GuestLevelFlow *)igi_ptr((uintptr_t)level_flow);
    memset(flow, 0, sizeof *flow);
    flow->menu = menu_manager;
    *(uint32_t *)(g_mem + US_LEVEL_FLOW_PTR_ADDR) = level_flow;
    return level_flow;
}

static int viewer_message_show(const char *text, uint32_t owner)
{
    viewer_level_flow();
    if (viewer_message_screen == 0u) {
        viewer_feature_log("no StatusMessageScreen in the status screen");
        return 0;
    }

    uint32_t text_address = scratch_strdup_permanent(text);
    uint32_t portrait = scratch_strdup_permanent("");
    uint32_t voice = scratch_strdup_permanent("");
    uint32_t show_arguments[4] = { owner, text_address, portrait, voice };
    uint32_t message_task = viewer_call("StatusMessageShow", 4, show_arguments);
    viewer_feature_log("message \"%s\" task %08X", text, message_task);
    if (message_task == 0u)
        return 0;

    /* StatusMessage_Run is the flow that adds the task to the screen, but it
     * reaches the screen through StatusScreen_Get() (the HUD task the level
     * creates) and that task does not exist in the viewer. Add the message to
     * the screen directly instead: same native, same screen. */
    uint32_t add_arguments[2] = { viewer_message_screen, message_task };
    viewer_call("StatusMessageScreen_AddMessage", 2, add_arguments);
    const GuestStatusMessageScreen *screen =
        (const GuestStatusMessageScreen *)igi_ptr((uintptr_t)viewer_message_screen);
    viewer_feature_log("message id '%s' shows \"%.200s\"", text, screen->lines[0].text);
    return 1;
}

static void viewer_message_frame(void)
{
    if (viewer_message_screen == 0u)
        return;
    /* The frame bracket the game's own draw runs in: next frame resets the
     * frame arena and the scene; end frame draws every queued primitive. */
    viewer_call("Display_NextFrame", 0, NULL);
    uint32_t scene = viewer_status_screen + STATUS_SCREEN_SCENE_FIELD;
    uint32_t select = 1u;
    uint32_t select_arguments[2] = { scene, select };
    viewer_call("Scene_Select", 2, select_arguments);
    /* StatusMessageScreen_Run gates on Game_IsPaused, and a viewer run has no
     * Game object; drive each used line through the same per-line native the
     * run handler calls. */
    GuestStatusMessageScreen *screen =
        (GuestStatusMessageScreen *)igi_ptr((uintptr_t)viewer_message_screen);
    for (int slot_index = 0; slot_index < 24; slot_index++) {
        if (screen->lines[slot_index].used == 0)
            continue;
        uint32_t update_arguments[2] = { viewer_message_screen, (uint32_t)slot_index };
        viewer_call("StatusMessageScreen_UpdateLine", 2, update_arguments);
    }
    viewer_call("StatusMessageScreen_Draw", 1, &viewer_message_screen);
    viewer_call("Display_EndFrame", 0, NULL);
}

/* ---- viewer hooks ------------------------------------------------------- */

void viewer_features_start(void)
{
    const ViewerConfig *config = viewer_config();
    if (!config)
        return;
    uint32_t owner = viewer_game_root();

    if (config->message && config->message[0]) {
        /* The message resource is loaded under the LANGUAGE alias; the game's
         * own config step sets it before the message resource load, and the
         * status screen's own text resources come from the computer resource. */
        viewer_call("Config_Apply", 0, NULL);
        viewer_call("ComputerRes_Load", 0, NULL);
        viewer_call("StatusMessages_Load", 0, NULL);
        uint32_t no_parent = 0u;
        viewer_status_screen = viewer_call("StatusScreen_New", 1, &no_parent);
        if (viewer_status_screen != 0u) {
            const GuestStatusScreen *status_screen =
                (const GuestStatusScreen *)igi_ptr((uintptr_t)viewer_status_screen);
            viewer_message_screen = status_screen->messages;
        }
        viewer_message_show(config->message, owner);
    }
    if (config->sound && config->sound[0])
        viewer_sound_start(config->sound);
    if (config->presentation->shows_weapon_sounds)
        viewer_weapon_start();
}

void viewer_features_frame(void)
{
    const ViewerConfig *config = viewer_config();
    if (!config)
        return;
    if (config->sound && config->sound[0])
        viewer_sound_frame();
    if (config->presentation->shows_weapon_sounds)
        viewer_weapon_frame();
    if (config->message && config->message[0])
        viewer_message_frame();
}
