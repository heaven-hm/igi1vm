/* VM Runtime viewer: a level's geometry and the placements its OBJECTS script makes.
 *
 * A `kind = level` section shows a mission's level geometry (terrain and the
 * level's model containers) and the objects the level's OBJECTS script places
 * on it.  The script the section names — the file the person selected or
 * edited, resolved through the game's file layer so the shadow directory's copy
 * wins — is the one the game's script VM runs: the stock file is never loaded
 * in its place.
 *
 * The game's own level start (`LevelStart`) does this in one block and also
 * starts the loading screen, the HUD, the player, the mission flow and the
 * Game object; the VM Runtime runs the geometry and the script without any of
 * that:
 *
 *   World_New / GameMaterial_Attach
 *                     the world the scene draws and the objects are added to
 *   World_LoadTextures + Terrain_Load
 *                     the level terrain (`<mission>/terrain/terrain`)
 *   Model_SetDir / Model_SetAnimDir / ModelFile_Load / Level_SetModels
 *                     the mission's common container and its level container
 *   DynCube_BuildMasks
 *                     the terrain's cull masks, per handler list
 *   Level_New         the Level task the script's `Task_New` calls are parented
 *                     to (`g_level`)
 *   Level_Load        the OBJECTS script in the game's script VM: every
 *                     `Task_New` runs its task type's create handler, the
 *                     handler registers the object with the world, and the
 *                     viewport draws the objects it made on the terrain
 *
 * The mission's directories come from the game's own mission table
 * (`Mission_LoadAll` / `Mission_Find`), so the level kind shows exactly the
 * level its mission defines.  The mission number is the section's `level` key
 * (default 1); the script path is the section's `script` key, else the
 * mission's own `OBJECTS.QVM`.
 *
 * Everything here is the recovered US retail code driven through guest calls;
 * the addresses are the US retail v1.0 addresses (IGI.EXE SHA-256
 * dea34892d417715873ea61d7b2ba5556655f1ad65385104348146f9679915a01).
 */
#include "recomp.h"
#include "runtime.h"
#include "viewer.h"
#include "viewer_camera.h"
#include "viewer_scene.h"
#include "igi.h"
#include "us_guest_types.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The recovered mission record's path fields (Mission table entry, 0x4A8
 * bytes; `DefineMission` fills them). */
typedef struct ViewerMissionRecord {
    uint8_t prefix0[0x144];
    char mission_directory[0x100]; /* 0x144: "missions/location0/level1" */
    char common_directory[0x100];  /* 0x244: "missions/location0/common" */
    char level_directory[0x100];   /* 0x344: "missions/location0/level1" */
    char common_container[0x20];   /* 0x444: "location0" */
    char level_container[0x20];    /* 0x464: "level1" */
    uint8_t tail[0x4A8 - 0x484];
} ViewerMissionRecord;
_Static_assert(sizeof(ViewerMissionRecord) == 0x4A8, "ViewerMissionRecord");

/* The Level task's frame rate, the value the game's own LevelLoad passes. */
#define LEVEL_FPS 30
/* The number of DynCube handler lists DynCube_BuildMasks walks. */
#define LEVEL_HANDLER_LISTS 6

/* The level's default overview camera distance and height above the player
 * start, used when the section names no explicit camera. */
#define LEVEL_OVERVIEW_DISTANCE 6000.0
#define LEVEL_OVERVIEW_HEIGHT 4000.0

static uint32_t g_level_task;
static uint32_t g_level_world;
static uint32_t g_level_game;
static int g_level_ready;

static void viewer_level_log(const char *format, ...)
{
    va_list arguments;
    va_start(arguments, format);
    fputs("viewer-level: ", stdout);
    vfprintf(stdout, format, arguments);
    va_end(arguments);
    fputc('\n', stdout);
    fflush(stdout);
}

/* One recovered native through the guest call path, so an active C11 native
 * and a recompiled guest body both work. */
static uint32_t viewer_level_call(const char *symbol_name, int argument_count, const uint32_t *arguments)
{
    Ctx *context = rt_current_ctx();
    uint32_t address = src_symbol_address(symbol_name);
    if (!context || address == 0u) {
        viewer_level_log("no recovered symbol named %s", symbol_name ? symbol_name : "(null)");
        return 0u;
    }
    return guest_call(context, address, argument_count, arguments);
}

static uint32_t viewer_level_call1(const char *symbol_name, uint32_t argument)
{
    return viewer_level_call(symbol_name, 1, &argument);
}

static uint32_t viewer_level_call2(const char *symbol_name, uint32_t first, uint32_t second)
{
    uint32_t arguments[2];
    arguments[0] = first;
    arguments[1] = second;
    return viewer_level_call(symbol_name, 2, arguments);
}

