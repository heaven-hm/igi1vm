/* VM Runtime viewer: the player's weapon held in the player's hands
 * (`kind = weapon`).
 *
 * A weapon section shows one weapon definition from the game the way the game
 * puts it in a human's hands:
 *
 *     [weapon]
 *     kind   = weapon
 *     weapon = <game weapon id (WeaponType_Find) or model key>; left out, the
 *              weapon of the WEAPONS/<name> script being run or shadowed
 *     view   = third              ; third | first
 *
 * The weapon definition is loaded through the game's own `WeaponType_LoadAll`
 * and looked up with `WeaponType_Find` / `WeaponType_FindByKey`, exactly as
 * the HUD section does.  Its `DefineWeaponType` entry carries two model keys:
 * `modelKey` (the weapon's own model: `Gun_ParamChangedHandler` calls
 * `VirModel_Find` on it and sets it on the gun object) and `casing` (the
 * ejected shell case model `Gun_FireHandler` spawns).  The held weapon is the
 * `modelKey` model, loaded with the game's own `VirModel_Add` /
 * `ModelFile_Load` / `VirModel_Find`.
 *
 * The attachment is the game's own: the human body (or, in the first-person
 * view, the player's view model `005_01_1`) is a `BoneDynCubeObj` posed by
 * `Human_PlayAnim` + `BoneObj_Update`, and `Human_GetWeaponBoneHandler` is the
 * handler `Human_Open` registers on the gun's bone event (`Gun_GetEvent2`). It
 * returns the animated weapon-bone position and rotation the gun's move
 * handler copies into the gun object: bone 22 of the body skeleton for the
 * third-person view, bone 3 of the view model skeleton when the view is in the
 * world (`Human_GetWeaponBoneHandler`'s first-person branch).  The weapon
 * object is a `RigidDynCubeObj` holding the weapon model, placed at that
 * transform the way `Gun_MoveHandler` places a gun (position at +0x20, matrix
 * at +0x70) and added to the world's dynamic list.
 *
 * The cameras are the human viewer's: the third-person view behind the body at
 * the distance `HumanCamera_ThirdPersonEnter` keeps (1024, or the bound when
 * larger), the first-person view at the eye position `Human_GetEyePos`
 * computes.
 *
 * Nothing here boots a level: the game's `Human`/`Gun` tasks would bring the
 * level's task lists and HUD with them, so the viewer builds the same objects
 * and drives the same animation, bone-attachment and draw natives directly.
 *
 * The addresses are the US retail v1.0 addresses (IGI.EXE SHA-256
 * dea34892d417715873ea61d7b2ba5556655f1ad65385104348146f9679915a01).
 */
#include "runtime.h"
#include "runtime_shadow.h"
#include "runtime_vm.h"
#include "viewer.h"
#include "viewer_weapon.h"
#include "viewer_camera.h"
#include "viewer_scene.h"
#include "recomp.h"
#include "igi.h"
#include "globals.h"
#include "us_guest_types.h"

#include <ctype.h>
#include <dirent.h>
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WEAPON_ANIM 2
#define WEAPON_BODY_BONE_TYPE 0
#define WEAPON_VIEW_BONE_TYPE 5
#define WEAPON_THIRD_PERSON_DISTANCE 1024.0
#define WEAPON_FRAME_DISTANCE_SCALE 1.15
#define WEAPON_FRAME_MAX_DISTANCE 5000.0
#define WEAPON_MESH_FORMAT_SKELETON 1

/* Guest views of the structures the attachment path reads and writes. */
typedef struct ViewerBoneObject {
    uint8_t task[0x20];             /* GuestTask, not read here */
    GuestVec3d pos;                 /* 0x20 */
    uint8_t gap38[0x30];            /* 0x38 */
    int32_t skeleton;               /* 0x68: BoneObj.skel */
    int32_t skeletonUnknown;        /* 0x6C */
    uint32_t bones;                 /* 0x70: the posed Bone array */
    uint32_t model;                 /* 0x74: the VirModel */
    Matrix matrix;                  /* 0x78 */
    float radius;                   /* 0xA0: the model's bound radius */
    uint8_t tailA4[0x30];           /* 0xA4 */
    int32_t draw_mode;              /* 0xD4 */
} ViewerBoneObject;

