/* VM Runtime viewer: a vehicle / placed 3D object from a level's OBJECTS.QVM
 * (`kind = vehicle`).
 *
 * A level's 3D objects are the tasks its OBJECTS.QVM creates through the
 * game's script VM: a `Car` placement carries the task's id and name ("Truck
 * which Jones will steal"), its position and orientation, and the model key
 * it draws ("622_01_1").  The vehicle's definition — its mass, size, wheels
 * and the model its wheels draw — is the vehicle script in physicsobj/
 * (physicsobj/CARS/<name>/CAR.QVM), which the game's PhysicsObjLoad parses
 * (DefinePhysicsObjType).
 *
 * The section names the inputs:
 *
 *     [vehicle]
 *     kind   = vehicle
 *     level  = 1                 ; the mission whose OBJECTS script is run
 *     asset  = 1099              ; the placement's task id in OBJECTS.QVM
 *     script = LOCAL:MISSIONS/location0/LEVEL1/OBJECTS.QVM   ; optional
 *
 * `viewer_level_start` builds the level (world, terrain, model containers,
 * the mission's resources and task context) and runs the edited OBJECTS.QVM
 * through the game's own `Level_Load`, so every `Task_New` runs its task
 * type's create handler and the changed-event broadcast runs each placed
 * object's ParamsChanged (Car_ParamsChanged loads the vehicle's model with
 * VirModel_Find + RigidDynCubeObj_SetModel, binds its physics type with
 * PhysicsObjType_Find + PhysicsObj_SetPhysType and builds its wheels with
 * Car_InitWheels).  This module then selects the placed vehicle the section
 * names, reports the placement's own script/id values and the vehicle
 * definition the vehicle script registered, and frames the camera on it.
 *
 * An edited vehicle script (the shadow copy of physicsobj/CARS/<name>/CAR.QVM)
 * changes the definition the game registers; an edited OBJECTS.QVM changes
 * the placement's id, name, model key and position — both are read back here
 * and drawn by the game's own object code.
 */
#include "recomp.h"
#include "runtime.h"
#include "viewer.h"
#include "viewer_scene.h"
#include "viewer_vehicle.h"
#include "igi.h"
#include "us_guest_types.h"