/* The mission number the section names (the `level` key; 1 when absent). */
static int viewer_level_mission_number(const ViewerConfig *config)
{
    return config && config->level > 0 ? config->level : 1;
}

/* The mission record of the level: reads the game's mission table (the same
 * `Mission_LoadAll` the game's own flow runs) and finds `mission_number`. */
static const ViewerMissionRecord *viewer_level_mission(int mission_number)
{
    (void)viewer_level_call("Mission_LoadAll", 0, NULL);
    uint32_t argument = (uint32_t)mission_number;
    uint32_t mission = viewer_level_call("Mission_Find", 1, &argument);
    if (mission == 0u)
        return NULL;
    return (const ViewerMissionRecord *)igi_ptr((uintptr_t)mission);
}

/* The OBJECTS script the run reads: the section's `script` key when it names
 * one (the file the person selected or edited), else the mission's own
 * OBJECTS.QVM.  Both go through the game's file layer, so the shadow
 * directory's edited copy is the one loaded. */
static void viewer_level_script_path(const ViewerConfig *config, const ViewerMissionRecord *mission,
                                     char *out, size_t size)
{
    if (config && config->script && config->script[0]) {
        snprintf(out, size, "%s", config->script);
        return;
    }
    snprintf(out, size, "LOCAL:%s/OBJECTS.QVM", mission->mission_directory);
}

/* The level geometry: the terrain into the world, the mission's common and
 * level model containers, the terrain's cull masks and the model init hook —
 * the geometry half of `LevelStart` without the flow. */
static void viewer_level_load_geometry(const ViewerMissionRecord *mission, uint32_t world)
{
    char path[1024];

    (void)viewer_level_call1("GameMaterial_Attach", world);
    g_terrain = world; /* the objects' create handlers add to the loaded world */

    snprintf(path, sizeof(path), "LOCAL:%s/terrain/terrain", mission->mission_directory);
    viewer_level_log("terrain '%s'", path);
    (void)viewer_level_call2("World_LoadTextures", world, scratch_strdup_permanent(path));
    (void)viewer_level_call2("Terrain_Load", world, scratch_strdup_permanent(path));

    (void)viewer_level_call1("Texture_SetActiveTMU", 0u);
    (void)viewer_level_call("Texture_BeginList", 2, (uint32_t[]){ 0x3F800000u, 0x000DB840u });
    (void)viewer_level_call("VirModel_RestoreCount", 0, NULL);

    snprintf(path, sizeof(path), "LOCAL:%s/", mission->common_directory);
    (void)viewer_level_call1("Model_SetDir", scratch_strdup_permanent(path));
    (void)viewer_level_call1("Model_SetAnimDir", scratch_strdup_permanent("LOCAL:common/"));
    uint32_t common = viewer_level_call1("ModelFile_Load", scratch_strdup_permanent(mission->common_container));
    viewer_level_log("common container '%s%s' -> %08X", path, mission->common_container, common);

    snprintf(path, sizeof(path), "LOCAL:%s/", mission->level_directory);
    (void)viewer_level_call1("Model_SetDir", scratch_strdup_permanent(path));
    uint32_t models = viewer_level_call1("ModelFile_Load", scratch_strdup_permanent(mission->level_container));
    viewer_level_log("level container '%s%s' -> %08X", path, mission->level_container, models);
    (void)viewer_level_call1("Level_SetModels", models);

    (void)viewer_level_call("Texture_EndList", 0, NULL);
    (void)viewer_level_call1("Texture_SetActiveTMU", 0xFFFFFFFFu);

    int32_t method = (int32_t)viewer_level_call("Model_GetInitMethod", 0, NULL);
    if (method >= 0 && method < 64) {
        uint32_t handler = (&globalData_00a94e84)[(uint32_t)method];
        if (handler != 0u) {
            uint32_t zero = 0u;
            (void)guest_call(rt_current_ctx(), handler, 1, &zero);
        }
    }

    for (int list = 0; list < LEVEL_HANDLER_LISTS; list++)
        (void)viewer_level_call2("DynCube_BuildMasks", world, (uint32_t)list);
}

/* A minimal Game record for the task create handlers that read the Game
 * pointer: the world the level's objects belong to, and the task lists the
 * game's own `Game_Init` allocates.  The level kind never runs the game's
 * flow, so only the fields those handlers read are filled. */
