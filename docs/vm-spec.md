# IGI-1 QVM Virtual Machine Specification

This document describes the QVM bytecode format, virtual machine state, opcode
set, stack model, calling convention, dispatch tables and error paths recovered
from the US retail Project I.G.I. (2000) executable.

* Executable: `IGI.EXE` (US retail v1.0)
* SHA-256: `dea34892d417715873ea61d7b2ba5556655f1ad65385148104348146f9679915a01`
* Source of truth: the recovered retail machine code and the decoded
  `Qvm_*`, `QvmAsm_*`, `QvmDis_*`, `QvmLex_*`, `Script_*` functions in
  `recovered/`.

`igi1vm` executes the same bytecode through the recovered handlers. The
assembler, disassembler and VM share one 32-bit guest address model, so a
bytecode image round-trips through `igi1vm -d` and `igi1vm -o` byte for byte.

---

<a id="overview"></a>

## Overview

The IGI-1 QVM is a 32-bit stack virtual machine used by Project I.G.I. (2000)
for its configuration and scripting layer. A QVM image is a flat `LOOP` file
containing identifier and string tables followed by a bytecode stream. The
interpreter dispatches one opcode per iteration through a 49-row handler table.
This document specifies the image layout, VM state, stack model, instruction
set, calling convention and error paths, and records the probe evidence used to
verify the standalone `igi1vm` implementation.

<a id="file-format"></a>

## 🧱 File Format

A QVM image is a little-endian flat file.

### 1.1 Header

The v8 header is 60 bytes for version 8.5 and 64 bytes for version 8.7 (the
extra dword at `0x3c` is `of_tvalue`).

| Offset | Size | Field | Meaning |
| --- | --- | --- | --- |
| 0x00 | 4 | `magic` | ASCII `LOOP` |
| 0x04 | 4 | `ver_major` | always `8` |
| 0x08 | 4 | `ver_minor` | `5` or `7` |
| 0x0c | 4 | `of_itable` | file offset of the identifier offset table |
| 0x10 | 4 | `of_ivalue` | file offset of identifier text |
| 0x14 | 4 | `sz_itable` | byte size of the identifier offset table (4 × entries) |
| 0x18 | 4 | `sz_ivalue` | byte size of identifier text |
| 0x1c | 4 | `of_stable` | file offset of the string offset table |
| 0x20 | 4 | `of_svalue` | file offset of string text |
| 0x24 | 4 | `sz_stable` | byte size of the string offset table |
| 0x28 | 4 | `sz_svalue` | byte size of string text |
| 0x2c | 4 | `of_ctable` | file offset of bytecode |
| 0x30 | 4 | `sz_ctable` | byte size of bytecode |
| 0x34 | 4 | `stackSize` | operand stack size in bytes (`Qvm_Load` reads this; 0 → `0x800`) |
| 0x38 | 4 | `typeStackSize` | type stack entries (`Qvm_Load` reads this; 0 → `0x100`) |
| 0x3c | 4 | `of_tvalue` | only for 8.7 images |

A real retail `config.qvm` header:

```
LOOP 8.5 of_itable=60 of_ivalue=364 sz_itable=304 sz_ivalue=827
of_stable=1191 of_svalue=1203 sz_stable=12 sz_svalue=44
of_ctable=1247 sz_ctable=1268 stack=0 type=0
```

### 1.2 Tables

Each table is a pair of regions:

* an unsigned 32-bit **offset table** (`count` entries, `size = count * 4`)
* a NUL-terminated **text blob** (concatenated entries)

The identifier table is addressed by 32-bit index (`PUSHI*` / `PUSHII*`,
symbol names such as `GOStart`). The string table is addressed by string index
(`PUSHS*` instructions, literal strings such as `""`, `"Heaven"`).

### 1.3 Bytecode region