typedef struct ViewerHumanRecord {
    uint8_t task[0x20];             /* 0x00: GuestTask */
    GuestVec3d pos;                 /* 0x20 */
    uint8_t gap38[0x30];            /* 0x38 */
    int32_t skeleton;               /* 0x68: BoneObj.skel */
    int32_t skeletonUnknown;        /* 0x6C */
    uint32_t bones;                 /* 0x70: the body's posed Bone array */
    uint8_t gap74[0x4EC - 0x74];    /* 0x74 */
    uint32_t view;                  /* 0x4EC: HumanView guest pointer */
} ViewerHumanRecord;

/* The mission record (0x4A8 bytes) as the game's own DefineMission fills it:
 * the mission's model directory/container and its level's model
 * directory/container.  LevelStart builds the same paths with
 * Game_DataSymbolLoad("LOCAL:%s", ...) and passes the container names to
 * ModelFile_Load. */
typedef struct ViewerMissionRecord {
    int32_t id;                     /* 0x000 */
    char name[0x20];                /* 0x004 */
    char unk24[0x100];              /* 0x024 */
    char unk124[0x20];              /* 0x124 */
    char alias[0x100];              /* 0x144 */
    char modelDir[0x100];           /* 0x244 */
    char levelDir[0x100];           /* 0x344 */
    char modelFile[0x20];           /* 0x444 */
    char levelFile[0x20];           /* 0x464 */
    char unk484[0x20];              /* 0x484 */
    int32_t number;                 /* 0x4A4 */
} ViewerMissionRecord;

typedef struct ViewerHumanViewRecord {
    uint8_t task[0x20];             /* 0x00: GuestTask */
    GuestVec3d pos;                 /* 0x20 */
    uint8_t gap38[0x30];            /* 0x38 */
    int32_t skeleton;               /* 0x68: BoneObj.skel */
    int32_t skeletonUnknown;        /* 0x6C */
    uint32_t bones;                 /* 0x70: the view model's posed Bone array */
    uint8_t gap74[0xD8 - 0x74];     /* 0x74 */
    uint8_t reservedD8;             /* 0xD8 */
    uint8_t inWorld;                /* 0xD9: HumanView.inWorld */
    uint8_t tail[0x328 - 0xDA];     /* 0xDA */
} ViewerHumanViewRecord;

/* The bone message `Human_GetWeaponBoneHandler` fills: the first word selects
 * the first-person view model's bone, then the bone's world position and its
 * ten-float rotation matrix. */
typedef struct ViewerHumanBoneMsg {
    int32_t firstPerson;            /* 0x00 */
    int32_t unk4;                   /* 0x04 */
    GuestVec3d pos;                 /* 0x08 */
    float matrix[10];               /* 0x20 */
} ViewerHumanBoneMsg;

/* The two MeshHeader/Model fields the viewer checks (the mesh format at +0x20
 * and the first LOD of a VirModel). */
typedef struct ViewerMeshHeader {
    uint8_t prefix0[0x20];
    uint32_t format;                /* 0x20 */
} ViewerMeshHeader;

typedef struct ViewerVirModel {
    uint32_t lods[5];               /* 0x00 */
    char name[16];                  /* 0x14 */
    uint32_t unk24;                 /* 0x24 */
    uint8_t unk28[0x14];            /* 0x28 */
    uint16_t lod_count;             /* 0x3C */
    uint16_t lod_distance[5];       /* 0x3E */
} ViewerVirModel;

static uint32_t g_weapon_object;
static uint32_t g_weapon_bone_message;
static uint32_t g_human_record;
static uint32_t g_view_record;
static uint32_t g_human_bone_object;
static int g_weapon_view_third;

static void viewer_weapon_log(const char *format, ...)
{
    va_list arguments;
    va_start(arguments, format);
    fputs("viewer-weapon: ", stdout);
    vfprintf(stdout, format, arguments);
    va_end(arguments);
    fputc('\n', stdout);
    fflush(stdout);
}

/* One recovered native through the guest call path, so an active C11 native
 * and a recompiled guest body both work. */
uint32_t viewer_weapon_call(const char *symbol_name, int argument_count,
                            const uint32_t *arguments)
{
    Ctx *context = rt_current_ctx();
    uint32_t address = src_symbol_address(symbol_name);
    if (!context || address == 0u) {
        rt_log_cat_now(RT_CAT_CORE, RT_LOG_ERROR, "viewer: no recovered symbol named %s",
                       symbol_name ? symbol_name : "(null)");
        return 0u;
    }
    return guest_call(context, address, argument_count, arguments);
}

void viewer_weapon_load_all(void)
{
    viewer_weapon_call("WeaponType_LoadAll", 0, NULL);
}

