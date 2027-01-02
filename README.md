<div align="center">
  <img src="assets/logo.svg" alt="IGI Virtual Machine logo" width="620">
  <h1>IGI Virtual Machine</h1>
  <p><strong>The runtime system for Project I.G.I. (2000) QVM scripts</strong></p>
  <p>
    <img alt="License: GPL-2.0" src="https://img.shields.io/badge/license-GPL--2.0-blue.svg">
    <img alt="Language: C11 and C-Plus" src="https://img.shields.io/badge/language-C11%20%2B%20C--Plus-6e40c9.svg">
    <img alt="Compiler: C-Plus 0.5.0" src="https://img.shields.io/badge/compiler-C--Plus%200.5.0-6e40c9.svg">
    <img alt="Version: 0.1.0" src="https://img.shields.io/badge/version-0.1.0-brightgreen.svg">
  </p>
</div>

## Overview

The **IGI Virtual Machine** is the runtime system for Project I.G.I. (2000)
QVM scripts. It opens QVM files so you can view them, manipulate them in the
built-in editor, and run them on the recovered IGI VM. It also ships the
**VM Runtime**, which shows your edits in the game quickly — a model, HUD,
sound, status message, level, weapon or the playable game.

## Table of Contents

- [Overview](#overview)
- [Features](#features)
- [Downloads](#downloads)
- [Build](#build)
- [Quick Start](#quick-start)
- [Docs](#docs)
- [License](#license)

## Features

- **VM tool** — assemble, disassemble, decompile a QVM to QSC, compile QSC back, inspect an image, list sections and run a script
- **Editor window** — script view, Script Type selector, VM menu with state and live screen, Settings reading `igi1vm.ini`, and the console pane
- **VM Runtime** — section kinds `model`, `human`, `hud`, `sound`, `status`, `script`, `level`, `weapon` and `game`; a shadow directory makes the edited file the one that loads, and **Safe Mode** (on by default) runs from a temporary copy so the game folder is never written
- **Recovered VM** — executes scripts through the game's own recovered code, standalone with test stubs or with your retail `IGI.EXE`

## Downloads

Release assets for macOS arm64:

- [`igi1vm-0.1.0-macos-arm64.zip`](https://github.com/heaven-hm/project-igi-vm/releases/latest/download/igi1vm-0.1.0-macos-arm64.zip) — prebuilt `igi1vm` and `igi1vm-gui` with `igi1vm.ini`; unzip and run the VM without building.
- [`cplus-compiler-0.5.0-macos-arm64.zip`](https://github.com/heaven-hm/project-igi-vm/releases/latest/download/cplus-compiler-0.5.0-macos-arm64.zip) — the C-Plus 0.5.0 compiler binary (`c+`) alone.
- [`cplus-sdk-0.5.0.zip`](https://github.com/heaven-hm/project-igi-vm/releases/latest/download/cplus-sdk-0.5.0.zip) — the C-Plus 0.5.0 SDK (`bin/c+`, headers, libraries, runtime, stdlib, `third_party/`); required to build from source.

## Build

Building from source uses the **C-Plus 0.5.0 SDK** from
[`cplus-sdk-0.5.0.zip`](https://github.com/heaven-hm/project-igi-vm/releases/latest/download/cplus-sdk-0.5.0.zip);
the compiler `bin/c+` is inside it. The standalone
[`cplus-compiler-0.5.0-macos-arm64.zip`](https://github.com/heaven-hm/project-igi-vm/releases/latest/download/cplus-compiler-0.5.0-macos-arm64.zip)
asset carries only that binary.

```sh
curl -LO https://github.com/heaven-hm/project-igi-vm/releases/latest/download/cplus-sdk-0.5.0.zip
unzip cplus-sdk-0.5.0.zip
git clone --recurse-submodules https://github.com/heaven-hm/project-igi-vm.git
cd project-igi-vm
CPLUS_SDK="$PWD/../cplus-sdk-0.5.0" ./build.sh
```

Other requirements and build options: [docs/build.md](docs/build.md).

## Quick Start

```sh
./build/igi1vm-gui                                         # open the editor window
./build/igi1vm --qsc WEAPONS/AK47/WEAPON.QVM -o ak47.qsc   # view a QVM as QSC
./build/igi1vm compile ak47.qsc -o ak47.qvm                # compile the edited script
./build/igi1vm run ak47.qvm                                # run it on the IGI VM
```

## Screenshots

![Project IGI - VM](assets/screenshots/gui-gtk4-editor.png)

![Project IGI - VM live runtime screen](assets/screenshots/gui-gtk4.png)

## Docs

- [docs/usage.md](docs/usage.md) — command line, configuration and script sections
- [docs/game-runtime.md](docs/game-runtime.md) — the VM Runtime
- [docs/runtime-kinds.md](docs/runtime-kinds.md) — every runtime kind: ini keys, command, what appears, limits
- [docs/gui.md](docs/gui.md) — the editor window
- [docs/build.md](docs/build.md) — build requirements and tests
- [docs/vm-spec.md](docs/vm-spec.md) — QVM file format, opcodes and calling convention
- [docs/verification.md](docs/verification.md) — round-trip and test evidence

## License

GPL-2.0. See [LICENSE](LICENSE).
