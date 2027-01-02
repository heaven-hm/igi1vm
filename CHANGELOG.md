# Changelog

All notable changes to the IGI Virtual Machine are documented here. The format
follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/).

## [Unreleased]

### Fixed

- **The viewer says why a model it cannot draw is not drawn.** `005_01_1` is a
  bone-skeleton mesh (mesh header format 1): `Direct3DRender_DrawRigidMesh`
  handles formats 0 and 3 only, and format 1 is drawn by
  `Direct3DRender_DrawBoneMesh` from a `BoneDynCubeObj` carrying the model's
  skeleton, which the viewer does not build. `605_08_1` carries 0 face groups in
  the `location0` container. Both used to capture a cleared frame and say
  nothing; the viewer now logs the mesh format and face-group count of the model
  it loaded and a line naming the blocker. `tests/test_viewer_model.py` asserts
  both lines.
- **The viewer's `width`/`height` no longer resize the renderer.** A 1280x960
  section resized the window to 2560x1920 (the window is opened at twice the
  game mode) and a Retina drawable doubled that to 5120x3840, so the first
  model frame took tens of seconds. The section's size now sizes the capture:
  the game keeps its own display mode (640x480) and the last presented frame is
  resampled from the viewport onto the section's grid.
- **The viewer's golden frame is repinned to the auto-framed scene.** The scene
  camera (elevated 20 degrees, field of view widened to the model's bounding
  radius) and the scene's clear colour change the `mapcomputer` capture, so
  `tests/golden/viewer/mapcomputer.png` was regenerated from a run at this head;
  the type-3 `switch` capture is now a visible shaded surface, asserted by
  `tests/test_viewer_model.py`.

### Added

- **VM Runtime: the runtime is named the VM Runtime and runs in two modes.**
  The runtime formerly called the Game Runtime is the **VM Runtime** in code,
  docs and CLI text (`igi1vm`). It has two modes: `console` (the default — the
  same run with no UI window, logs only: headless, no SDL video and no GL
  context, the same log lines as the game mode) and `game` (the real game
  running with the edited files from the shadow directory in the runtime's
  window). `igi1vm start runtime <section> --mode console|game` is the one
  command (`runtime-game` / `runtime-console` remain as aliases for the command
  word, and `--game` / `--console` alias `--mode`); instance records and `ps`
  report the mode. A section can name its own mode with `mode = console` or
  `mode = game` (the command line's `--mode` wins; `runtime list` prints
  `mode=`). `kind = game` stays the game mode. A capture requested in
  `console` mode is skipped and logged as skipped. Tests cover the CLI mode
  plumbing, the section mode key and the headless playable run.
- **Viewer: the game's own human / player model for a `kind = human` section.**
  The section names a skeleton (bone) model in its container (`asset`,
  `model_dir`, `model_file`), the view (`view = third | first`) and the
  animation item (`anim`, default 2 — the standing pose `HumanPlayer_CreateHandler`
  plays). The viewer loads the model with the game's own loader
  (`Model_SetDir`, `Model_SetAnimDir`, `VirModel_Add`, `ModelFile_Load`,
  `VirModel_Find`), builds the `BoneDynCubeObj` a Human task is built on
  (`BoneDynCubeObj_GetType`, `BoneDynCubeObj_Init_004D9620`,
  `BoneDynCubeObj_SetModel`), poses it with `Human_PlayAnim` +
  `BoneObj_Update` and puts it in the world's dynamic list (`DynCube_ListAdd`),
  so the viewport draws it through the engine's own `Direct3DRender_DrawBoneMesh`.
  `view = third` shows the game's human body (the object
  `HumanPlayer_CreateHandler` builds, bone skeleton type 0) from behind at the
  game's third-person distance (`HumanCamera_ThirdPersonEnter`: 1024, widened to
  fit a larger model's bound); `view = first` shows the game's first-person view
  object (`HumanView_AddToWorld`: model `005_01_1`, bone skeleton type 5)
  attached to the camera at the human's eyes, the position `Human_GetEyePos`
  computes. The character models come from the mission's own container
  (`LEVEL1`) with the animations from the mission's `COMMON/location0`
  container, loaded first. Nothing boots a level; `tests/test_viewer_human.py`
  captures both views and `tests/test_viewer_human_section.py` pins the
  section's keys and the wiring.

