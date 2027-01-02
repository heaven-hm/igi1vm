# VM Runtime kinds

A runtime section in `igi1vm.ini` is a `[<name>]` block whose `kind` decides
what the run shows. One kind, one view: a section never draws a HUD, model,
sound or message it did not select. The target of a viewer section comes from
the compiled script or the game's own definitions, never from a section default.

## Running a section

```sh
# Single process, foreground: the viewer runs the section and exits
./build/igi1vm --viewer <section> --ini igi1vm.ini --game-dir ~/Downloads/IGI \
    --frames 30 --capture out.png --logs

# Detached lifecycle with a log
./build/igi1vm start runtime <section> --mode console --frames 30 --logs --game-dir ~/Downloads/IGI
./build/igi1vm runtime list          # the sections the ini offers (alias --list-viewer)
./build/igi1vm ps
./build/igi1vm stop    runtime <section>
./build/igi1vm restart runtime <section>
./build/igi1vm pause   runtime <section>
./build/igi1vm resume  runtime <section>
```

The VM Runtime has two modes, chosen by `--mode console|game` (or a section's
`mode` key):

- `console` — no UI window, logs only.
- `game` — the runtime opens its game window and renders.

`start runtime <section>` runs in `console` mode by default. A single-process
`--viewer` run opens the game window unless `--mode console` is passed or the
section sets `mode = console`.

Aliases: `runtime-console` / `runtime-game` and `--console` / `--game`.

Section keys shared by every kind:

