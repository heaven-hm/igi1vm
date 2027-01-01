#!/usr/bin/env python3
"""Differential fuzz harness for igi1vm.

Generates seeded random integer programs, runs them through the igi1vm VM, and
compares the final stack/state with a direct expected-value model.  With
--oracle-cases it also runs the same images through the original retail Qvm_Run
in Unicorn and compares pc, sp, error, stack depth and stack values.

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
PUSH0, PUSH1, PUSHM, POP = 0x0F, 0x10, 0x11, 0x12
ADD, SUB, MUL, DIV, SHL, SHR = 0x19, 0x1A, 0x1B, 0x1C, 0x1D, 0x1E
AND, OR, XOR, LAND, LOR = 0x1F, 0x20, 0x21, 0x22, 0x23
EQ, NE, LT, LE, GT, GE = 0x24, 0x25, 0x26, 0x27, 0x28, 0x29
PLUS, MINUS, INV, NOT = 0x2B, 0x2C, 0x2D, 0x2E
BRK = 0x00

BINARY = {ADD, SUB, MUL, DIV, SHL, SHR, AND, OR, XOR, LAND, LOR,
          EQ, NE, LT, LE, GT, GE}
UNARY = {PLUS, MINUS, INV, NOT}


def s32(value: int) -> int:
    value &= 0xFFFFFFFF
    return value - 0x100000000 if value & 0x80000000 else value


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


INTERESTING = [0, 1, -1, 2, -2, 127, -128, 128, 255, 256, 32767, -32768,
               65535, 0x7FFFFFFF, -0x80000000, 0x12345678, -0x12345678]


def build_program(rng: random.Random) -> tuple[bytes, list[int]]:
    code = bytearray()
    stack: list[int] = []
    for _ in range(rng.randint(1, 24)):
        choice = rng.random()
        if len(stack) < 2 or choice < 0.40:
            value = rng.choice(INTERESTING) if rng.random() < 0.55 else rng.randint(-0x80000000, 0x7FFFFFFF)
            code += push_code(value, rng)
            stack.append(s32(value))
        elif choice < 0.72:
            op = rng.choice(sorted(BINARY))
            right = stack.pop()
            left = stack.pop()
            if op == DIV and right == 0:
                op = ADD
            code.append(op)
            stack.append(apply_binary(op, left, right))
        elif choice < 0.88:
            op = rng.choice(sorted(UNARY))
            stack[-1] = apply_unary(op, stack[-1])
            code.append(op)
        elif stack:
            code.append(POP)
            stack.pop()
    code.append(BRK)
    stack_bytes = len(code)
    header = bytearray(60)
    header[0:4] = b"LOOP"
    struct.pack_into("<I", header, 4, 8)
    struct.pack_into("<I", header, 8, 5)
    struct.pack_into("<I", header, 0x0C, 60)
    struct.pack_into("<I", header, 0x10, 60)
    struct.pack_into("<I", header, 0x1C, 60)
    struct.pack_into("<I", header, 0x20, 60)
    struct.pack_into("<I", header, 0x2C, 60)
    struct.pack_into("<I", header, 0x30, stack_bytes)
    return bytes(header + code), stack


def run_igi1vm(path: Path) -> dict:
    result = subprocess.run([str(BIN), "-r", str(path), "--state"],
                            capture_output=True, text=True, timeout=10)
    if result.returncode != 0 and not result.stdout.strip():
        raise RuntimeError(f"igi1vm failed: {result.stderr.strip()}")
    return json.loads(result.stdout.strip().splitlines()[-1])


class RetailOrValueError(RuntimeError):
    pass


def retail_run(code: bytes) -> dict:
    import pefile
    from unicorn import Uc, UcError, UC_ARCH_X86, UC_MODE_32
    from unicorn.x86_const import UC_X86_REG_EIP, UC_X86_REG_ESP

    exe = GAME_PATH / "IGI.EXE"
    if not exe.exists():
        raise RetailOrValueError(f"retail executable not found at {exe}")
    pe = pefile.PE(str(exe))
    base = pe.OPTIONAL_HEADER.ImageBase
    size = (pe.OPTIONAL_HEADER.SizeOfImage + 0xFFF) & ~0xFFF
    image = pe.get_memory_mapped_image()
    uc = Uc(UC_ARCH_X86, UC_MODE_32)
    uc.mem_map(base, size)
    uc.mem_write(base, image)
    uc.mem_map(0x70000000, 0x100000)
    uc.mem_map(0x7D000000, 0x1000)
    qvm, code_addr, stack, types = 0x1000000, 0x1100000, 0x1200000, 0x1300000
    thunk = 0x1400000
    for page in (qvm, code_addr, stack, types, thunk):
        uc.mem_map(page, 0x1000)
    uc.mem_write(0x7D000000, b"\xF4")
    struct_bytes = bytearray(0x500)
    struct.pack_into("<I", struct_bytes, 0x00, code_addr)
    struct.pack_into("<I", struct_bytes, 0x04, len(code))
    struct.pack_into("<I", struct_bytes, 0x08, 512)
    struct.pack_into("<I", struct_bytes, 0x0C, 512)
    struct.pack_into("<I", struct_bytes, 0x18, 512)
    struct.pack_into("<I", struct_bytes, 0x1C, 512)
    struct.pack_into("<I", struct_bytes, 0x24, stack)
    struct.pack_into("<I", struct_bytes, 0x28, types)
    uc.mem_write(qvm, bytes(struct_bytes))
    uc.mem_write(code_addr, code)
    thunk_code = bytearray()
    thunk_code += b"\xe8" + struct.pack("<i", 0x004BD430 - (thunk + 5))
    thunk_code += b"\x8b\x44\x24\x04\x50"
    thunk_code += b"\xe8" + struct.pack("<i", 0x004BD080 - (thunk + len(thunk_code) + 5))
    thunk_code += b"\x83\xc4\x04\xc3"
    uc.mem_write(thunk, bytes(thunk_code))
    esp = 0x700FF000
    for value in (qvm, 0x7D000000):
        esp -= 4
        uc.mem_write(esp, struct.pack("<I", value))
    uc.reg_write(UC_X86_REG_ESP, esp)
    try:
        uc.emu_start(thunk, 0x7D000000, count=2_000_000)
    except UcError as exc:
        eip = uc.reg_read(UC_X86_REG_EIP)
        raise RetailOrValueError(f"{exc} at eip=0x{eip:08x}") from exc
    state = uc.mem_read(qvm, 0x300)
    pc, sp, tsp, error = struct.unpack_from("<iiii", state, 0x14)
    depth = 512 - sp
    values = list(struct.unpack_from(f"<{max(depth, 0)}i", uc.mem_read(stack + sp * 4, max(depth, 0) * 4))) if depth > 0 else []
    return {"pc": pc, "sp": sp, "tsp": tsp, "error_code": error,
            "stack_depth": depth, "stack_values": values[:32]}


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--cases", type=int, default=1000)
    parser.add_argument("--oracle-cases", type=int, default=0)
    parser.add_argument("--seed", type=int, default=12345)
    parser.add_argument("--repro-dir", type=Path)
    args = parser.parse_args()
    if not BIN.exists():
        print(f"missing binary {BIN}", file=sys.stderr)
        return 2

    rng = random.Random(args.seed)
    passed = 0
    oracle_compared = 0
    failures = 0
    with tempfile.TemporaryDirectory(prefix="igi1vm-fuzz-") as scratch:
        image_path = Path(scratch) / "case.qvm"
        for index in range(args.cases):
            code, expected = build_program(rng)
            image_path.write_bytes(code)
            try:
                state = run_igi1vm(image_path)
            except Exception as exc:
                print(f"FAIL case {index}: igi1vm error: {exc}")
                failures += 1
                continue
            got = state.get("stack_values", [])
            got_types = state.get("stack_types", [])
            ok = (state.get("status") == "ok" and state.get("error_code") == 0
                  and state.get("stop") == 1 and state.get("pc") == len(code) - 60 - 1
                  and got == list(reversed(expected)) and all(t == 1 for t in got_types))
            if ok:
                passed += 1
            else:
                failures += 1
                print(f"FAIL case {index}: expected {expected} got {got} "
                      f"state={json.dumps(state)}")
                if args.repro_dir:
                    args.repro_dir.mkdir(parents=True, exist_ok=True)
                    (args.repro_dir / f"case-{index}.qvm").write_bytes(code)
                if failures >= 10:
                    break
            if index < args.oracle_cases:
                try:
                    oracle = retail_run(code[60:])
                except Exception as exc:
                    print(f"ORACLE unavailable for case {index}: {exc}")
                    args.oracle_cases = 0
                    continue
                if (oracle["pc"] == state.get("pc")
                        and oracle["sp"] == state.get("sp")
                        and oracle["error_code"] == state.get("error_code")
                        and oracle["stack_depth"] == state.get("stack_depth")
                        and oracle["stack_values"] == list(reversed(expected))):
                    oracle_compared += 1
                else:
                    failures += 1
                    print(f"ORACLE DIVERGENCE case {index}: retail={oracle} "
                          f"igi1vm={state}")
                    if args.repro_dir:
                        args.repro_dir.mkdir(parents=True, exist_ok=True)
                        (args.repro_dir / f"oracle-case-{index}.qvm").write_bytes(code)
    print(f"fuzz cases={args.cases} passed={passed} oracle_compared={oracle_compared} "
          f"failures={failures}")
    return 0 if failures == 0 else 1


if __name__ == "__main__":
    raise SystemExit(main())
