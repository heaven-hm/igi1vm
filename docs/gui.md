# Project IGI - VM (desktop app)

**Project IGI - VM** is the GTK4 + GtkSourceView application (`gui/gtk/`) for
the IGI virtual machine: it loads and runs the original recovered source
through the game's own code. The application and the GTK 4 + GtkSourceView
GUI are written in the C-Plus language (C+) with the C-Plus 0.5.0 compiler;
the IGI VM is built from the original recovered source by HeavenHM. The script
view is where a script is loaded, compiled and run; `gui/gtk/gtk_document.c`
handles open, save and compile through `igi1vm_compile_qsc`, `igi1vm_compile`,
`igi1vm_decompile_qsc` and `igi1vm_read_image_info`, so no VM logic lives in
the window and the document behaviour is testable without a display.

The header bar holds **Open**, **Save**, **Compile**, **Run** and the **VM**
menu (Start, Pause, Resume, Stop, Step, Reset, Run to End, Settings);
everything else — Decompile, Save As, Find, Inspect, Save Compiled QVM, Clear
Output, List Sections, VM Screen, Version, themes, About — lives in the menu
strip with its keyboard shortcut. A console pane with an `igi1vm>` prompt sits
below the OUTPUT panel and carries the same commands as the CLI.

## Script Type

A dropdown next to the script view with the categories Weapon, Sound, AI,
Model, Human, HUD, Map/Level, Config, Game, Status and Script/misc. It is
picked automatically from the file name (`weapons/...` → Weapon, `sounds*.qvm`
→ Sound, `config.qvm` → Config, a mission/level script → Map/Level, `human*` →
Human, `model*` → Model, `hud`/menu → HUD, `ai*` → AI, `game*` → Game) and can
be changed by hand. Every category maps to a kind the VM Runtime actually
dispatches: `model` → 3D view with the free camera and no HUD, `human` →
3PP/1PP human model view, `hud` → the weapon/health HUD view, `sound` → the
sound view with no HUD, `script` → run the script then show its asset,
`status` → the status message view and `game` → playable mode (a mission
script selects the script view, never an undispatched kind). **VM > Settings...**
lists the runtime kinds next to every section so a section's `kind` can be
switched there as well, and shows the keys each kind needs.

## Running a session

**Start** compiles the active script and starts the VM; the Game Runtime draws
the game's own screen for the running session (the **Screen** tab shows its
live frames and VM status, refreshed as the session runs, with **Open
larger**). The runtime reads the compiled image through a **script shadow
directory** (`--shadow`): the edited QVM is staged at the same relative path
under the game folder, so the runtime runs the edited script instead of the
game install's stale copy. With **Safe Mode** on (the default) that staged copy
is loaded from a temporary per-run folder the runtime removes when the run
ends — the game folder is never written; off, the run loads the game folder
directly. The VM strip names the mode and the folder the run loaded from. The run's `[viewer]` section is built from that
compiled file — its `kind`, its `script` (only for the `script` kind) and the
keys the kind needs, with the values the file names: the `weapon` its compiled
image's `DefineWeaponType(...)` call declares (hud), a human's skeleton and
`view` (human), a `DefineSound` name from a sound script (sound), the message
id a `StatusMessage` task shows (status), the model and its container (model,
from a `.mtp`/`.res` pack or a level script) and the mission level
(`DefineMission` or the `LEVELn` folder, game). A value the file does not name
keeps the section's own value, so a value set in Settings decides the run. An
edited clip size on the open weapon script shows in the HUD. The VM strip
names the section, kind and identity it is running.

## Model pack

**Open** on a `.mtp` model pack opens it in the **Model pack** panel instead of
a script tab: the panel lists every model in the pack's `MODS` chunk, with the
game folder and container path the pack resolved to. Clicking a model row (or
passing `--model NAME` on the command line) writes the run section for that
model — `kind = model`, `asset`, `model_dir`, `model_file` — and starts the VM
Runtime against the game folder that holds the pack, so a pack replaced in a
scratch copy of the game is the one drawn. The model, its mesh and its textures
are loaded by the game's own model loader; the GUI has no loader or asset
editor of its own.

## Errors