uint32_t viewer_weapon_find(const char *weapon_name)
{
    if (!weapon_name || !weapon_name[0])
        return 0u;
    int numeric = 1;
    for (const char *character = weapon_name; *character; character++) {
        if (!isdigit((unsigned char)*character)) {
            numeric = 0;
            break;
        }
    }
    if (numeric) {
        uint32_t weapon_id = (uint32_t)atoi(weapon_name);
        return viewer_weapon_call("WeaponType_Find", 1, &weapon_id);
    }
    uint32_t key = scratch_strdup_permanent(weapon_name);
    return viewer_weapon_call("WeaponType_FindByKey", 1, &key);
}

void viewer_weapon_folder_from_path(const char *script_path, char *folder, size_t folder_size)
{
    folder[0] = '\0';
    if (!script_path || !script_path[0] || folder_size == 0)
        return;
    const char *segment = script_path;
    while (*segment) {
        const char *slash = strchr(segment, '/');
        const char *backslash = strchr(segment, '\\');
        const char *end = slash;
        if (backslash && (!end || backslash < end))
            end = backslash;
        if (!end)
            end = segment + strlen(segment);
        /* The game's resource paths carry a "LOCAL:" device prefix. */
        if ((size_t)(end - segment) > 6 && tolower((unsigned char)segment[0]) == 'l' &&
            tolower((unsigned char)segment[1]) == 'o' && tolower((unsigned char)segment[2]) == 'c' &&
            tolower((unsigned char)segment[3]) == 'a' && tolower((unsigned char)segment[4]) == 'l' &&
            segment[5] == ':')
            segment += 6;
        size_t length = (size_t)(end - segment);
        if (length == 7 && strncasecmp(segment, "WEAPONS", 7) == 0 && *end) {
            const char *name = end + 1;
            const char *name_end = name;
            while (*name_end && *name_end != '/' && *name_end != '\\')
                name_end++;
            size_t name_length = (size_t)(name_end - name);
            if (name_length > 0 && name_length < folder_size) {
                memcpy(folder, name, name_length);
                folder[name_length] = '\0';
            }
            return;
        }
        if (!*end)
            break;
        segment = end + 1;
    }
}

void viewer_weapon_folder_from_shadow(char *folder, size_t folder_size)
{
    folder[0] = '\0';
    const char *shadow = rt_shadow_dir();
    if (!shadow || !shadow[0] || folder_size == 0)
        return;
    char weapons[RT_SHADOW_PATH_MAX + 16];
    snprintf(weapons, sizeof(weapons), "%s/WEAPONS", shadow);
    DIR *directory = opendir(weapons);
    if (!directory)
        return;
    struct dirent *entry;
    while ((entry = readdir(directory)) != NULL) {
        if (entry->d_name[0] == '.')
            continue;
        char script[RT_SHADOW_PATH_MAX + 280];
        snprintf(script, sizeof(script), "%s/%s/WEAPON.QVM", weapons, entry->d_name);
        FILE *probe = fopen(script, "rb");
        if (probe != NULL) {
            fclose(probe);
            snprintf(folder, folder_size, "%s", entry->d_name);
            break;
        }
    }
    closedir(directory);
}

static int viewer_weapon_equals_ignore_case(const char *left, const char *right)
{
    while (*left && *right) {
        if (tolower((unsigned char)*left) != tolower((unsigned char)*right))
            return 0;
        left++;
        right++;
    }
    return *left == '\0' && *right == '\0';
}

/* The loaded weapon definition whose DefineWeaponType name is
 * WEAPON_ID_<folder> (the game's own naming for the folder a weapon script
 * lives in). */
uint32_t viewer_weapon_from_folder(const char *folder)
{
    char wanted[160];
    snprintf(wanted, sizeof(wanted), "WEAPON_ID_%s", folder);
    uint32_t count = viewer_weapon_call("WeaponType_GetCount", 0, NULL);
    for (uint32_t index = 0; index < count; index++) {
        uint32_t index_argument = index;
        uint32_t entry = viewer_weapon_call("WeaponType_Get", 1, &index_argument);
        if (entry == 0u)
            continue;
        const GuestWeaponType *type = (const GuestWeaponType *)igi_ptr((uintptr_t)entry);
        if (viewer_weapon_equals_ignore_case(type->name, wanted))
            return entry;
    }
    return 0u;
}

static uint32_t viewer_weapon_call1(const char *symbol_name, uint32_t argument)
{
    return viewer_weapon_call(symbol_name, 1, &argument);
}

