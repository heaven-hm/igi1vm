<div align="center">
  <img src="assets/logo.svg" alt="igi1vm logo" width="620">
  <p><strong>Standalone assembler, disassembler and virtual machine for Project I.G.I. (2000) QVM bytecode</strong></p>
  <p>
    <img alt="License: GPL-2.0" src="https://img.shields.io/badge/license-GPL--2.0-blue.svg">
    <img alt="Language: C11 and C-Plus" src="https://img.shields.io/badge/language-C11%20%2B%20C--Plus-6e40c9.svg">
    <img alt="Compiler: C-Plus 0.5.0" src="https://img.shields.io/badge/compiler-C--Plus%200.5.0-6e40c9.svg">
    <img alt="Version: 0.1.0" src="https://img.shields.io/badge/version-0.1.0-brightgreen.svg">
  </p>
</div>

## Overview

`igi1vm` is a standalone toolchain for the IGI `VM` used by **Project I.G.I.
(2000)**. It assembles the game's QVM text dialect into `.qvm` images,
disassembles images back into assembler-ready text, decompiles them into QSC
script source, inspects their headers and tables, and executes bytecode on a
virtual machine built from the game's own recovered native routines at their
retail addresses. Assembly, disassembly, the
inspector and the standalone VM run without the game executable; **hybrid mode**
loads the US retail `IGI.EXE` and dispatches script natives to the original
runtime through libunicorn.

<a id="contents"></a>

## 🧭 Table of Contents

