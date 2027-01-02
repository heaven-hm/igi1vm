# Verification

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

## Test suites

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

## How the pieces fit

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