static uint32_t viewer_weapon_call2(const char *symbol_name, uint32_t first, uint32_t second)
{
    uint32_t arguments[2];
    arguments[0] = first;
    arguments[1] = second;
    return viewer_weapon_call(symbol_name, 2, arguments);
}

/* The weapon's model key is `modelKey`; the casing is not the held model. */
static void viewer_weapon_model_key(const GuestWeaponType *type, char *key, size_t key_size)
{
    snprintf(key, key_size, "%s", type->modelKey);
}

static uint32_t viewer_weapon_model_lod(uint32_t model, int *mesh_format, int *face_groups)
{
    const ViewerVirModel *vir_model = (const ViewerVirModel *)igi_ptr((uintptr_t)model);
    if (!vir_model || vir_model->lods[0] == 0u)
        return 0u;
    const GuestModelLod *lod = (const GuestModelLod *)igi_ptr((uintptr_t)vir_model->lods[0]);
    if (!lod)
        return 0u;
    const GuestMesh *mesh = (const GuestMesh *)igi_ptr((uintptr_t)lod->mesh);
    const ViewerMeshHeader *header = mesh ? (const ViewerMeshHeader *)igi_ptr((uintptr_t)mesh->header) : NULL;
    *mesh_format = header ? (int)header->format : -1;
    *face_groups = lod->count;
    return lod->mesh;
}

/* The mission's own model containers: the game's Mission_LoadAll (run by
 * Modules_Open) filled the mission table, and LevelStart reads the same record
 * fields to set Model_SetDir and call ModelFile_Load.  The mission number is
 * the section's `level` key, defaulting to the first mission. */
static int viewer_weapon_mission_containers(const RtVmSection *section,
                                            char *common_dir, size_t common_dir_size,
                                            char *common_file, size_t common_file_size,
                                            char *level_dir, size_t level_dir_size,
                                            char *level_file, size_t level_file_size)
{
    const int mission_number = section && section->level > 0 ? section->level : 1;
    const uint32_t mission = viewer_weapon_call1("Mission_Find", (uint32_t)mission_number);
    if (mission == 0u) {
        viewer_weapon_log("mission %d is not in the game's mission table", mission_number);
        return 0;
    }
    const ViewerMissionRecord *record = (const ViewerMissionRecord *)igi_ptr((uintptr_t)mission);
    const uint32_t format = igi_guest_addr((const void *)string_LOCAL_s_0053977c);
    const uint32_t common_text = scratch_alloc_permanent(256u, 4u);
    const uint32_t level_text = scratch_alloc_permanent(256u, 4u);
    if (common_text == 0u || level_text == 0u)
        return 0;
    const uint32_t model_dir_argument = mission + (uint32_t)offsetof(ViewerMissionRecord, modelDir);
    (void)viewer_weapon_call("Game_DataSymbolLoad", 3,
                             (uint32_t[]){ common_text, format, model_dir_argument });
    const uint32_t level_dir_argument = mission + (uint32_t)offsetof(ViewerMissionRecord, levelDir);
    (void)viewer_weapon_call("Game_DataSymbolLoad", 3,
                             (uint32_t[]){ level_text, format, level_dir_argument });
    snprintf(common_dir, common_dir_size, "%s", (const char *)igi_ptr((uintptr_t)common_text));
    snprintf(level_dir, level_dir_size, "%s", (const char *)igi_ptr((uintptr_t)level_text));
    snprintf(common_file, common_file_size, "%s", record->modelFile);
    snprintf(level_file, level_file_size, "%s", record->levelFile);
    viewer_weapon_log("mission %d '%s': model container '%s%s', level container '%s%s'",
                      mission_number, record->name, common_dir, common_file, level_dir, level_file);
    return 1;
}

/* Load the containers the view needs with the game's own loader: the mission's
 * animation container first (the skeleton's animation IFFs), then the weapon's
 * model key and the human/view model. */