A script compile error (bad syntax, bad opcode, broken config) stops the start
with `runtime: ...` in the red OUTPUT line and `VM: ERROR` in the status strip;
a Game Runtime failure routes its log and return code into OUTPUT with the same
`runtime:` label and keeps the window up. It never crashes, hangs or leaves a
blank screen.

## Settings

**Settings** (Ctrl+,) starts with the **Game path** setting: the Project I.G.I.
install folder every runtime kind, script section and console run uses. Type a
folder or press **Browse...** to choose one; the folder is validated (it must
contain `IGI.EXE` with the `WEAPONS`, `MISSIONS` and `COMMON` game folders) and
saved to `[runtime] game_path` in `igi1vm.ini` as soon as it is accepted. A
wrong folder is refused with the reason in the dialog, and the current resolved
path is shown below the field and in the OUTPUT line when the VM runs. The
setting survives a restart and the environment variable is not needed.

**Settings** also lists every VM Runtime section kind (`model`, `human`,
`hud`, `sound`, `script`, `status`, `game`) with the section that carries it,
and **Switch to [section]** / **Add section** switches `[runtime] active` to
that section, adding `[<kind>]` with `kind = <kind>` when none exists. A
section also shows the keys its kind needs (`asset`/`view` for a human, the
`asset` for a sound or a status message id, the model `asset` and container,
the HUD `weapon`, the `script` path, the mission `level`) as rows to fill in;
each section's `kind` row is a dropdown, so a section's kind can be switched
too; every write goes to the same `igi1vm.ini` and keeps its other keys.

The **Safe Mode** checkbox at the top of the dialog writes `[runtime]
safe_mode = true|false`: on, every run copies the changed files into a
temporary run folder and loads from there; off, a run loads the game folder
directly.

## Launching

```sh
./build/igi1vm-gui                                    # open the window
./build/igi1vm-gui script.qsc                         # open a QSC source
./build/igi1vm-gui --qvm config.qvm                   # open and decompile a QVM image
./build/igi1vm-gui script.qsc config.qvm              # one tab per file
./build/igi1vm-gui script.qsc --theme light           # light theme
./build/igi1vm-gui script.qsc --shot frame.png        # capture the window, exit
```

Options: `--model NAME` (select a model from the opened `.mtp` pack and draw it), `--script-type KIND` (select a Script Type by kind or label, e.g.
`human`), `--qsc FILE` (alias `--qas FILE`), `--qvm FILE`, `--run` (run the
opened image), `--theme dark|light`, `--actions name[,name...]` (activate
window actions such as `compile,run` or `vm-start,vm-step` after opening),
`--shot FILE.png`, `--frames N`, `--version`, `--help`; each bare file
argument opens in its own tab.

## CLI equivalent

The same edit-and-run chain without the window is in
[game-runtime.md](game-runtime.md).

## Tests

The headless tests cover the document layer (content sniffing, open, edit,
save, QSC compile, QVM decompile, scratch-only image output, missing files,
theme persistence and the status-bar text), the runtime shadow bridge (HUD
section lookup, game folder resolution, shadow copy and .qsc-to-.qvm mapping),
a broken-script GUI run that leaves the window up with the error visible, the
panel models (opcode table, output log, explorer scan, inspector formatting)
and the CLI-parity commands:

```sh
./build/igi1vm_gtk_editor_tests
./build/igi1vm_gtk_panel_tests
./build/igi1vm_gui_command_tests
```

The C-Plus GUI model modules (`gui/model.cp`, `gui/editor.cp`,
`gui/explorer.cp`, `gui/syntax.cp`) remain built and tested by
`./build/igi1vm_gui_tests`; the SDL3/Nuklear shell they were written for is no
longer the shipped front end.

## Screenshots

**Project IGI - VM** with the panels mounted and the live Game Runtime screen,
captured with `--shot`:

| Dark theme, QVM image open (decompiled QSC + inspector) | Light theme |
| --- | --- |
| ![Project IGI - VM](../assets/screenshots/gui-gtk4-editor.png) | ![Project IGI - VM light](../assets/screenshots/gui-gtk4-editor-light.png) |

![Project IGI - VM live runtime screen](../assets/screenshots/gui-gtk4.png)
