# igi1vm

`igi1vm` is a standalone assembler, disassembler and virtual machine for the
QVM bytecode used by **Project I.G.I. (2000)**. It is built from the original
game's own recovered source code with native addresses, and runs without the
game executable, Win32 runtime or device layer.

The command line follows the classic Quake III `q3asm` / `q3vm` workflow:

```sh
# assemble QVM text into a .qvm image (q3asm style)
igi1vm -o config.qvm config.qas

# disassemble a .qvm image into assembler-ready QVM text
igi1vm -d config.qvm -o config.qas

# execute a .qvm image with the recovered VM
igi1vm -r script.qvm

# inspect the image header, tables and code summary
igi1vm -i config.qvm
```

`-h` prints help and `-v` prints the version and provenance banner. The
equivalent subcommands `compile`, `decompile`, `run`, `inspect`, `version` and
`help` are also accepted. `-L`/`--listing` adds byte offsets to disassembly
output for reading; the default text is assembler-ready.

## Features

* **Assembler** — `QvmAsm_Assemble` (retail `0x004BB270`) parses the recovered
  QVM text dialect, resolves labels, strings and identifiers and writes a
  complete `LOOP` image with its identifier and string tables.
* **Disassembler** — the recovered `QvmDis_*` handlers (`0x004C10E0`) walk a
  `.qvm` image and emit the same text dialect, so disassemble then assemble
  reproduces the original image byte for byte.
* **VM** — `Qvm_Load`/`Qvm_Run`/`Qvm_Execute` (retail `0x004BD220` /
  `0x004BD080` / `0x004BCFD0`) execute bytecode on the original 32-bit stack
  machine with the original opcode handlers, symbol resolution and error paths.
* **Inspect** — prints the `LOOP` header, identifier and string tables, and a
  decoded instruction count.
* **C API** — `include/igi1vm.h` is a small stable interface intended for a GUI
  later (`igi1vm_compile`, `igi1vm_decompile`, `igi1vm_run`, `igi1vm_inspect`).

## VM specification

The complete ISA, file format, stack layout, calling convention and error
reference is in [docs/vm-spec.md](docs/vm-spec.md). It includes the full opcode
table with encodings, stack effects, engine handler addresses and a comparison
against the Quake III VM.

## Build

Requires CMake 3.20+ and a C11 compiler. On macOS/arm64 the recovered sources
are compiled at `-O0` to preserve the decompiled frame layout.

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
./build/igi1vm -v
```

The unit tests are built alongside the executable:

```sh
ctest --test-dir build --output-on-failure
# or
./build/igi1vm_tests
```

## Round-trip evidence

The following retail `.qvm` images were disassembled with `igi1vm -d` and
re-assembled with `igi1vm -o`; every result is byte-identical to the input:

| Image | Result |
| --- | --- |
| `config.qvm` | byte-identical |
| `humanplayer.qvm` | byte-identical |
| `lod.qvm` | byte-identical |
| `material.qvm` | byte-identical |
| `physicsobj.qvm` | byte-identical |
| `weaponconfig.qvm` | byte-identical |
| `animtrigger.qvm` | byte-identical |
| `magicobj.qvm` | byte-identical |
| `menusystem/mainmenu.qvm` | byte-identical |
| `menusystem/ingamemenu.qvm` | byte-identical |

A minimal VM program (`PUSH 1234 / PUSH1 / ADD / POP / BRK`) assembles,
disassembles, re-assembles and executes with exit status 0 through the recovered
`Qvm_Run`/`Qvm_Execute` path.

## Provenance

Built from the US retail Project I.G.I. (2000) v1.0 executable:

* `IGI.EXE` SHA-256 `dea34892d417715873ea61d7b2ba5556655f1ad65385148104348146f9679915a01`
* Recovered routines retain their retail address in the header comment of every
  file under `recovered/`.
* The recovered source was re-hosted on a 4 GiB-aligned guest image and routed
  through the recovered handler tables; see `tools/refresh_recovered.py` for the
  documented adaptation.

## Licence

GPL-2.0. See [LICENSE](LICENSE).