static int viewer_weapon_load_models(const char *view, const char *model_name, const char *common_dir,
                                     const char *common_file, const char *level_dir,
                                     const char *level_file, const char *model_dir_override,
                                     const char *model_file_override, const char *weapon_model_key,
                                     uint32_t *human_model_out, uint32_t *weapon_model_out)
{
    const uint32_t animation_dir = igi_guest_addr((const void *)string_LOCAL_common_0053974c);
    (void)viewer_weapon_call1("Model_SetDir", scratch_strdup_permanent(common_dir));
    (void)viewer_weapon_call1("Model_SetAnimDir", animation_dir);
    const uint32_t animations = viewer_weapon_call1("ModelFile_Load",
                                                    scratch_strdup_permanent(common_file));
    viewer_weapon_log("animation container '%s%s' -> %08X", common_dir, common_file, animations);

    const int third = viewer_weapon_equals_ignore_case(view, "third");
    (void)viewer_weapon_call1("VirModel_Add", scratch_strdup_permanent(weapon_model_key));
    if (!third)
        (void)viewer_weapon_call1("VirModel_Add", scratch_strdup_permanent(model_name));
    uint32_t loaded = viewer_weapon_call1("ModelFile_Load", scratch_strdup_permanent(common_file));
    viewer_weapon_log("weapon container '%s%s' -> %08X", common_dir, common_file, loaded);
    uint32_t weapon_model = viewer_weapon_call1("VirModel_Find", scratch_strdup_permanent(weapon_model_key));
    const char *weapon_source_dir = common_dir;
    const char *weapon_source_file = common_file;
    uint32_t human_model = 0u;
    const char *human_dir = model_dir_override && model_dir_override[0]
                                ? model_dir_override
                                : (third ? level_dir : common_dir);
    const char *human_file = model_file_override && model_file_override[0]
                                 ? model_file_override
                                 : (third ? level_file : common_file);
    if (weapon_model == 0u || third) {
        (void)viewer_weapon_call1("Model_SetDir", scratch_strdup_permanent(level_dir));
        if (third)
            (void)viewer_weapon_call1("VirModel_Add", scratch_strdup_permanent(model_name));
        loaded = viewer_weapon_call1("ModelFile_Load", scratch_strdup_permanent(level_file));
        viewer_weapon_log("level container '%s%s' -> %08X", level_dir, level_file, loaded);
        if (weapon_model == 0u) {
            weapon_model = viewer_weapon_call1("VirModel_Find",
                                               scratch_strdup_permanent(weapon_model_key));
            weapon_source_dir = level_dir;
            weapon_source_file = level_file;
        }
        if (third)
            human_model = viewer_weapon_call1("VirModel_Find", scratch_strdup_permanent(model_name));
    } else {
        human_model = viewer_weapon_call1("VirModel_Find", scratch_strdup_permanent(model_name));
    }
    int mesh_format = -1;
    int face_groups = 0;
    (void)viewer_weapon_model_lod(weapon_model, &mesh_format, &face_groups);
    viewer_weapon_log("weapon model '%s' from '%s%s': VirModel %08X, mesh format %d, %d face group(s)",
                      weapon_model_key, weapon_source_dir, weapon_source_file, weapon_model,
                      mesh_format, face_groups);
    if (weapon_model == 0u || face_groups <= 0 ||
        (mesh_format != 0 && mesh_format != 3)) {
        viewer_weapon_log("weapon model '%s' is not a rigid model this view can draw", weapon_model_key);
        return 0;
    }
    const ViewerVirModel *vir_human = (const ViewerVirModel *)igi_ptr((uintptr_t)human_model);
    int human_format = -1;
    int human_groups = 0;
    if (vir_human)
        (void)viewer_weapon_model_lod(human_model, &human_format, &human_groups);
    viewer_weapon_log("human model '%s' from '%s%s': VirModel %08X, mesh format %d, %d face group(s)",
                      model_name, human_dir, human_file, human_model, human_format, human_groups);
    if (human_model == 0u || human_groups <= 0 || human_format != WEAPON_MESH_FORMAT_SKELETON) {
        viewer_weapon_log("human model '%s' is not a skeleton (bone) mesh", model_name);
        return 0;
    }
    (void)viewer_weapon_call("Direct3DRender_InitModels", 0, NULL);
    *human_model_out = human_model;
    *weapon_model_out = weapon_model;
    return 1;
}

/* ---- objects and the bone attachment ------------------------------------ */

static uint32_t viewer_weapon_create_bone_object(uint32_t world, uint32_t model, uint32_t bone_type)
{
    const uint32_t object_type = viewer_weapon_call("BoneDynCubeObj_GetType", 0, NULL);
    if (object_type == 0u)
        return 0u;
    const uint32_t object = viewer_weapon_call("Task_New", 3, (uint32_t[]){ 0u, object_type, 0u });
    if (object == 0u)
        return 0u;
    ViewerBoneObject *bone_object = (ViewerBoneObject *)igi_ptr((uintptr_t)object);
    bone_object->pos.x = 0.0;
    bone_object->pos.y = 0.0;
    bone_object->pos.z = 0.0;
    (void)viewer_weapon_call("BoneDynCubeObj_Init_004D9620", 4,
                             (uint32_t[]){ world, object, bone_type, model });
    (void)viewer_weapon_call2("BoneDynCubeObj_SetModel", object, model);
    bone_object->draw_mode = 0;
    (void)viewer_weapon_call("DynCube_ListAdd", 3, (uint32_t[]){ world, object, 1u });
    return object;
}

