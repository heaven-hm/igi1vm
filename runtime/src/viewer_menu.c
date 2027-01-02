/* VM Runtime viewer: a section with `kind = menu` draws the game's own menu
 * screen, built by the game's own menu code from the section's script.
 *
 * The game builds every menu the same way: `MenuManager_New` loads the menu
 * script (a compiled QVM image) and runs it in the game's script VM, which
 * creates the `MenuManager`, its `MenuScreen`s and every `MenuFrame`,
 * `MenuText` and menu box item the script declares. The manager then runs in
 * the flow: its run handler (`MenuManager_Run`) is the screen state machine
 * (open, fade, input, popup) and its draw handler renders the current screen
 * through the game's menu draw path. The viewer owns a screen task for the
 * menu to hang in, calls the game's own `MenuManager_New` with the section's
 * script and drives the manager's run handler and the screen's draw pass once
 * per frame.
 *
 * Only the menu is drawn: no human, no player, no level. The menu is the one
 * the script declares, read through the game's file layer, so a copy of the
 * script in the shadow directory (`--shadow`) is the one the manager builds
 * the screen from.
 */
#include "viewer_menu.h"
#include "viewer.h"
#include "runtime.h"
#include "igi.h"
#include "us_guest_types.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static uint32_t g_menu_root_task;    /* the root task the screen hangs under */
static uint32_t g_menu_screen_task;  /* the game's Screen task the menu opens in */
static uint32_t g_menu_manager;      /* the MenuManager task the script built */

static void viewer_menu_log(const char *format, ...)
{
    va_list arguments;
    va_start(arguments, format);
    fputs("viewer-menu: ", stdout);
    vfprintf(stdout, format, arguments);
    va_end(arguments);
    fputc('\n', stdout);
    fflush(stdout);
}

/* One recovered native through the guest call path, so an active C11 native
 * and a recompiled guest body both work. */
static uint32_t viewer_menu_call(const char *symbol_name, int argument_count, const uint32_t *arguments)
{
    Ctx *context = rt_current_ctx();
    uint32_t address = src_symbol_address(symbol_name);
    if (!context || address == 0u) {
        viewer_menu_log("no recovered symbol named %s", symbol_name ? symbol_name : "(null)");
        return 0u;
    }
    return guest_call(context, address, argument_count, arguments);
}

/* The menu script's own conditions call the level flow's predicates
 * (LevelFlow_LevelFailed, LevelFlow_IsCountryUSA) and read the flow block at
 * its global pointer. A viewer run has no level, so the script's evaluate step
 * gets a zeroed flow block: no level failed, no ticks, no hour. */
static uint32_t viewer_menu_level_flow(void)
{
    uint32_t level_flow = us_guest_read_u32_global(US_LEVEL_FLOW_PTR_ADDR);
    if (level_flow != 0u)
        return level_flow;
    uint32_t alloc_arguments[2] = { (uint32_t)sizeof(GuestLevelFlow), 4u };
    level_flow = viewer_menu_call("Mem_Alloc", 2, alloc_arguments);
    if (level_flow == 0u)
        return 0u;
    memset((void *)igi_ptr((uintptr_t)level_flow), 0, sizeof(GuestLevelFlow));
    *(uint32_t *)(g_mem + US_LEVEL_FLOW_PTR_ADDR) = level_flow;
    return level_flow;
}

/* The first MenuScreen the script declared for the manager (`Current
 * menuscreen`): the screen the manager opens. */
static uint32_t viewer_menu_current_screen(uint32_t menu_manager)
{
    const GuestMenuManager *manager = (const GuestMenuManager *)igi_ptr((uintptr_t)menu_manager);
    return (uint32_t)manager->screen;
}

int viewer_menu_start(const char *script_path)
{
    if (!script_path || !script_path[0]) {
        viewer_menu_log("no menu script named (set `script` in the section)");
        return 0;
    }

    /* The game's language alias and the computer/status resources the menu's
     * text and fonts resolve through are set and loaded by the flow's config
     * step, which a viewer run does not reach. */
    viewer_menu_call("Config_Apply", 0, NULL);
    viewer_menu_call("ComputerRes_Load", 0, NULL);
    viewer_menu_level_flow();

    /* The task tree the menu hangs in: the game's root task, then the Screen
     * task the flow would hold (Flow_GetScreen) as the menu manager's parent. */
    uint32_t root_type = viewer_menu_call("Task_GetRootType", 0, NULL);
    uint32_t root_arguments[3] = { 0u, root_type, 0u };
    g_menu_root_task = viewer_menu_call("Task_New", 3, root_arguments);
    uint32_t screen_arguments[1] = { g_menu_root_task };
    g_menu_screen_task = viewer_menu_call("Screen_New", 1, screen_arguments);
    if (g_menu_root_task == 0u || g_menu_screen_task == 0u) {
        viewer_menu_log("could not create the screen task the menu opens in");
        return 0;
    }

    /* The game's own menu builder: loads the script (the shadowed copy when a
     * shadow directory is configured), runs it in the script VM and returns
     * the MenuManager it created. The manager does not own the display mode:
     * the viewer's display already exists, so the game's display mode stays. */
    uint32_t script_address = scratch_strdup_permanent(script_path);
    uint32_t menu_arguments[5] = {
        g_menu_screen_task,
        script_address,
        0u, /* ownsDisplay: the viewer owns the display */
        1u, /* start: open the script's first screen */
        0u  /* idleTimeout: none */
    };
    g_menu_manager = viewer_menu_call("MenuManager_New", 5, menu_arguments);
    if (g_menu_manager == 0u) {
        viewer_menu_log("menu script '%s' built no menu manager", script_path);
        return 0;
    }

    /* The menu's own resources: its fonts, sprites, pictures and the language
     * resource the menu text resolves through. */
    uint32_t manager_argument = g_menu_manager;
    viewer_menu_call("MenuManager_LoadResources", 1, &manager_argument);

    /* The screen names its pictures by resource name; resolving them after the
     * resource load is the game's own menu-screen data handler, the same call
     * the param change makes at creation — now with the resources loaded. */
    uint32_t screen_id = viewer_menu_current_screen(g_menu_manager);
    uint32_t screen_id_argument = screen_id;
    uint32_t current_screen = screen_id ? viewer_menu_call("Task_FindById", 1, &screen_id_argument) : 0u;
    if (current_screen != 0u) {
        uint32_t data_arguments[2] = { current_screen, 0u };
        viewer_menu_call("MenuScreen_UpdateInternalDataHandler", 2, data_arguments);
    }

    uint32_t level_flow = us_guest_read_u32_global(US_LEVEL_FLOW_PTR_ADDR);
    if (level_flow != 0u)
        ((GuestLevelFlow *)igi_ptr((uintptr_t)level_flow))->menu = g_menu_manager;

    viewer_menu_log("menu '%s' built: manager %08X screen task %08X screen %u", script_path,
                    g_menu_manager, g_menu_screen_task, current_screen);
    return 1;
}

void viewer_menu_frame(void)
{
    if (g_menu_manager == 0u || g_menu_screen_task == 0u)
        return;

    /* The game's own frame for a menu: the Screen task's run handler
     * (`SubLevel_Run`) runs every child's run handler — the menu manager's
     * state machine — and `Screen_Draw` is the game's draw pass, which calls
     * each child's draw handler (the manager's menu draw) inside a
     * Display_NextFrame / Display_EndFrame frame. */
    uint32_t screen_argument = g_menu_screen_task;
    viewer_menu_call("SubLevel_Run", 1, &screen_argument);
    viewer_menu_call("Screen_Draw", 1, &screen_argument);
}
