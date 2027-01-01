#!/usr/bin/env python3
"""Seeded differential fuzz harness for igi1vm.

Generates seeded random QVM programs, runs them through the igi1vm VM, checks
the result against a direct model where one exists (integer arithmetic and
control flow), and — with --oracle-cases — runs the same code through the
original retail Qvm_Run in Unicorn and compares pc, sp, error code, stack
depth and stack values.

Suites:
  arith   integer pushes, binary/unary operators, pop
  branch  forward branches (BRA / BF / BT) with both paths ending in BRK
  float   PUSHF with arbitrary bit patterns mixed into arithmetic
  mixed   picks one of the above per case (default)

Requires: python3. Optional retail oracle requires `unicorn` and `pefile`.
"""
from __future__ import annotations

import argparse
import json
import os
import random
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

BIN = Path(os.environ.get("IGI1VM_BIN", "build/igi1vm"))
GAME_PATH = Path(os.environ.get("IGI_GAME_PATH", "/Users/haseeb-mir/Downloads/IGI"))

PUSH, PUSHB, PUSHW, PUSHF, PUSHA = 0x02, 0x03, 0x04, 0x05, 0x06
PUSH0, PUSH1, PUSHM, POP, NOP = 0x0F, 0x10, 0x11, 0x12, 0x01
BRA, BF, BT = 0x14, 0x15, 0x16
ADD, SUB, MUL, DIV, SHL, SHR = 0x19, 0x1A, 0x1B, 0x1C, 0x1D, 0x1E
AND, OR, XOR, LAND, LOR = 0x1F, 0x20, 0x21, 0x22, 0x23
EQ, NE, LT, LE, GT, GE = 0x24, 0x25, 0x26, 0x27, 0x28, 0x29
PLUS, MINUS, INV, NOT = 0x2B, 0x2C, 0x2D, 0x2E
BRK = 0x00

BINARY = [ADD, SUB, MUL, DIV, SHL, SHR, AND, OR, XOR, LAND, LOR,
          EQ, NE, LT, LE, GT, GE]
UNARY = [PLUS, MINUS, INV, NOT]
BRANCHES = [BRA, BF, BT]

OPCODE_NAMES = {
    BRK: "BRK", NOP: "NOP", PUSH: "PUSH", PUSHB: "PUSHB", PUSHW: "PUSHW",
    PUSHF: "PUSHF", PUSHA: "PUSHA", PUSH0: "PUSH0", PUSH1: "PUSH1",
    PUSHM: "PUSHM", POP: "POP", BRA: "BRA", BF: "BF", BT: "BT",
    ADD: "ADD", SUB: "SUB", MUL: "MUL", DIV: "DIV", SHL: "SHL", SHR: "SHR",
    AND: "AND", OR: "OR", XOR: "XOR", LAND: "LAND", LOR: "LOR",
    EQ: "EQ", NE: "NE", LT: "LT", LE: "LE", GT: "GT", GE: "GE",
    PLUS: "PLUS", MINUS: "MINUS", INV: "INV", NOT: "NOT",
}

INTERESTING = [0, 1, -1, 2, -2, 127, -128, 128, 255, 256, 32767, -32768,
               65535, 0x7FFFFFFF, -0x80000000, 0x12345678, -0x12345678]
INTERESTING_FLOATS = [0x00000000, 0x80000000, 0x3F800000, 0xBF800000,
                      0x3727C5AC, 0x7F7FFFFF, 0x00000001, 0x80000001,
                      0x3F000000, 0x40490FDB]


def s32(value: int) -> int:
    value &= 0xFFFFFFFF
    return value - 0x100000000 if value & 0x80000000 else value


def f32(value: float) -> int:
    return struct.unpack("<I", struct.pack("<f", value))[0]


def u32_to_float_bits(bits: int) -> float:
    return struct.unpack("<f", struct.pack("<I", bits & 0xFFFFFFFF))[0]


def push_code(value: int, rng: random.Random) -> bytes:
    if value == 0 and rng.random() < 0.5:
        return bytes([PUSH0])
    if value == 1 and rng.random() < 0.5:
        return bytes([PUSH1])
    if value == -1 and rng.random() < 0.5:
        return bytes([PUSHM])
    if -128 <= value <= 127 and rng.random() < 0.5:
        return bytes([PUSHB]) + struct.pack("<b", value)
    if -32768 <= value <= 32767 and rng.random() < 0.5:
        return bytes([PUSHW]) + struct.pack("<h", value)
    return bytes([PUSH]) + struct.pack("<i", value)


