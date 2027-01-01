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

`igi1vm` is a standalone toolchain for the QVM bytecode used by **Project I.G.I.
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
- [Install and Build](#install-and-build)
- [Usage](#usage)
- [How It Works](#how-it-works)
- [VM Specification](#specification)
- [Verification](#verification)
- [GUI](#gui)
- [License](#license)

<a id="features"></a>

## ✨ Features

| Feature | What it does |
| --- | --- |
| **Assembler** | `QvmAsm_Assemble` (`0x004BB270`) parses QVM assembly, resolves labels, strings and identifiers, and writes a complete `LOOP` image with its identifier and string tables. |
| **Disassembler** | The recovered `QvmDis_*` handlers (`0x004C10E0`) walk a `.qvm` image and emit the same text dialect, so disassemble then assemble reproduces the input byte for byte. |
| **QSC decompiler** | `igi1vm --qsc` lifts a `.qvm` image back into readable QSC script source (calls, arithmetic, `if`/`else`, `while`, strings, floats), matching the web QVM editor's decompiler on every retail image; `igi1vm_compile_qsc` compiles QSC back through the recovered `QvmAsm_Assemble`, so QVM to QSC to QVM round-trips byte for byte. |
| **Virtual machine** | `Qvm_Load`, `Qvm_Run` and `Qvm_Execute` (`0x004BD220`, `0x004BD080`, `0x004BCFD0`) execute bytecode on the original 32-bit stack machine with the original opcode handlers, symbol resolution and error paths. |
| **Inspector** | Prints the `LOOP` header, identifier and string tables, and a decoded instruction count. |
| **q3asm-style CLI** | Familiar `-o`, `-d`, `-r`, `-i` and `-L` flags, plus subcommands for scripts and automation. |
| **C API** | A small stable interface in `include/igi1vm.h` shared by the CLI and GUI. |
| **Runtime profiles** | `igi1vm.ini` holds one section per environment/subsystem (`weapon`, `player`, `ui`, `mission`, `sound`, ...); `--section <name>` selects it. |
| **Hybrid runtime** | `--mode hybrid` loads `IGI.EXE` into the guest image, runs the game's script registrations, and dispatches script-native CALLs to the retail x86 implementations in libunicorn. |
| **Stub-native sandbox** | `--mode stub` resolves every script identifier to a recording stub and logs each call with evaluated arguments; VM-level verification only. |
| **C-Plus GUI** | SDL3 + Nuklear desktop editor written in C-Plus: editable QSC source editor, compile / decompile toolchain, VM run pane, inspector, an opcode reference generated from the specification, and a dark/light theme switch persisted in `igi1vm.ini`. |

<a id="install-and-build"></a>

## 🔧 Install and Build

Requirements: the **C-Plus 0.5.0** compiler, libunicorn for the hybrid runtime
(`brew install unicorn`), and, for the GUI, SDL3 (`brew install sdl3`). The one
`igi1vm` binary also carries the Game Runtime: the engine submodule
(`extern/igi-engine` → `heaven-hm/project-igi-reversed`) needs SDL2
(`brew install sdl2`) and the system C compiler. All of the toolchain's own code
— the recovered VM runtime, the CLI and the C-Plus GUI — is compiled with
C-Plus. On macOS/arm64 the recovered sources compile at `-O0` to preserve the
decompiled frame layout.

```sh
git clone --recurse-submodules https://github.com/heaven-hm/igi1vm.git
cd igi1vm

CPLUS_SDK=/path/to/cplus-sdk-0.5.0 ./build.sh   # builds build/igi1vm and build/igi1vm-gui

./build/igi1vm -v
```

`build.sh` locates the compiler through `CPLUS_SDK` (an installed C-Plus 0.5.0
SDK) or `CPLUS_BIN` (a `c+` binary), defaulting to
`~/.capy/work/cplus-sdk-0.5.0`. If the compiler is missing or reports a version
other than 0.5.0 the build stops — it never falls back to the system compiler.

The recovered natives are decompiled C and compile in C-Plus's legacy-C mode
with the code-generation flags the recovery was written for; the GUI
(`gui/app.cp`, `gui/model.cp`, `gui/model.hp`) is C-Plus.

The Game Runtime engine at `extern/igi-engine` is built alongside the toolchain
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

# Execute a .qvm image with the recovered VM
igi1vm -r script.qvm

# Inspect the image header, tables and code summary
igi1vm -i config.qvm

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
igi1vm version
```

`-h` prints help and `-v` prints the version and provenance banner. Default
disassembly output is assembler-ready; `-L` / `--listing` adds byte offsets for
reading. `--qsc` (or the `qsc` subcommand) writes QSC source; without `-o` the
input's extension is replaced with `.qsc`. The same conversions are available
to C callers as `igi1vm_decompile_qsc` and `igi1vm_compile_qsc` in
`include/igi1vm.h`.

<a id="game-runtime"></a>

## 🎬 Game Runtime (the linked engine)

The same binary runs the Game Runtime viewer — a visual runtime that shows the
one thing a section names (a model, a sound or a status message) in the game's
own renderer; it never boots a level or starts a mission. The sections live in
the same `igi1vm.ini`: a block with a `kind`, an `asset` and its render grid,
with `[runtime] active` naming the default.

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

The shipped `[model]` section shows the mission control room's `mapcomputer`
model (`asset = mapcomputer`, `model_dir = LOCAL:MISSIONS/location0/COMMON/`,
`model_file = location0`, `width = 1280`, `height = 960`).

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
(calls, assignments, `if`/`else`, `while`); `igi1vm_compile_qsc` parses that
source on the host, emits QVM assembly and hands it to the recovered
`QvmAsm_Assemble`. The VM loads an image, resolves symbols and dispatches
opcodes through the recovered handler table.

<a id="gui"></a>

## 🖥️ GUI

`igi1vm` ships a **C-Plus** desktop GUI (`gui/`) on top of the same public C
API as the CLI. The shell is SDL3 with the C-Plus stdlib UI layer
(`stdlib/window.hp`, `stdlib/graphics.hp`, `stdlib/gui.hp`, Nuklear widgets);
`gui/model.cp` is the only place that calls `igi1vm_read_image_info`,
`igi1vm_decompile`, `igi1vm_compile` and `igi1vm_run_snapshot`, so no VM logic
lives in the GUI.

The window is titled **IGI QVM - Q-Virtual Machine**. Its split layout and
theme follow the Project IGI QVM web editor (top bar, toolbar, editor pane
with the output panel and status bar, and an inspector column on the right);
the controls and their labels are this tool's own commands. Colours come from
a single palette (`gui/theme.hp`) with matching dark and light themes. The GUI
code is written as C-Plus classes (`GuiApp`, `GuiModel`, `GuiEditor`) over the
SDK's Nuklear UI layer.

* **Menu strip** — File (Open, Save, Save As, Close tab, Compile to QVM, Quit),
  Edit (Find, Find next, Replace all), Run (Run, Step, Reset), View (Run pane,
  Inspector, Opcodes, Settings, line-number and opcode-column toggles),
  Settings (dark / light theme) and Help. Shortcuts: `Ctrl+O` open, `Ctrl+S`
  save, `Ctrl+F` find, `Ctrl+W` close tab, `Ctrl+Q` quit, `Ctrl+E` edit text.
* **Toolbar** — a **Runtime** selector (`IGI 1 · QVM 8.5`, `IGI 2 · QVM 8.7`)
  and the VM controls **Run**, **Step** and **Reset**.
* **Document tabs** — up to two files open at once, each with its own buffer
  and modified marker; drop files on the window to open them.
* **QSC source editor** (`gui/editor.cp`): the syntax view colours
  instructions, identifiers, numbers, strings, comments and addresses from the
  active palette in both themes, with a line-number and opcode column; **Edit
  text** (or clicking a line number) switches the same buffer to the plain
  text editor with a cursor and selection. **Find** opens the find / replace
  bar (find next, replace, replace all). `Open` loads a `.qsc`/`.qas` source
  or a `.qvm` image (a compiled image is disassembled into the buffer);
  `Save` writes the buffer back; the **OUTPUT** panel shows the assembler,
  decompiler and VM messages and the status bar reads
  `Ln 1, Col 1   UTF-8 · QSC · N lines`.
* **Opening a file** is decided by content, not by extension: the retail tree
  ships QSC source under a `.QVM` name (for example
  `MISSIONS/location0/LEVEL12/AI/1888.QVM`), so a file that does not start with
  the `LOOP` magic of a compiled image is opened as text.
* **QVM IMAGE** column: the detected game, QVM version, instructions,
  identifiers, strings and file size of the open image, with **Decompile**
  (image → QSC text in the editor) and **Save compiled QVM**.
* **Run** loads a live VM session, steps or runs it, and reports the outcome,
  instruction count and machine state. The **Inspector** tab continues with
  the live `pc`, `sp`, `tsp`, `error`, `stop`, snapshot summary and operand
  stack cells with their QVM type tags.
* **Opcodes** is the full 49-row instruction set from
  [`docs/vm-spec.md`](docs/vm-spec.md#opcode-table): opcode, mnemonic, byte
  encoding, operand, stack effect, engine handler address and Quake III
  equivalent. The search box filters every column (including handler
  addresses and notes, case-insensitive); selecting a mnemonic pins its row
  and shows its specification note underneath. The table is generated from
  the specification by `tools/gen_opcode_table.py` (`--check` verifies it).
* **Settings** holds the **dark / light theme** switch. The choice applies to
  the whole window and is persisted as `[gui] theme = dark|light` in
  `igi1vm.ini` (or the file named by `IGI1VM_INI`); every other section of the
  file is preserved.

File open and save dialogs are SDL3 native dialogs on macOS, Linux and
Windows; scratch paths come from `TMPDIR` (POSIX) or `TEMP` (Windows).

```sh
./build/igi1vm-gui                                   # open the window
./build/igi1vm-gui --qvm config.qvm --run --screen run
./build/igi1vm-gui --qsc script.qsc                  # open a source in the editor
./build/igi1vm-gui --qvm config.qvm --shot frame.png # render, save PNG, exit
./build/igi1vm-gui --theme light --screen settings   # light theme, settings pane
```

Options: `--qvm FILE`, `--qsc FILE` (alias `--qas FILE`), `--run`,
`--screen run|inspector|opcodes|settings`, `--theme dark|light`,
`--edit` (start in text editing), `--find` (open the find bar),
`--shot FILE.png`, `--frames N`.

The GUI model test drives the same code the window calls (assemble, open,
disassemble, byte-identical round-trip, run, inspector state, opcode table,
editor open/edit/compile/decompile and theme persistence in `igi1vm.ini`)
without opening a window:

```sh
./build/igi1vm_gui_tests
```

The screenshots below are the running GUI's own frames, read back from the SDL
renderer with `--shot`:

| Editor (AI script, syntax view) | Empty state |
| --- | --- |
| ![GUI editor](assets/screenshots/gui-editor.png) | ![GUI empty state](assets/screenshots/gui-empty.png) |

| Text editing with find / replace | Run pane after execution |
| --- | --- |
| ![GUI editor editing](assets/screenshots/gui-editor-edit.png) | ![GUI run](assets/screenshots/gui-run.png) |

| Inspector after a run | Opcode reference |
| --- | --- |
| ![GUI inspector](assets/screenshots/gui-inspector.png) | ![GUI opcode reference](assets/screenshots/gui-opcodes.png) |

| Settings and light theme |
| --- |
| ![GUI settings and light theme](assets/screenshots/gui-settings-light.png) |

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

`build/igi1vm_qsc_tests` covers the QSC decompiler and compiler: golden text
equal to the web QSC/QVM editor's `qvm_native decompile` output, a byte-identical
QVM to QSC to QVM round trip through the recovered assembler, and rejection of
truncated images, bad signatures, CALL blocks without their skip branch,
unsupported opcodes and malformed QSC source. Across the retail corpus every
valid `.qvm` image matches the web decompiler byte for byte and round-trips
byte-identically.

`tests/fuzz_qvm.py` is the seeded differential harness. Its `arith`,
`branch` and `float` suites generate integer, control-flow and float programs
(35 of the 35 QVM opcodes are exercised) and compare the standalone VM with a
model where one exists; with `--oracle-cases N` it also runs the same code
through the retail `Qvm_Run` in Unicorn and compares pc, sp, error code, stack
values and stack types. `--seed` makes every sweep reproducible.

<a id="license"></a>

## ⚖️ License

GPL-2.0. See [LICENSE](LICENSE).

The QSC decompiler, QSC lexer/parser and QVM compiler in `src/qvm_image.c`,
`src/qsc_*.c`, `src/qsc_*.h`, `src/decompile_qsc.c` and `src/compile_qsc.c` are
ported from the QSC/QVM web editor (`heaven-hm/project-igi-qvm-editor-web`,
`core/`), which is copyright Heaven-HM.
