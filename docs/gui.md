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
Model, Human, HUD, Map/Level, Config, Game and Script/misc. It is picked
automatically from the file name (`weapons/...` → Weapon, `sounds*.qvm` →
Sound, `config.qvm` → Config, a mission/level script → Map/Level, `human*` →
Human, `model*` → Model, `hud`/menu → HUD, `ai*` → AI, `game*` → Game) and can
be changed by hand. The choice is written into the `kind` of the app's active
`[viewer]` section in `igi1vm.ini` and drives the runtime presentation:
`model` → 3D view with the free camera and no HUD, `hud` → the weapon/health
HUD view, `human` → the 3PP/1PP human model view, `sound` → the sound view
with no HUD, `script` → the script's asset, `map` → the map/level 3D view and
`game` → playable mode. **VM > Settings...** lists the runtime kinds next to
every section so a section's `kind` can be switched there as well.

## Running a session

**Start** compiles the active script and starts the VM; the Game Runtime draws
the game's own screen for the running session (the **Screen** tab shows its
live frames and VM status, refreshed as the session runs, with **Open
larger**). The runtime reads the compiled image through a **script shadow
directory** (`--shadow`): the edited QVM is staged at the same relative path
under the game folder, so the runtime runs the edited script instead of the
game install's stale copy. The run's `[viewer]` section is built from that
compiled script — its `kind`, its `script` and, for a weapon script, the
`weapon` its compiled image's `DefineWeaponType(...)` call declares — so a
`kind = hud` run draws the HUD for the weapon that is open (never an ini
default) and an edited clip size shows. The VM strip names the section and
weapon it is running. A `kind = model` section draws the named model with the
free camera.

## Errors

A script compile error (bad syntax, bad opcode, broken config) stops the start
with `runtime: ...` in the red OUTPUT line and `VM: ERROR` in the status strip;
a Game Runtime failure routes its log and return code into OUTPUT with the same
`runtime:` label and keeps the window up. It never crashes, hangs or leaves a
blank screen.

## Settings

**Settings** (Ctrl+,) lists every Game Runtime section kind (`model`, `human`,
`hud`, `sound`, `script`, `game`, `config`, `map`, `status`) with the section
that carries it, and **Switch to [section]** / **Add section** switches
`[runtime] active` to that section, adding `[<kind>]` with `kind = <kind>` when
none exists. Each section's `kind` row is a dropdown, so a section's kind can
be switched too; every write goes to the same `igi1vm.ini` and keeps its other
keys.

## Launching

```sh
./build/igi1vm-gui                                    # open the window
./build/igi1vm-gui script.qsc                         # open a QSC source
./build/igi1vm-gui --qvm config.qvm                   # open and decompile a QVM image
./build/igi1vm-gui script.qsc config.qvm              # one tab per file
./build/igi1vm-gui script.qsc --theme light           # light theme
./build/igi1vm-gui script.qsc --shot frame.png        # capture the window, exit
```

Options: `--qsc FILE` (alias `--qas FILE`), `--qvm FILE`, `--run` (run the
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