- **Viewer: a level's geometry and the places its OBJECTS script makes
  (`kind = level`).** The section names the mission (`level`, default 1) and
  the OBJECTS script it runs (`script`, the file that was selected or edited —
  resolved through the game's file layer, so the shadow directory's copy is the
  one loaded; the mission's own `OBJECTS.QVM` only when the section names
  none). The viewer loads the level the way the game's own level start does
  and without the mission flow — the terrain (`World_LoadTextures`,
  `Terrain_Load`), the mission's common and level model containers
  (`ModelFile_Load`, `Level_SetModels`), the terrain's cull masks
  (`DynCube_BuildMasks`) and the sprites/textures/definition tables the object
  create handlers read — then runs the OBJECTS script in the game's script VM
  (`Level_Load` over a `Level_New` task). Every `Task_New` runs its task type's
  create handler, the handler registers the object with the loaded world, and
  the viewport draws the terrain and the places it made. The camera defaults to
  an overview of the player start (`task id 0`) and the section's own camera
  keys override it. `tests/test_viewer_level.py` captures the level with its
  places, then runs again with an edited OBJECTS.QVM in the shadow directory
  and asserts the frame changes; `tests/test_viewer_section_kinds.py` pins the
  presentation row.
- **VM Runtime playable mode (`kind = game`).** A section with `kind = game`
  and `level = 3` boots the real game: the mission goes onto the guest command
  line as the retail `level3` token that `Game_Init` (0x00415B10) parses into
  the mission id with the intro off, so `Game_Start` requests the level and the
  game's own 30 fps loop runs it with its own input (the `config.qvm` bindings)
  and its own HUD. The run requires a shadow directory (`--shadow <dir>` or the
  section's `shadow` key) and refuses before the guest starts without one: the
  game loads the person's edited files from there and its own writes land
  there, never in the install folder. `frames`/`seconds` bound the run, which
  saves the last presented frame, clears the game's loop flag (0x005C8DE8) and
  exits 0; `--level N` overrides the section's mission and `runtime list`
  prints `level=`.
- **VM Runtime: the section `kind` selects the presentation in one place.**
  `runtime/src/viewer_presentation.c` maps the kind to what the run shows:
  `model` is the 3D view with the free camera and no HUD, `human`/`player` the
  3PP/1PP player view, `hud` the HUD view, `sound` the sound alone, `script`
  the section's asset with its script run first, `status`/`message` the status
  message, and `game` the playable mode (the viewer returns to the game's own
  `Game_Start`). `viewer_config()` fills the configuration and every run gate
  reads the selected presentation's flags, so a section cannot draw a HUD it
  did not select; an unknown kind keeps the model view. Tests cover every kind
  (`tests/test_viewer_section_kinds.py`).

- **Runtime native policy: no fakes, mocks or raw guest pokes in the VM Runtime.**
  `tools/check_runtime_natives.py` scans `runtime/`, `shim/` and any viewer/HUD/sound/model
  path for fake/mock/stub/dummy stand-ins, hand-written game functions that already have a
  recovered native in `src/`, hard-coded game layout values and resource paths, raw
  guest-memory pokes, and bare retail addresses where the recovered symbol has a name. Each
  finding names its file, line and rule; `tests/test_runtime_native_policy.py` runs the check
  in the portable pytest suite. Legitimate host plumbing is listed one entry at a time with a
  required reason in `tools/runtime_native_allowlist.json`, and pre-existing violations are
  pinned per file and rule in `tools/runtime_native_debt.txt` (counts may only fall). A lane
  can run the check before pushing with `python3 tools/check_runtime_natives.py --base-ref
  origin/develop`.
- **Viewer: the game's own HUD for a `kind = hud` section.** The section names
  the weapon the way the game does (`weapon = 4`, looked up with
  `WeaponType_Find`, or a model key with `WeaponType_FindByKey` after
  `WeaponType_LoadAll`) plus `ammo`, `mag` and `health`. The weapon's name, icon
  and magazine size come from its own `WeaponType` definition — the
  `weapons_strings_s<id>` language resource when present, else the display name
  `Gun_HudHandler` falls back to, and the STATUSSCREEN sprite it selects by
  weapon id. `StatusScreen_New` creates the game's HUD task (its
  `StatusScreen_Create` loads the STATUSSCREEN sprites and the HUD text grid);
  each frame draws the health bar with `Draw_Sprite` + `QVertex_DrawQuadUV` and
  the weapon name, icon and count with `Text_SetString` + `Text_DrawAlt`, at the
  anchors the game's own HUD handlers compute. The viewer loads the resources a
  level would have loaded (`Config_Apply` for the LANGUAGE alias,
  `ComputerRes_Load` for the HUD font, `WeaponType_LoadAll` for the weapon
  definitions). Editing the section changes the picture;
  `tests/test_viewer_hud.py` captures two value sets and asserts both HUD
  corners draw and both change, and `tests/test_viewer_hud_section.py` pins the
  section's keys and the wiring.