The bytecode is a flat stream of 1–9 byte instructions beginning at
`of_ctable` (`QvmHeader.code`, length `QvmHeader.codeSize`). `Qvm_Load` maps the
code pointer into `Qvm.code`.

---

<a id="stack-model"></a>

## 🧠 Stack Model

The VM keeps its operand stack and a parallel type stack in the `Qvm` record.
Both stacks grow downward (`sp`/`tsp` are decremented on push, incremented on
pop), and every value is a 32-bit cell in the operand stack plus a type tag in
the type stack. The `Qvm` state layout is the following table.

`Qvm_Load` allocates and zero-initialises a `Qvm` record and fills it from the
image. All pointers are 32-bit guest addresses in the original engine.

| Offset | Field | Meaning |
| --- | --- | --- |
| 0x00 | `code` | code pointer (points at `of_ctable`) |
| 0x04 | `codeSize` | byte length of code |
| 0x08 | `stackSize` | operand stack byte size |
| 0x0c | `typeStackSize` | type stack entries |
| 0x10 | `errorPc` | PC where the last error occurred |
| 0x14 | `pc` | program counter (index into `code`) |
| 0x18 | `sp` | stack pointer: index of the next free operand slot, grows **down** |
| 0x1c | `tsp` | type-stack pointer, grows down with `sp` |
| 0x20 | `error` | error code (see §6), 0 = OK |
| 0x24 | `stack` | operand stack base (32-bit slots) |
| 0x28 | `types` | type stack base (32-bit slots) |
| 0x2c | `stop` | set by `BRK` |
| 0x30 | `strings` | string table descriptor (6 dwords: unused, unused, count, size, offsets, text) |
| 0x48 | `names` | identifier table descriptor |
| 0x60 | `symVars` | per-identifier cached variable symbol table |
| 0x64 | `symRefs` | per-identifier reference list |
| 0x68 | `name[0x200]` | script/module name buffer |
| 0x268 | `message[0x200]` | last error message |
| 0x468 | `file` | debug file name pointer |

### 2.1 Operands and stack types

`Qvm_PushInt` (0x004BDA00) and `Qvm_PushFloat`/`Qvm_PushString`/`Qvm_PushSymbol`
push a 32-bit value and a type tag on two parallel stacks. `sp` and `tsp` are
decremented by one slot per push and incremented per pop, so the top of stack
is at `stack[sp]` and `types[tsp]`.

| Tag | Value | Meaning |
| --- | --- | --- |
| `QVM_INT` | 1 | signed 32-bit integer |
| `QVM_REAL` | 2 | IEEE-754 single precision float |
| `QVM_STRING` | 3 | pointer to string data |
| `QVM_NAME` | 4 | identifier string |
| `QVM_ADDRESS` | 5 | address value |
| `QVM_SYMBOL` | 6 | symbol reference |
| `QVM_DATA` | 7 | data block |

The stack is limited by `stackSize` / `typeStackSize`; overflow sets error 2
and underflow sets error 1.

---

<a id="opcode-table"></a>

## 🔣 Opcode Table

Single source of truth for the instruction set.  Stack effects use the
convention `... a b -> ... c` with the top of the stack on the right; `i` is a
32-bit int, `r` is an IEEE-754 float, `s` is a string, `id` is an identifier,
`a` is an address value.

The GUI's [Opcode Reference pane](../README.md#gui) renders this table as a
filterable list.  `tools/gen_opcode_table.py` generates
`gui/opcode_table.hp` from the table below, so the application reference
cannot drift from this specification; edit the specification and regenerate.