def push_float_code(bits: int, rng: random.Random) -> bytes:
    if bits == 0 and rng.random() < 0.5:
        return bytes([PUSH0])
    if bits == 0x3F800000 and rng.random() < 0.5:
        return bytes([PUSH1])
    return bytes([PUSHF]) + struct.pack("<I", bits & 0xFFFFFFFF)


def apply_binary(op: int, left: int, right: int) -> int:
    if op == ADD: return s32(left + right)
    if op == SUB: return s32(left - right)
    if op == MUL: return s32(left * right)
    if op == DIV: return s32(int(left / right)) if right != 0 else 0
    if op == SHL: return s32(left << (right & 31))
    if op == SHR: return s32(left >> (right & 31))
    if op == AND: return s32(left & right)
    if op == OR: return s32(left | right)
    if op == XOR: return s32(left ^ right)
    if op == LAND: return 1 if (left and right) else 0
    if op == LOR: return 1 if (left or right) else 0
    if op == EQ: return 1 if left == right else 0
    if op == NE: return 1 if left != right else 0
    if op == LT: return 1 if left < right else 0
    if op == LE: return 1 if left <= right else 0
    if op == GT: return 1 if left > right else 0
    if op == GE: return 1 if left >= right else 0
    raise ValueError(op)


def apply_unary(op: int, value: int) -> int:
    if op == PLUS: return value
    if op == MINUS: return s32(-value)
    if op == INV: return s32(~value)
    if op == NOT: return 1 if value == 0 else 0
    raise ValueError(op)


def wrap_image(code: bytes) -> bytes:
    """A LOOP header with empty identifier and string tables around `code`."""
    header = bytearray(60)
    header[0:4] = b"LOOP"
    struct.pack_into("<I", header, 4, 8)
    struct.pack_into("<I", header, 8, 5)
    struct.pack_into("<I", header, 0x0C, 60)
    struct.pack_into("<I", header, 0x10, 60)
    struct.pack_into("<I", header, 0x1C, 60)
    struct.pack_into("<I", header, 0x20, 60)
    struct.pack_into("<I", header, 0x2C, 60)
    struct.pack_into("<I", header, 0x30, len(code))
    return bytes(header + code)


class ProgramBuilder:
    """Emits code with named labels; branch targets are patched on finish."""

    def __init__(self) -> None:
        self.code = bytearray()
        self.labels: dict[str, int] = {}
        self.fixups: list[tuple[int, str]] = []
        self.emitted: list[int] = []

    def emit(self, data: bytes) -> None:
        self.code += data
        self.emitted.append(data[0])

    def label(self, name: str) -> None:
        self.labels[name] = len(self.code)

    def branch(self, opcode: int, label: str) -> None:
        self.code.append(opcode)
        self.emitted.append(opcode)
        self.fixups.append((len(self.code), label))
        self.code += b"\x00\x00\x00\x00"

    def finish(self) -> bytes:
        for position, label in self.fixups:
            offset = self.labels[label] - (position + 4)
            self.code[position:position + 4] = struct.pack("<i", offset)
        return bytes(self.code)


def simulate(code: bytes, max_steps: int = 4000) -> int | None:
    """Integer model of the pushed instruction set; returns the final stack.

    Branches follow the retail rule: BF pops a number and branches when it is
    zero, BT pops and branches when it is non-zero, BRA always branches; the
    target is pc + 5 + offset (relative to the instruction after the branch).
    """
    stack: list[int] = []
    pc = 0
    steps = 0
    while steps < max_steps:
        steps += 1
        if pc < 0 or pc >= len(code):
            return None
        opcode = code[pc]
        if opcode == BRK:
            return stack
        if opcode == NOP:
            pc += 1
        elif opcode == PUSH0:
            stack.append(0)
            pc += 1
        elif opcode == PUSH1:
            stack.append(1)
            pc += 1
        elif opcode == PUSHM:
            stack.append(-1)
            pc += 1
        elif opcode == PUSHB:
            stack.append(s32(struct.unpack_from("<b", code, pc + 1)[0]))
            pc += 2
        elif opcode == PUSHW:
            stack.append(s32(struct.unpack_from("<h", code, pc + 1)[0]))
            pc += 3
        elif opcode in (PUSH, PUSHA):
            stack.append(struct.unpack_from("<i", code, pc + 1)[0])
            pc += 5
        elif opcode in BINARY:
            if len(stack) < 2:
                return None
            right = stack.pop()
            left = stack.pop()
            if opcode == DIV and right == 0:
                return None
            stack.append(apply_binary(opcode, left, right))
            pc += 1
        elif opcode in UNARY:
            if not stack:
                return None
            stack[-1] = apply_unary(opcode, stack[-1])
            pc += 1
        elif opcode == POP:
            if not stack:
                return None
            stack.pop()
            pc += 1
        elif opcode in (BRA, BF, BT):
            offset = struct.unpack_from("<i", code, pc + 1)[0]
            taken = True
            if opcode != BRA:
                if not stack:
                    return None
                condition = stack.pop()
                taken = (condition == 0) if opcode == BF else (condition != 0)
            pc = pc + 5 + (offset if taken else 0)
        else:
            return None
        if len(stack) > 480:
            return None
    return None


