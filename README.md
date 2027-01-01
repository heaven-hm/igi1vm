<div align="center">
  <img src="assets/logo.svg" alt="igi1vm logo" width="620">
  <p><strong>Standalone assembler, disassembler and virtual machine for Project I.G.I. (2000) QVM bytecode</strong></p>
  <p>
    <img alt="License: GPL-2.0" src="https://img.shields.io/badge/license-GPL--2.0-blue.svg">
    <img alt="Language: C11" src="https://img.shields.io/badge/language-C11-00599C.svg">
    <img alt="Build: CMake" src="https://img.shields.io/badge/build-CMake-064F8C.svg">
    <img alt="Version: 0.1.0" src="https://img.shields.io/badge/version-0.1.0-brightgreen.svg">
  </p>
</div>

## Overview

`igi1vm` is a standalone toolchain for the QVM bytecode used by **Project I.G.I.
(2000)**. It assembles the game's QVM text dialect into `.qvm` images,
disassembles images back into assembler-ready text, inspects their headers and
tables, and executes bytecode on a virtual machine built from the game's own
recovered native routines at their retail addresses. It runs on macOS, Linux and
Windows without the game executable, Win32 runtime or device layer.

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
| **Virtual machine** | `Qvm_Load`, `Qvm_Run` and `Qvm_Execute` (`0x004BD220`, `0x004BD080`, `0x004BCFD0`) execute bytecode on the original 32-bit stack machine with the original opcode handlers, symbol resolution and error paths. |
| **Inspector** | Prints the `LOOP` header, identifier and string tables, and a decoded instruction count. |
| **q3asm-style CLI** | Familiar `-o`, `-d`, `-r`, `-i` and `-L` flags, plus subcommands for scripts and automation. |
| **C API** | A small stable interface in `include/igi1vm.h` shared by the CLI and GUI. |
| **C++ GUI** | Optional Dear ImGui + GLFW desktop interface with disassembly, assembly, run, inspector and opcode reference views. |

<a id="install-and-build"></a>

## 🔧 Install and Build

Requirements: CMake 3.20+ and a C11 compiler. On macOS/arm64 the recovered
sources compile at `-O0` to preserve the decompiled frame layout.

```sh
git clone https://github.com/heaven-hm/igi1vm.git
cd igi1vm

cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel

./build/igi1vm -v
```

Run the unit tests:

```sh
ctest --test-dir build --output-on-failure
# or
./build/igi1vm_tests
```

<a id="usage"></a>

## 🚀 Usage

The command line follows the classic Quake III `q3asm` / `q3vm` workflow:

```sh
# Assemble QVM text into a .qvm image (q3asm style)
igi1vm -o config.qvm config.qas

# Disassemble a .qvm image into assembler-ready QVM text
igi1vm -d config.qvm -o config.qas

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
igi1vm run       script.qvm
igi1vm inspect   config.qvm
igi1vm version
```

`-h` prints help and `-v` prints the version and provenance banner. Default
disassembly output is assembler-ready; `-L` / `--listing` adds byte offsets for
reading.

<a id="how-it-works"></a>

## 🧩 How It Works

```mermaid
flowchart LR
    QAS[".qas assembly text"] -->|"igi1vm -o"| QVM[".qvm image"]
    QVM -->|"igi1vm -d"| QAS2[".qas assembly text"]
    QAS2 -->|"igi1vm -o"| QVM2["reassembled .qvm"]
    QVM -->|"igi1vm -r"| VM["Recovered QVM"]
    QVM -->|"igi1vm -i"| INFO["Header, tables, code summary"]
    QVM2 -.->|"byte-identical"| QVM
```

The assembler produces the `LOOP` header, identifier and string tables, and the
bytecode region. The disassembler reads the same structures back and prints each
instruction through the recovered `QvmDis_*` handlers. The VM loads an image,
resolves symbols and dispatches opcodes through the recovered handler table.

<a id="gui"></a>

## 🖥️ GUI

`igi1vm` ships an optional C++ desktop GUI built with Dear ImGui and GLFW on
top of the same C core as the CLI. It provides an open/load view for `.qvm`
images, a disassembly view, assembly of `.qas` files, VM execution, a live
inspector for `pc`, `sp`, stack cells and error state, and a searchable opcode
reference table.

Build it with the optional CMake flag (the default CLI build stays
dependency-free):

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DIGI1VM_BUILD_GUI=ON
cmake --build build --parallel
./build/igi1vm-gui
```

Run the GUI end-to-end test:

```sh
./build/igi1vm_gui_tests
```

The test assembles a script, loads the resulting image, disassembles and
reassembles it byte-identically, runs it on the recovered VM, and checks the
inspector state (`pc`, `sp`, stack value and type). When `IGI1VM_GAME_DATA` is
set it also runs the same checks on that directory's `config.qvm`.

| Disassembly view | Inspector after run |
| --- | --- |
| ![GUI disassembly](assets/screenshots/gui-disassembly.png) | ![GUI inspector](assets/screenshots/gui-inspector.png) |

![GUI opcode reference](assets/screenshots/gui-opcodes.png)

<a id="specification"></a>

## 📚 VM Specification

The complete ISA, file format, stack layout, calling convention and error
reference lives in [docs/vm-spec.md](docs/vm-spec.md), including the full opcode
table with encodings, stack effects, engine handler addresses and a comparison
against the Quake III VM.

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

<a id="license"></a>

## ⚖️ License

GPL-2.0. See [LICENSE](LICENSE).