| IGI | Mnemonic | Byte encoding | Operand | Stack effect | Engine handler (address) | Quake III equivalent | Notes |
| --- | --- | --- | --- | --- | --- | --- | --- |
| `0x00` | `BRK` | 1 | — | — (sets `stop`, ends VM) | `Qvm_OpBrk` 0x004BEC80 | `BREAK` (same role) | Ends `Qvm_Execute` loop. |
| `0x01` | `NOP` | 1 | — | `... -> ...` | `Qvm_OpNop` 0x004BEC70 | `IGNORE`/no-op (same) | `pc += 1`. |
| `0x02` | `PUSH` | 1 + 4 | signed imm32 | `... -> ... i` | `Qvm_OpPush` 0x004BE8F0 | `CONST` (same encoding) | Integer constant. |
| `0x03` | `PUSHB` | 1 + 1 | imm8 | `... -> ... i` | `Qvm_OpPushB` 0x004BE870 | `CONST` compact (near) | Byte-sized integer push. |
| `0x04` | `PUSHW` | 1 + 2 | imm16 | `... -> ... i` | `Qvm_OpPushW` 0x004BE8B0 | `CONST` compact (near) | Word-sized integer push. |
| `0x05` | `PUSHF` | 1 + 4 | float32 | `... -> ... r` | `Qvm_OpPushF` 0x004BE9A0 | `CONST` for float (near) | IEEE-754 single. |
| `0x06` | `PUSHA` | 1 + 4 | address32 | `... -> ... a` | `Qvm_OpPush` 0x004BE8F0 | `ADDR` (near) | Pushes an `ADDRESS`-typed value. |
| `0x07` | `PUSHS` | 1 + NUL text | inline string | `... -> ... s` | `Qvm_OpPushS` 0x004BE9D0 | — (no inline strings in Q3) | `Qvm_OpPushS` reads a NUL-terminated string. |
| `0x08` | `PUSHSI` | 1 + 4 | string table index | `... -> ... s` | `Qvm_OpPushIndexed` 0x004BEA30 | — | `Qvm_OpPushIndexed` resolves index. |
| `0x09` | `PUSHSIB` | 1 + 1 | imm8 index | `... -> ... s` | `Qvm_OpPushIndexed` 0x004BEA30 | — | Most common string push; used in `config.qvm`. |
| `0x0a` | `PUSHSIW` | 1 + 2 | imm16 index | `... -> ... s` | `Qvm_OpPushIndexed` 0x004BEA30 | — | Word-sized index. |
| `0x0b` | `PUSHI` | 1 + 4 | identifier index | `... -> ... id` | `Qvm_OpPushS` 0x004BE9D0 | — | Pushes identifier name (cached symbol later). |
| `0x0c` | `PUSHII` | 1 + 4 | imm32 index | `... -> ... id` | `Qvm_OpPushIndexed` 0x004BEA30 | — | Identifier index push. |
| `0x0d` | `PUSHIIB` | 1 + 1 | imm8 index | `... -> ... id` | `Qvm_OpPushIndexed` 0x004BEA30 | — | Identifier index byte. |
| `0x0e` | `PUSHIIW` | 1 + 2 | imm16 index | `... -> ... id` | `Qvm_OpPushIndexed` 0x004BEA30 | — | Identifier index word. |
| `0x0f` | `PUSH0` | 1 | — | `... -> ... 0` | `Qvm_OpPush0` 0x004BE830 | `CONST 0` (split) | Compact zero. |
| `0x10` | `PUSH1` | 1 | — | `... -> ... 1` | `Qvm_OpPush1` 0x004BE810 | `CONST 1` (split) | Compact one. |
| `0x11` | `PUSHM` | 1 | — | `... -> ... -1` | `Qvm_OpPushM` 0x004BE850 | `CONST -1` (split) | Compact minus one. |
| `0x12` | `POP` | 1 | — | `... v -> ...` | `Qvm_OpPop` 0x004BD860 | `POP` (same) | Discards one value and its type. |
| `0x13` | `RET` | 1 | — | trap | `Qvm_OpIllegal` 0x004BEC90 | `LEAVE` (near in role) | Not used by IGI scripts. |
| `0x14` | `BRA` | 1 + 4 | signed rel32 | `... -> ...` | `Qvm_OpBranch` 0x004BD730 | `JUMP` (same) | `pc = pc + 5 + rel32`. |
| `0x15` | `BF` | 1 + 4 | signed rel32 | `... cond -> ...` | `Qvm_OpBranch` 0x004BD730 | conditional `JUMP` (near) | Branches when popped value is false/zero. |
| `0x16` | `BT` | 1 + 4 | signed rel32 | `... cond -> ...` | `Qvm_OpBranch` 0x004BD730 | conditional `JUMP` (near) | Branches when popped value is true/nonzero. |
| `0x17` | `JSR` | 1 | — | trap | `Qvm_OpIllegal` 0x004BEC90 | `CALL` (near in role) | Not used by IGI scripts. |
| `0x18` | `CALL` | 1 + 4 + 4n | arg count + n targets | `... id -> ... result` | `Qvm_OpCall` 0x004BD880 | `CALL` / `NATIVE` (split) | Calls a native/script symbol; argument records follow. |
| `0x19` | `ADD` | 1 | — | `... a b -> ... (a+b)` | `Qvm_OpBinary` 0x004BDC40 | arithmetic ADD (same) | int/real add; string concatenation on string operands. |
| `0x1a` | `SUB` | 1 | — | `... a b -> ... (a-b)` | `Qvm_OpBinary` 0x004BDC40 | arithmetic SUB (same) | int/real subtract. |
| `0x1b` | `MUL` | 1 | — | `... a b -> ... (a*b)` | `Qvm_OpBinary` 0x004BDC40 | `MULF`/int mul (near) | int/real multiply. |
| `0x1c` | `DIV` | 1 | — | `... a b -> ... (a/b)` | `Qvm_OpBinary` 0x004BDC40 | `DIVF`/int div (near) | Signed integer division on `QVM_INT`. |
| `0x1d` | `SHL` | 1 | — | `... a b -> ... (a<<b)` | `Qvm_OpBinary` 0x004BDC40 | — (no direct Q3 op) | Shift count masked with `0x1f`. |
| `0x1e` | `SHR` | 1 | — | `... a b -> ... (a>>b)` | `Qvm_OpBinary` 0x004BDC40 | — | Arithmetic right shift, count masked `0x1f`. |
| `0x1f` | `AND` | 1 | — | `... a b -> ... (a&b)` | `Qvm_OpBinary` 0x004BDC40 | `BAND` (same) | Bitwise. |
| `0x20` | `OR` | 1 | — | `... a b -> ... (a|b)` | `Qvm_OpBinary` 0x004BDC40 | `BOR` (same) | Bitwise. |
| `0x21` | `XOR` | 1 | — | `... a b -> ... (a^b)` | `Qvm_OpBinary` 0x004BDC40 | `BXOR` (same) | Bitwise. |
| `0x22` | `LAND` | 1 | — | `... a b -> ... (a&&b)` | `Qvm_OpBinary` 0x004BDC40 | short-circuit branch (near) | Logical and, yields int 0/1. |
| `0x23` | `LOR` | 1 | — | `... a b -> ... (a||b)` | `Qvm_OpBinary` 0x004BDC40 | short-circuit branch (near) | Logical or, yields int 0/1. |
| `0x24` | `EQ` | 1 | — | `... a b -> ... (a==b)` | `Qvm_OpBinary` 0x004BDC40 | `EQ`/`EQF` (near split) | int/real; string content compare. |
| `0x25` | `NE` | 1 | — | `... a b -> ... (a!=b)` | `Qvm_OpBinary` 0x004BDC40 | `NE`/`NEF` (near split) | int/real. |
| `0x26` | `LT` | 1 | — | `... a b -> ... (a<b)` | `Qvm_OpBinary` 0x004BDC40 | `LTI`/`LTF` (near split) | Signed int / real compare. |
| `0x27` | `LE` | 1 | — | `... a b -> ... (a<=b)` | `Qvm_OpBinary` 0x004BDC40 | `LEI`/`LEF` (near split) | Signed int / real compare. |
| `0x28` | `GT` | 1 | — | `... a b -> ... (a>b)` | `Qvm_OpBinary` 0x004BDC40 | `GTI`/`GTF` (near split) | Signed int / real compare. |
| `0x29` | `GE` | 1 | — | `... a b -> ... (a>=b)` | `Qvm_OpBinary` 0x004BDC40 | `GEI`/`GEF` (near split) | Signed int / real compare. |
| `0x2a` | `ASSIGN` | 1 | — | `... value lvalue -> ... value` | `Qvm_OpAssign` 0x004BDA60 | `STORE*` (near) | Stores into variable/symbol lvalue. |
| `0x2b` | `PLUS` | 1 | — | `... a -> ... (+a)` | `Qvm_OpUnary` 0x004BE6A0 | `NEGI`/no-op (near) | Unary plus (identity). |
| `0x2c` | `MINUS` | 1 | — | `... a -> ... (-a)` | `Qvm_OpUnary` 0x004BE6A0 | `NEGI`/`NEGF` (near split) | Unary minus. |
| `0x2d` | `INV` | 1 | — | `... a -> ... (~a)` | `Qvm_OpUnary` 0x004BE6A0 | `BCOM` (same) | Bitwise complement. |
| `0x2e` | `NOT` | 1 | — | `... a -> ... (!a)` | `Qvm_OpUnary` 0x004BE6A0 | compare-to-zero branch (near) | Logical not, yields int 0/1. |
| `0x2f` | `BLK` | 1 + 4 | signed rel32 | `... -> ...` | `Qvm_OpBlk` 0x004BE980 | — (structured skip) | `pc += 5 + rel32`; block skip used by structured scripts. |
| `0x30` | `ILLEGAL` | 1 | — | trap | `Qvm_OpNotImplemented` 0x004BC950 | `UNDEF` (same role) | Raises illegal instruction / not implemented. |

