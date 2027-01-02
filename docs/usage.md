# Usage

## Command line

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

## Configuration and script sections

`igi1vm.ini` is the single configuration file for runs. It has one section per
environment/subsystem (`runtime`, `weapon`, `player`, `ui`, `ai`, `mission`,
`sound`, `magicobj`, `material`, `animtrigger`, `physicsobj`, `lod`,
`config`), each naming a real game script and the VM mode it runs in:

```ini
[weapon]
mode = stub
script = ${IGI_GAME_PATH}/WEAPONS/weaponconfig.qvm
description = Weapon configuration: weapon types, parameters and values.
```

```sh
# Set the game path once; it is saved in [runtime] game_path of igi1vm.ini
igi1vm settings game-path ~/Downloads/IGI

# Show the saved setting and the resolved folder
igi1vm settings show

# List the sections and run one of them against its real game script
igi1vm --list-sections
igi1vm -r --ini igi1vm.ini --section weapon --state

# Override the section's VM mode
igi1vm -r --ini igi1vm.ini --section weapon --mode hybrid
```

### Game path setting

`igi1vm settings game-path <dir>` validates the folder (it must be a Project
I.G.I. install: `IGI.EXE` plus the `WEAPONS`, `MISSIONS` and `COMMON` folders)
and writes it to `[runtime] game_path`; a wrong folder is refused with the
reason and the ini is left untouched. `igi1vm settings show` prints the
configured value and the resolved folder. The runtime resolves the game path
from the ini setting first and only then from `IGI_GAME_PATH`, so no
environment variable is needed; an explicit `--game-dir` still wins on the
command line. The GUI's Settings dialog edits the same setting with a folder
browser. Scripts keep using `${IGI_GAME_PATH}`, which expands from the
resolved setting.

### VM modes

Real game scripts call engine natives (`Task_New`, `Task_DeclareParameters`, ...)
that do not exist outside `IGI.EXE`. The standalone VM answers those calls
through a sandbox host in `shim/script_runtime.c`:

* **`mode = stub`** (default) — every identifier in the loaded image is
  registered as a script native whose handler is a clearly labelled C **test
  stub**. The stub is not a game native: it evaluates the argument records the
  script passed, logs the call and answers with zero. Identifiers the script
  uses as constants are registered as value stubs that answer zero.
* **`mode = hybrid`** — with the game path setting (or `IGI_GAME_PATH` /
  `IGI_EXE`) pointing at the US retail game folder, the runtime loads `IGI.EXE`,
  runs `Script_Init` and the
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

## Feature reference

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
| **GTK4 virtual machine** | **Project IGI - VM**, a GTK4 + GtkSourceView window that loads and runs the original recovered source through the game's own code. See [gui.md](gui.md). |
