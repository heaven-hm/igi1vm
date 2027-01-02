# Build

## Prebuilt binaries

Prebuilt `igi1vm` and `igi1vm-gui` are attached to the release as
[`igi1vm-0.1.0-macos-arm64.zip`](https://github.com/heaven-hm/project-igi-vm/releases/latest/download/igi1vm-0.1.0-macos-arm64.zip);
unzip and run without building.

## Requirements

- **C-Plus 0.5.0 compiler and its SDK.** Download
  [`cplus-sdk-0.5.0.zip`](https://github.com/heaven-hm/project-igi-vm/releases/latest/download/cplus-sdk-0.5.0.zip)
  from the release assets and extract it; the archive holds the compiler
  (`bin/c+`) plus the headers, libraries, runtime, stdlib and `third_party/`
  files the build needs. The compiler binary is also published alone as
  [`cplus-compiler-0.5.0-macos-arm64.zip`](https://github.com/heaven-hm/project-igi-vm/releases/latest/download/cplus-compiler-0.5.0-macos-arm64.zip).
  `build.sh` checks that the compiler reports 0.5.0 and stops otherwise; it
  never falls back to the system compiler.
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

## Steps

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

## Languages

| Part | Language | Compiled with |
| --- | --- | --- |
| GUI — **Project IGI - VM** (`gui/`, the GTK4 + GtkSourceView window) | C-Plus (C+) | C-Plus 0.5.0 compiler |
| Core VM, CLI, host shim and tests (`recovered/`, `src/`, `shim/`, `tests/`) | C (C11 / decompiled C) | C-Plus 0.5.0 compiler in `--legacy-c` mode |
| Game Runtime engine (`extern/igi-engine`, upstream submodule) | C11 | system C compiler (`ENGINE_CC`, default `cc`) |

The GUI is written in the C-Plus language (C+), so it is built with the
C-Plus 0.5.0 compiler. The core library, the CLI and the test binaries are C;
they are compiled with the same C-Plus 0.5.0 compiler, which preserves the C
ABI.

The recovered natives are decompiled C and compile in C-Plus's legacy-C mode
with the code-generation flags the recovery was written for; the GUI
(`gui/app.cp`, `gui/model.cp`, `gui/model.hp`) is C-Plus.

## Build internals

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

## Tests

```sh
./build.sh test          # unit, negative, GUI-model and game-file suites
./build/igi1vm_tests     # or one at a time
```

See [verification.md](verification.md) for what each suite covers.