### 3.1 Notes on binary operations

`Qvm_OpBinary` (0x004BDC40) pops two operands through `Qvm_PopNumbers`
(0x004BE1C0) / `Qvm_PopString`. Operand order is `lhs`, `rhs`:

* int: `ADD`, `SUB`, `MUL`, `DIV` (signed), `SHL`, `SHR` (arithmetic),
  `AND`, `OR`, `XOR`; shifts mask the count with `0x1f`.
* real: same arithmetic; shifts/bitwise are invalid on reals.
* string: `ADD` concatenates the two string operands into a heap buffer.
  `EQ`/`NE` compare string content; comparisons promote strings as needed.
* logical values are 32-bit ints; zero is false.

### 3.2 Special forms

* `PUSH0`/`PUSH1`/`PUSHM` are compact integer pushes (`0`, `1`, `-1`).
* `PUSHS` carries its NUL-terminated text inline.
* `PUSHS*`/`PUSHI*` resolve table entries at run time. If an identifier has
  not been resolved yet, the interpreter caches the `ScriptSymbol*` in
  `symVars` / `symRefs` (`Qvm_OpPushIndexed`, 0x004BEA30).
* `BLK` is the conditional/loop block skip emitted by the QSC front end.
* `CALL` encodes a native function selector followed by `n` argument
  descriptors (the assembler emits `CALL (@target, ...)`); see §5.