#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Camera framing of the placed object: the eye sits a little more than one
 * bound radius from the object's position, 20 degrees above the horizon, on
 * the -Y side (the model viewer's own framing). */
#define VEHICLE_FRAME_DISTANCE_SCALE 1.6
#define VEHICLE_FRAME_ELEVATION_DEG 20.0
#define VEHICLE_FRAME_MAX_DISTANCE 200000.0

/* The placed task's layout: a RigidDynCubeObj (0xF0 bytes; its world position
 * at +0x20 and its VirModel at +0x6C) followed by the vehicle fields
 * Car_ParseDef fills.  The model key is the String16 the task's `Model`
 * parameter stores at +0x154; Car_ParamsChanged reads it there. */
typedef struct ViewerVehicleTask {
    GuestRigidDynCubeObj object;    /* 0x000 */
    uint8_t gapF0[0x154 - 0xF0];    /* 0x0F0 */
    char model_key[16];             /* 0x154: the model name the vehicle draws */
} ViewerVehicleTask;

/* PhysicsObjType: the definition a vehicle script registered.  The model key
 * the script names is the String16 at +0x138 (the value PhysicsObjType_Find
 * compares); the definition's own name and description are the strings
 * before it and its size and mass follow the type word. */
typedef struct ViewerPhysicsType {
    uint16_t kind;                  /* 0x000: the task type the script defines for */
    int32_t index;                  /* 0x004 */
    float mass;                     /* 0x008 */
    float size[3];                  /* 0x00C */
    char labels[0x20];              /* 0x018 */
    char details[0x100];            /* 0x038 */
    char model_key[16];             /* 0x138 */
} ViewerPhysicsType;

static uint32_t g_vehicle_object;
static uint32_t g_vehicle_model;

static void viewer_vehicle_log(const char *format, ...)
{
    va_list arguments;
    va_start(arguments, format);
    fputs("viewer-vehicle: ", stdout);
    vfprintf(stdout, format, arguments);
    va_end(arguments);
    fputc('\n', stdout);
    fflush(stdout);
}

/* One recovered native through the guest call path, so an active C11 native
 * and a recompiled guest body both work. */
static uint32_t viewer_vehicle_call(const char *symbol_name, int argument_count,
                                    const uint32_t *arguments)
{
    Ctx *context = rt_current_ctx();
    uint32_t address = src_symbol_address(symbol_name);
    if (!context || address == 0u) {
        viewer_vehicle_log("no recovered symbol named %s", symbol_name ? symbol_name : "(null)");
        return 0u;
    }
    return guest_call(context, address, argument_count, arguments);
}

static uint32_t viewer_vehicle_call1(const char *symbol_name, uint32_t argument)
{
    return viewer_vehicle_call(symbol_name, 1, &argument);
}

static uint32_t viewer_vehicle_call2(const char *symbol_name, uint32_t first, uint32_t second)
{
    uint32_t arguments[2];
    arguments[0] = first;
    arguments[1] = second;
    return viewer_vehicle_call(symbol_name, 2, arguments);
}

/* The task type's own name (TaskType_GetName): a guest pointer to the name
 * string. */
static uint32_t viewer_vehicle_type_name(uint16_t type)
{
    return viewer_vehicle_call1("TaskType_GetName", (uint32_t)type);
}

/* 1 when the task type's name is one of the vehicles the game's vehicle module
 * defines: the placed objects whose OBJECTS.QVM task is a vehicle. */
static int viewer_vehicle_is_vehicle_name(const char *type_name)
{
    if (!type_name || !type_name[0])
        return 0;
    return strcmp(type_name, "Car") == 0 || strcmp(type_name, "Heli") == 0 ||
           strcmp(type_name, "Plane") == 0 || strcmp(type_name, "Train") == 0;
}

/* The placement id the section names (OBJECTS.QVM's Task_New id), or — when
 * the section names none — the first vehicle task the level task holds, found
 * through the game's own task-type lookup and child search. */
static uint32_t viewer_vehicle_find_task(const char *placement)
{
    if (placement && placement[0] && placement[0] >= '0' && placement[0] <= '9') {
        const int task_id = atoi(placement);
        const uint32_t task = viewer_vehicle_call1("Task_FindById", (uint32_t)task_id);
        if (task == 0u) {
            viewer_vehicle_log("no task with id %d in the level's OBJECTS script", task_id);
            return 0u;
        }
        return task;
    }
    /* No id named: the level's task-id table is what Task_FindById reads;
     * walk it and take the first placed task whose type a vehicle. */
    for (uint32_t task_id = 0; task_id <= 0xFFFu; task_id++) {
        const uint32_t task = viewer_vehicle_call1("Task_FindById", task_id);
        if (task == 0u)
            continue;
        const GuestTask *task_record = (const GuestTask *)igi_ptr(task);
        const uint32_t name_address = viewer_vehicle_type_name(task_record->type);
        const char *type_name = name_address ? (const char *)igi_ptr(name_address) : "";
        if (viewer_vehicle_is_vehicle_name(type_name))
            return task;
    }
    return 0u;
}

static void viewer_vehicle_report_task(uint32_t task, const char *placement)
{
    const GuestTask *task_record = (const GuestTask *)igi_ptr(task);
    const uint32_t name_address = viewer_vehicle_type_name(task_record->type);
    const char *type_name = name_address ? (const char *)igi_ptr(name_address) : "";

    const uint32_t buffer = heap_alloc(256u);
    char task_name[256];
    task_name[0] = '\0';
    if (buffer != 0u) {
        uint32_t arguments[2];
        arguments[0] = buffer;
        arguments[1] = task;
        (void)viewer_vehicle_call("Task_GetName", 2, arguments);
        const char *name = (const char *)igi_ptr(buffer);
        if (name)
            snprintf(task_name, sizeof(task_name), "%s", name);
    }

    const ViewerVehicleTask *placed = (const ViewerVehicleTask *)igi_ptr(task);
    char model_key[16];
    snprintf(model_key, sizeof(model_key), "%s", placed->model_key);
    viewer_vehicle_log("task %s type '%s' name '%s' model '%s' position (%.1f %.1f %.1f)",
                       placement && placement[0] ? placement : "(first vehicle)", type_name,
                       task_name, model_key, placed->object.pos.x, placed->object.pos.y,
                       placed->object.pos.z);
}

/* The definition the vehicle script registered for the placed model key: the
 * vehicle's own name, description, mass and size from DefinePhysicsObjType. */
static void viewer_vehicle_report_definition(const char *model_key)
{
    if (!model_key || !model_key[0])
        return;
    const uint32_t physics_type =
        viewer_vehicle_call1("PhysicsObjType_Find", scratch_strdup_permanent(model_key));
    if (physics_type == 0u) {
        viewer_vehicle_log("no physics-object definition for model key '%s' "
                           "(no vehicle script defines it)", model_key);
        return;
    }
    const ViewerPhysicsType *definition = (const ViewerPhysicsType *)igi_ptr(physics_type);
    viewer_vehicle_log("vehicle definition '%s' ('%s') for '%s': type %u, mass %.1f, "
                       "size %.2f %.2f %.2f",
                       definition->labels, definition->details, definition->model_key,
                       (uint32_t)definition->kind, (double)definition->mass,
                       (double)definition->size[0], (double)definition->size[1],
                       (double)definition->size[2]);
}

/* Frame the placed object by its own bound radius, around its placed position. */
static void viewer_vehicle_frame_camera(uint32_t task, uint32_t model)
{
    const ViewerVehicleTask *placed = (const ViewerVehicleTask *)igi_ptr(task);
    const double target[3] = { placed->object.pos.x, placed->object.pos.y, placed->object.pos.z };
    const float radius = viewer_scene_model_radius(model);
    double distance = radius > 0.0f ? (double)radius * VEHICLE_FRAME_DISTANCE_SCALE : 1.0;
    if (distance > VEHICLE_FRAME_MAX_DISTANCE)
        distance = VEHICLE_FRAME_MAX_DISTANCE;
    const double elevation = VEHICLE_FRAME_ELEVATION_DEG * 3.14159265358979323846 / 180.0;
    /* The level is Z-up: the eye sits on the -Y side of the object and above
     * it, the same side the level viewer's overview camera uses. */
    double eye[3];
    eye[0] = target[0];
    eye[1] = target[1] - distance * cos(elevation);
    eye[2] = target[2] + distance * sin(elevation);
    double forward[3] = { target[0] - eye[0], target[1] - eye[1], target[2] - eye[2] };
    double length = sqrt(forward[0] * forward[0] + forward[1] * forward[1] + forward[2] * forward[2]);
    if (length < 1.0e-6)
        length = 1.0;
    forward[0] /= length;
    forward[1] /= length;
    forward[2] /= length;
    viewer_scene_camera_move(eye, forward, 45.0f);
    viewer_vehicle_log("camera eye (%.1f %.1f %.1f) target (%.1f %.1f %.1f) bound radius %.2f",
                       eye[0], eye[1], eye[2], target[0], target[1], target[2], (double)radius);
}

int viewer_vehicle_start(const char *placement)
{
    const ViewerConfig *config = viewer_config();
    if (!config || !config->vehicle)
        return 0;

    /* The level the placement belongs to: its world, terrain, model
     * containers, resources, task context and the edited OBJECTS script the
     * game's own loader runs. */
    if (!viewer_level_start(config->script))
        return 0;

    const uint32_t task = viewer_vehicle_find_task(placement);
    if (task == 0u) {
        viewer_vehicle_log("no placed vehicle task found; the level script placed none");
        return 0;
    }
    viewer_vehicle_report_task(task, placement);

    const ViewerVehicleTask *placed = (const ViewerVehicleTask *)igi_ptr(task);
    char model_key[16];
    snprintf(model_key, sizeof(model_key), "%s", placed->model_key);
    const uint32_t model = viewer_vehicle_call1("VirModel_Find", scratch_strdup_permanent(model_key));
    if (model == 0u) {
        viewer_vehicle_log("model '%s' could not be resolved", model_key);
        return 0;
    }
    viewer_vehicle_report_definition(model_key);
    g_vehicle_model = model;
    g_vehicle_object = task;
    viewer_vehicle_frame_camera(task, model);
    viewer_vehicle_log("object %08X (type %u) model %08X", task,
                       (uint32_t)((const GuestTask *)igi_ptr(task))->type, model);
    return 1;
}

void viewer_vehicle_frame(void)
{
    if (g_vehicle_object == 0u)
        return;
    viewer_scene_frame();
}