- [Overview](#overview)
- [Features](#features)
- [Languages](#languages)
- [Install and Build](#install-and-build)
- [Usage](#usage)
- [How It Works](#how-it-works)
- [VM Specification](#specification)
- [Verification](#verification)
- [GUI](#gui)
- [Branches](#branches)
- [License](#license)

<a id="features"></a>

## ✨ Features

| Feature | What it does |
| --- | --- |
| **Assembler** | `QvmAsm_Assemble` (`0x004BB270`) parses QVM assembly, resolves labels, strings and identifiers, and writes a complete `LOOP` image with its identifier and string tables. |
| **Disassembler** | The recovered `QvmDis_*` handlers (`0x004C10E0`) walk a `.qvm` image and emit the same text dialect, so disassemble then assemble reproduces the input byte for byte. |
| **QSC decompiler** | `igi1vm --qsc` lifts a `.qvm` image back into readable QSC script source (calls, arithmetic, `if`/`else`, `while`, strings, floats) from the image's instruction stream; `igi1vm_compile_qsc` compiles QSC back with the recovered `QscGen_Compile` (`0x004BBCB0`) and `QvmAsm_Assemble` (`0x004BB270`), so QVM to QSC to QVM round-trips byte for byte on the retail corpus. |
| **Virtual machine** | `Qvm_Load`, `Qvm_Run` and `Qvm_Execute` (`0x004BD220`, `0x004BD080`, `0x004BCFD0`) execute bytecode on the original 32-bit stack machine with the original opcode handlers, symbol resolution and error paths. |
| **Inspector** | Prints the `LOOP` header, identifier and string tables, and a decoded instruction count. |
| **Weapon id resolver** | Reads the weapon id and model key from a compiled weapon image's `DefineWeaponType` call: the id `WeaponType_Find` matches and the key `WeaponType_FindByKey` compares. |
| **q3asm-style CLI** | Familiar `-o`, `-d`, `-r`, `-i` and `-L` flags, plus subcommands for scripts and automation. |
| **C API** | A small stable interface in `include/igi1vm.h` shared by the CLI and GUI. |
| **Runtime profiles** | `igi1vm.ini` holds one section per environment/subsystem (`weapon`, `player`, `ui`, `mission`, `sound`, ...); `--section <name>` selects it. |
| **Hybrid runtime** | `--mode hybrid` loads `IGI.EXE` into the guest image, runs the game's script registrations, and dispatches script-native CALLs to the retail x86 implementations in libunicorn. |
| **Stub-native sandbox** | `--mode stub` resolves every script identifier to a recording stub and logs each call with evaluated arguments; VM-level verification only. |
| **GTK4 virtual machine** | **Project IGI - VM**, a GTK4 + GtkSourceView window that loads and runs the original recovered source through the game's own code: script view with syntax highlighting, compile QSC, decompile, find/replace, OUTPUT log, VM inspector and opcodes, the VM menu with live session controls, the live VM Runtime screen, and settings persisted in `igi1vm.ini`. |

<a id="languages"></a>

## 🧩 Languages

| Part | Language | Compiled with |
| --- | --- | --- |
| GUI — **Project IGI - VM** (`gui/`, the GTK4 + GtkSourceView window) | C-Plus (C+) | C-Plus 0.5.0 compiler |
| Core VM, CLI, host shim and tests (`recovered/`, `src/`, `shim/`, `tests/`) | C (C11 / decompiled C) | C-Plus 0.5.0 compiler in `--legacy-c` mode |
| Game Runtime engine (`extern/igi-engine`, upstream submodule) | C11 | system C compiler (`ENGINE_CC`, default `cc`) |

The GUI is written in the C-Plus language (C+), so it is built with the
C-Plus 0.5.0 compiler. The core library, the CLI and the test binaries are C;
they are compiled with the same C-Plus 0.5.0 compiler, which preserves the C
ABI.

<a id="install-and-build"></a>

## 🔧 Install and Build

### Build requirements

- **C-Plus 0.5.0 compiler and its SDK.** Download
  [`cplus-sdk-0.5.0.zip`](https://github.com/heaven-hm/project-igi-vm/releases/latest/download/cplus-sdk-0.5.0.zip)
  from the release assets and extract it. The compiler (`bin/c+`) is inside the
  SDK archive — there is no separate compiler download. `build.sh` checks that
  the compiler reports 0.5.0 and stops otherwise; it never falls back to the
  system compiler.
- **libunicorn** for the hybrid runtime (`brew install unicorn`).
- **GTK4 and GtkSourceView 5** for the **Project IGI - VM** window
  (`brew install gtk4 gtksourceview`); set `IGI1VM_SKIP_GUI=1` to build only
  the core, CLI and tests.
- **SDL2** for the Game Runtime engine (`brew install sdl2`), plus the system
  C compiler for that upstream C11 submodule.
- **US retail `IGI.EXE`** at build time, because the dispatch table and guest
  data are generated from it (`$IGI1VM_RETAIL_EXE` or `~/Downloads/IGI/IGI.EXE`).

On macOS/arm64 the recovered sources compile at `-O0` to preserve the
decompiled frame layout.

Exact steps:

```sh
# 1. Download and extract the C-Plus 0.5.0 compiler + SDK from the release
curl -LO https://github.com/heaven-hm/project-igi-vm/releases/latest/download/cplus-sdk-0.5.0.zip
unzip cplus-sdk-0.5.0.zip

# 2. Clone the project with its engine submodule
git clone --recurse-submodules https://github.com/heaven-hm/project-igi-vm.git
cd project-igi-vm

# 3. Build with the extracted SDK (builds build/igi1vm, build/igi1vm-gui and the tests)
CPLUS_SDK="$PWD/../cplus-sdk-0.5.0" ./build.sh

./build/igi1vm -v
```

`build.sh` locates the compiler through `CPLUS_SDK` (an extracted C-Plus 0.5.0
SDK directory) or `CPLUS_BIN` (a `c+` binary), defaulting to
`~/.capy/work/cplus-sdk-0.5.0`.

The recovered natives are decompiled C and compile in C-Plus's legacy-C mode
with the code-generation flags the recovery was written for; the GUI
(`gui/app.cp`, `gui/model.cp`, `gui/model.hp`) is C-Plus.

The VM Runtime engine at `extern/igi-engine` is built alongside the toolchain
and linked into the same `igi1vm` executable. It is upstream C11 and is
compiled with the system C compiler (`ENGINE_CC`, default `cc`): a few of its
files use pointer arithmetic that the C-Plus 0.5.0 compiler rejects, and the
submodule is upstream and unmodified. Its generators run on a staged copy under
`build/igi-engine`, so the submodule checkout stays clean, and
`tools/engine_symbol_prefix.h` renames the engine's copy of the recovered
routines both sides share (`Qvm_*`, `Script_*`, ...).

The build also generates two source units into `build/gen/`: the recovered
symbol dispatch table (`tools/generate_dispatch.py`) and the static guest data
extracted from the US retail executable (`tools/generate_guest_data.py`).
Because of that the retail `IGI.EXE` is needed at build time; `build.sh` looks
for it at `$IGI1VM_RETAIL_EXE` or `~/Downloads/IGI/IGI.EXE`.

Run the tests:

```sh
./build.sh test          # unit, negative, GUI-model and game-file suites
./build/igi1vm_tests     # or one at a time
```

<a id="usage"></a>

## 🚀 Usage

The command line follows the classic Quake III `q3asm` / `q3vm` workflow:

```sh
# Assemble QVM text into a .qvm image (q3asm style)
igi1vm -o config.qvm config.qas

# Disassemble a .qvm image into assembler-ready QVM text
igi1vm -d config.qvm -o config.qas

# Decompile a .qvm image into readable QSC script source
igi1vm --qsc config.qvm -o config.qsc

# Compile QSC script source back into a .qvm image
igi1vm -o config.qvm config.qsc

# Execute a .qvm image with the recovered VM
igi1vm -r script.qvm

# Inspect the image header, tables and code summary
igi1vm -i config.qvm

# Resolve the weapon id and model key a weapon image defines
igi1vm weapon WEAPONS/AK47/WEAPON.QVM

# Disassemble with byte offsets for reading
igi1vm -d -L config.qvm
```

Subcommand equivalents are also accepted:

```sh
igi1vm compile   -o config.qvm config.qas
igi1vm decompile config.qvm -o config.qas
igi1vm qsc       config.qvm -o config.qsc
igi1vm run       script.qvm
igi1vm inspect   config.qvm
igi1vm weapon    WEAPONS/AK47/WEAPON.QVM
igi1vm version
```

`-h` prints help and `-v` prints the version and provenance banner. Default
disassembly output is assembler-ready; `-L` / `--listing` adds byte offsets for
reading. `--qsc` (or the `qsc` subcommand) writes QSC source; without `-o` the
input's extension is replaced with `.qsc`. The same conversions are available
to C callers as `igi1vm_decompile_qsc` and `igi1vm_compile_qsc` in
`include/igi1vm.h`.

<a id="game-runtime"></a>

## 🎬 VM Runtime (the linked engine)

The same binary runs the VM Runtime viewer — a visual runtime that shows the
one thing a section names (a model, a sound or a status message) in the game's
own renderer; a viewer section never boots a level or starts a mission. The
sections live in the same `igi1vm.ini`: a block with a `kind`; the target
(asset, weapon, script) comes from the run or from the game's own definitions,
never from a section default. The GUI builds the `[viewer]` section from the
compiled script; a CLI run names the section it runs.

A section with `kind = game` is the **playable mode**: the real game on the
section's `level`, with its own 30 FPS loop, input and HUD, and a shadow folder
holding the edited files the game loads. The GUI's Script Type `Game` starts it
and Start VM gives it no frame or time budget — it stays up until Stop is
pressed or the window closes. Only a viewer section is a bounded capture run.

```sh
# Start the viewer's section detached; --logs follows the runtime log
igi1vm start runtime-game model --frames 30 --logs --game-dir ~/Downloads/IGI

# Lifecycle of a running instance
igi1vm ps
igi1vm pause   runtime-game model
igi1vm resume  runtime-game model
igi1vm stop    runtime-game model
igi1vm restart runtime-game model

# List the viewer sections in igi1vm.ini
igi1vm runtime list

# Run the viewer in this process and save the last presented frame
igi1vm --viewer model --frames 30 --capture shot.png --game-dir ~/Downloads/IGI
```

The shipped viewer sections carry only their `kind` (and a description); the
game's own definitions supply the model, weapon and HUD values at run time.

<a id="sandbox"></a>

## 🧪 Sandbox Host and `igi1vm.ini`

Real game scripts call engine natives (`Task_New`, `Task_DeclareParameters`, ...)
that do not exist outside `IGI.EXE`. The standalone VM answers those calls
through a sandbox host in `shim/script_runtime.c`:

* **`mode = stub`** (default) — every identifier in the loaded image is
  registered as a script native whose handler is a clearly labelled C **test
  stub**. The stub is not a game native: it evaluates the argument records the
  script passed, logs the call and answers with zero. Identifiers the script
  uses as constants are registered as value stubs that answer zero.
* **`mode = hybrid`** — with `IGI_GAME_PATH` (or `IGI_EXE`) set to the US
  retail game folder, the runtime loads `IGI.EXE`, runs `Script_Init` and the
  game's script registration modules, registers any remaining script functions
  from the generated registration table, and preloads the WEAPONS/AMMO
  definition scripts. A CALL to a game native then executes the original x86
  callback in libunicorn against the same guest memory and VM state. Script
  names not registered by the game fall back to a recovered native address;
  names with no handler are listed as unresolved. Without the game executable
  the mode uses only the recovered native addresses.

Every stubbed call is logged to stderr on one line with its name, arguments and
return value:

```
stub-test: Task_DeclareParameters argc=5 arg0="TagItemReal32" arg1="Name" arg2="String256" arg3="Value" arg4="Real32" -> ret=0
stub-test: Task_New argc=27 arg0=-1 arg1="WeaponConfigContainer" arg2="" ... -> ret=0
igi1vm: stub-calls=52 mode=stub
```

`igi1vm.ini` is the single configuration file for these runs. It has one
section per environment/subsystem (`runtime`, `weapon`, `player`, `ui`, `ai`,
`mission`, `sound`, `magicobj`, `material`, `animtrigger`, `physicsobj`, `lod`,
`config`), each naming a real game script and the VM mode it runs in:

```ini
[weapon]
mode = stub
script = ${IGI_GAME_PATH}/WEAPONS/weaponconfig.qvm
description = Weapon configuration: weapon types, parameters and values.
```

```sh
export IGI_GAME_PATH=~/Downloads/IGI

# List the sections and run one of them against its real game script
igi1vm --list-sections
igi1vm -r --ini igi1vm.ini --section weapon --state

# Override the section's VM mode
igi1vm -r --ini igi1vm.ini --section weapon --mode hybrid
```

### Per-section proof

`tests/run_profiles.py` runs every section of `igi1vm.ini` separately against
its real game script: it copies the script, decompiles it, records the baseline
stub-call log, edits one real parameter literal in the script's assembly text,
reassembles and runs it again, and checks that the edited value reaches the
script-native call log. It then renders a report card per section (and an
`igi1vm-gui --run --screen inspector` frame of the edited script) into
`reports/runtime-profiles/`:

```sh
python3 tests/run_profiles.py --game-path ~/Downloads/IGI
```

Each section directory holds `original.qas`, `original.log`, `modified.qas`,
`modified.log` and `hybrid.log`; `screenshots/<section>.png` is the report card
and `screenshots/<section>-gui.png` the GUI inspector frame.

<a id="how-it-works"></a>

## 🧩 How It Works

```mermaid
flowchart LR
    QAS[".qas assembly text"] -->|"igi1vm -o"| QVM[".qvm image"]
    QVM -->|"igi1vm -d"| QAS2[".qas assembly text"]
    QAS2 -->|"igi1vm -o"| QVM2["reassembled .qvm"]
    QVM -->|"igi1vm --qsc"| QSC[".qsc script source"]
    QSC -->|"igi1vm_compile_qsc"| QVM3["recompiled .qvm"]
    QVM -->|"igi1vm -r"| VM["Recovered QVM"]
    QVM -->|"igi1vm -i"| INFO["Header, tables, code summary"]
    QVM2 -.->|"byte-identical"| QVM
    QVM3 -.->|"byte-identical"| QVM
```

The assembler produces the `LOOP` header, identifier and string tables, and the
bytecode region. The disassembler reads the same structures back and prints each
instruction through the recovered `QvmDis_*` handlers. The QSC decompiler walks
the same bytecode with an expression stack and rebuilds the script statements
(calls, assignments, `if`/`else`, `while`); `igi1vm_compile_qsc` feeds that
source to the recovered `QscGen_Compile` — the game's own lexer, parser and
assembly writer — and hands its output to the recovered `QvmAsm_Assemble`. The
VM loads an image, resolves symbols and dispatches opcodes through the recovered
handler table.

<a id="gui"></a>

## 🖥️ GUI

**Project IGI - VM** is the GTK4 + GtkSourceView application (`gui/gtk/`) for
the IGI virtual machine: it loads and runs the original recovered source
through the game's own code. The application and the GTK 4 + GtkSourceView
GUI are written in the C-Plus language (C+) with the C-Plus 0.5.0 compiler;
the IGI VM is built from the original recovered source by HeavenHM. The
script view is where a script is loaded, compiled and run; `gui/gtk/gtk_document.c`
handles open, save and compile through `igi1vm_compile_qsc`, `igi1vm_compile`,
`igi1vm_decompile_qsc` and `igi1vm_read_image_info`, so no VM logic lives in
the window and the document behaviour is testable without a display.

The header bar holds **Open**, **Save**, **Compile**, **Run** and the **VM**
menu (Start, Pause, Resume, Stop, Step, Reset, Run to End, Settings);
everything else — Decompile, Save As, Find, Inspect, Save Compiled QVM, Clear
Output, List Sections, VM Screen, Version, themes, About — lives in the menu
strip with its keyboard shortcut.

* **Script Type** — a dropdown next to the script view with the categories
  Weapon, Sound, AI, Model, Human, HUD, Map/Level, Config, Game and
  Script/misc. It is picked automatically from the file name (`weapons/...` →
  Weapon, `sounds*.qvm` → Sound, `config.qvm` → Config, a mission/level script
  → Map/Level, `human*` → Human, `model*` → Model, `hud`/menu → HUD, `ai*` →
  AI, `game*` → Game) and can be changed by hand. The choice is written into
  the `kind` of the app's active `[viewer]` section in `igi1vm.ini` and drives
  the runtime presentation: `model` → 3D view with the free camera and no HUD,
  `hud` → the weapon/health HUD view, `human` → the 3PP/1PP human model view,
  `sound` → the sound view with no HUD, `script` → the script's asset and
  `game` → playable mode. A level script selects the script view; a script
  type never selects a kind the runtime does not dispatch, so no run falls
  back to the default model view. **VM > Settings...** lists the runtime kinds
  next to every section so a section's `kind` can be switched there as well.
* **VM session and live screen** — **Start** compiles the active script and
  starts the VM; the VM Runtime draws the game's own screen for the running
  session (the **Screen** tab shows its live frames and VM status, refreshed as
  the session runs, with **Open larger**). The runtime reads the compiled image
  through a **script shadow directory** (`--shadow`, #522): the edited QVM is
  staged at the same relative path under the game folder, so the runtime runs
  the edited script instead of the game install's stale copy. The run's
  `[viewer]` section is built from that compiled file, never from an
  `igi1vm.ini` default: its `kind`, its `script`, for a weapon script the
  `weapon` its compiled image's `DefineWeaponType(...)` call declares, a sound
  script's first `DefineSound` name, a model pack's first model with its
  directory and container, and a mission's `DefineMission` level. Identity
  keys the file does not supply are cleared, so a config script runs as a
  script, a level script runs its mission script, and a human script selects
  the human view without inheriting the model section's asset. A
  `kind = hud` run draws the HUD for the weapon that is open (never an ini
  default) and an edited clip size shows. The VM strip names the section and
  weapon it is running. A `kind = model` section draws the named model with
  the free camera.
* **VM Runtime modes** — the VM Runtime selector next to Script Type chooses
  **Game** (the runtime shows its window/screen) or **Console** (headless, no
  UI window: the run is started with `--mode console`, `IGI_HEADLESS=1` and no
  capture path, and its log lines go to the OUTPUT/console pane). The choice is
  saved as `runtime_mode` in the `[viewer]` section of `igi1vm.ini` and can be
  forced with `--runtime-mode game|console`. Viewer sections and playable runs
  sit on top of these two modes.
* **Playable Start has no frame budget** — when the Script Type is Game
  (`kind = game`, playable mode) **Start** launches the runtime without a
  `--frames` limit or a capture path, so the game keeps running until **Stop**
  or the window closes; viewer sections keep their short capture run. While any
  run is in progress the runtime's log lines — section start, display mode,
  model/asset load, HUD values, frames and errors — stream live into **OUTPUT**
  labelled `runtime: ...` and stay there after the run ends.
* **Docked console panel** — the bottom panel carries an `igi1vm>` prompt under
  OUTPUT (VS Code style, Ctrl+Up/Down history) with its scrollback printed in
  place. Commands share the OUTPUT stream and the same verbs as the CLI:
  `compile [file] [out]`, `decompile [qvm] [out]`, `qsc [qvm] [out]`,
  `run [qvm]`, `inspect [qvm]`, `list-sections [ini]`,
  `start runtime [--mode game|console]`, `stop`, `ps`, `pause`, `resume`,
  `viewer list`, `viewer <section>`, `clear`, `version` and `help`.
* **Light theme by default** — the GUI opens in the light theme; the dark theme
  is still selectable from the menu or `--theme dark`, and the choice is saved
  as `theme` in the `[gui]` section of `igi1vm.ini`.

* **Errors stay visible** — a script compile error (bad syntax, bad opcode,
  broken config) stops the start with `runtime: ...` in the red OUTPUT line and
  `VM: ERROR` in the status strip; a VM Runtime failure routes its log and
  return code into OUTPUT with the same `runtime:` label and keeps the window
  up. It never crashes, hangs or leaves a blank screen.
* **Settings lists every section kind** — **Settings** (Ctrl+,) lists every
  VM Runtime section kind (`model`, `human`, `hud`, `sound`, `script`,
  `game`, `config`, `map`, `status`) with the section that carries it, and
  **Switch to [section]** / **Add section** switches `[runtime] active` to that
  section, adding `[<kind>]` with `kind = <kind>` when none exists. Each
  section's `kind` row is a dropdown, so a section's kind can be switched too;
  every write goes to the same `igi1vm.ini` and keeps its other keys.
* **CLI equivalent** — the same chain without the window:

```sh
./build/igi1vm --qsc WEAPONS/DESERTEAGLE/WEAPON.QVM -o deagle.qsc
# edit deagle.qsc (for example the clip size)
./build/igi1vm compile deagle.qsc -o shadow/WEAPONS/DESERTEAGLE/WEAPON.QVM
cat > hud.ini <<'EOF'
[hud]
kind = hud
weapon = 3          ; the weapon id the edited script defines
EOF
./build/igi1vm --viewer hud --ini hud.ini --game-dir ~/Downloads/IGI \
    --shadow shadow --capture hud.png --logs
# -> viewer-hud: ... weapon 3 'DEagle' clip ... ammo ... ; hud.png shows that weapon
```

The id can also come from the image itself: pass a compiled weapon image with
`--script` and the shared resolver supplies its `DefineWeaponType` weapon id,
with no `weapon` key in the ini:

```sh
cat > hud.ini <<'EOF'
[hud]
kind = hud
EOF
./build/igi1vm --viewer hud --ini hud.ini --game-dir ~/Downloads/IGI \
    --script WEAPONS/M16A2/WEAPON.QVM --frames 2 --logs
# -> viewer-hud: ... weapon 4 'M16 A2' ...
# AK47 resolves 5 and DESERTEAGLE resolves 3 the same way
```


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

**Project IGI - VM** with the panels mounted and the live VM Runtime screen,
captured with `--shot`:

| Light theme (default), QVM image open (decompiled QSC + console) | Dark theme |
| --- | --- |
| ![Project IGI - VM](assets/screenshots/gui-gtk4-editor.png) | ![Project IGI - VM dark](assets/screenshots/gui-gtk4-editor-dark.png) |

![Project IGI - VM live runtime screen](assets/screenshots/gui-gtk4.png)

![Project IGI - VM bottom console panel](assets/screenshots/gui-gtk4-console.png)

<a id="specification"></a>

## 📚 VM Specification

The complete ISA, file format, stack layout, calling convention and error
reference lives in [docs/vm-spec.md](docs/vm-spec.md), including the full opcode
table with encodings, stack effects, engine handler addresses and a comparison
against the Quake III VM. The GUI's Opcode Reference pane renders the same
table (`tools/gen_opcode_table.py` generates it from the specification).

- [File format](docs/vm-spec.md#file-format)
- [Stack model](docs/vm-spec.md#stack-model)
- [Opcode table](docs/vm-spec.md#opcode-table)
- [Calling convention](docs/vm-spec.md#calling-convention)
- [Native interface](docs/vm-spec.md#native-interface)
- [Error paths](docs/vm-spec.md#error-paths)

<a id="verification"></a>

## 🧪 Verification

Every retail `.qvm` image below was disassembled with `igi1vm -d` and
reassembled with `igi1vm -o`; each result is byte-identical to the input:

| Image | Result |
| --- | --- |
| `config.qvm` | byte-identical |
| `humanplayer/humanplayer.qvm` | byte-identical |
| `lod.qvm` | byte-identical |
| `material/material.qvm` | byte-identical |
| `physicsobj/physicsobj.qvm` | byte-identical |
| `weapons/weaponconfig.qvm` | byte-identical |
| `animtrigger/animtrigger.qvm` | byte-identical |
| `magicobj/magicobj.qvm` | byte-identical |
| `menusystem/mainmenu.qvm` | byte-identical |
| `menusystem/ingamemenu.qvm` | byte-identical |

The unit tests cover assembly, disassembly, round-trip equality, execution,
inspection and error cases. A minimal VM program (`PUSH 1234 / PUSH1 / ADD / POP
/ BRK`) assembles, disassembles, reassembles and executes with exit status 0
through the recovered `Qvm_Run` / `Qvm_Execute` path.

`build/igi1vm_game_tests` walks every `.qvm`, `.qsc` and `.qas` file under
`IGI_GAME_PATH` and requires each image to disassemble, reassemble to a
byte-identical image, decompile to QSC and run.

`build/igi1vm_qsc_tests` covers the QSC decompiler and compiler: the golden
lift, a byte-identical QVM to QSC to QVM round trip through the recovered
`QscGen_Compile` and `QvmAsm_Assemble`, and rejection of truncated images, bad
signatures, CALL blocks without their skip branch, unsupported opcodes and
malformed QSC source. Across the retail corpus (995 of 997 images; two carry a
non-IGI1 signature) every valid `.qvm` image decompiles and recompiles
byte-identically.

`tests/fuzz_qvm.py` is the seeded differential harness. Its `arith`,
`branch` and `float` suites generate integer, control-flow and float programs
(35 of the 35 QVM opcodes are exercised) and compare the standalone VM with a
model where one exists; with `--oracle-cases N` it also runs the same code
through the retail `Qvm_Run` in Unicorn and compares pc, sp, error code, stack
values and stack types. `--seed` makes every sweep reproducible.

<a id="branches"></a>

## 🌿 Branches

| Branch | Purpose |
| --- | --- |
| `main` | The stable VM tree |
| `develop` | The latest updated work |

<a id="license"></a>

## ⚖️ License

GPL-2.0. See [LICENSE](LICENSE).