---

<a id="calling-convention"></a>

## 📞 Calling Convention

The engine dispatches every instruction through a fixed handler table and
passes arguments to native functions through a cdecl-style argument block.

### Handler table

The VM has a per-opcode, per-slot handler table at guest address **0x00A96108**:

```
handler(opcode, slot) = *(uint32_t *)(0xA96108 + (opcode * 6 + slot) * 4)
```

There are `0x31` (49) opcode rows and 6 dwords per row; slots 0–3 are used:

| Slot | Registered by | Purpose |
| --- | --- | --- |
| 0 | `Qvm_Init` (0x004BD430) | VM execution handlers used by `Qvm_Execute` (0x004BCFD0) |
| 1 | `Qvm_Init` → `Qvm_OpName` (0x004BECB0) | mnemonic table for the disassembler/assembler |
| 2 | `QvmAsm_RegisterOps` (0x004C0900) | assembler operand parsers (`QvmAsm_OpPush/Branch/Call/Plain`) |
| 3 | `QvmDis_RegisterOps` (0x004C10E0) | disassembler operand printers (`QvmDis_Op*`) |

Handler signature: `void handler(Qvm *vm, void *arg2, int opcode, int slot)`.
Slot 0 passes `(vm, 0, opcode, 0)`. `Qvm_CallHandler` (0x004BD3F0) looks up the
slot and calls it.