- **Viewer: draw a named model with the game's own loader.** A section with
  `kind = model` and `asset = <name>` draws that model: its `model_dir` /
  `model_file` keys name the resource directory and the `.mtp` container it lives
  in. The viewer loads it through `VirModel_Add` → `ModelFile_Load` →
  `VirModel_Find`, builds a scene of its own (`World_New`, `Camera_Init`,
  `Viewport_New`, a `TerraDraw` task and a `RigidDynCubeObj` holding the model),
  runs `Direct3DRender_InitModels` so the sub-mesh vertex buffers exist, and draws
  it every frame. The scene is `viewer_scene` (auto-framed camera, clear colour,
  directional light, fog off); the display mode comes from the game's own config
  (see below). Verified with
  `mapcomputer` (plain) and `switch` (lightmapped) from
  `LOCAL:MISSIONS/location0/COMMON/location0`: `tests/test_viewer_model.py`
  asserts the loader log lines and that the captured frame carries more than one
  colour. The object keeps its own model-view projection (`object+0xec = 0`) —
  the shared viewport view leaves a small prop such as `108_04_1` empty at any
  eye distance — and the auto-frame clamps its eye distance to 5000, the
  renderer's own draw distance (the level mesh `210_01_1` draws at 6000 and is
  gone at 8000).
- **VM Runtime CLI (`igi1vm`)**: `igi1vm start game <name> [--frames N] [--logs]
  [--capture out.png]` starts the VM Runtime as a detached process recorded under
  `$TMPDIR/igi1vm-runtime/<name>.json`; `ps`, `pause`, `resume`, `stop`, `restart` act on that
  instance from another shell (SIGSTOP/SIGCONT/SIGTERM on POSIX), `--logs` follows the runtime log
  on stdout, and `runtime list` / `--list-viewer` prints the `igi1vm.ini` sections with their
  asset and state. A run names its section (`start game <name>`, `--viewer <name>`) or
  falls back to the `[runtime] active` key; without either the loader reports `no runtime named`.
  `--frames N` bounds the loop so the run exits by itself; `--capture` writes
  PNG (8-bit RGB, resampled to the section's display size so the image is the same on a Retina
  and a 1x display); `help`, `version` and `inspect <file.qvm>` complete the surface, with the
  viewer options also available in the single-process `igi1 <game> --viewer <name>` form.
- **VM Runtime viewer: run a compiled script before the frame loop.** A
  viewer section can name a compiled QVM (`script = LOCAL:scripts/demo.qvm` or
  `--script <file>`): the viewer runs it in the game's script VM after
  `Modules_Open` and the display mode and before its frame loop, then draws the
  section's model/sound/status as usual. The image is read through the game's
  file layer, so a copy in the script shadow directory is the one that runs. A
  script that names a command that would boot a level, start a mission or drive
  the menu flow (`Flow_RequestEvent`, `Game_SetMission`, `MenuManager_*`,
  `LevelFlow_LevelFailed`) is refused and logged before the VM sees it — the
  VM Runtime is a visual runtime and never starts the game.
- **VM Runtime script shadow directory** (`--shadow DIR`, ini `shadow = DIR`, or
  `IGI_SCRIPT_SHADOW`): the shadow folder mirrors the game folder, and when the runtime reads a
  game file — a script image, a model container, any game resource — the copy at the same
  relative path in the shadow directory wins over the install's own copy, so an edited file is
  the one the runtime loads. Writes and deletes go under the shadow directory too, so a
  shadowed run never modifies the game folder. File lookups (`CreateFileA`, `FindFirstFileA`)
  are case-insensitive per path segment and never leave the shadow directory. Each shadowed
  read is logged as `shadow: <game path> -> <shadow path>`.
- **VM Runtime viewer bring-up (`--viewer`)**: a viewer run boots the game but replaces
  `Game_Start` (0x00401000) so the flow screen never starts — `Flow_New`/`Flow_SetRequest`
  are not reached, so there is no intro, menu or level. The bring-up runs the engine's own
  init (`Modules_Open`, which owns the single `Display_Open`), reads the profile
  configuration (as the flow's create handler would), sets the display mode
  (`Game_SetDisplayMode`, which creates the Direct3D device) and then runs a bounded frame
  loop (clear, feature draws, `Display_SwapBuffers`). A `[viewer]` section (or `--runtime
  <section>`) selects what is shown (`model`, `sound`, `message`, `frames`), `--frames`
  bounds the loop and `--capture <file>.png` saves the last frame. No mod gates, no
  recovered-body changes.

### Changed

- **The viewer runs the game's own boot path for its profile and model bound.**
  The viewer now calls `Game_Start`'s own preamble (`AppContext_SetName`,
  `AppContext_SetQvmOnly`) and the game's config loader `Config_Read` on
  `LOCAL:config.qsc` — the first call `Flow_CreateHandler` makes — instead of
  seeding 640x480x16 and a zero DirectDraw driver GUID, so the display mode and
  the language alias come from the game's own config. `viewer_scene` calls the
  recovered `VirModel_GetRadius` instead of re-reading the model header, and the
  sound paths use the game's own `LOCAL:common/sounds` strings from its data
  segment.