def emit_arith_block(builder: ProgramBuilder, rng: random.Random, low: int = 0) -> None:
    """Emit straight-line integer operations that never underflow `low`."""
    depth = 0
    for _ in range(rng.randint(1, 16)):
        choice = rng.random()
        if depth < low + 2 or choice < 0.45:
            value = rng.choice(INTERESTING) if rng.random() < 0.5 else rng.randint(-0x80000000, 0x7FFFFFFF)
            builder.emit(push_code(value, rng))
            depth += 1
        elif choice < 0.78:
            opcode = rng.choice(BINARY)
            builder.emit(bytes([opcode]))
            depth -= 1
        elif choice < 0.90:
            builder.emit(bytes([rng.choice(UNARY)]))
        elif choice < 0.94:
            builder.emit(bytes([NOP]))
        else:
            builder.emit(bytes([POP]))
            depth -= 1


def build_arith(rng: random.Random) -> tuple[bytes, list[int] | None, list[int]]:
    builder = ProgramBuilder()
    emit_arith_block(builder, rng)
    builder.emit(bytes([BRK]))
    code = builder.finish()
    return code, simulate(code), builder.emitted


def build_branch(rng: random.Random) -> tuple[bytes, list[int] | None, list[int]]:
    """Forward branches whose two arms leave different, observable stacks."""
    builder = ProgramBuilder()
    blocks = rng.randint(1, 3)
    for index in range(blocks):
        cond = rng.choice([0, 1, 2, -1, 0x7FFFFFFF])
        builder.emit(push_code(cond, rng))
        builder.branch(rng.choice([BF, BT]), f"else{index}")
        emit_arith_block(builder, rng)
        builder.branch(BRA, f"end{index}")
        builder.label(f"else{index}")
        emit_arith_block(builder, rng)
        builder.label(f"end{index}")
    emit_arith_block(builder, rng)
    builder.emit(bytes([BRK]))
    code = builder.finish()
    return code, simulate(code), builder.emitted


def build_float(rng: random.Random) -> tuple[bytes, list[int] | None, list[int]]:
    """Floats mixed into the same operators; the retail oracle is the model."""
    builder = ProgramBuilder()
    depth = 0
    for _ in range(rng.randint(2, 18)):
        choice = rng.random()
        if depth < 2 or choice < 0.5:
            if rng.random() < 0.45:
                bits = rng.choice(INTERESTING_FLOATS) if rng.random() < 0.4 else rng.getrandbits(32)
                builder.emit(push_float_code(bits, rng))
            elif rng.random() < 0.12:
                builder.emit(bytes([PUSHA]) + struct.pack("<i", rng.randint(-0x80000000, 0x7FFFFFFF)))
            else:
                value = rng.choice(INTERESTING) if rng.random() < 0.5 else rng.randint(-0x80000000, 0x7FFFFFFF)
                builder.emit(push_code(value, rng))
            depth += 1
        elif choice < 0.8:
            if rng.random() < 0.2:
                builder.emit(bytes([rng.choice([POP])]))
                depth -= 1
            else:
                builder.emit(bytes([rng.choice(BINARY)]))
                depth -= 1
        else:
            builder.emit(bytes([rng.choice(UNARY)]))
    builder.emit(bytes([BRK]))
    return builder.finish(), None, builder.emitted


SUITES = {"arith": build_arith, "branch": build_branch, "float": build_float}