### Register Model

The VM is a stack machine with 32-bit slots, no general-purpose registers
visible to bytecode. The execution loop, `Qvm_Execute` (0x004BCFD0):

```
vm->stop = 0
while (vm->error == 0):
    opcode = code[vm->pc]
    handler = handler_table[opcode][0]
    handler(vm, 0, opcode, 0)
    if (vm->stop) break
```

`Qvm_Run` (0x004BD080) resets `pc = 0`, `sp = stackSize/4 ?`, `tsp = typeStackSize`,
`stop = 0`, calls `Qvm_Execute`, and turns `vm->error` into an error message
with `Qvm_DumpStack`.

### Native Call Convention

| Item | IGI QVM | Quake III VM (q3vm) |
| --- | --- | --- |
| Call opcode | `CALL` (`0x18`), inline argument count + address/identifier list | `CALL` (`0x05`) / `NATIVE` (`0x35`) with `ARG` prologue |
| Argument passing | Arguments popped from the VM operand/type stacks by `Qvm_PopNumber` / `Qvm_PopString` | `ARG` copies VM stack slots into a contiguous argument block |
| Native entry | `QvmArgs *native(QvmArgs *args, Qvm *vm, int arg_count)` via symbol pointer | `void native(qvm_t *vm)` via syscall table |
| Return value | pushed back as `QVM_INT` / `QVM_REAL` / `QVM_STRING` per the symbol's return type | written into `vm->programStack` result slot |
| Script calls | `CALL` with a script symbol recurses through `Qvm_Run` with `Qvm_SaveStack` / `Qvm_RestoreStack` | `CALL` / `ENTER` / `LEAVE` with an explicit frame |
| Stack frame | `Qvm.{pc,sp,tsp,stop}`; operand stack grows down; parallel type stack | `programStack` byte stack, `sp`-relative addressing |
| Error path | `Qvm.error` code + `Qvm_DumpStack` (0x004BC960) | `VM_Error` / `Com_Error` with opcode dump |

`Qvm_OpCall` (0x004BD880) pops the symbol, checks `*sym == 1` (native) or
`*sym == 2` (script), builds the argument block from the `CALL` stream and
dispatches through the symbol's 32-bit code pointer.

<a id="native-interface"></a>

## 🔌 Native Interface

Native functions are reached through `CALL` and the symbol table described
above. The interface mirrors the table below.

<a id="error-paths"></a>

## ⚠️ Error Paths

Errors are recorded in `Qvm.error`; `Qvm_Run` maps the code to a message and
prints the stack trace through `Qvm_DumpStack`.

Error numbers (`Qvm.error`) and messages from `Qvm_Run`:

| Code | Meaning |
| --- | --- |
| 1 | Stack underflow |
| 2 | Stack overflow |
| 3 | Internal error (read BUG) |
| 5 | Illegal instruction |
| 6 | Illegal operand for instruction |
| 7 | Unknown identifier (message formatted from `Qvm.name`) |
| 8 | Identifier not a variable |
| 9 | Identifier not a function |
| 10 | No function on stack |
| 11 | Syntax error |
| 13 | Function argument overflow (reports the argument count at `code[pc+1]`) |
| 14 | Datablock not present |
| 15 | Index out of range |
| 0 | no error |