static void viewer_level_game_context(uint32_t world)
{
    /* The Game task type `Game_Init` registered (Modules_Open runs it).  The
     * record is allocated as a real task — its child list has to be a valid
     * list, since the level's camera control task is parented to it — without
     * running the type's create handler, which is the level start itself. */
    uint32_t game_type = (uint32_t)g_game_type;
    uint32_t game = viewer_level_call("Task_Alloc", 2, (uint32_t[]){ 0u, game_type });
    if (game == 0u)
        return;
    g_level_game = game;
    GuestGame *record = (GuestGame *)igi_ptr(game);
    uint8_t *record_bytes = (uint8_t *)record;
    memset(record_bytes + sizeof(GuestTask), 0, sizeof(GuestGame) - sizeof(GuestTask));
    record->world = world;
    WR32(US_GAME_PTR_ADDR, game);

    uint32_t lists[5] = {
        viewer_level_call1("QTaskList_New", 0x200u),
        viewer_level_call1("QTaskList_New", 0x40u),
        viewer_level_call1("QTaskList_New", 0x100u),
        viewer_level_call1("QTaskList_New", 0x100u),
        viewer_level_call1("QTaskList_New", 0x80u),
    };
    globalData_0057ba9c = lists[0];
    globalData_0057baa0 = lists[1];
    globalData_0057baa4 = lists[2];
    globalData_0057baa8 = lists[3];
    g_cutscene_list = lists[4];

    /* The game's camera control task, the listener the flow registers: the
     * level flow task's create handler reads it (Game_ResetState). */
    uint32_t camera_control = viewer_level_call1("CameraControl_New", game);
    uint32_t camera_control_ref = viewer_level_call1("TaskRef_Add", camera_control);
    record->ref54 = camera_control_ref;
    /* A minimal Flow task: the draw handlers read the flow's render counter
     * (`Flow_GetRenders`), and the flow's own create handler would start the
     * menu flow. */
    uint32_t flow_type = (uint32_t)g_flow_type;
    uint32_t flow = viewer_level_call("Task_Alloc", 2, (uint32_t[]){ 0u, flow_type });
    if (flow != 0u) {
        uint8_t *flow_bytes = (uint8_t *)igi_ptr(flow);
        memset(flow_bytes + sizeof(GuestTask), 0, sizeof(GuestFlow) - sizeof(GuestTask));
        WR32(US_FLOW_PTR_ADDR, flow);
    }
    viewer_level_log("game context %08X, world %08X, camera control %08X, flow %08X", game, world,
                     camera_control, flow);
}

/* The definition scripts the flow handler loads once at startup; the level's
 * object create handlers read them (magic object types, weapons, human, anim
 * trigger and physics definitions). */
static void viewer_level_load_definitions(void)
{
    (void)viewer_level_call("WeaponType_LoadAll", 0, NULL);
    (void)viewer_level_call("HumanPlayer_LoadParameters", 0, NULL);
    (void)viewer_level_call("GameMaterial_LoadParameters", 0, NULL);
    (void)viewer_level_call1("MagicObjLoad", scratch_strdup_permanent("LOCAL:magicobj"));
    (void)viewer_level_call1("AnimTriggerLoad", scratch_strdup_permanent("LOCAL:animtrigger"));
    (void)viewer_level_call1("PhysicsObjLoad", scratch_strdup_permanent("LOCAL:physicsobj"));
    viewer_level_log("definitions loaded");
}

/* The non-flow resource loads `LevelStart` runs before the OBJECTS script:
 * the common sprites and textures the HUD and task handlers read, the
 * computer resources and the status messages. */
static void viewer_level_load_resources(void)
{
    if (g_level_game == 0u)
        return;
    GuestGame *game = (GuestGame *)igi_ptr(g_level_game);
    uint32_t sprites = viewer_level_call2("Resource_Load",
                                          scratch_strdup_permanent("LOCAL:common/sprites/sprites.res"), 0u);
    game->sprites = sprites;
    (void)viewer_level_call("Game_LoadSprites", 0, NULL);
    uint32_t textures = viewer_level_call2("Resource_Load",
                                           scratch_strdup_permanent("LOCAL:common/textures/textures.res"), 0u);
    game->textures = textures;
    (void)viewer_level_call("Game_LoadTextures", 0, NULL);
    (void)viewer_level_call("ComputerRes_Load", 0, NULL);
    (void)viewer_level_call("StatusMessages_Load", 0, NULL);
    viewer_level_log("resources: sprites %08X, textures %08X", sprites, textures);
}

/* The game screen task `LevelStart` builds after the sprite/texture resources
 * are loaded; the level flow task's create handler parents the menu manager
 * to it (game+0x44). */
static void viewer_level_game_screen(void)
{
    if (g_level_game == 0u)
        return;
    uint32_t game_screen = viewer_level_call1("GameScreen_New", 0u);
    GuestGame *game_record = (GuestGame *)igi_ptr(g_level_game);
    game_record->root = game_screen;
    viewer_level_log("game screen %08X", game_screen);
}

