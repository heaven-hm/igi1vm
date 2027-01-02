/* Host bridge for the VM Runtime linked into the engine.
 *
 * The engine's boot entry and Win32 file shim call through `rt_host_bridge()`
 * (runtime/include/runtime_host.h in extern/igi-engine).  The VM Runtime links
 * this table so the engine's igi1vm host gets the lifecycle CLI, the section
 * and shadow configuration, the playable-mode budget, the section log line
 * and the shadow file overlay; a plain engine executable links none of it.
 */
#include "runtime_host.h"
#include "runtime_cli.h"
#include "runtime_game.h"
#include "runtime_shadow.h"
#include "runtime_vm.h"
#include "viewer_presentation.h"
#include "runtime.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int section_kind_is_playable(void)
{
    const RtVmSection *section = rt_vm_active() ? rt_vm_section() : NULL;
    return section && viewer_presentation_for_kind(section->kind)->playable;
}

static int section_kind_is_ai(void)
{
    const RtVmSection *section = rt_vm_active() ? rt_vm_section() : NULL;
    return section && viewer_presentation_for_kind(section->kind)->selection == VIEWER_KIND_AI;
}

static int host_cli_main(int *argc, char ***argv)
{
    return runtime_cli_main(argc, argv);
}

static const char *host_game_dir(void)
{
    return runtime_cli_game_dir();
}

static int host_prepare_boot(const char *game_dir)
{
    if (runtime_cli_requested() && runtime_cli_apply_section(game_dir) != 0)
        return -1;
    if (runtime_cli_apply_shadow(game_dir) != 0)
        return -1;
    if (runtime_cli_requested() && runtime_cli_console_mode()) {
#if defined(_WIN32)
        _putenv("IGI_HEADLESS=1");
#else
        setenv("IGI_HEADLESS", "1", 1);
#endif
    }
    if (runtime_cli_requested() && section_kind_is_ai())
        g_rt_config.cat_enabled[RT_CAT_AI] = 1;
    if (runtime_cli_requested() && section_kind_is_playable()) {
        if (rt_game_configure() != 0) {
            fprintf(stderr, "[runtime] ERROR: %s\n", rt_game_error());
            return -1;
        }
        size_t used = strlen(g_guest_cmdline_args);
        snprintf(g_guest_cmdline_args + used, sizeof(g_guest_cmdline_args) - used,
                 "%slevel%d", used ? " " : "", rt_game_level());
    }
    return 0;
}

static int host_entry_requested(void)
{
    return runtime_cli_requested();
}

static int host_logs(void)
{
    return runtime_cli_logs();
}

static void host_log_run(void)
{
    if (!rt_vm_active())
        return;
    const RtVmSection *vm = rt_vm_section();
    rt_log_cat_now(RT_CAT_CORE, RT_LOG_INFO,
                   "runtime: [%s] kind=%s mode=%s asset=%s capture='%s' %dx%d frames=%d seconds=%d",
                   vm->name, vm->kind[0] ? vm->kind : "(unset)",
                   runtime_cli_console_mode() ? "console" : "game", vm->asset,
                   vm->capture, vm->width, vm->height, vm->frames, vm->seconds);
}

static int host_frame_tick(void)
{
    return rt_game_frame_tick();
}

static const char *host_section_asset(void)
{
    if (!rt_vm_active())
        return "";
    const RtVmSection *section = rt_vm_section();
    return section ? section->asset : "";
}

static int host_shadow_configured(void)
{
    return rt_shadow_configured();
}

static int host_shadow_find(const char *relative, char *out, size_t size)
{
    return rt_shadow_find(relative, out, size);
}

static int host_shadow_write_path(const char *relative, char *out, size_t size)
{
    return rt_shadow_write_path(relative, out, size);
}

static int host_shadow_find_directory(const char *relative, char *out, size_t size)
{
    return rt_shadow_find_directory(relative, out, size);
}

const RtHostBridge *rt_host_bridge(void)
{
    static const RtHostBridge bridge = {
        host_cli_main,
        host_game_dir,
        host_prepare_boot,
        host_entry_requested,
        host_logs,
        host_log_run,
        host_frame_tick,
        host_section_asset,
        host_shadow_configured,
        host_shadow_find,
        host_shadow_write_path,
        host_shadow_find_directory,
    };
    return &bridge;
}