`Qvm_DumpStack` (0x004BC960) walks the VM stack from `tsp` to the top and
formats each slot using the slot's type tag:

* type 1 (`INT`): `%d`
* type 2 (`REAL`): `%f`
* type 3 (`STRING`): `"%s"`
* type 4 (`NAME`): `%s`
* type 7 (`DATA`): `"d words of data"` followed by the raw words
* other: generic pointer text

The error message is also stored in `Qvm.message` at offset `0x268`.

---

## 📝 Assembler and Disassembler Text Dialect

The assembler (`QvmAsm_Assemble`, 0x004BB270) and disassembler
(`QvmDis_RegisterOps`, 0x004C10E0) share a line-oriented dialect:

```
CALL       (@00000010)
BRA        @00000012
PUSHIIB    GOStart
PUSHSIB    "Heaven"
PUSHF      0.399999976
PUSH0
BRK
POP
```

Rules:

* one instruction per line, optional leading whitespace
* mnemonics are case-insensitive (uppercased by the lexer)
* branch targets are absolute byte addresses written `@XXXXXXXX`; the
  assembler converts them to the signed `rel32` stored in the instruction
* `CALL` arguments are parenthesised, comma separated, either `@address` or
  identifier names
* identifiers (`GOStart`, ...) populate the identifier table; double-quoted
  strings populate the string table
* `;`/`//` comments are accepted by the lexer
* float immediates are formula-encoded: `0` → `PUSH0`, `1` → `PUSH1`,
  `-1` → `PUSHM`, otherwise `PUSHF`

`igi1vm -d` emits assembler-compatible text without byte offsets by default;
`-L`/`--listing` prefixes each line with the byte offset for human listings.

---

<a id="evidence"></a>

## 🧪 Evidence

The following notes describe the standalone implementation and the probes
used to verify it. Standalone assembly, disassembly, inspection and stub-mode
execution need no game executable, device or Win32 runtime; hybrid execution
requires the retail `IGI.EXE` and libunicorn:

`igi1vm` is a re-hosting of the recovered engine routines in `recovered/`:

* 4 GiB-aligned 1 GiB guest image (`shim/guest_memory.c`) so 32-bit guest
  pointers round-trip through the original pointer arithmetic
* a guest stack for recovered frame locals (`shim/guest_stack.c`)
* `Qvm_Init` / `QvmAsm_Init` / `Script_InitSymbols` initialisers
* `Qvm_Execute` and `Qvm_CallHandler` route through the recovered native
  dispatch table (`build/gen/dispatch.c`, generated at build time by
  `tools/generate_dispatch.py`)
* `Qvm_Load` reads `.qvm` images through the host file layer
* assembler and disassembler use the same recovered handler tables

### Verification Probes

* `igi1vm -d config.qvm -o config.qas` then `igi1vm -o re.qvm config.qas`
  produces a byte-identical image to the retail `config.qvm`
  (`cmp` clean; header `of_ctable=1247 sz_ctable=1268`).
* `igi1vm -o tiny.qvm` on `PUSH0 / POP / BRK`, then `igi1vm -r tiny.qvm`
  exits 0 through `Qvm_Run` (0x004BD080) and `Qvm_Execute` (0x004BCFD0).
* In hybrid mode the PE image is loaded into the guest image and `Script_Init`
  plus the game's script registration modules build the real script symbol
  table. Script-native calls execute the original x86 callbacks in Unicorn;
  the standalone/stub paths still report `Qvm_Run` error 7 for identifiers that
  have no registered handler.

### Provenance

All recovered routines retain their original address in the file headers under
`recovered/`. See `tools/refresh_recovered.py` for the documented adaptation
from the upstream decompilation tree (32-bit guest pointer normalisation,
lost-local restorations, and the assembler patch-phase reconstruction).
