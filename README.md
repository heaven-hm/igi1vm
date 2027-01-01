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
| **GTK4 editor** | A GTK4 + GtkSourceView desktop editor window: syntax-highlighted QSC and QVM assembly buffers, open/save, QSC compile and QVM decompile, find/replace, an OUTPUT log and an image inspector, with a dark/light theme persisted in `igi1vm.ini`. |

<a id="install-and-build"></a>

## 🔧 Install and Build

Requirements: the **C-Plus 0.5.0** compiler, libunicorn for the hybrid runtime
(`brew install unicorn`), and, for the GTK4 editor window, GTK4 and
GtkSourceView5 (`brew install gtk4 gtksourceview`). The recovered VM runtime
and the CLI are compiled with the C-Plus compiler; the editor window is plain
C on GTK4 and goes through the same public C API. On macOS/arm64 the recovered
sources compile at `-O0` to preserve the decompiled frame layout.

```sh
git clone https://github.com/heaven-hm/igi1vm.git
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

`igi1vm` ships a **GTK4 + GtkSourceView** editor window (`gui/gtk/`) on top
of the same public C API as the CLI. The application and the GTK 4 +
GtkSourceView GUI are written in the C-Plus language (C+) with the C-Plus
0.5.0 compiler; the IGI VM is built from the original recovered source by
HeavenHM. `gui/gtk/gtk_document.c` handles open,
save and compile through `igi1vm_compile_qsc`, `igi1vm_compile`,
`igi1vm_decompile_qsc` and `igi1vm_read_image_info`, so no VM logic lives in
the window and the document behaviour is testable without a display.

The window is titled **IGI QVM - Q-Virtual Machine**: a file explorer on the
left, the tabbed editor with the OUTPUT panel in the centre, and an
Inspector / Opcodes notebook on the right.

* **Editor** — a GtkSourceView with line numbers, current-line highlight,
  matching brackets, 4-space auto-indent and syntax highlighting for both QSC
  and QVM assembly. The language definitions live in
  `gui/gtk/language-specs/` (`qsc.lang`, `qvm-assembly.lang`); the style
  scheme follows the dark/light theme. `IGI1VM_LANGUAGE_DIR` overrides the
  installed language directory.
* **Opening a file** is decided by content, not extension: a file that starts
  with the `LOOP` magic of a compiled image is decompiled to QSC in the buffer
  (`igi1vm_decompile_qsc`) and remembered as the image of that buffer; any
  other file opens as text, with `.qas` files treated as QVM assembly.
* **Document tabs** — every opened file gets its own tab with a modified
  marker and a close button; each tab keeps its own document, language and
  search context. `Ctrl+W` closes the active tab.
* **Toolbar and menu** — the header bar keeps three primary controls:
  **Compile**, **Decompile** and **Run**, plus a **VM** menu with Start,
  Pause, Resume, Stop, Step, Reset, Run to End and Settings. Everything else
  lives in the menu button: Open, Save, Save As, Close Tab, Compile QVM,
  Assemble QVM, Decompile to QAS / to QSC, Save Compiled QVM, Run, Quit,
  Undo/Redo, Find next/previous, Clear Output, Inspect Image, List Sections,
  the dark/light theme switch, Version and About, with the same shortcuts:
  `Ctrl+O` open, `Ctrl+S` save, `Ctrl+Shift+S` save as, `Ctrl+B` compile,
  `Ctrl+Shift+B` assemble, `Ctrl+D` decompile, `Ctrl+Shift+D` decompile to
  QSC, `Ctrl+I` inspect, `Ctrl+L` list sections, `Ctrl+K` clear output, `F1`
  version, `Ctrl+R` run, `F5` start, `F6` pause, `F7` resume, `F8` stop,
  `F9` reset, `F10` step, `Ctrl+,` settings, `Ctrl+W` close tab, `Ctrl+F`
  find, `F3` / `Shift+F3` find next/previous, `Ctrl+Z` / `Ctrl+Shift+Z`
  undo/redo, `Ctrl+Q` quit.
* **Compile QVM / Assemble** — a QSC buffer is compiled with
  `igi1vm_compile_qsc`; a QVM-assembly buffer with `igi1vm_compile`. The image
  is written to a scratch path under the temp directory, never beside the
  opened source; **Save Compiled QVM** copies it wherever the user chooses.
* **Decompile / Inspect** — `win.decompile` and `win.decompile-qsc` write the
  disassembly or decompiled source to scratch and open it in a new tab;
  `win.inspect` prints `igi1vm -i`'s header and tables into OUTPUT, and
  `win.list-sections` prints the configuration sections (all through
  `gui/gui_commands.c`, the same code the CLI runs).
* **Panels** (`gui/gtk/panel_*.c`, model in `panel_model.c`) — the explorer
  walks the home directory and opens a file on click; OUTPUT is a levelled
  message log with Clear; the Inspector shows the machine state and operand
  stack of the last run; the Opcode Reference renders the 49-row table from
  `docs/vm-spec.md` with a filter.
* **Find and replace** — the search bar uses GtkSourceSearch to highlight
  matches, select the next/previous match with wrap-around and report the
  match count, with replace and replace-all.
* **VM session controls** — **Run** executes the active tab's compiled image
  to the end on a live VM session (`igi1vm_vm_open` / `igi1vm_vm_run`) and
  reports the final `pc`, `sp`, `tsp`, stack depth, error code and executed
  instruction count. The VM menu's **Start**, **Pause**, **Resume**, **Stop**,
  **Step** and **Reset** drive the same session (timed in 16 ms slices), and
  the status strip beside the status bar shows the live VM state (`STOPPED`,
  `RUNNING`, `PAUSED`) with PC, instruction count and stack depth while the
  Inspector shows the full snapshot.
* **Mini screen** — the right-hand **Screen** tab shows a compact thumbnail of
  a captured PNG/JPG runtime frame, refreshed after each run or session tick;
  **Choose frame** picks the image and remembers it as `[gui] frame` in
  `igi1vm.ini`, and **Open larger** shows it in its own window.
* **Settings** — the **VM > Settings...** dialog reads every key of
  `igi1vm.ini` (or the file named by `IGI1VM_INI`) fresh from disk, edits the
  rows in place, and writes them back to that same file, preserving comments,
  sections and unknown keys. The dark / light theme switch is persisted as
  `[gui] theme = dark|light` in the same file.
* **About** — the About dialog and this README state that the application and
  its GTK 4 + GtkSourceView GUI are written in the C-Plus language (C+, C-Plus
  0.5.0 compiler), and that the IGI VM is built from the original recovered
  source by HeavenHM.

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
theme persistence and the status-bar text), the panel models (opcode table,
output log, explorer scan, inspector formatting) and the CLI-parity commands:

```sh
./build/igi1vm_gtk_editor_tests
./build/igi1vm_gtk_panel_tests
./build/igi1vm_gui_command_tests
```

The C-Plus GUI model modules (`gui/model.cp`, `gui/editor.cp`,
`gui/explorer.cp`, `gui/syntax.cp`) remain built and tested by
`./build/igi1vm_gui_tests`; the SDL3/Nuklear shell they were written for is no
longer the shipped front end.

The GTK4 editor window with the panels mounted, captured with `--shot`:

| Dark theme, QVM image open (decompiled QSC + inspector) | Light theme |
| --- | --- |
| ![GTK4 editor](assets/screenshots/gui-gtk4-editor.png) | ![GTK4 editor light](assets/screenshots/gui-gtk4-editor-light.png) |

![Unified GTK4 shell](assets/screenshots/gui-gtk4.png)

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
