/*
 * project-igi-reversed — the VM Runtime's menu view.
 *
 * A section with `kind = menu` names a menu script (`script = ...`, for the
 * game's own menus `LOCAL:menusystem/ingamemenu.qsc` or
 * `LOCAL:menusystem/mainmenu.qsc`). The viewer builds the screen the way the
 * game does — `MenuManager_New` loads the script (the shadowed copy when a
 * shadow directory is configured) and runs it, which creates the MenuScreen
 * and every MenuFrame / MenuText / MenuButton item it declares — then drives
 * the game's own menu manager through its run and draw handlers each frame.
 *
 * Nothing else is drawn: no human, no player, no level. The menu screen is
 * the game's own render output through the game's menu draw path.
 */
#ifndef IGI_VIEWER_MENU_H
#define IGI_VIEWER_MENU_H

#include "recomp.h"

/* Builds the menu screen from the script at `path` (game-relative with the
 * game's "LOCAL:" prefix, e.g. "LOCAL:menusystem/ingamemenu.qsc").
 * Returns 1 when the menu manager was created and its screen opened; 0 when
 * the script could not be loaded or the menu could not be built. */
int viewer_menu_start(const char *path);

/* One frame: the manager's run handler (the game's own state machine) and
 * the screen's draw pass. */
void viewer_menu_frame(void);

#endif
