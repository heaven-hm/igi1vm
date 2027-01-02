#!/usr/bin/env python3
"""End-to-end matrix for the igi1vm binary (QVM toolchain + VM Runtime).

Every input is copied into a scratch corpus first — all *.qas, *.qsc and *.qvm
from the game folder, the repository fixtures, and the malformed variants this
script generates.  The game folder itself is only read, never written and
never the target of a run.

The matrix prints one PASS/FAIL line per case:

    GROUP | CASE | EXPECTED | ACTUAL | RESULT

and writes the same rows plus failure repro commands to <corpus>/results.json.

Usage:
    python3 tests/end_to_end_matrix.py --binary build/igi1vm --gui build/igi1vm-gui
    python3 tests/end_to_end_matrix.py --corpus ~/.capy/work/corpus --quick
"""
from __future__ import annotations

import argparse
import concurrent.futures
import hashlib
import json
import os
import re
import shutil
import struct
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
DEFAULT_BIN = ROOT / "build" / "igi1vm"
DEFAULT_GUI = ROOT / "build" / "igi1vm-gui"
DEFAULT_GAME = Path.home() / "Downloads" / "IGI"
DEFAULT_CORPUS = Path.home() / ".capy" / "work" / "corpus"

GAME_COPY_EXCLUDES = [
    "project-igi-reversed", "screenshots", "igi1*", "*.zip", "*.log",
    "igi-graph.json", "*.bak*", ".DS_Store", "savedstate.*",
]

MALFORMED_QAS = {
    "empty.qas": "",
    "garbage.qas": "this is not QVM assembly at all\n",
    "missing_operand.qas": "PUSH\n",
    "unclosed_string.qas": 'PUSHS "hello\n',
    "bad_label.qas": "BRA @nowhere\n",
    "undefined_label.qas": "BRA missing_label\n",
    "unknown_opcode.qas": "BOGUS 1\n",
    "bad_call.qas": "CALL (@nowhere)\n",
    "vm_fault_error10.qas": "PUSH 1\nCALL (@00000005)\nBRK\n",
    "unknown_symbol.qas": "PUSHIIB UnknownSymbol\nCALL (@0000000B)\nBRK\n",
    "stack_underflow.qas": "POP\nBRK\n",
    "level_script.qas": "PUSHIIB LevelStart\nCALL (@0000000B)\nPOP\nBRK\n",
}

MALFORMED_QSC = {
    "empty.qsc": "",
    "garbage.qsc": "not a script at all\n",
    "syntax_error.qsc": "Foo(;\n",
    "unclosed_string.qsc": 'Foo("abc);\n',
    "bad_expression.qsc": "x = ;\n",
    "unknown_symbol.qsc": "UnknownSymbol(42);\n",
}


def sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as handle:
        for chunk in iter(lambda: handle.read(1 << 16), b""):
            digest.update(chunk)
    return digest.hexdigest()


def make_image(code: bytes) -> bytes:
    """The 60-byte v8.5 LOOP header from tests/test_negative.c plus `code`."""
    header = bytearray(60)
    header[0:4] = b"LOOP"
    struct.pack_into("<I", header, 0x04, 8)
    struct.pack_into("<I", header, 0x08, 5)
    struct.pack_into("<I", header, 0x0C, 60)
    struct.pack_into("<I", header, 0x10, 60)
    struct.pack_into("<I", header, 0x1C, 60)
    struct.pack_into("<I", header, 0x20, 60)
    struct.pack_into("<I", header, 0x2C, 60)
    struct.pack_into("<I", header, 0x30, len(code))
    return bytes(header) + code


class Matrix:
    def __init__(self, binary: Path, gui: Path, corpus: Path, game_root: Path,
                 quick: bool):
        self.binary = binary
        self.gui = gui
        self.corpus = corpus
        self.game_root = game_root
        self.quick = quick
        self.work = corpus / "work"
        self.rows: list[dict] = []
        self.temp = self.work / "tmp"

    # ---- result rows ---------------------------------------------------
    def add(self, group: str, case: str, expected: str, actual: str, ok: bool,
            repro: str = "", shot: str = "") -> bool:
        result = "PASS" if ok else "FAIL"
        self.rows.append({
            "group": group, "case": case, "expected": expected,
            "actual": actual, "result": result, "repro": repro,
            "screenshot": shot,
        })
        print(f"{group} | {case} | {expected} | {actual} | {result}", flush=True)
        return ok

    # ---- command execution --------------------------------------------
    def env(self, extra: dict | None = None) -> dict:
        base = {k: v for k, v in os.environ.items()
                if k not in ("IGI1VM_INI", "IGI_PATH", "IGI_DIR", "IGI_GAME_PATH")}
        base["TMPDIR"] = str(self.temp)
        if extra:
            base.update(extra)
        return base

    def run(self, args: list, cwd: Path | None = None, env: dict | None = None,
            timeout: int = 60):
        try:
            proc = subprocess.run(
                [str(a) for a in args], cwd=cwd, env=self.env(env),
                capture_output=True, text=True, timeout=timeout)
            return proc.returncode, proc.stdout, proc.stderr
        except subprocess.TimeoutExpired as expired:
            out = expired.stdout or ""
            if isinstance(out, bytes):
                out = out.decode(errors="replace")
            return 124, out, "TIMEOUT"

    def cli(self, args: list, cwd: Path | None = None, env: dict | None = None,
            timeout: int = 60):
        return self.run([self.binary] + list(args), cwd=cwd, env=env, timeout=timeout)

    def gui_case(self, group: str, case: str, args: list, expected_rc: int,
                 needle: str, expected: str, shot: str = "") -> None:
        """Run the GTK GUI with actions, capture a frame and the OUTPUT log."""
        shot_path = self.work / f"gui-{case}.png"
        output_path = self.work / f"gui-{case}.txt"
        for stale in (shot_path, output_path):
            stale.unlink(missing_ok=True)
        command = [self.gui] + args + [
            "--shot", str(shot_path), "--output", str(output_path),
            "--frames", "30",
        ]
        rc, out, err = self.run(command, cwd=self.work, timeout=90)
        log = output_path.read_text() if output_path.exists() else ""
        matches = needle in log if needle else True
        shot_ok = shot_path.exists() and shot_path.stat().st_size > 1000
        capture_error = ""
        if not shot_ok:
            # The window draws on its own timer; a cold start can snapshot
            # before the widget has a size. The app says so on stderr.
            capture_error = (err or out).strip().splitlines()[-1][:80] if (err or out).strip() else ""
        # window alive: the app exited on its own only after its frames, rc 0
        actual = (f"rc={rc} window_alive={'yes' if rc == 0 else 'no'} "
                  f"output={'yes' if matches else 'no'} shot={shot_ok}")
        if capture_error:
            actual += f" capture='{capture_error}'"
        repro = " ".join(str(c) for c in command)
        self.add(group, case, expected, actual,
                 rc == expected_rc and matches and shot_ok, repro, str(shot_path))
        if not shot_ok or not matches:
            print(f"    gui output: {log.strip()[:400]}", flush=True)


# ---- corpus preparation ---------------------------------------------------

def copy_game_sources(game_dir: Path, corpus: Path) -> int:
    destination = corpus / "game"
    destination.mkdir(parents=True, exist_ok=True)
    count = 0
    for path in sorted(game_dir.rglob("*")):
        if not path.is_file() or path.suffix.lower() not in (".qas", ".qsc", ".qvm"):
            continue
        target = destination / path.relative_to(game_dir)
        target.parent.mkdir(parents=True, exist_ok=True)
        if not target.exists():
            shutil.copyfile(path, target)
        count += 1
    return count


def copy_game_root(game_dir: Path, game_root: Path) -> None:
    if (game_root / "config.qvm").exists() and (game_root / "IGI.EXE").exists():
        return
    game_root.mkdir(parents=True, exist_ok=True)
    if shutil.which("rsync"):
        command = ["rsync", "-a"]
        for pattern in GAME_COPY_EXCLUDES:
            command += ["--exclude", pattern]
        command += [str(game_dir) + "/", str(game_root) + "/"]
        subprocess.run(command, check=True)
    else:
        shutil.copytree(
            game_dir, game_root, dirs_exist_ok=True,
            ignore=shutil.ignore_patterns(*GAME_COPY_EXCLUDES))