def build_program(rng: random.Random, suite: str) -> tuple[bytes, list[int] | None, list[int]]:
    if suite == "mixed":
        suite = rng.choice(["arith", "branch", "float"])
    for _ in range(64):
        code, expected, emitted = SUITES[suite](rng)
        if (expected is not None or suite == "float") and len(code) <= 3800:
            return code, expected, emitted
    raise RuntimeError(f"could not generate a valid {suite} program")


def run_igi1vm(path: Path) -> dict:
    result = subprocess.run([str(BIN), "-r", str(path), "--state"],
                            capture_output=True, text=True, timeout=10)
    if result.returncode != 0 and not result.stdout.strip():
        raise RuntimeError(f"igi1vm failed: {result.stderr.strip()}")
    return json.loads(result.stdout.strip().splitlines()[-1])


class RetailOracle:
    """The retail Qvm_Run in Unicorn.

    The PE image is parsed once; every case runs in a fresh Unicorn instance
    because the retail image raises a CPU exception on some programs (divide by
    zero) and a reused emulator keeps that CPU state.
    """

    def __init__(self, exe: Path) -> None:
        import pefile

        self.pe = pefile.PE(str(exe))
        self.base = self.pe.OPTIONAL_HEADER.ImageBase
        self.image = self.pe.get_memory_mapped_image()
        self.size = (self.pe.OPTIONAL_HEADER.SizeOfImage + 0xFFF) & ~0xFFF
        self.qvm, self.code_addr, self.stack = 0x1000000, 0x1100000, 0x1200000
        self.types, self.thunk = 0x1300000, 0x1400000
        thunk_code = bytearray()
        thunk_code += b"\xe8" + struct.pack("<i", 0x004BD430 - (self.thunk + 5))
        thunk_code += b"\x8b\x44\x24\x04\x50"
        thunk_code += b"\xe8" + struct.pack("<i", 0x004BD080 - (self.thunk + len(thunk_code) + 5))
        thunk_code += b"\x83\xc4\x04\xc3"
        self.thunk_code = bytes(thunk_code)

    def run(self, code: bytes) -> dict:
        from unicorn import Uc, UcError, UC_ARCH_X86, UC_MODE_32
        from unicorn.x86_const import UC_X86_REG_EIP, UC_X86_REG_ESP

        uc = Uc(UC_ARCH_X86, UC_MODE_32)
        uc.mem_map(self.base, self.size)
        uc.mem_write(self.base, self.image)
        uc.mem_map(0x70000000, 0x100000)
        uc.mem_map(0x7D000000, 0x1000)
        for page in (self.qvm, self.code_addr, self.stack, self.types, self.thunk):
            uc.mem_map(page, 0x1000)
        uc.mem_write(0x7D000000, b"\xF4")
        uc.mem_write(self.thunk, self.thunk_code)
        struct_bytes = bytearray(0x500)
        struct.pack_into("<I", struct_bytes, 0x00, self.code_addr)
        struct.pack_into("<I", struct_bytes, 0x04, len(code))
        struct.pack_into("<I", struct_bytes, 0x08, 512)
        struct.pack_into("<I", struct_bytes, 0x0C, 512)
        struct.pack_into("<I", struct_bytes, 0x18, 512)
        struct.pack_into("<I", struct_bytes, 0x1C, 512)
        struct.pack_into("<I", struct_bytes, 0x24, self.stack)
        struct.pack_into("<I", struct_bytes, 0x28, self.types)
        uc.mem_write(self.qvm, bytes(struct_bytes))
        uc.mem_write(self.code_addr, code)
        esp = 0x700FF000
        for value in (self.qvm, 0x7D000000):
            esp -= 4
            uc.mem_write(esp, struct.pack("<I", value))
        uc.reg_write(UC_X86_REG_ESP, esp)
        try:
            uc.emu_start(self.thunk, 0x7D000000, count=2_000_000)
        except UcError as exc:
            eip = uc.reg_read(UC_X86_REG_EIP)
            raise RuntimeError(f"{exc} at eip=0x{eip:08x}") from exc
        state = uc.mem_read(self.qvm, 0x300)
        pc, sp, tsp, error = struct.unpack_from("<iiii", state, 0x14)
        depth = 512 - sp
        values = (list(struct.unpack_from(f"<{max(depth, 0)}i", uc.mem_read(self.stack + sp * 4, max(depth, 0) * 4)))
                  if depth > 0 else [])
        types = (list(struct.unpack_from(f"<{max(depth, 0)}i", uc.mem_read(self.types + tsp * 4, max(depth, 0) * 4)))
                 if depth > 0 else [])
        return {"pc": pc, "sp": sp, "tsp": tsp, "error_code": error,
                "stack_depth": depth, "stack_values": values[:32], "stack_types": types[:32]}


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--cases", type=int, default=1000)
    parser.add_argument("--oracle-cases", type=int, default=0)
    parser.add_argument("--seed", type=int, default=12345)
    parser.add_argument("--suite", choices=["mixed", *SUITES], default="mixed")
    parser.add_argument("--repro-dir", type=Path)
    args = parser.parse_args()
    if not BIN.exists():
        print(f"missing binary {BIN}", file=sys.stderr)
        return 2

    rng = random.Random(args.seed)
    passed = 0
    oracle_compared = 0
    oracle_skipped = 0
    failures = 0
    opcode_hits: dict[str, int] = {name: 0 for name in OPCODE_NAMES.values()}
    oracle: RetailOracle | None = None
    oracle_disabled = False

    with tempfile.TemporaryDirectory(prefix="igi1vm-fuzz-") as scratch:
        image_path = Path(scratch) / "case.qvm"
        for index in range(args.cases):
            suite = args.suite
            code, expected, emitted = build_program(rng, suite)
            for opcode in emitted:
                name = OPCODE_NAMES.get(opcode)
                if name is not None:
                    opcode_hits[name] += 1
            image_path.write_bytes(wrap_image(code))
            try:
                state = run_igi1vm(image_path)
            except Exception as exc:
                print(f"FAIL case {index}: igi1vm error: {exc}")
                failures += 1
                continue
            got = state.get("stack_values", [])
            got_types = state.get("stack_types", [])
            if expected is None:
                ok = state.get("status") in ("ok", "error")
            else:
                ok = (state.get("status") == "ok" and state.get("error_code") == 0
                      and state.get("stop") == 1 and state.get("pc") == len(code) - 1
                      and got == list(reversed(expected)) and all(t == 1 for t in got_types))
            if ok:
                passed += 1
            else:
                failures += 1
                print(f"FAIL case {index}: expected {expected} got {got} "
                      f"state={json.dumps(state)}")
                if args.repro_dir:
                    args.repro_dir.mkdir(parents=True, exist_ok=True)
                    (args.repro_dir / f"case-{index}.qvm").write_bytes(wrap_image(code))
                if failures >= 10:
                    break
            if index < args.oracle_cases and not oracle_disabled:
                if oracle is None:
                    try:
                        exe = GAME_PATH / "IGI.EXE"
                        if not exe.exists():
                            raise RuntimeError(f"retail executable not found at {exe}")
                        oracle = RetailOracle(exe)
                    except Exception as exc:
                        print(f"ORACLE unavailable: {exc}")
                        oracle_disabled = True
                        continue
                try:
                    retail = oracle.run(code)
                except Exception as exc:
                    # Some combinations fault inside the retail image itself
                    # (an unresolved retail call); that is not a comparison.
                    oracle_skipped += 1
                    continue
                same = (retail["pc"] == state.get("pc")
                        and retail["sp"] == state.get("sp")
                        and retail["error_code"] == state.get("error_code")
                        and retail["stack_depth"] == state.get("stack_depth")
                        and retail["stack_values"] == got
                        and retail["stack_types"] == got_types)
                if same:
                    oracle_compared += 1
                else:
                    failures += 1
                    print(f"ORACLE DIVERGENCE case {index}: retail={retail} "
                          f"igi1vm={state} code={code.hex()}")
                    if args.repro_dir:
                        args.repro_dir.mkdir(parents=True, exist_ok=True)
                        (args.repro_dir / f"oracle-case-{index}.qvm").write_bytes(wrap_image(code))

    covered = sum(1 for count in opcode_hits.values() if count > 0)
    print(f"fuzz cases={args.cases} seed={args.seed} suite={args.suite} passed={passed} "
          f"oracle_compared={oracle_compared} oracle_skipped={oracle_skipped} "
          f"failures={failures} opcodes_covered={covered}/{len(OPCODE_NAMES)}")
    uncovered = sorted(name for name, count in opcode_hits.items() if count == 0)
    if uncovered:
        print("uncovered: " + " ".join(uncovered))
    return 0 if failures == 0 else 1


if __name__ == "__main__":
    raise SystemExit(main())
