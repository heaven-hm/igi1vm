<div align="center">
  <img src="assets/logo.svg" alt="igi1vm logo" width="620">
  <p><strong>IGI Virtual Machine — view, edit and run Project I.G.I. (2000) QVM scripts</strong></p>
  <p>
    <img alt="License: GPL-2.0" src="https://img.shields.io/badge/license-GPL--2.0-blue.svg">
    <img alt="Language: C11 and C-Plus" src="https://img.shields.io/badge/language-C11%20%2B%20C--Plus-6e40c9.svg">
    <img alt="Compiler: C-Plus 0.5.0" src="https://img.shields.io/badge/compiler-C--Plus%200.5.0-6e40c9.svg">
    <img alt="Version: 0.1.0" src="https://img.shields.io/badge/version-0.1.0-brightgreen.svg">
  </p>
</div>

`igi1vm` is the IGI Virtual Machine for **Project I.G.I. (2000)**: open a QVM
file, read its script, edit it, compile it and run it — from the command line
or in the **Project IGI - VM** desktop app.

## ✨ Features

- **View** — open a `.qvm` image as readable QSC script, with an inspector and opcode reference
- **Edit and compile** — edit the QSC script and compile it back into a `.qvm` image
- **Assemble and disassemble** — `.qvm` images and QVM assembly text, byte for byte
- **Run** — execute scripts on the recovered IGI VM, standalone or with your retail `IGI.EXE`
- **Game Runtime** — see an edited model, HUD, human, sound or status message, or play the game with your edited files
- **Desktop app** — **Project IGI - VM**, a GTK4 window for all of the above

## 🔧 Build

The toolchain and the GUI are built with the **C-Plus 0.5.0 compiler and SDK**.
Download [`cplus-sdk-0.5.0.zip`](https://github.com/heaven-hm/project-igi-vm/releases/latest/download/cplus-sdk-0.5.0.zip)
from the release assets — the compiler is inside the SDK.

```sh
curl -LO https://github.com/heaven-hm/project-igi-vm/releases/latest/download/cplus-sdk-0.5.0.zip
unzip cplus-sdk-0.5.0.zip
git clone --recurse-submodules https://github.com/heaven-hm/project-igi-vm.git
cd project-igi-vm
CPLUS_SDK="$PWD/../cplus-sdk-0.5.0" ./build.sh
```

Other requirements and build options: [docs/build.md](docs/build.md).

## 🚀 Quick Start

```sh
./build/igi1vm-gui                                         # open the desktop app
./build/igi1vm --qsc WEAPONS/AK47/WEAPON.QVM -o ak47.qsc   # view a QVM as QSC
./build/igi1vm compile ak47.qsc -o ak47.qvm                # compile the edited script
./build/igi1vm run ak47.qvm                                # run it on the IGI VM
```

## 📸 Screenshots

![Project IGI - VM](assets/screenshots/gui-gtk4-editor.png)

![Project IGI - VM live runtime screen](assets/screenshots/gui-gtk4.png)

## 📚 Docs

- [docs/usage.md](docs/usage.md) — command line, configuration and script sections
- [docs/game-runtime.md](docs/game-runtime.md) — the Game Runtime
- [docs/gui.md](docs/gui.md) — the desktop app
- [docs/build.md](docs/build.md) — build requirements and tests
- [docs/vm-spec.md](docs/vm-spec.md) — QVM file format, opcodes and calling convention
- [docs/verification.md](docs/verification.md) — round-trip and test evidence

## ⚖️ License

GPL-2.0. See [LICENSE](LICENSE).