/* The scene's camera for a level: the section's camera keys when it names
 * them, else an overview of the mission's player start (the HumanPlayer task
 * the OBJECTS script placed, task id 0). */
static void viewer_level_camera(void)
{
    uint32_t player_task = viewer_level_call1("Task_FindById", 0u);
    if (player_task == 0u) {
        viewer_level_log("no player start task: keeping the scene camera");
        return;
    }
    const uint8_t *player_bytes = (const uint8_t *)igi_ptr(player_task);
    double target[3];
    memcpy(target, player_bytes + 0x20, sizeof(target));
    double eye[3] = { target[0], target[1] - LEVEL_OVERVIEW_DISTANCE, target[2] + LEVEL_OVERVIEW_HEIGHT };
    double forward[3] = { target[0] - eye[0], target[1] - eye[1], target[2] - eye[2] };
    double length = sqrt(forward[0] * forward[0] + forward[1] * forward[1] + forward[2] * forward[2]);
    if (length > 1.0e-6) {
        forward[0] /= length;
        forward[1] /= length;
        forward[2] /= length;
    }
    viewer_scene_camera_move(eye, forward, 60.0f);
    viewer_level_log("overview camera at player start (%.0f %.0f %.0f)", target[0], target[1], target[2]);
}

int viewer_level_start(const char *script)
{
    const ViewerConfig *config = viewer_config();
    int mission_number = viewer_level_mission_number(config);
    const ViewerMissionRecord *mission = viewer_level_mission(mission_number);
    if (!mission) {
        viewer_level_log("the game's mission table has no mission %d", mission_number);
        return 0;
    }
    viewer_level_log("mission %d: directory '%s', level container '%s'", mission_number,
                     mission->mission_directory, mission->level_container);

    /* The "MISSION:" resource alias the mission's own files are named under
     * (LevelStart sets it from the same mission record before loading). */
    char mission_path[512];
    snprintf(mission_path, sizeof(mission_path), "LOCAL:%s/", mission->mission_directory);
    (void)viewer_level_call2("Alias_Set", scratch_strdup_permanent("MISSION:"),
                             scratch_strdup_permanent(mission_path));

    viewer_level_load_definitions();

    ViewerSceneConfig scene_config;
    viewer_scene_defaults(&scene_config);
    viewer_scene_load_config(config->ini_path, config->section, &scene_config);
    /* The levels are Z-up: the camera's up reference is -Z, the reference the
     * human view uses (the scene's own right vector is cross(up, forward), so
     * +Z came out upside down). */
    scene_config.camera_up[0] = 0.0f;
    scene_config.camera_up[1] = 0.0f;
    scene_config.camera_up[2] = -1.0f;
    const int explicit_camera = !scene_config.auto_frame;
    scene_config.auto_frame = 0;
    if (viewer_scene_init(&scene_config, 0) != 0)
        return 0;
    const uint32_t world = viewer_scene_world();
    g_level_world = world;
    if (config->presentation->free_camera)
        (void)viewer_camera_init(&scene_config);

    viewer_level_game_context(world);
    viewer_level_load_geometry(mission, world);
    viewer_level_load_resources();
    viewer_level_game_screen();

    /* The Level task the script's Task_New calls are parented to (the game
     * parents it to the Game task, LevelStart stores it at game+0x4c). */
    g_level_task = viewer_level_call1("Level_New", g_level_game);
    if (g_level_task == 0u) {
        viewer_level_log("Level_New returned no level task");
        return 0;
    }
    GuestGame *game_record = (GuestGame *)igi_ptr(g_level_game);
    game_record->unk4C = g_level_task;

    char script_path[1024];
    viewer_level_script_path(config, mission, script_path, sizeof(script_path));
    viewer_level_log("script '%s'", script_path);
    uint32_t script_argument = scratch_strdup_permanent(script_path);
    (void)viewer_level_call2("Level_Load", script_argument, (uint32_t)LEVEL_FPS);

    viewer_level_log("script placed %u tasks", (uint32_t)viewer_level_call("Task_GetCount", 0, NULL));

    if (!explicit_camera)
        viewer_level_camera();

    uint32_t viewport = viewer_scene_viewport();
    (void)viewer_level_call2("Viewport_SetDrawWorld", viewport, 1u);
    (void)viewer_level_call2("Viewport_SetFog", viewport, 1u);

    g_level_ready = 1;
    viewer_level_log("level %d ready: world %08X, viewport %08X", mission_number, world, viewport);
    return 1;
}

void viewer_level_frame(void)
{
    if (!g_level_ready)
        return;
    viewer_scene_frame();
}