| key | meaning |
| --- | --- |
| `kind` | what the section shows (this page) |
| `mode` | `console` or `game`; default `console` for `start runtime` |
| `capture` | PNG to save the last presented frame to (`--capture` overrides) |
| `width`, `height` | capture size in pixels (the display mode stays the game's) |
| `frames` | frame budget (default 30; `--frames` overrides); ignored for `game` |
| `seconds` | run-time budget in seconds; ignored for `game` |
| `shadow` | script shadow directory, relative to the game folder |

`--shadow DIR` makes the edited copy of a game file the one the run loads.
With Safe Mode on (`[runtime] safe_mode`, the default) the changed files are
copied into a temporary run folder and loaded from there, and the folder is
removed when the run ends; `--safe-mode` / `--no-safe-mode` override the
setting for one run.
`--script FILE` runs a compiled script before the frame loop; `--level N`
overrides a `game` section's mission. An unknown or missing `kind` falls back
to the `model` presentation. `player` is an alias for `human`, `message` for
`status`.

## model — a 3D model, free camera, no HUD

| ini key | meaning |
| --- | --- |
| `kind = model` | |
| `asset` (alias `model`) | the model's name in its container |
| `model_dir` | the resource directory the container lives in |
| `model_file` | the `.mtp` container that holds the model |

```ini
[model]
kind       = model
asset      = mapcomputer
model_dir  = LOCAL:MISSIONS/location0/COMMON/
model_file = location0
```

```sh
./build/igi1vm --viewer model --ini model.ini --game-dir ~/Downloads/IGI \
    --frames 30 --capture model.png --logs
```

**What appears:** the named model drawn by the game's own renderer in a scene
built for it (world, clear colour, one light), framed on the model's own bound
radius. The mouse turns the camera through the game's own camera-input path.
Log: `viewer: model '<asset>' loaded`. No HUD, no level.

**Limits:** the camera can look but cannot move (`HumanCamera_MovementUpdate`
needs a level and `FreeCamera_Run` reads no input). A mesh that the shared-view
draw path leaves empty draws nothing: `005_01_1` is a bone-skeleton mesh
(format 1), which the rigid draw path does not draw, and `605_08_1` carries no
face groups in the `location0` container (measured drawing: `mapcomputer`,
`switch`, `108_04_1`, `210_01_1`). The run never boots a level.

## human — the player model, third or first person

| ini key | meaning |
| --- | --- |
| `kind = human` | |
| `asset` | the skeleton model's name in its container (e.g. `000_01_1`) |
| `model_dir` | the resource directory of the container that holds it |
| `model_file` | that container (e.g. `LEVEL1`) |
| `view` | `third` (default) or `first` |
| `anim` | animation item (default 2, the item a player is created with) |

```ini
[human]
kind       = human
asset      = 000_01_1
model_dir  = LOCAL:MISSIONS/location0/LEVEL1/
model_file = LEVEL1
view       = third
anim       = 2
```

**What appears:** the game's human model drawn the way the game draws a human —
the skeleton loaded from its container, a `BoneDynCubeObj` carrying it, the
standing animation posed per frame. `view = third` is the body seen from
behind at the third-person camera distance; `view = first` is the game's
first-person view object (the player's arms) at the eye position. Log:
`viewer: human '<asset>' loaded (third person)`. No HUD, no level.

**Limits:** the skeleton must be in the container `model_file` names — the body
skeleton is not in `location0.MTP`, which is why the level container is used.
The animation `.IFF` files come from the mission's common container
(`LOCAL:MISSIONS/location0/COMMON/`, container `location0`).

## hud — the game's own HUD, no 3D view

| ini key | meaning |
| --- | --- |
| `kind = hud` | |
| `weapon` | the game's weapon id or model key; left out, the weapon of the `WEAPONS/<name>/WEAPON.QVM` file being run |
| `ammo` | rounds in the magazine; left out, the weapon definition's own `clipSize` |
| `mag` | rounds in reserve (0 = the count alone) |
| `health` | health percent; left out, the game's full starting health |

```sh
./build/igi1vm --viewer hud --ini hud.ini --game-dir ~/Downloads/IGI \
    --script WEAPONS/M16A2/WEAPON.QVM --frames 2 --logs
```

**What appears:** the game's own HUD drawn through its status screen natives —
health bar, weapon icon, weapon name, ammo counts. Log:
`viewer-hud: HUD screen … weapon 4 'M16 A2' clip … ammo … mag … health …%`.
No 3D view, no level.

**Limits:** the game's own HUD handlers (`Human_RenderHandler`,
`Gun_HudHandler`) read a level's Game object and a Gun task a level creates, so
the viewer drives the same HUD object's drawing natives directly. With no
`weapon` and no weapon image being run there is no weapon to draw. The HUD
anchors at the display mode's proportions; its sprites and glyphs are drawn at
their fixed 640x480 pixel sizes.

## sound — play a sound, nothing drawn

| ini key | meaning |
| --- | --- |
| `kind = sound` | |
| `asset` | the sound's name (from `DefineSound` / `Sound_PlayName`) |

```ini
[sound]
kind  = sound
asset = ak47_loop
```

**What appears:** nothing drawn — the sound plays through the game's sound
system. Log: `viewer-audio: sound 'ak47_loop' bucket … loaded sound …`, then
`play request -> 1` and `voices playing: …`. No capture is needed.

**Limits:** no HUD and no model. A name that is not in the game's sound data is
reported `sound '<name>' not found in the game sound data; no play requested`,
and the run still exits 0.

## status — the game's status message

| ini key | meaning |
| --- | --- |
| `kind = status` | |
| `asset` | the message id in the game's `LANGUAGE:messages.res` resource |

```ini
[status]
kind  = status
asset = SECURITYBUILDING_TITLE
```

**What appears:** the game's status message text drawn through the status
screen's own message natives, e.g.
`viewer-audio: message id 'SECURITYBUILDING_TITLE' shows "Security Building."`.
Appears from the second frame on (the default 30-frame budget captures it).
No HUD, no 3D view.

**Limits:** the id must exist in the game's message resource; the text is the
retail resource's, never a string the viewer supplies.

## menu — the game's own menu screen built from its script

| ini key | meaning |
| --- | --- |
| `kind = menu` | |
| `script` | the menu script: `LOCAL:menusystem/ingamemenu.qsc` (the in-game menu) or `LOCAL:menusystem/mainmenu.qsc` (the main menu) |

```ini
[menu]
kind   = menu
script = LOCAL:menusystem/ingamemenu.qsc
```

**What appears:** the game's own menu screen, built by the game's menu code
from the script — the game's `MenuManager_New` loads and runs the menu script,
which creates the `MenuScreen` and every `MenuFrame`, `MenuText` and box item
it declares — drawn through the game's menu run handler and draw pass every
frame, with the menu's own fonts, sprites, pictures and text. Log:
`viewer: menu 'LOCAL:menusystem/ingamemenu.qsc' built`. No human, no player,
no HUD, no level.

**Limits:** the menu's own script is the only content the run draws. With
`--shadow DIR`, the compiled menu script in the shadow directory
(`menusystem/ingamemenu.qvm`) is the one the menu builds the screen from, so
an edited label, item position or invented entry appears in the drawn menu.

## script — run the section's script, then show its asset

| ini key | meaning |
| --- | --- |
| `kind = script` | |
| `script` | `LOCAL:<game-relative path>` of the compiled image |
| `asset`, `model_dir`, `model_file` | the model shown after the script runs |

```ini
[script]
kind   = script
script = LOCAL:config.qvm
asset  = mapcomputer
model_dir  = LOCAL:MISSIONS/location0/COMMON/
model_file = location0
```

**What appears:** the compiled image runs in the game's script VM once the
engine and display are up and before the frame loop
(`viewer: script 'LOCAL:config.qvm' ran`), then the section's asset is shown
through the `model` view.

**Limits:** only `kind = script` runs its script — the other kinds do not run a
definition script as a viewer script. A script that would boot a level, start a
mission or drive the menu flow is refused before it runs (`Flow_RequestEvent`,
`Game_SetMission`, `LevelFlow_LevelFailed`, `MenuManager_*`), logged as
`viewer: script '<path>' refused`. The shadow directory's copy of the script is
the one run.

## level — a level's geometry and the objects its OBJECTS script places

| ini key | meaning |
| --- | --- |
| `kind = level` | |
| `level` | mission number (default 1) |
| `script` | the mission's `OBJECTS` script image; left out, the mission's own `OBJECTS.QVM` |

**What appears:** the mission's level geometry — terrain and the mission's
model containers — with the objects the level's `OBJECTS` script places on it,
loaded and placed through the game's own loaders and script VM. An overview
camera sits at the mission's player start. Log: `viewer: level loaded`.

**Limits:** no mission flow, no gameplay, no HUD, no player. The script named
is the one the script VM runs; with `--shadow`, the edited `OBJECTS.QVM` in the
shadow directory is the copy that places the objects.

## vehicle — a level's placed vehicle, drawn with its own script values

| ini key | meaning |
| --- | --- |
| `kind = vehicle` | (`object` is an alias) |
| `level` | the mission whose `OBJECTS` script is run (default 1) |
| `asset` | the placement's task id in `OBJECTS.QVM`; left out, the first placed vehicle is taken |
| `script` | the mission's `OBJECTS` script image; left out, the mission's own `OBJECTS.QVM` |

**What appears:** the vehicle the mission's `OBJECTS` script places — a
`Car`, `Heli`, `Plane` or `Train` task — loaded and drawn by the game's own
object code, with its definition (the one the level's vehicle script in
`physicsobj/` registers through `PhysicsObjLoad`) read back and logged. The
camera frames the vehicle from its bound radius. Log:

```
viewer-vehicle: task 1099 type 'Car' name 'Car_1099' model '622_01_1' position (...)
viewer-vehicle: vehicle definition '<TRUCK>' ('<TRUCKDESC>') for '622_01_1': type 245, mass 3000.0, size 2.20 7.80 3.00
```

**Limits:** no driving, no mission flow, no HUD, no player. An edited
`OBJECTS.QVM` placement (its model key, id, name or position) changes what is
drawn and logged; an edited vehicle script (`physicsobj/CARS/<name>/CAR.QVM`)
changes the definition the log reports, and the wheels and other parts it
names.

## weapon — the player's weapon held in the player's hands

| ini key | meaning |
| --- | --- |
| `kind = weapon` | |
| `weapon` | the game's weapon id or model key; left out, the weapon of the `WEAPONS/<name>/WEAPON.QVM` file being run or shadowed |
| `view` | `third` (default) or `first` |

```ini
[weapon]
kind   = weapon
weapon = 5
view   = third
```

**What appears:** the weapon definition's model attached to the human's weapon
bone by the game's own attachment path (`Human_GetWeaponBoneHandler`), posed by
the body's animation: `view = third` is the human body over the shoulder with
the weapon in hand, `view = first` is the first-person view model with the
weapon. Log: `viewer: weapon loaded`.

**Limits:** no level, no HUD, no firing or ammo logic. The held model is the
weapon definition's `modelKey`; the weapon definition is resolved through the
game's own `WeaponType_Find` / `WeaponType_FindByKey`.

## game — the playable game

| ini key | meaning |
| --- | --- |
| `kind = game` | |
| `level` | the mission the playable mode boots (required) |
| `shadow` | the directory the edited files load from (required too: `--shadow DIR`) |

```sh
./build/igi1vm start runtime level3 --mode game --shadow ~/IGI-edits --game-dir ~/Downloads/IGI
./build/igi1vm start runtime level3 --mode console --shadow ~/IGI-edits --frames 300 --logs
```

**What appears:** the real playable game — the game's own level start, loading
screen, briefing (`Esc` skips it), the player, the game's own 30 FPS loop, its
own HUD and the input bindings from `config.qvm`. The game's window opens in
`--mode game`; in `console` mode it is the same run with no UI window, logs
only.

**Limits:** a playable section is refused without a `level` and without a
shadow directory — the game loads the edited files from the shadow directory
and its own writes land there, never in the game install. `frames` / `seconds`
are the viewer's budget and are ignored for `game`: the game runs until its
window closes (or `stop` is issued). An explicit `--frames N` on the command
line still bounds a run. In console mode there is no rendered frame, so
`--capture` is skipped.