def prepare_malformed(corpus: Path) -> None:
    malformed = corpus / "malformed"
    malformed.mkdir(parents=True, exist_ok=True)
    base = (corpus / "game" / "config.qvm").read_bytes()

    def write_bytes(name: str, data: bytes) -> None:
        (malformed / name).write_bytes(data)

    write_bytes("empty.qvm", b"")
    write_bytes("truncated_header.qvm", base[:32])
    write_bytes("truncated_half.qvm", base[: len(base) // 2])
    write_bytes("bad_magic.qvm", b"LOOX" + base[4:])

    header = bytearray(base)
    struct.pack_into("<I", header, 0x04, 9)
    write_bytes("bad_version_major.qvm", bytes(header))
    header = bytearray(base)
    struct.pack_into("<I", header, 0x08, 9)
    write_bytes("bad_version_minor.qvm", bytes(header))

    code_offset = struct.unpack_from("<I", base, 0x2C)[0]
    code_size = struct.unpack_from("<I", base, 0x30)[0]

    header = bytearray(base)
    struct.pack_into("<I", header, 0x30, code_size + len(base) + 1024)
    write_bytes("code_out_of_range.qvm", bytes(header))

    header = bytearray(base)
    struct.pack_into("<I", header, 0x0C, len(base) + 4096)
    write_bytes("ident_offset_out_of_range.qvm", bytes(header))

    header = bytearray(base)
    struct.pack_into("<I", header, 0x1C, len(base) + 4096)
    write_bytes("string_offset_out_of_range.qvm", bytes(header))

    header = bytearray(base)
    header[code_offset] = 0x7F
    write_bytes("invalid_opcode.qvm", bytes(header))

    header = bytearray(base)
    header[code_offset] = 0xFE
    write_bytes("invalid_opcode_fe.qvm", bytes(header))

    header = bytearray(base)
    struct.pack_into("<I", header, 0x30, 0)
    write_bytes("zero_code_size.qvm", bytes(header))

    # Minimal images from tests/test_negative.c.
    write_bytes("truncated_instruction.qvm", make_image(bytes([0x02, 0x01])))
    write_bytes("bad_string_index.qvm", make_image(bytes([0x09, 0xC8, 0x00])))
    overflow = bytes([0x10]) * 513 + bytes([0x00])
    write_bytes("stack_overflow.qvm", make_image(overflow))
    underflow = bytes([0x12, 0x00])
    write_bytes("stack_underflow.qvm", make_image(underflow))
    write_bytes("jump_out_of_range.qvm",
                make_image(bytes([0x14]) + struct.pack("<I", 0x100000) + bytes([0x00])))

    # A valid image with 12 MiB of trailing padding.  The header and code are
    # intact, so inspect and the loader must still work.
    huge = bytearray(base)
    huge.extend(b"\x00" * (12 * 1024 * 1024))
    write_bytes("huge.qvm", bytes(huge))

    for name, text in MALFORMED_QAS.items():
        (malformed / name).write_text(text)
    for name, text in MALFORMED_QSC.items():
        (malformed / name).write_text(text)


def prepare_paths(corpus: Path) -> None:
    paths = corpus / "paths" / "with spaces"
    paths.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(corpus / "game" / "config.qvm", paths / "config copy.qvm")


def prepare_fixtures(corpus: Path) -> None:
    fixtures = corpus / "fixtures"
    fixtures.mkdir(parents=True, exist_ok=True)
    for source in (ROOT / "examples").glob("*.qas"):
        target = fixtures / source.name
        if not target.exists():
            shutil.copyfile(source, target)


# ---- matrix groups --------------------------------------------------------

def matrix_cli(m: Matrix) -> None:
    g = "CLI"
    empty = m.work / "empty-dir"
    empty.mkdir(parents=True, exist_ok=True)
    fixture = m.corpus / "fixtures" / "stack-sum.qas"
    stack_qvm = m.work / "stack-sum.qvm"

    rc, out, err = m.cli(["-h"], cwd=empty)
    m.add(g, "help -h", "rc=0, usage text",
          f"rc={rc}, usage={'Usage:' in out}", rc == 0 and "Usage:" in out,
          "igi1vm -h")
    rc, out, err = m.cli(["help"], cwd=empty)
    m.add(g, "help subcommand", "rc=0, usage text",
          f"rc={rc}, usage={'Usage:' in out}", rc == 0 and "Usage:" in out,
          "igi1vm help")
    rc, out, err = m.cli(["-v"], cwd=empty)
    m.add(g, "version -v", "rc=0, version banner",
          f"rc={rc}, banner={'0.1.0' in out}", rc == 0 and "0.1.0" in out,
          "igi1vm -v")
    rc, out, err = m.cli(["version"], cwd=empty)
    m.add(g, "version subcommand", "rc=0, banner",
          f"rc={rc}", rc == 0, "igi1vm version")
    rc, out, err = m.cli([], cwd=empty)
    m.add(g, "no arguments", "rc=2, usage on stderr",
          f"rc={rc}, usage={'Usage:' in err}", rc == 2 and "Usage:" in err,
          "igi1vm")
    rc, out, err = m.cli(["--bogus"], cwd=empty)
    m.add(g, "unknown option", "rc=2, unknown option message",
          f"rc={rc}, msg={err.strip()[:60]}", rc == 2 and "unknown option" in err,
          "igi1vm --bogus")
    for flag in ("-o", "--ini", "--section", "--mode"):
        rc, out, err = m.cli([flag], cwd=empty)
        m.add(g, f"{flag} missing value", "rc=2, explicit message",
              f"rc={rc}, msg={err.strip()[:60]}",
              rc == 2 and "requires" in err, f"igi1vm {flag}")

    for label, args in (
        ("assemble", ["-o", m.work / "nope.qvm", m.work / "nope.qas"]),
        ("disassemble", ["-d", m.work / "nope.qvm"]),
        ("qsc", ["--qsc", m.work / "nope.qvm"]),
        ("run", ["-r", m.work / "nope.qvm"]),
        ("inspect", ["-i", m.work / "nope.qvm"]),
    ):
        rc, out, err = m.cli(list(args), cwd=empty)
        m.add(g, f"missing file ({label})", "rc=1, cannot-open error",
              f"rc={rc}, msg={err.strip().splitlines()[-1][:60] if err.strip() else ''}",
              rc == 1 and "error" in err.lower(),
              " ".join(str(a) for a in ["igi1vm"] + list(args)))

    # Valid fixture: assemble, run and check the computed result.
    rc, out, err = m.cli(["-o", stack_qvm, fixture], cwd=empty)
    m.add(g, "assemble fixture .qas", "rc=0, .qvm written",
          f"rc={rc}, exists={stack_qvm.exists()}",
          rc == 0 and stack_qvm.exists(), f"igi1vm -o stack-sum.qvm {fixture}")
    rc, out, err = m.cli(["-r", "--state", stack_qvm], cwd=empty)
    ok_run = rc == 0 and '[1235]' in out
    m.add(g, "run assembled fixture", "rc=0, stack top 1235",
          f"rc={rc}, state_has_1235={'[1235]' in out}", ok_run,
          f"igi1vm -r --state {stack_qvm}")

    # Default output extension for each mode.
    src = m.work / "defaults.qas"
    src.write_text((m.corpus / "fixtures" / "stack-sum.qas").read_text())
    rc, out, err = m.cli([src], cwd=empty)
    derived_qvm = src.with_suffix(".qvm")
    m.add(g, "default output assemble", "rc=0 and <input>.qvm written",
          f"rc={rc}, derived={derived_qvm.exists()}",
          rc == 0 and derived_qvm.exists(), f"igi1vm {src}")
    rc, out, err = m.cli(["-d", derived_qvm], cwd=empty)
    derived_qas = derived_qvm.with_suffix(".qas")
    m.add(g, "default output disassemble", "rc=0 and <input>.qas written",
          f"rc={rc}, derived={derived_qas.exists()}",
          rc == 0 and derived_qas.exists(), f"igi1vm -d {derived_qvm}")
    rc, out, err = m.cli(["--qsc", derived_qvm], cwd=empty)
    derived_qsc = derived_qvm.with_suffix(".qsc")
    m.add(g, "default output qsc", "rc=0 and <input>.qsc written",
          f"rc={rc}, derived={derived_qsc.exists()}",
          rc == 0 and derived_qsc.exists(), f"igi1vm --qsc {derived_qvm}")

    # Listing adds byte offsets.
    listing = m.work / "listing.qas"
    rc, out, err = m.cli(["-d", "-L", m.corpus / "game" / "config.qvm",
                          "-o", listing], cwd=empty)
    first = listing.read_text().splitlines()[0] if listing.exists() else ""
    m.add(g, "disassemble -L listing", "rc=0, offsets in output",
          f"rc={rc}, first={first[:40]}",
          rc == 0 and bool(re.match(r"^[0-9A-Fa-f]{8}", first)),
          f"igi1vm -d -L config.qvm -o listing.qas")

    # Subcommand equivalents.
    compile_dir = m.work / "subcommands"
    compile_dir.mkdir(parents=True, exist_ok=True)
    rc, out, err = m.cli(["compile", fixture, compile_dir / "a.qvm"], cwd=empty)
    rc_d, out_d, err_d = m.cli(["decompile", compile_dir / "a.qvm",
                                compile_dir / "a.qas"], cwd=empty)
    rc_q, out_q, err_q = m.cli(["qsc", compile_dir / "a.qvm",
                                compile_dir / "a.qsc"], cwd=empty)
    rc_i, out_i, err_i = m.cli(["inspect", compile_dir / "a.qvm"], cwd=empty)
    m.add(g, "subcommand compile/decompile/qsc/inspect",
          "all rc=0",
          f"compile={rc} decompile={rc_d} qsc={rc_q} inspect={rc_i}",
          rc == 0 and rc_d == 0 and rc_q == 0 and rc_i == 0,
          "igi1vm compile|decompile|qsc|inspect <file>")

    # QSC compile through the CLI (the GUI's Compile parity).
    qsc_source = m.work / "qsc-cli.qsc"
    rc, out, err = m.cli(["--qsc", m.corpus / "game" / "config.qvm",
                          "-o", qsc_source], cwd=empty)
    qsc_image = m.work / "qsc-cli.qvm"
    rc_c, out_c, err_c = m.cli(["-o", qsc_image, qsc_source], cwd=empty)
    identical = qsc_image.exists() and sha256(qsc_image) == sha256(
        m.corpus / "game" / "config.qvm")
    m.add(g, "compile .qsc via CLI", "rc=0 and byte-identical to source image",
          f"rc={rc_c}, identical={identical}",
          rc == 0 and rc_c == 0 and identical,
          f"igi1vm -o qsc-cli.qvm {qsc_source}")


def matrix_ini(m: Matrix) -> None:
    g = "INI"
    ini = ROOT / "igi1vm.ini"
    empty = m.work / "empty-dir"
    fixture = m.corpus / "fixtures" / "stack-sum.qas"
    game_env = {"IGI_GAME_PATH": str(m.game_root)}

    rc, out, err = m.cli(["--list-sections", "--ini", ini], cwd=empty)
    count = len([line for line in out.splitlines() if line.strip()])
    m.add(g, "--list-sections", "rc=0, 16 sections listed (runtime, model, hud, viewer, 12 script sections)",
          f"rc={rc}, sections={count}", rc == 0 and count == 16,
          f"igi1vm --list-sections --ini {ini}")

    rc, out, err = m.cli(["--list-sections", "--ini", m.work / "no-such.ini"],
                         cwd=empty)
    m.add(g, "--list-sections missing ini", "rc=2, no config error",
          f"rc={rc}, msg={err.strip()[:60]}",
          rc == 2 and "configuration" in err, "igi1vm --list-sections --ini missing.ini")

    cwd_dir = m.work / "ini-cwd"
    cwd_dir.mkdir(parents=True, exist_ok=True)
    rc, out, err = m.cli(["--list-sections"], cwd=cwd_dir,
                         env={"IGI1VM_INI": str(ini)})
    m.add(g, "--list-sections via IGI1VM_INI", "rc=0, sections listed",
          f"rc={rc}, lines={len(out.splitlines())}",
          rc == 0 and len(out.splitlines()) == 16,
          f"IGI1VM_INI={ini} igi1vm --list-sections")

    shutil.copyfile(ini, cwd_dir / "igi1vm.ini")
    rc, out, err = m.cli(["--list-sections"], cwd=cwd_dir)
    m.add(g, "--list-sections default igi1vm.ini in cwd", "rc=0, sections listed",
          f"rc={rc}, lines={len(out.splitlines())}",
          rc == 0 and len(out.splitlines()) == 16, "cd <dir-with-ini> && igi1vm --list-sections")

    script_sections = ["weapon", "player", "ui", "ai", "mission", "sound",
                       "magicobj", "material", "animtrigger", "physicsobj",
                       "lod", "config"]
    for section in script_sections:
        rc, out, err = m.cli(["-r", "--ini", ini, "--section", section,
                              "--state"], cwd=empty, env=game_env)
        state_ok = '"status":"ok"' in out and "stub-calls=" in err
        m.add(g, f"section [{section}] run", "rc=0, VM state ok with stub calls",
              f"rc={rc}, state_ok={state_ok}",
              rc == 0 and state_ok,
              f"IGI_GAME_PATH={m.game_root} igi1vm -r --ini igi1vm.ini --section {section} --state")

    rc, out, err = m.cli(["-r", "--ini", ini, "--profile", "weapon"], cwd=empty,
                         env=game_env)
    m.add(g, "--profile alias", "rc=0, same as --section",
          f"rc={rc}", rc == 0, "igi1vm -r --ini igi1vm.ini --profile weapon")

    rc, out, err = m.cli(["-r", "--ini", ini, "--section", "nosuch"], cwd=empty,
                         env=game_env)
    m.add(g, "unknown section", "rc=2, section-not-found message",
          f"rc={rc}, msg={err.strip().splitlines()[-1][:60] if err.strip() else ''}",
          rc == 2 and "not found" in err,
          "igi1vm -r --ini igi1vm.ini --section nosuch")

    rc, out, err = m.cli(["-r", "--ini", ini, "--section", "weapon",
                          "--mode", "stub", "--state"], cwd=empty, env=game_env)
    m.add(g, "--mode stub override", "rc=0, state ok",
          f"rc={rc}, state_ok={'"status":"ok"' in out}",
          rc == 0 and '"status":"ok"' in out,
          "igi1vm -r --ini igi1vm.ini --section weapon --mode stub --state")

    # ---- runtime kinds and key combinations ---------------------------
    kinds_ini = m.work / "kinds.ini"
    kinds_ini.write_text(
        "[runtime]\n"
        "active = model\n"
        "mode = stub\n"
        "game_path = ${IGI_GAME_PATH}\n\n"
        "[model]\n"
        "kind = model\n"
        "asset = mapcomputer\n"
        "model_dir = LOCAL:MISSIONS/location0/COMMON/\n"
        "model_file = location0\n"
        "width = 320\n"
        "height = 240\n"
        "frames = 2\n"
        "capture =\n"
        "seconds = 0\n\n"
        "[sound-kind]\n"
        "kind = sound\n"
        "asset = ak47_loop\n"
        "frames = 2\n\n"
        "[status-kind]\n"
        "kind = status\n"
        "asset = viewer status message\n"
        "frames = 2\n\n"
        "[hud-kind]\n"
        "kind = hud\n"
        "weapon = 4\n"
        "ammo = 30\n"
        "mag = 30\n"
        "health = 100\n"
        "frames = 2\n\n"
        "[script-kind]\n"
        "kind = model\n"
        "asset = mapcomputer\n"
        "model_dir = LOCAL:MISSIONS/location0/COMMON/\n"
        "model_file = location0\n"
        "script = LOCAL:MATRIX/benign.qvm\n"
        "frames = 2\n\n"
        "[script-refused]\n"
        "kind = model\n"
        "asset = mapcomputer\n"
        "model_dir = LOCAL:MISSIONS/location0/COMMON/\n"
        "model_file = location0\n"
        "script = LOCAL:MATRIX/level_refused.qvm\n"
        "frames = 2\n\n"
        "[script-shadowed]\n"
        "kind = model\n"
        "asset = mapcomputer\n"
        "model_dir = LOCAL:MISSIONS/location0/COMMON/\n"
        "model_file = location0\n"
        "script = LOCAL:MATRIX/shadow_probe.qvm\n"
        "frames = 2\n\n"
        "[unknown-kind]\n"
        "kind = wrogn\n"
        "asset = mapcomputer\n"
        "model_dir = LOCAL:MISSIONS/location0/COMMON/\n"
        "model_file = location0\n"
        "frames = 2\n\n"
        "[missing-kind]\n"
        "asset = mapcomputer\n"
        "model_dir = LOCAL:MISSIONS/location0/COMMON/\n"
        "model_file = location0\n"
        "frames = 2\n\n"
        "[missing-asset]\n"
        "kind = model\n"
        "frames = 2\n\n"
        "[bad-size]\n"
        "kind = model\n"
        "asset = mapcomputer\n"
        "width = abc\n"
        "height = -4\n"
        "frames = 2\n")

    matrix_dir = m.game_root / "MATRIX"
    matrix_dir.mkdir(parents=True, exist_ok=True)
    benign_qas = m.work / "matrix-benign.qas"
    benign_qas.write_text("PUSH 1\nPOP\nBRK\n")
    m.cli(["-o", matrix_dir / "benign.qvm", benign_qas], cwd=empty)
    refused_qas = m.work / "matrix-level-refused.qas"
    refused_qas.write_text("PUSHIIB Flow_RequestEvent\nCALL (@0000000B)\nBRK\n")
    m.cli(["-o", matrix_dir / "level_refused.qvm", refused_qas], cwd=empty)
    shadow_dir = m.corpus / "shadow"
    (shadow_dir / "MATRIX").mkdir(parents=True, exist_ok=True)
    shutil.copyfile(matrix_dir / "benign.qvm", shadow_dir / "MATRIX" / "shadow_probe.qvm")

    def viewer(section: str, args: list | None = None, timeout: int = 60):
        command = ["--viewer", section, "--frames", "2",
                   "--game-dir", str(m.game_root), "--ini", str(kinds_ini)]
        if args:
            command += args
        return m.cli(command, cwd=empty, timeout=timeout)

    rc, out, err = viewer("model", ["--capture", str(m.work / "model.png")])
    model_ok = rc == 0 and "model 'mapcomputer' loaded" in (out + err)
    capture_ok = (m.work / "model.png").exists()
    m.add(g, "kind model section", "rc=0, model loaded, capture written",
          f"rc={rc}, loaded={model_ok}, capture={capture_ok}",
          model_ok and capture_ok,
          "igi1vm --viewer model --frames 2 --game-dir <corpus> --ini kinds.ini")

    rc, out, err = viewer("sound-kind")
    m.add(g, "kind sound section", "rc=0, sound play request logged",
          f"rc={rc}, play={'play request' in (out + err)}",
          rc == 0 and "play request" in (out + err),
          "igi1vm --viewer sound-kind --frames 2 --game-dir <corpus> --ini kinds.ini")

    rc, out, err = viewer("status-kind")
    m.add(g, "kind status section", "rc=0, message shown without crash",
          f"rc={rc}, frames={'frame 2/2 presented' in (out + err)}",
          rc == 0 and "frame 2/2 presented" in (out + err),
          "igi1vm --viewer status-kind --frames 2 --game-dir <corpus> --ini kinds.ini")

    rc, out, err = viewer("hud-kind")
    hud_ok = rc == 0 and "frame 2/2 presented" in (out + err)
    m.add(g, "kind hud section", "rc=0, HUD rendered for the section",
          f"rc={rc}, completed={hud_ok}",
          hud_ok,
          "igi1vm --viewer hud-kind --frames 2 --game-dir <corpus> --ini kinds.ini")

    rc, out, err = viewer("script-kind")
    script_ran = "script 'LOCAL:MATRIX/benign.qvm' ran" in (out + err)
    completed = "frame 2/2 presented" in (out + err)
    m.add(g, "script section key (benign script)",
          "rc=0, script runs and the viewer completes its frames",
          f"rc={rc}, script_ran={script_ran}, completed={completed}",
          rc == 0 and script_ran and completed,
          "igi1vm --viewer script-kind --frames 2 --game-dir <corpus> --ini kinds.ini")

    rc, out, err = viewer("script-refused")
    refused = ("refused" in (out + err) and "Flow_RequestEvent" in (out + err))
    completed = "frame 2/2 presented" in (out + err)
    m.add(g, "level script refused (calls Flow_RequestEvent)",
          "rc=0, refusal names the level command, nothing boots, viewer completes",
          f"rc={rc}, refused={refused}, completed={completed}",
          rc == 0 and refused and completed,
          "igi1vm --viewer script-refused --frames 2 --game-dir <corpus> --ini kinds.ini")

    rc, out, err = viewer("script-shadowed")
    missing = "cannot resolve" in (out + err)
    completed = "frame 2/2 presented" in (out + err)
    m.add(g, "script file outside the game folder is not found",
          "script refused with cannot resolve, viewer completes",
          f"rc={rc}, cannot_resolve={missing}, completed={completed}",
          rc == 0 and missing and completed,
          "igi1vm --viewer script-shadowed --frames 2 --game-dir <corpus> --ini kinds.ini")

    rc, out, err = viewer("script-shadowed", ["--shadow", str(shadow_dir)])
    shadow_ran = "script 'LOCAL:MATRIX/shadow_probe.qvm' ran" in (out + err)
    m.add(g, "script file resolved from the shadow directory",
          "shadow copy is found and runs (script ran logged)",
          f"rc={rc}, shadow_ran={shadow_ran}", shadow_ran,
          "igi1vm --viewer script-shadowed --frames 2 --shadow <dir> --game-dir <corpus> --ini kinds.ini")

    # Safe Mode (on by default): the changed files are copied into a per-run
    # temp folder the run loads from, the log names the folder, the folder is
    # removed when the run ends and the game file is untouched.
    probe = shadow_dir / "MATRIX" / "shadow_probe.qvm"
    checksum_before = sha256(probe)
    safe_tmp = m.temp / "safe-mode-on"
    if safe_tmp.exists():
        shutil.rmtree(safe_tmp)
    safe_tmp.mkdir(parents=True, exist_ok=True)
    rc, out, err = m.cli(["--viewer", "script-shadowed", "--frames", "2",
                          "--game-dir", str(m.game_root), "--ini", str(kinds_ini),
                          "--shadow", str(shadow_dir)], cwd=empty,
                         env={"TMPDIR": str(safe_tmp)}, timeout=60)
    safe_text = out + err
    run_match = re.search(r"safe-mode: on; loading from (\S+)", safe_text)
    run_folder = run_match.group(1) if run_match else ""
    loaded_from_run = bool(run_folder) and run_folder.startswith(str(safe_tmp))
    ran_from_copy = "script 'LOCAL:MATRIX/shadow_probe.qvm' ran" in safe_text
    cleaned_up = bool(run_folder) and not Path(run_folder).exists()
    untouched = sha256(probe) == checksum_before
    m.add(g, "Safe Mode on: changed files run from a temporary run folder",
          "safe-mode log names a temp run folder, the changed script runs, "
          "the folder is removed at the end, the game file is unchanged",
          f"rc={rc}, run_folder={run_folder}, ran={ran_from_copy}, "
          f"cleaned={cleaned_up}, untouched={untouched}",
          rc == 0 and loaded_from_run and ran_from_copy and cleaned_up and untouched,
          "igi1vm --viewer script-shadowed --shadow <dir> --game-dir <corpus> "
          "--ini kinds.ini (TMPDIR=<temp>)")

    # Safe Mode off: the run loads the game folder directly, no temporary
    # folder is created and the edited shadow copy is not loaded.
    off_tmp = m.temp / "safe-mode-off"
    if off_tmp.exists():
        shutil.rmtree(off_tmp)
    off_tmp.mkdir(parents=True, exist_ok=True)
    rc, out, err = m.cli(["--viewer", "script-shadowed", "--frames", "2",
                          "--game-dir", str(m.game_root), "--ini", str(kinds_ini),
                          "--no-safe-mode"], cwd=empty,
                         env={"TMPDIR": str(off_tmp)}, timeout=60)
    off_text = out + err
    off_log = f"safe-mode: off; loading from {m.game_root}" in off_text
    no_run_folder = list(off_tmp.iterdir()) == []
    not_shadowed = "cannot resolve" in off_text
    m.add(g, "Safe Mode off: the run loads the game folder directly",
          "safe-mode off log names the game folder, no temp folder is created, "
          "the edited shadow file is not loaded",
          f"rc={rc}, off_log={off_log}, no_run_folder={no_run_folder}, "
          f"not_shadowed={not_shadowed}",
          rc == 0 and off_log and no_run_folder and not_shadowed,
          "igi1vm --viewer script-shadowed --no-safe-mode --game-dir <corpus> "
          "--ini kinds.ini")

    # The --safe-mode flag overrides safe_mode = false in the ini.
    off_ini = m.work / "safe-mode-off.ini"
    off_ini.write_text(kinds_ini.read_text().replace(
        "[runtime]\n", "[runtime]\nsafe_mode = false\n"))
    rc, out, err = m.cli(["--viewer", "script-shadowed", "--frames", "2",
                          "--game-dir", str(m.game_root), "--ini", str(off_ini),
                          "--shadow", str(shadow_dir), "--safe-mode"],
                         cwd=empty, env={"TMPDIR": str(safe_tmp)}, timeout=60)
    flag_text = out + err
    flag_on = "safe-mode: on; loading from " in flag_text
    flag_ran = "script 'LOCAL:MATRIX/shadow_probe.qvm' ran" in flag_text
    m.add(g, "--safe-mode flag overrides an ini that turns Safe Mode off",
          "safe-mode on log, the changed script runs from the temp run folder",
          f"rc={rc}, on={flag_on}, ran={flag_ran}",
          rc == 0 and flag_on and flag_ran,
          "igi1vm --viewer script-shadowed --shadow <dir> --safe-mode --ini <safe_mode=false ini>")

    rc, out, err = viewer("unknown-kind")
    m.add(g, "unknown kind falls back to the model section",
          "rc=0, model path taken (kind is a hint; model is the default)",
          f"rc={rc}, loaded={'model ' in (out + err) and 'loaded' in (out + err)}",
          rc == 0 and "loaded" in (out + err),
          "igi1vm --viewer unknown-kind --frames 2 --game-dir <corpus> --ini kinds.ini")

    rc, out, err = viewer("missing-kind")
    m.add(g, "missing kind key", "rc=0 default model section",
          f"rc={rc}", rc == 0,
          "igi1vm --viewer missing-kind --frames 2 --game-dir <corpus> --ini kinds.ini")

    rc, out, err = viewer("missing-asset")
    m.add(g, "missing asset key", "no crash (rc=0 no-op or clear error)",
          f"rc={rc}, msg={(out + err).strip().splitlines()[-1][:60] if (out + err).strip() else ''}",
          rc in (0, 1), "igi1vm --viewer missing-asset --frames 2 --game-dir <corpus> --ini kinds.ini")

    rc, out, err = viewer("bad-size")
    m.add(g, "non-numeric size keys", "does not crash; rc=0 or clear error",
          f"rc={rc}", rc in (0, 1, 2),
          "igi1vm --viewer bad-size --frames 2 --game-dir <corpus> --ini kinds.ini")

    rc, out, err = viewer("nosuch-section")
    m.add(g, "missing runtime section", "rc!=0, section error",
          f"rc={rc}, msg={(out + err).strip().splitlines()[-1][:60] if (out + err).strip() else ''}",
          rc != 0 and "nosuch-section" in (out + err),
          "igi1vm --viewer nosuch-section --frames 2 --game-dir <corpus> --ini kinds.ini")

    # QVM toolchain section edge cases.
    edge_ini = m.work / "edge.ini"
    edge_ini.write_text(
        "[runtime]\nmode = stub\ngame_path = /no/such/game/folder\n"
        "[no-script]\nmode = stub\ndescription = no script key\n"
        "[bad-mode]\nmode = banana\nscript = ${IGI_GAME_PATH}/config.qvm\n"
        "[missing-script]\nmode = stub\nscript = ${IGI_GAME_PATH}/missing.qvm\n"
        "[bad-active-when-absent]\nkind = model\nasset = mapcomputer\n")
    rc, out, err = m.cli(["-r", "--ini", edge_ini, "--section", "no-script"],
                         cwd=empty)
    m.add(g, "section without script key", "rc=2, no input file given",
          f"rc={rc}, msg={err.strip().splitlines()[-1][:60] if err.strip() else ''}",
          rc == 2 and "no input file" in err,
          "igi1vm -r --ini edge.ini --section no-script")
    rc, out, err = m.cli(["-r", "--ini", edge_ini, "--section", "bad-mode"],
                         cwd=empty, env=game_env)
    m.add(g, "invalid mode value", "clear error or default fallback",
          f"rc={rc}, msg={err.strip().splitlines()[-1][:60] if err.strip() else ''}",
          rc in (0, 1, 2),
          "igi1vm -r --ini edge.ini --section bad-mode")
    rc, out, err = m.cli(["-r", "--ini", edge_ini, "--section", "missing-script"],
                         cwd=empty)
    m.add(g, "section script missing on disk", "rc=1, cannot-open error",
          f"rc={rc}, msg={err.strip().splitlines()[-1][:60] if err.strip() else ''}",
          rc != 0 and "missing.qvm" in err,
          "igi1vm -r --ini edge.ini --section missing-script")
    rc, out, err = m.cli(["--viewer", "bad-active-when-absent", "--frames", "2",
                          "--game-dir", str(m.game_root), "--ini", edge_ini],
                         cwd=empty)
    m.add(g, "viewer section with no [runtime] active match", "rc!=0 or default handled",
          f"rc={rc}", rc in (0, 1, 2),
          "igi1vm --viewer bad-active-when-absent --frames 2 --ini edge.ini")

    # runtime list
    rc, out, err = m.cli(["runtime", "list", "--ini", ini], cwd=empty)
    m.add(g, "runtime list", "rc=0, model section listed",
          f"rc={rc}, model={'model' in out}", rc == 0 and "model" in out,
          f"igi1vm runtime list --ini {ini}")
    rc, out, err = m.cli(["--list-viewer", "--ini", ini], cwd=empty)
    m.add(g, "runtime list alias --list-viewer", "rc=0",
          f"rc={rc}", rc == 0, f"igi1vm --list-viewer --ini {ini}")


def matrix_game_files(m: Matrix) -> None:
    g = "GAMEFILES"
    empty = m.work / "empty-dir"
    empty.mkdir(parents=True, exist_ok=True)
    out_dir = m.work / "gamefiles"
    out_dir.mkdir(parents=True, exist_ok=True)
    edits_dir = m.corpus / "edits"
    all_qvm = sorted(path for path in (m.corpus / "game").rglob("*")
                     if path.suffix.lower() == ".qvm")
    # Two retail .QVM files are assembler text, not LOOP images; they are an
    # edge case of their own, checked below.
    text_named_qvm = []
    game_files = []
    for path in all_qvm:
        with path.open("rb") as handle:
            magic = handle.read(4)
        if magic == b"LOOP":
            game_files.append(path)
        else:
            text_named_qvm.append(path)
    if m.quick:
        game_files = game_files[:25]
    total = len(game_files)

    def per_file(relative: Path):
        source = m.corpus / "game" / relative
        stem = relative.as_posix().replace("/", "__")
        failure = []

        rc, out, err = m.cli(["-i", source], cwd=empty)
        if rc != 0 or "header: LOOP version 8" not in out:
            failure.append(f"inspect rc={rc}")

        qas = out_dir / (stem + ".qas")
        rc, out, err = m.cli(["-d", source, "-o", qas], cwd=empty)
        if rc != 0:
            failure.append(f"disassemble rc={rc} {err.strip()[:80]}")
        else:
            rebuilt = out_dir / (stem + ".rebuilt.qvm")
            rc2, out2, err2 = m.cli(["-o", rebuilt, qas], cwd=empty)
            if rc2 != 0:
                failure.append(f"reassemble rc={rc2} {err2.strip()[:80]}")
            elif sha256(rebuilt) != sha256(source):
                failure.append("round-trip bytes differ")

        qsc = out_dir / (stem + ".qsc")
        rc, out, err = m.cli(["--qsc", source, "-o", qsc], cwd=empty)
        if rc != 0:
            failure.append(f"qsc rc={rc} {err.strip()[:80]}")
        else:
            recompiled = out_dir / (stem + ".recompiled.qvm")
            rc2, out2, err2 = m.cli(["-o", recompiled, qsc], cwd=empty)
            if rc2 != 0:
                failure.append(f"qsc-compile rc={rc2} {err2.strip()[:80]}")
            elif sha256(recompiled) != sha256(source):
                failure.append("qsc round-trip bytes differ")

        rc, out, err = m.cli(["-r", "--mode", "stub", source], cwd=empty)
        if rc != 0 or "stub-calls=" not in err:
            failure.append(f"run rc={rc} {err.strip().splitlines()[-1][:80] if err.strip() else ''}")
        return relative.as_posix(), failure

    failures = []
    workers = 1  # the toolchain uses scratch names in its working directory
    with concurrent.futures.ThreadPoolExecutor(max_workers=workers) as pool:
        for relative, failure in pool.map(per_file, [p.relative_to(m.corpus / "game") for p in game_files]):
            if failure:
                failures.append((relative, failure))

    for path in text_named_qvm:
        relative = path.relative_to(m.corpus / "game")
        source = path
        rc_i, _, err_i = m.cli(["-i", source], cwd=empty)
        rc_d, _, err_d = m.cli(["-d", source, "-o", str(out_dir / (relative.as_posix().replace("/", "__") + ".qas"))], cwd=empty)
        rc_q, _, err_q = m.cli(["--qsc", source, "-o", str(out_dir / (relative.as_posix().replace("/", "__") + ".qsc"))], cwd=empty)
        rc_r, _, err_r = m.cli(["-r", "--state", source], cwd=empty)
        ok = all(rc == 1 for rc in (rc_i, rc_d, rc_q, rc_r))
        m.add(g, f"immutable {relative.as_posix()} (assembler text named .QVM)",
              "all 4 verbs reject a text file that carries a .QVM name",
              f"inspect={rc_i} disasm={rc_d} qsc={rc_q} run={rc_r}", ok,
              f"igi1vm -i {source}")
        source_qas = edits_dir / (relative.name.replace(".QVM", "-from-text.qas"))
        edits_dir.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(source, source_qas)
        rc_a, _, err_a = m.cli(["-o", out_dir / (relative.name + ".qvm"), source_qas], cwd=empty)
        m.add(g, f"text-source .QVM assembles as .qas ({relative.as_posix()})",
              "assembles rc=0 when given the .qas suffix",
              f"rc={rc_a}", rc_a == 0,
              f"igi1vm -o out.qvm {source_qas}")

    m.add(g, f"all game .qvm ({total} files, 6 verbs each)",
          "inspect, disassemble, reassemble-identical, decompile-qsc, "
          "recompile-identical, run stub all succeed",
          f"failures={len(failures)}",
          not failures,
          "python3 tests/end_to_end_matrix.py --only GAMEFILES")
    for relative, failure in failures[:20]:
        m.add(g, f"game .qvm {relative}", "all 6 verbs succeed",
              "; ".join(failure), False, f"igi1vm -i {m.corpus / 'game' / relative}")
    for relative, failure in failures[:20]:
        print(f"    {relative}: {'; '.join(failure)}", flush=True)

    # Named game files from the brief, each one checked individually.
    named = [
        "config.qvm",
        "WEAPONS/ak47/weapon.qvm",
        "WEAPONS/glock/weapon.qvm",
        "WEAPONS/m16a2/weapon.qvm",
        "MISSIONS/location0/LEVEL1/MISSION.QVM",
        "MISSIONS/location0/LEVEL1/OBJECTS.QVM",
        "COMMON/SOUNDS/SOUNDS.QVM",
        "MAGICOBJ/MAGICOBJ.QVM",
        "LOD.QVM",
    ]
    for relative in named:
        source = m.corpus / "game" / relative
        exists = source.exists()
        rc = 3
        if exists:
            rc, out, err = m.cli(["-i", source], cwd=empty)
        m.add(g, f"game file {relative}", "exists and inspects rc=0",
              f"exists={exists}, rc={rc}", exists and rc == 0,
              f"igi1vm -i {source}")

    # Non-QVM game file kinds.
    kinds = {
        "model pack (.mtp)": m.corpus / "game_root" / "MISSIONS" / "location0" / "COMMON" / "location0.mtp",
        "data (.dat)": m.corpus / "game_root" / "MISSIONS" / "location0" / "COMMON" / "location0.dat",
        "resource (.res)": m.corpus / "game_root" / "menusystem" / "ingamemenu.res",
        "animation (.afp)": m.corpus / "game_root" / "ANYS.AFP",
        "config (.ini)": m.corpus / "game_root" / "igi.ini",
        "text (.txt)": m.corpus / "game_root" / "LANGUAGE" / "USA" / "README.TXT",
    }
    for label, source in kinds.items():
        exists = source.exists()
        if exists:
            rc, out, err = m.cli(["-i", source], cwd=empty)
        else:
            rc = 3
        m.add(g, f"non-QVM {label} inspect", "exists; inspect rejects it as not a QVM image",
              f"exists={exists}, rc={rc}",
              exists and rc == 1,
              f"igi1vm -i {source}")

    # Model pack through the viewer path (asset pack is the model's source).
    rc, out, err = m.cli(["--viewer", "model", "--frames", "2", "--game-dir",
                          str(m.game_root), "--ini", str(m.work / "kinds.ini")],
                         cwd=empty)
    mtp_loaded = "model 'mapcomputer' loaded" in (out + err)
    m.add(g, "model pack (.mtp) loads in viewer",
          "rc=0 and model loaded from location0 pack",
          f"rc={rc}, loaded={mtp_loaded}",
          rc == 0 and "model 'mapcomputer' loaded" in (out + err),
          "igi1vm --viewer model --frames 2 --game-dir <corpus> --ini kinds.ini")

    # Path with spaces and a path outside the game folder.
    spaced = m.corpus / "paths" / "with spaces" / "config copy.qvm"
    rc, out, err = m.cli(["-i", spaced], cwd=empty)
    m.add(g, "path with spaces", "inspect rc=0",
          f"rc={rc}", rc == 0, f'igi1vm -i "{spaced}"')
    rc, out, err = m.cli(["-d", spaced, "-o", m.work / "spaced.qas"], cwd=empty)
    m.add(g, "path with spaces disassemble", "rc=0",
          f"rc={rc}", rc == 0, f'igi1vm -d "{spaced}" -o spaced.qas')
    outside = Path("/tmp/igi1vm-matrix-outside.qvm")
    shutil.copyfile(m.corpus / "game" / "config.qvm", outside)
    rc, out, err = m.cli(["-i", outside], cwd=empty)
    m.add(g, "path outside corpus/game", "inspect rc=0",
          f"rc={rc}", rc == 0, f"igi1vm -i {outside}")
    outside.unlink(missing_ok=True)

    # Huge file (valid header, 12 MiB).
    huge = m.corpus / "malformed" / "huge.qvm"
    rc, out, err = m.cli(["-i", huge], cwd=empty, timeout=120)
    m.add(g, "huge file (12 MiB qvm)", "inspect rc=0 without crash",
          f"rc={rc}", rc == 0, f"igi1vm -i {huge}")
    rc, out, err = m.cli(["-r", "--mode", "stub", huge], cwd=empty, timeout=120)
    m.add(g, "huge file run", "run rc=0 (valid header, intact code)",
          f"rc={rc}", rc == 0, f"igi1vm -r --mode stub {huge}")


def matrix_malformed(m: Matrix) -> None:
    g = "EDGE"
    empty = m.work / "empty-dir"
    empty.mkdir(parents=True, exist_ok=True)
    malformed = m.corpus / "malformed"

    # ---- malformed QVM images -----------------------------------------
    def verb_rc(name, args):
        rc, out, err = m.cli(args + [malformed / name], cwd=empty, timeout=20)
        return rc, out, err

    def check_qvm(name, expected, inspect_ok, disasm_ok, qsc_ok, run_ok):
        rc_i, out_i, err_i = verb_rc(name, ["-i"])
        rc_d, out_d, err_d = verb_rc(name, ["-d", "-o", str(m.work / (name + ".qas"))])
        rc_q, out_q, err_q = verb_rc(name, ["--qsc", "-o", str(m.work / (name + ".qsc"))])
        rc_r, out_r, err_r = verb_rc(name, ["-r", "--state"])
        actual = f"inspect={rc_i} disasm={rc_d} qsc={rc_q} run={rc_r}"
        ok = (inspect_ok(rc_i) and disasm_ok(rc_d) and qsc_ok(rc_q) and
              run_ok(rc_r, out_r + err_r))
        m.add(g, f"malformed qvm: {name}", expected, actual, ok,
              f"igi1vm -r --state {malformed / name}")
        return rc_i, rc_d, rc_q, rc_r, out_r + err_r

    reject_all = lambda rc: rc == 1
    allow_any = lambda rc: rc in (0, 1)
    allow_inspect = lambda rc: rc in (0, 1)

    check_qvm("empty.qvm", "all verbs reject", reject_all, reject_all, reject_all,
              lambda rc, text: rc == 1)
    check_qvm("truncated_header.qvm", "all verbs reject", reject_all, reject_all,
              reject_all, lambda rc, text: rc == 1)
    check_qvm("truncated_half.qvm", "run/qsc reject; inspect may read the header",
              allow_inspect, allow_any, reject_all, lambda rc, text: rc == 1)
    check_qvm("bad_magic.qvm", "all verbs reject", reject_all, reject_all,
              reject_all, lambda rc, text: rc == 1)
    check_qvm("bad_version_major.qvm", "disasm/qsc/run reject unsupported version",
              allow_inspect, reject_all, reject_all, lambda rc, text: rc == 1)
    check_qvm("bad_version_minor.qvm", "disasm/qsc/run reject unsupported version",
              allow_inspect, reject_all, reject_all, lambda rc, text: rc == 1)
    check_qvm("code_out_of_range.qvm", "run/qsc reject; header may be read",
              allow_inspect, allow_any, reject_all, lambda rc, text: rc == 1)
    check_qvm("ident_offset_out_of_range.qvm", "qsc/run reject", allow_inspect,
              allow_any, reject_all, lambda rc, text: rc == 1)
    check_qvm("string_offset_out_of_range.qvm", "qsc/run reject", allow_inspect,
              allow_any, reject_all, lambda rc, text: rc == 1)
    check_qvm("invalid_opcode.qvm", "disasm/qsc/run reject invalid opcode",
              allow_inspect, reject_all, reject_all,
              lambda rc, text: rc == 1 and "invalid opcode" in text)
    check_qvm("invalid_opcode_fe.qvm", "disasm/qsc/run reject invalid opcode",
              allow_inspect, reject_all, reject_all,
              lambda rc, text: rc == 1 and "invalid opcode" in text)
    check_qvm("zero_code_size.qvm", "run rejects empty code section; inspect/disasm may read it",
              allow_inspect, allow_any, allow_any, lambda rc, text: rc == 1)
    check_qvm("truncated_instruction.qvm", "run rejects truncated instruction",
              allow_inspect, allow_any, allow_any, lambda rc, text: rc == 1)
    check_qvm("bad_string_index.qvm", "run reports VM error 15",
              allow_inspect, allow_any, allow_any,
              lambda rc, text: rc == 1 and "error 15" in text)
    check_qvm("stack_overflow.qvm", "run reports stack overflow (VM error 2)",
              allow_inspect, allow_any, allow_any,
              lambda rc, text: rc == 1 and ("error 2" in text or "stack overflow" in text))
    check_qvm("stack_underflow.qvm", "run reports stack underflow (VM error 1)",
              allow_inspect, allow_any, allow_any,
              lambda rc, text: rc == 1 and ("error 1" in text or "stack underflow" in text))
    check_qvm("jump_out_of_range.qvm", "run rejects an out-of-range branch target",
              allow_inspect, allow_any, allow_any,
              lambda rc, text: rc == 1 and rc != 0)

    # ---- malformed .qas ------------------------------------------------
    qas_expected = {
        "empty.qas": ("rc=0; run rejects the empty image", True),
        "garbage.qas": ("rc=1 unknown mnemonic", False),
        "missing_operand.qas": ("rc=1 requires an operand", False),
        "unclosed_string.qas": ("rc=1 requires a closed quoted string", False),
        "bad_label.qas": ("rc=1 invalid label", False),
        "undefined_label.qas": ("rc=1 Unknown label", False),
        "unknown_opcode.qas": ("rc=1 unknown mnemonic", False),
        "bad_call.qas": ("rc=1 invalid label", False),
        "vm_fault_error10.qas": ("rc=0; run reports VM error 10", True),
        "unknown_symbol.qas": ("rc=0; stub run logs UnknownSymbol", True),
        "stack_underflow.qas": ("rc=0; run reports stack underflow -1", True),
        "level_script.qas": ("rc=0; run does not boot a level (refused or stubbed)", True),
    }
    for name, (expected, should_assemble) in qas_expected.items():
        source = malformed / name
        image = m.work / (name + ".qvm")
        rc, out, err = m.cli(["-o", image, source], cwd=empty, timeout=20)
        detail = f"assemble={rc}"
        ok = (rc == 0) if should_assemble else (rc == 1)
        if "unknown mnemonic" in expected or "requires an operand" in expected or \
           "closed quoted string" in expected or "invalid label" in expected or \
           "Unknown label" in expected:
            needle = expected.split(" ", 1)[1]
            ok = ok and needle in err
            detail += f" ({needle in err})"
        if should_assemble and rc == 0:
            rc_r, out_r, err_r = m.cli(["-r", "--state", image], cwd=empty, timeout=20)
            detail += f" run={rc_r}"
            if name == "vm_fault_error10.qas":
                ok = ok and rc_r == 1 and "error 10" in (out_r + err_r)
            elif name == "unknown_symbol.qas":
                ok = ok and rc_r == 0 and "stub-test: UnknownSymbol" in err_r
            elif name == "stack_underflow.qas":
                ok = ok and rc_r == 1 and ("error 1" in (out_r + err_r) or "stack underflow" in (out_r + err_r))
            elif name == "level_script.qas":
                ok = ok and rc_r in (0, 1)
            elif name == "empty.qas":
                ok = ok and rc_r == 1
        m.add(g, f"malformed qas: {name}", expected, detail, ok,
              f"igi1vm -o out.qvm {source}")

    # ---- malformed .qsc via the CLI QSC compiler -----------------------
    for name, expected_ok in (
        ("empty.qsc", True),
        ("garbage.qsc", False),
        ("syntax_error.qsc", False),
        ("unclosed_string.qsc", False),
        ("bad_expression.qsc", True),
        ("unknown_symbol.qsc", True),
    ):
        source = malformed / name
        image = m.work / (name + ".qvm")
        rc, out, err = m.cli(["-o", image, source], cwd=empty, timeout=20)
        ok = (rc == 0) if expected_ok else (rc == 1)
        detail = f"compile={rc}"
        if name == "unknown_symbol.qsc" and rc == 0:
            rc_r, out_r, err_r = m.cli(["-r", "--mode", "stub", "--state", image],
                                       cwd=empty, timeout=20)
            rc_h, out_h, err_h = m.cli(["-r", "--mode", "hybrid", "--state", image],
                                       cwd=empty, env={"IGI_GAME_PATH": str(m.game_root)},
                                       timeout=30)
            detail += f" stub={rc_r} hybrid={rc_h}"
            ok = ok and rc_r == 0 and "stub-test: UnknownSymbol" in err_r
            ok = ok and rc_h == 1 and "unresolved script native" in (out_h + err_h)
        if name == "bad_expression.qsc" and rc == 0:
            rc_r, out_r, err_r = m.cli(["-r", image], cwd=empty, timeout=20)
            detail += f" run={rc_r}"
            ok = ok and rc_r == 1 and "error 11" in (out_r + err_r)
        m.add(g, f"malformed qsc: {name}",
              "compiles" if expected_ok else "compile rejected with error",
              detail, ok, f"igi1vm -o out.qvm {source}")

    # Unknown opcode in .qas and unknown opcode in a .qvm are covered above;
    # the level-boot argument must be refused rather than booted.
    rc, out, err = m.cli([str(m.game_root), "Level1"], cwd=empty, timeout=20)
    m.add(g, "level-boot argument refused", "rc=2, refusal message, no level boot",
          f"rc={rc}, msg={err.strip().splitlines()[0][:70] if err.strip() else ''}",
          rc == 2 and "Level1" in err,
          f"igi1vm {m.game_root} Level1")
    rc, out, err = m.cli(["start", "runtime-game", "Level1", "--frames", "1",
                          "--logs", "--game-dir", str(m.game_root),
                          "--ini", str(m.work / "kinds.ini")], cwd=empty, timeout=20)
    m.add(g, "level section refused", "rc!=0, no [Level1] runtime block",
          f"rc={rc}", rc != 0,
          "igi1vm start runtime-game Level1 --frames 1 --game-dir <corpus> --ini kinds.ini")


def matrix_edits(m: Matrix) -> None:
    g = "EDITS"
    empty = m.work / "empty-dir"
    empty.mkdir(parents=True, exist_ok=True)
    edits = m.corpus / "edits"
    edits.mkdir(parents=True, exist_ok=True)
    config = m.corpus / "game" / "config.qvm"

    # Valid .qas edit: disassemble, change the profile name, reassemble, run.
    original_qas = edits / "config-original.qas"
    m.cli(["-d", config, "-o", original_qas], cwd=empty)
    text = original_qas.read_text()
    edited_text = text.replace('"heaven"', '"heaven-edited"', 1)
    edited_qas = edits / "config-valid-edit.qas"
    edited_qas.write_text(edited_text)
    edited_qvm = edits / "config-valid-edit.qvm"
    rc, out, err = m.cli(["-o", edited_qvm, edited_qas], cwd=empty)
    rc_r, out_r, err_r = m.cli(["-r", "--state", edited_qvm], cwd=empty)
    reached = "heaven-edited" in err_r and '"status":"ok"' in out_r
    m.add(g, "edit .qas valid (change literal)", "assemble rc=0, run shows edited value",
          f"assemble={rc}, run={rc_r}, edited_value={reached}",
          rc == 0 and rc_r == 0 and reached,
          f"igi1vm -o edited.qvm {edited_qas} && igi1vm -r --state edited.qvm")

    # Invalid .qas edit: a bad mnemonic inserted in the middle.
    invalid_lines = text.splitlines()
    invalid_lines.insert(2, "BOGUS 1")
    invalid_qas = edits / "config-invalid-edit.qas"
    invalid_qas.write_text("\n".join(invalid_lines) + "\n")
    rc, out, err = m.cli(["-o", edits / "config-invalid-edit.qvm", invalid_qas],
                         cwd=empty)
    m.add(g, "edit .qas invalid (bad mnemonic)", "assemble rc=1, unknown mnemonic error",
          f"rc={rc}, msg={err.strip().splitlines()[-1][:70] if err.strip() else ''}",
          rc == 1 and "unknown mnemonic" in err,
          f"igi1vm -o invalid.qvm {invalid_qas}")

    # Valid .qsc edit: decompile, change GOPlayer("Joe") to "Joey", compile, run.
    original_qsc = edits / "config-original.qsc"
    m.cli(["--qsc", config, "-o", original_qsc], cwd=empty)
    qsc_text = original_qsc.read_text()
    if 'GOPlayer("Joe")' in qsc_text:
        qsc_edit = qsc_text.replace('GOPlayer("Joe")', 'GOPlayer("Joey")', 1)
    else:
        qsc_edit = qsc_text.replace('"Joe"', '"Joey"', 1)
    edited_qsc = edits / "config-valid-edit.qsc"
    edited_qsc.write_text(qsc_edit)
    edited_qsc_qvm = edits / "config-valid-edit-qsc.qvm"
    rc, out, err = m.cli(["-o", edited_qsc_qvm, edited_qsc], cwd=empty)
    rc_r, out_r, err_r = m.cli(["-r", "--state", edited_qsc_qvm], cwd=empty)
    reached = "Joey" in err_r and '"status":"ok"' in out_r
    m.add(g, "edit .qsc valid (change call argument)", "compile rc=0, run shows edited value",
          f"compile={rc}, run={rc_r}, edited_value={reached}",
          rc == 0 and rc_r == 0 and reached,
          f"igi1vm -o edited.qvm {edited_qsc} && igi1vm -r --state edited.qvm")

    # Invalid .qsc edit: break the syntax.
    invalid_qsc = edits / "config-invalid-edit.qsc"
    invalid_qsc.write_text(qsc_text.replace(")", ";", 1))
    rc, out, err = m.cli(["-o", edits / "config-invalid-edit.qvm", invalid_qsc],
                         cwd=empty)
    m.add(g, "edit .qsc invalid (syntax)", "compile rc=1, compile error reported",
          f"rc={rc}, msg={err.strip().splitlines()[-1][:70] if err.strip() else ''}",
          rc == 1 and "error" in err.lower(),
          f"igi1vm -o invalid.qvm {invalid_qsc}")

    # .qsc that compiles but faults in the VM (error 11: syntax error at run).
    fault_qsc = edits / "vm-fault.qsc"
    fault_qsc.write_text('x = "abc";\n')
    fault_qsc_qvm = edits / "vm-fault-qsc.qvm"
    rc, out, err = m.cli(["-o", fault_qsc_qvm, fault_qsc], cwd=empty)
    rc_r, out_r, err_r = m.cli(["-r", "--state", fault_qsc_qvm], cwd=empty)
    m.add(g, "script compiles but faults in the VM",
          "compile rc=0; run rc=1 VM error 11",
          f"compile={rc}, run={rc_r}, error11={'error 11' in (out_r + err_r)}",
          rc == 0 and rc_r == 1 and "error 11" in (out_r + err_r),
          f"igi1vm -o vm-fault-qsc.qvm {fault_qsc} && igi1vm -r --state vm-fault-qsc.qvm")

    # .qsc that references an unknown symbol (assembles, faults in hybrid VM).
    unknown_qsc = edits / "unknown-symbol.qsc"
    unknown_qsc.write_text("UnknownSymbol(42);\n")
    unknown_qvm = edits / "unknown-symbol.qvm"
    rc, out, err = m.cli(["-o", unknown_qvm, unknown_qsc], cwd=empty)
    rc_s, out_s, err_s = m.cli(["-r", "--mode", "stub", "--state", unknown_qvm],
                               cwd=empty)
    rc_h, out_h, err_h = m.cli(["-r", "--mode", "hybrid", "--state", unknown_qvm],
                               cwd=empty, env={"IGI_GAME_PATH": str(m.game_root)},
                               timeout=30)
    ok = (rc == 0 and rc_s == 0 and "stub-test: UnknownSymbol" in err_s and
          rc_h == 1 and "unresolved script native" in (out_h + err_h))
    m.add(g, "unknown symbol .qsc (stub logs, hybrid fails with error 7)",
          "compile rc=0; stub logs UnknownSymbol; hybrid rc=1 error 7",
          f"compile={rc} stub={rc_s} hybrid={rc_h}",
          ok, f"igi1vm -r --mode hybrid --state {unknown_qvm}")

    # Script that assembles but faults in the VM.
    fault_qas = edits / "vm-fault.qas"
    fault_qas.write_text("PUSH 1\nCALL (@00000005)\nBRK\n")
    fault_qvm = edits / "vm-fault.qvm"
    rc, out, err = m.cli(["-o", fault_qvm, fault_qas], cwd=empty)
    rc_r, out_r, err_r = m.cli(["-r", "--state", fault_qvm], cwd=empty)
    m.add(g, "script assembles but faults in the VM",
          "assemble rc=0; run rc=1 VM error 10",
          f"assemble={rc}, run={rc_r}, error10={'error 10' in (out_r + err_r)}",
          rc == 0 and rc_r == 1 and "error 10" in (out_r + err_r),
          f"igi1vm -o vm-fault.qvm {fault_qas} && igi1vm -r --state vm-fault.qvm")

    # Script with an unknown opcode (assembler path).
    unknown_op = edits / "unknown-opcode.qas"
    unknown_op.write_text("BOGUS 1\n")
    rc, out, err = m.cli(["-o", edits / "unknown-opcode.qvm", unknown_op], cwd=empty)
    m.add(g, "script with unknown opcode (assembler)",
          "assemble rc=1 unknown mnemonic error",
          f"rc={rc}, msg={err.strip().splitlines()[-1][:70] if err.strip() else ''}",
          rc == 1 and "unknown mnemonic" in err,
          f"igi1vm -o unknown-opcode.qvm {unknown_op}")

    # Script with an unknown opcode (image path).
    source = m.corpus / "malformed" / "invalid_opcode.qvm"
    rc, out, err = m.cli(["-r", "--state", source], cwd=empty)
    m.add(g, "image with unknown opcode",
          "run rc=1 invalid opcode 0x7F",
          f"rc={rc}, msg={(out + err).strip().splitlines()[-1][:70]}",
          rc == 1 and "invalid opcode" in (out + err),
          f"igi1vm -r --state {source}")


def matrix_runtime_cli(m: Matrix) -> None:
    g = "RUNTIME"
    empty = m.work / "empty-dir"
    empty.mkdir(parents=True, exist_ok=True)
    ini = m.work / "kinds.ini"
    if not ini.exists():
        # matrix_ini creates it; build a minimal one if this group runs alone.
        ini.write_text("[runtime]\nactive = model\nmode = stub\n"
                       "[model]\nkind = model\nasset = mapcomputer\n"
                       "model_dir = LOCAL:MISSIONS/location0/COMMON/\n"
                       "model_file = location0\nframes = 2\n")

    tmp = m.temp / "lifecycle"
    if tmp.exists():
        shutil.rmtree(tmp)
    tmp.mkdir(parents=True, exist_ok=True)
    env = {"TMPDIR": str(tmp)}

    def life(*args, timeout=30):
        return m.run([m.binary] + list(args), cwd=empty, env=env, timeout=timeout)

    rc, out, err = life("start", "runtime-cli", "model", "--frames", "500",
                        "--game-dir", str(m.game_root), "--ini", str(ini))
    started = rc == 0 and "started" in out
    m.add(g, "start runtime-cli", "rc=0, instance started with pid",
          f"rc={rc}, out={out.strip().splitlines()[0][:60] if out.strip() else ''}",
          started, "igi1vm start runtime-cli model --frames 500 --game-dir <corpus> --ini kinds.ini")
    pid_match = re.search(r"pid (\d+)", out)
    pid = pid_match.group(1) if pid_match else ""

    if started:
        rc, out, err = life("ps")
        running = "running" in out and pid in out
        m.add(g, "ps shows running instance", "rc=0, model running with pid",
              f"rc={rc}, running={running}", rc == 0 and running, "igi1vm ps")
        rc, out, err = life("pause", "runtime-cli", "model")
        rc_ps, out_ps, _ = life("ps")
        m.add(g, "pause instance", "rc=0, state paused",
              f"rc={rc}, paused={'paused' in out_ps}",
              rc == 0 and "paused" in out_ps, "igi1vm pause runtime-cli model")
        rc, out, err = life("resume", "runtime-cli", "model")
        rc_ps, out_ps, _ = life("ps")
        m.add(g, "resume instance", "rc=0, state running",
              f"rc={rc}, running={'running' in out_ps}",
              rc == 0 and "running" in out_ps, "igi1vm resume runtime-cli model")
        rc, out, err = life("restart", "runtime-cli", "model")
        new_pid = re.search(r"pid (\d+)", out)
        rc_ps, out_ps, _ = life("ps")
        alive = rc == 0 and "running" in out_ps and (new_pid is not None)
        m.add(g, "restart instance", "rc=0, new pid running",
              f"rc={rc}, running={'running' in out_ps}",
              alive, "igi1vm restart runtime-cli model")
        rc, out, err = life("stop", "runtime-cli", "model")
        rc_ps, out_ps, _ = life("ps")
        m.add(g, "stop instance", "rc=0, instance stopped",
              f"rc={rc}, stopped={'stopped' in out_ps or 'exited' in out_ps}",
              rc == 0 and ("stopped" in out_ps or "exited" in out_ps),
              "igi1vm stop runtime-cli model")
        # make sure nothing was left running
        life("stop", "runtime-cli", "model")

    # Direct in-process viewer with --capture.
    capture = m.work / "runtime-viewer.png"
    rc, out, err = m.cli(["--viewer", "model", "--frames", "2", "--capture",
                          str(capture), "--game-dir", str(m.game_root),
                          "--ini", str(ini)], cwd=empty, timeout=60)
    m.add(g, "--viewer with --capture", "rc=0, capture png written",
          f"rc={rc}, png={capture.exists()}, size={capture.stat().st_size if capture.exists() else 0}",
          rc == 0 and capture.exists() and capture.stat().st_size > 1000,
          "igi1vm --viewer model --frames 2 --capture out.png --game-dir <corpus>")

    # --shadow takes a directory and configures the script shadow path.
    rc, out, err = m.cli(["--viewer", "model", "--frames", "1", "--game-dir",
                          str(m.game_root), "--ini", str(ini), "--shadow",
                          str(m.corpus / "shadow")], cwd=empty, timeout=60)
    m.add(g, "--shadow DIR flag", "rc=0, viewer runs with a shadow directory",
          f"rc={rc}", rc == 0,
          "igi1vm --viewer model --frames 1 --shadow <dir> --game-dir <corpus> --ini kinds.ini")

    # The CLI resolves a compiled weapon image's identity from the image itself
    # (DefineWeaponType's id and model key), never from a default.
    weapon_image = m.game_root / "WEAPONS" / "M16A2" / "WEAPON.QVM"
    rc, out, err = m.cli(["weapon", str(weapon_image)], cwd=empty, timeout=60)
    weapon_text = out + err
    weapon_ok = "id=4" in weapon_text and "key=108_01_1" in weapon_text
    m.add(g, "weapon image identity comes from the compiled file",
          "id=4 key=108_01_1 resolved from the M16A2 image, not a default",
          f"rc={rc}, identity_ok={weapon_ok}, "
          f"out={weapon_text.strip().splitlines()[-1][:80] if weapon_text.strip() else ''}",
          rc == 0 and weapon_ok,
          f"igi1vm weapon {weapon_image}")

    # A run started from a supplied compiled file takes its identity from that
    # file: the section's hardcoded `weapon = 5` (AK47) must not decide the HUD
    # when the supplied image is M16A2 (weapon id 4).
    hud_trap_ini = m.work / "hud-ini-default.ini"
    hud_trap_ini.write_text(
        "[runtime]\n"
        "active = hud-trap\n\n"
        "[hud-trap]\n"
        "kind = hud\n"
        "weapon = 5\n"
        "mag = 120\n"
        "health = 55\n"
        "frames = 2\n")
    rc, out, err = m.cli(
        ["--viewer", "hud-trap", "--ini", str(hud_trap_ini),
         "--game-dir", str(m.game_root), "--frames", "2",
         "--script", "LOCAL:WEAPONS/M16A2/WEAPON.QVM"],
        cwd=empty, timeout=120)
    hud_log = out + err
    from_compiled = "weapon 4 'M16 A2'" in hud_log
    from_ini_default = "weapon 5 'AK47'" in hud_log
    m.add(g, "supplied weapon file decides the HUD weapon (not the ini default)",
          "HUD reports weapon 4 'M16 A2' from the supplied M16A2 image, not weapon 5 'AK47' from the ini",
          f"rc={rc}, file_identity={from_compiled}, ini_default={from_ini_default}",
          rc == 0 and from_compiled and not from_ini_default,
          "igi1vm --viewer hud-trap --script LOCAL:WEAPONS/M16A2/WEAPON.QVM "
          "--ini hud-ini-default.ini --game-dir <corpus>")


def matrix_hud_weapon(m: Matrix) -> None:
    """A compiled weapon image passed to the CLI resolves its own weapon id."""
    g = "HUDWEAPON"
    empty = m.work / "empty-hudweapon"
    empty.mkdir(parents=True, exist_ok=True)
    ini = m.work / "hud-weapon.ini"
    ini.write_text(
        "[runtime]\n"
        "active = hud\n"
        "[hud]\n"
        "kind = hud\n"
        "ammo = 10\n"
        "mag = 20\n"
        "health = 55\n"
        "width = 320\n"
        "height = 240\n"
        "frames = 2\n"
    )

    def viewer(*extra):
        return m.cli(["--viewer", "hud", "--ini", str(ini), "--game-dir",
                      str(m.game_root), "--frames", "2"] + list(extra),
                     cwd=empty, timeout=120)

    for name, weapon_id in (
        ("AK47", 5),
        ("M16A2", 4),
        ("DESERTEAGLE", 3),
    ):
        script = f"WEAPONS/{name}/WEAPON.QVM"
        rc, out, err = viewer("--script", script)
        text = out + err
        expected = f"weapon {weapon_id} '"
        m.add(g, f"{name} image resolves its own weapon id",
              f"rc=0, HUD reports weapon {weapon_id}",
              f"rc={rc}, found={expected in text}",
              rc == 0 and expected in text,
              f"igi1vm --viewer hud --script {script} --game-dir <corpus> --ini hud-weapon.ini")

    rc, out, err = viewer()
    text = out + err
    no_weapon = "no weapon definition" in text
    m.add(g, "no weapon image and no weapon key draws no default",
          "rc=0, HUD reports no weapon definition",
          f"rc={rc}, no_weapon={no_weapon}",
          rc == 0 and no_weapon,
          "igi1vm --viewer hud --game-dir <corpus> --ini hud-weapon.ini")


def matrix_gui(m: Matrix) -> None:
    g = "GUI"
    if not m.gui.exists():
        m.add(g, "gui binary", "build/igi1vm-gui exists", f"missing {m.gui}",
              False, str(m.gui))
        return
    empty = m.work / "empty-dir"
    edits = m.corpus / "edits"
    malformed = m.corpus / "malformed"
    config = m.corpus / "game" / "config.qvm"

    # Valid QSC: compile action logs success in OUTPUT.
    valid_qsc = edits / "gui-valid.qsc"
    qsc_text = edits.joinpath("config-original.qsc")
    if not qsc_text.exists():
        m.cli(["--qsc", config, "-o", qsc_text], cwd=empty)
    valid_qsc.write_text(qsc_text.read_text())
    m.gui_case(g, "compile valid qsc", ["--qsc", str(valid_qsc), "--actions", "compile"],
               0, "Compiled", "rc=0, OUTPUT shows Compiled", )

    # Invalid QSC: compile action logs the error in OUTPUT and the window lives.
    m.gui_case(g, "compile invalid qsc", ["--qsc", str(malformed / "syntax_error.qsc"),
               "--actions", "compile"], 0, "Compilation failed",
               "rc=0 window alive, OUTPUT shows Compilation failed")

    # Invalid QAS: compile action logs the assembler error in OUTPUT.
    m.gui_case(g, "compile invalid qas", ["--qas", str(malformed / "missing_operand.qas"),
               "--actions", "compile"], 0, "Compilation failed",
               "rc=0 window alive, OUTPUT shows Compilation failed")

    # Valid QAS: compile succeeds.
    m.gui_case(g, "compile valid qas", ["--qas", str(m.corpus / "fixtures" / "stack-sum.qas"),
               "--actions", "compile"], 0, "Compiled",
               "rc=0, OUTPUT shows Compiled")

    # Script that assembles but faults in the VM: run action logs the error.
    fault_qvm = edits / "vm-fault.qvm"
    if not fault_qvm.exists():
        m.cli(["-o", fault_qvm, edits / "vm-fault.qas"], cwd=empty)
    # A faulting image may not decompile as QSC (the GUI decompiles on open),
    # so compile the faulting source in the GUI first and then run it.
    m.gui_case(g, "run vm fault", ["--qsc", str(edits / "vm-fault.qsc"),
               "--actions", "compile,run"], 0, "error 11",
               "rc=0 window alive, OUTPUT shows VM error 11")

    # Image with an unknown opcode cannot be opened as an image: the GUI must
    # say so in OUTPUT rather than open binary data as source.
    m.gui_case(g, "open invalid qvm", ["--qvm", str(malformed / "bad_magic.qvm"),
               "--actions", "compile"], 0, "not a QVM image",
               "rc=0 window alive, OUTPUT reports the invalid image")

    # Unknown symbol in hybrid mode via the GUI session is not vended (the GUI
    # runs the stub session); its compile path is checked above.  Open a valid
    # decompiled image and run it.
    m.gui_case(g, "open valid qvm", ["--qvm", str(config), "--actions", "run"],
               0, "Decompiled", "rc=0, OUTPUT shows Decompiled and Run")

    # A run started from a compiled file takes its weapon identity from that
    # file, never from the ini's hardcoded default: the trap section names
    # AK47 (weapon 5), the compiled M16A2 file defines weapon 4.
    gui_ini = m.work / "igi1vm.ini"
    previous_ini = gui_ini.read_text() if gui_ini.exists() else None
    gui_ini.write_text(
        "[runtime]\n"
        "active = viewer\n"
        f"game_path = {m.game_root}\n\n"
        "[viewer]\n"
        "kind = script\n"
        "weapon = 5\n"
        "mag = 120\n"
        "health = 55\n"
        "asset = mapcomputer\n"
        "model_dir = LOCAL:MISSIONS/location0/COMMON/\n"
        "model_file = location0\n"
        "width = 320\n"
        "height = 240\n"
        "frames = 2\n")
    shot_path = m.work / "gui-run-identity.png"
    output_path = m.work / "gui-run-identity.txt"
    for stale in (shot_path, output_path):
        stale.unlink(missing_ok=True)
    m16_image = m.game_root / "WEAPONS" / "M16A2" / "WEAPON.QVM"
    command = [str(m.gui), "--qvm", str(m16_image),
               "--actions", "compile,vm-start", "--shot", str(shot_path),
               "--output", str(output_path), "--frames", "140"]
    rc, out, err = m.run(command, cwd=m.work, timeout=150)
    log = output_path.read_text() if output_path.exists() else ""
    ini_text = gui_ini.read_text() if gui_ini.exists() else ""
    file_identity = (
        "weapon 4" in log or "WEAPON_ID_M16A2" in log or "M16 A2" in log or
        re.search(r"\[viewer\][^\[]*?\bweapon\s*=\s*4\b", ini_text, re.S) is not None)
    ini_default_used = "weapon 5" in log or "AK47" in log
    shot_ok = shot_path.exists() and shot_path.stat().st_size > 1000
    m.add(g, "GUI run from a weapon file uses its own identity (not the ini default)",
          "compiled M16A2 file runs as weapon 4 (M16 A2), never the ini's weapon 5 (AK47)",
          f"rc={rc}, file_identity={file_identity}, ini_default={ini_default_used}, "
          f"shot={shot_ok}",
          rc == 0 and file_identity and not ini_default_used and shot_ok,
          " ".join(str(c) for c in command), str(shot_path))
    if previous_ini is not None:
        gui_ini.write_text(previous_ini)
    else:
        gui_ini.unlink(missing_ok=True)


# ---- main -----------------------------------------------------------------

def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--binary", type=Path, default=DEFAULT_BIN)
    parser.add_argument("--gui", type=Path, default=DEFAULT_GUI)
    parser.add_argument("--game-dir", type=Path, default=DEFAULT_GAME)
    parser.add_argument("--corpus", type=Path, default=DEFAULT_CORPUS)
    parser.add_argument("--only", default="", help="comma-separated groups: CLI,INI,GAMEFILES,EDGE,EDITS,RUNTIME,HUDWEAPON,GUI")
    parser.add_argument("--rebuild-corpus", action="store_true")
    parser.add_argument("--quick", action="store_true", help="sample the game files (25)")
    parser.add_argument("--json", type=Path, default=None)
    args = parser.parse_args()

    corpus = args.corpus
    if args.rebuild_corpus and corpus.exists():
        shutil.rmtree(corpus)
    corpus.mkdir(parents=True, exist_ok=True)
    for sub in ("game", "fixtures", "malformed", "edits", "work", "work/tmp"):
        (corpus / sub).mkdir(parents=True, exist_ok=True)
    game_root = corpus / "game_root"

    copy_game_sources(args.game_dir, corpus)
    prepare_fixtures(corpus)
    prepare_malformed(corpus)
    prepare_paths(corpus)
    copy_game_root(args.game_dir, game_root)

    work = corpus / "work"
    for pattern in ("*.qas", "*.qvm", "*.qsc", "gui-*"):
        for path in work.glob(pattern):
            if path.is_file():
                path.unlink()
    shutil.rmtree(corpus / "work" / "tmp", ignore_errors=True)
    (corpus / "work" / "tmp").mkdir(parents=True, exist_ok=True)

    matrix = Matrix(args.binary, args.gui, corpus, game_root, args.quick)
    groups = {name.strip().upper() for name in args.only.split(",") if name.strip()}
    runners = {
        "CLI": matrix_cli,
        "INI": matrix_ini,
        "GAMEFILES": matrix_game_files,
        "EDGE": matrix_malformed,
        "EDITS": matrix_edits,
        "RUNTIME": matrix_runtime_cli,
        "HUDWEAPON": matrix_hud_weapon,
        "GUI": matrix_gui,
    }
    for name, runner in runners.items():
        if groups and name not in groups:
            continue
        runner(matrix)

    passed = sum(1 for row in matrix.rows if row["result"] == "PASS")
    failed = len(matrix.rows) - passed
    print(f"\nSUMMARY: {passed} passed, {failed} failed, {len(matrix.rows)} cases")
    results_path = args.json or (corpus / "results.json")
    results_path.write_text(json.dumps({
        "binary": str(args.binary),
        "gui": str(args.gui),
        "corpus": str(corpus),
        "passed": passed,
        "failed": failed,
        "rows": matrix.rows,
    }, indent=1))
    print(f"results: {results_path}")
    return 0 if failed == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