static uint32_t viewer_weapon_create_rigid_object(uint32_t world, uint32_t model)
{
    const uint32_t object_type = viewer_weapon_call("RigidDynCubeObj_GetType", 0, NULL);
    if (object_type == 0u)
        return 0u;
    const uint32_t object = viewer_weapon_call("Task_New", 3, (uint32_t[]){ 0u, object_type, 0u });
    if (object == 0u)
        return 0u;
    GuestRigidDynCubeObj *rigid = (GuestRigidDynCubeObj *)igi_ptr((uintptr_t)object);
    rigid->pos.x = 0.0;
    rigid->pos.y = 0.0;
    rigid->pos.z = 0.0;
    (void)viewer_weapon_call("RigidDynCubeObj_Init", 3, (uint32_t[]){ world, object, model });
    rigid->hidden = 0;
    (void)viewer_weapon_call("DynCube_ListAdd", 3, (uint32_t[]){ world, object, 1u });
    return object;
}

/* The eye offset `Human_GetEyePos` adds to a human's position (standing eye
 * height), read from the game's own routine on a zeroed human record. */
static double viewer_weapon_eye_height(uint32_t human_record)
{
    const uint32_t eye = heap_alloc(24u);
    if (eye == 0u || human_record == 0u)
        return 0.0;
    double *eye_position = (double *)igi_ptr(eye);
    eye_position[0] = 0.0;
    eye_position[1] = 0.0;
    eye_position[2] = 0.0;
    (void)viewer_weapon_call2("Human_GetEyePos", eye, human_record);
    return eye_position[2];
}

/* Place the weapon object at the bone `Human_GetWeaponBoneHandler` returns,
 * copying the bone's world position and rotation into the object's transform
 * fields the way `Gun_MoveHandler` copies the weapon bone message into the gun
 * object. */
static void viewer_weapon_attach(void)
{
    if (g_weapon_object == 0u || g_human_record == 0u || g_weapon_bone_message == 0u)
        return;
    ViewerHumanBoneMsg *message = (ViewerHumanBoneMsg *)igi_ptr(g_weapon_bone_message);
    message->firstPerson = g_weapon_view_third ? 0 : 1;
    message->unk4 = 0;
    (void)viewer_weapon_call2("Human_GetWeaponBoneHandler", g_human_record, g_weapon_bone_message);
    GuestRigidDynCubeObj *weapon = (GuestRigidDynCubeObj *)igi_ptr(g_weapon_object);
    weapon->pos = message->pos;
    memcpy(&weapon->matrix, message->matrix, sizeof(weapon->matrix));
}

static void viewer_weapon_pose(void)
{
    if (g_human_bone_object != 0u) {
        (void)viewer_weapon_call2("BoneObj_Update", g_human_bone_object + 0x78u,
                                  g_human_bone_object + 0x68u);
    }
    viewer_weapon_attach();
}

static int viewer_weapon_is_first(const char *view)
{
    if (!view || !view[0])
        return 0;
    return strcmp(view, "first") == 0 || strcmp(view, "first-person") == 0 ||
           strcmp(view, "firstperson") == 0 || strcmp(view, "1") == 0 ||
           strcmp(view, "1pp") == 0 || strcmp(view, "fpp") == 0;
}

int viewer_weapon_model_start(void)
{
    const ViewerConfig *config = viewer_config();
    const RtVmSection *section = rt_vm_section();
    if (!config || !section)
        return 0;

    g_weapon_view_third = !viewer_weapon_is_first(section->human_view);
    viewer_weapon_log("view %s person", g_weapon_view_third ? "third" : "first");

    /* The sound half of the section loads sound defs and the weapon
     * definitions once for both halves: only load them when nothing did. */
    if (viewer_weapon_call("WeaponType_GetCount", 0, NULL) == 0u)
        (void)viewer_weapon_call("WeaponType_LoadAll", 0, NULL);
    uint32_t weapon_type = 0u;
    if (config->weapon && config->weapon[0]) {
        weapon_type = viewer_weapon_find(config->weapon);
        if (weapon_type == 0u)
            viewer_weapon_log("no weapon definition for '%s' (weapon id or model key)",
                              config->weapon);
    } else {
        char folder[128] = "";
        viewer_weapon_folder_from_path(config->script, folder, sizeof(folder));
        if (!folder[0])
            viewer_weapon_folder_from_shadow(folder, sizeof(folder));
        if (folder[0]) {
            weapon_type = viewer_weapon_from_folder(folder);
            if (weapon_type == 0u)
                viewer_weapon_log("no weapon definition loaded for the folder '%s' being run", folder);
        } else {
            viewer_weapon_log("no weapon named: the section names none and no weapon script is being run");
        }
    }
    if (weapon_type == 0u)
        return 0;
    const GuestWeaponType *type = (const GuestWeaponType *)igi_ptr((uintptr_t)weapon_type);
    char weapon_model_key[16];
    viewer_weapon_model_key(type, weapon_model_key, sizeof(weapon_model_key));
    viewer_weapon_log("weapon id %d '%s' model key '%s' casing '%s'", type->id, type->name,
                      weapon_model_key, type->casing);

    const char *model_name = config->model && config->model[0]
                                 ? config->model
                                 : (g_weapon_view_third ? "000_01_1" : "005_01_1");
    char common_dir[256], common_file[32], level_dir[256], level_file[32];
    if (!viewer_weapon_mission_containers(section, common_dir, sizeof(common_dir),
                                          common_file, sizeof(common_file),
                                          level_dir, sizeof(level_dir),
                                          level_file, sizeof(level_file)))
        return 0;
    uint32_t human_model = 0u;
    uint32_t weapon_model = 0u;
    if (!viewer_weapon_load_models(g_weapon_view_third ? "third" : "first", model_name,
                                   common_dir, common_file, level_dir, level_file,
                                   config->model_dir, config->model_file, weapon_model_key,
                                   &human_model, &weapon_model))
        return 0;

    const float radius = viewer_scene_model_radius(human_model);
    g_human_record = heap_alloc(0x4F0u);
    g_view_record = heap_alloc(0x328u);
    g_weapon_bone_message = heap_alloc((uint32_t)sizeof(ViewerHumanBoneMsg));
    if (g_human_record == 0u || g_view_record == 0u || g_weapon_bone_message == 0u)
        return 0;
    memset(igi_ptr(g_human_record), 0, 0x4F0u);
    memset(igi_ptr(g_view_record), 0, 0x328u);
    memset(igi_ptr(g_weapon_bone_message), 0, sizeof(ViewerHumanBoneMsg));
    const double eye_height = viewer_weapon_eye_height(g_human_record);
    if (eye_height <= 0.0) {
        viewer_weapon_log("Human_GetEyePos returned no eye height");
        return 0;
    }

    ViewerSceneConfig scene_config;
    viewer_scene_defaults(&scene_config);
    viewer_scene_load_config(config->ini_path, config->section, &scene_config);
    scene_config.auto_frame = 0;
    scene_config.camera_up[0] = 0.0f;
    scene_config.camera_up[1] = 0.0f;
    scene_config.camera_up[2] = -1.0f;
    const double facing[3] = { 0.0, 1.0, 0.0 };
    double camera_distance = (double)radius * WEAPON_FRAME_DISTANCE_SCALE;
    if (camera_distance < WEAPON_THIRD_PERSON_DISTANCE)
        camera_distance = WEAPON_THIRD_PERSON_DISTANCE;
    if (camera_distance > WEAPON_FRAME_MAX_DISTANCE)
        camera_distance = WEAPON_FRAME_MAX_DISTANCE;
    if (g_weapon_view_third) {
        /* Initial third-person placement (behind and to the right of the body);
         * once the weapon bone is posed the camera is re-aimed at the hand. */
        const double shoulder_offset = (double)radius * 0.28;
        scene_config.camera_pos[0] = (float)(shoulder_offset * facing[1] - facing[0] * camera_distance);
        scene_config.camera_pos[1] = (float)(-facing[1] * camera_distance);
        scene_config.camera_pos[2] = (float)(eye_height * 0.85);
        scene_config.camera_target[0] = (float)(shoulder_offset * 0.35);
        scene_config.camera_target[1] = 0.0f;
        scene_config.camera_target[2] = (float)(eye_height * 0.45);
        viewer_weapon_log("view third-person: eye behind the model at %.0f (shoulder offset %.0f), "
                          "bound radius %.2f, eye height %.2f",
                          camera_distance, shoulder_offset, radius, eye_height);
    } else {
        scene_config.camera_pos[0] = 0.0f;
        scene_config.camera_pos[1] = 0.0f;
        scene_config.camera_pos[2] = (float)eye_height;
        scene_config.camera_target[0] = (float)facing[0];
        scene_config.camera_target[1] = (float)facing[1];
        scene_config.camera_target[2] = (float)eye_height;
        viewer_weapon_log("view first-person: eye at the human's eyes (height %.2f)", eye_height);
    }
    if (viewer_scene_init(&scene_config, human_model) != 0)
        return 0;
    const uint32_t world = viewer_scene_world();
    (void)viewer_camera_init(&scene_config);

    const uint32_t bone_type = g_weapon_view_third ? WEAPON_BODY_BONE_TYPE : WEAPON_VIEW_BONE_TYPE;
    g_human_bone_object = viewer_weapon_create_bone_object(world, human_model, bone_type);
    if (g_human_bone_object == 0u)
        return 0;
    ViewerBoneObject *human_object = (ViewerBoneObject *)igi_ptr(g_human_bone_object);
    ViewerHumanRecord *human_record = (ViewerHumanRecord *)igi_ptr(g_human_record);
    human_record->bones = human_object->bones;
    if (g_weapon_view_third) {
        human_record->pos.x = human_object->pos.x;
        human_record->pos.y = human_object->pos.y;
        human_record->pos.z = human_object->pos.z;
    } else {
        human_object->pos.z = eye_height;
        ViewerHumanViewRecord *view_record = (ViewerHumanViewRecord *)igi_ptr(g_view_record);
        view_record->pos.x = 0.0;
        view_record->pos.y = 0.0;
        view_record->pos.z = eye_height;
        view_record->bones = human_object->bones;
        view_record->inWorld = 1u;
        human_record->view = g_view_record;
    }
    (void)viewer_weapon_call("Human_PlayAnim", 4,
                             (uint32_t[]){ g_human_bone_object, (uint32_t)WEAPON_ANIM, 0u, 0u });
    (void)viewer_weapon_call2("BoneObj_Update", g_human_bone_object + 0x78u, g_human_bone_object + 0x68u);

    g_weapon_object = viewer_weapon_create_rigid_object(world, weapon_model);
    if (g_weapon_object == 0u)
        return 0;
    viewer_weapon_attach();
    const ViewerHumanBoneMsg *placed = (const ViewerHumanBoneMsg *)igi_ptr(g_weapon_bone_message);
    if (g_weapon_view_third) {
        /* Over-the-shoulder framing from the weapon they hold: the eye sits
         * behind and to the right of the body and looks at the hand the bone
         * handler placed the weapon in, so the weapon is in view. */
        const double azimuth = 1.20;
        const double target[3] = { placed->pos.x * 0.5, placed->pos.y * 0.5,
                                   placed->pos.z + eye_height * 0.25 };
        double eye[3];
        const double hand_distance = camera_distance * 0.72;
        eye[0] = target[0] + sin(azimuth) * hand_distance;
        eye[1] = target[1] - cos(azimuth) * hand_distance;
        eye[2] = target[2] + eye_height * 0.25;
        double forward[3] = { target[0] - eye[0], target[1] - eye[1], target[2] - eye[2] };
        const double forward_length = sqrt(forward[0] * forward[0] + forward[1] * forward[1] +
                                           forward[2] * forward[2]);
        if (forward_length > 1.0e-6) {
            forward[0] /= forward_length;
            forward[1] /= forward_length;
            forward[2] /= forward_length;
        }
        double current_eye[3];
        double current_forward[3];
        float fov = 0.0f;
        viewer_scene_camera_state(current_eye, current_forward, &fov);
        viewer_scene_camera_move(eye, forward, fov);
        viewer_weapon_log("view third-person: over-the-shoulder camera at %.0f %.0f %.0f "
                          "looking at %.0f %.0f %.0f",
                          eye[0], eye[1], eye[2], target[0], target[1], target[2]);
    }
    viewer_weapon_log("object %08X (bone type %u), weapon object %08X, animation item %d, "
                      "bone position %.1f %.1f %.1f",
                      g_human_bone_object, bone_type, g_weapon_object, WEAPON_ANIM,
                      placed->pos.x, placed->pos.y, placed->pos.z);
    return 1;
}

void viewer_weapon_model_frame(void)
{
    if (g_weapon_object == 0u)
        return;
    viewer_weapon_pose();
    viewer_scene_frame();
}
