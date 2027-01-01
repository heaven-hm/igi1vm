#!/usr/bin/env python3
"""Per-section proof for the igi1vm sandbox host.

For every section of igi1vm.ini this script:

  1. copies the section's real game script into a scratch directory,
  2. decompiles it to QVM assembly text,
  3. runs the unedited script in the section's VM mode and records the
     stub-native call log,
  4. picks one parameter that is visible in that call log, edits the matching
     literal in the real script's assembly text, reassembles it and runs it
     again, and
  5. proves the edit reached the script-native call log.

The report (report.json + a screenshot per section) is written under
--out; the game folder is never modified.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
DEFAULT_BINARY = ROOT / "build" / "igi1vm"
DEFAULT_GUI = ROOT / "build" / "igi1vm-gui"
DEFAULT_INI = ROOT / "igi1vm.ini"
DEFAULT_OUT = ROOT / "reports" / "runtime-profiles"
# Sections that only hold defaults, not an environment.
CONTROL_SECTIONS = {"runtime", "stub", "hybrid"}

STUB_LINE = re.compile(r"^stub-test: (?P<name>\S+) argc=(?P<argc>\d+)(?P<args>.*?) -> ret=(?P<ret>-?\d+)$")
ARG_VALUE = re.compile(r'arg\d+=("(?:[^"\\]|\\.)*"|-?[0-9]+(?:\.[0-9]+)?(?:e[-+]?[0-9]+)?)')


def parse_ini(path: Path) -> dict[str, dict[str, str]]:
    sections: dict[str, dict[str, str]] = {}
    section = "runtime"
    for raw in path.read_text().splitlines():
        line = raw.strip()
        if not line or line.startswith(";") or line.startswith("#"):
            continue
        if line.startswith("[") and "]" in line:
            section = line[1:line.index("]")].strip()
            sections.setdefault(section, {})
            continue
        if "=" in line:
            key, value = line.split("=", 1)
            sections.setdefault(section, {})[key.strip()] = value.strip()
    return sections


def expand(value: str, game_path: str) -> str:
    return value.replace("${IGI_GAME_PATH}", game_path)


def sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1 << 16), b""):
            digest.update(block)
    return digest.hexdigest()


def run(command: list[str], env: dict[str, str], timeout: int = 60):
    try:
        return subprocess.run(command, capture_output=True, text=True,
                              env=env, timeout=timeout)
    except subprocess.TimeoutExpired as error:
        class TimeoutResult:
            returncode = 124
            stdout = error.stdout.decode() if isinstance(error.stdout, bytes) else (error.stdout or "")
            stderr = error.stderr.decode() if isinstance(error.stderr, bytes) else (error.stderr or "")
        return TimeoutResult()


def parse_state(stdout: str):
    for line in stdout.splitlines():
        line = line.strip()
        if line.startswith("{"):
            try:
                return json.loads(line)
            except json.JSONDecodeError:
                pass
    return None


def stub_calls(stderr: str):
    """Return the parsed stub-test call lines: name, args, ret."""
    calls = []
    for line in stderr.splitlines():
        match = STUB_LINE.match(line.strip())
        if match:
            calls.append({
                "name": match.group("name"),
                "argc": int(match.group("argc")),
                "args": ARG_VALUE.findall(match.group("args")),
                "ret": int(match.group("ret")),
                "line": line.strip(),
            })
    return calls


def logged_values(calls):
    values = []
    for call in calls:
        for value in call["args"]:
            if value not in values:
                values.append(value)
    return values


def find_candidates(lines: list[str], values: list[str]):
    numeric = [v for v in values if not v.startswith('"')]
    strings = [v for v in values if v.startswith('"')]
    candidates = []
    for value in numeric:
        try:
            number = float(value)
        except ValueError:
            continue
        if abs(number) < 2 or abs(number) > 100000:
            continue
        if "." in value or "e" in value.lower():
            old = f"{number:.9f}"
            new = f"{number + 7.25:.9f}"
            for index, line in enumerate(lines):
                stripped = line.strip()
                if stripped.startswith("PUSHF") and stripped.split(None, 1)[1] == old:
                    candidates.append((index, old, new, "float"))
                    break
        else:
            old = str(int(number))
            new = str(int(number) + 777)
            for index, line in enumerate(lines):
                stripped = line.strip()
                parts = stripped.split()
                if len(parts) == 2 and parts[0] in ("PUSH", "PUSHW", "PUSHB") and parts[1] == old:
                    if parts[0] == "PUSHB" and int(new) > 255:
                        continue
                    candidates.append((index, old, new, "int"))
                    break
    for value in strings:
        if len(value) < 4:
            continue
        new = value[:-1] + "_edit" + '"'
        for index, line in enumerate(lines):
            stripped = line.strip()
            if stripped.startswith("PUSHS") and stripped.endswith(value):
                candidates.append((index, value, new, "string"))
                break
    return candidates


def rewrite_line(line: str, old: str, new: str) -> str:
    if line.strip().startswith("PUSHS"):
        return line[:line.rfind(old)] + new
    return re.sub(r'(?<!\S)' + re.escape(old) + r'(?!\S)', new, line)


def run_vm(binary: Path, ini: Path, section: str, qvm: Path,
           env: dict[str, str], log_path: Path, timeout: int = 60,
           mode_override: str | None = None):
    command = [str(binary), "-r", str(qvm), "--ini", str(ini),
               "--section", section, "--state"]
    if mode_override:
        command += ["--mode", mode_override]
    result = run(command, env, timeout=timeout)
    log_path.write_text(result.stderr)
    calls = stub_calls(result.stderr)
    state = parse_state(result.stdout) or {}
    return {
        "status": "ok" if result.returncode == 0 else "error",
        "returncode": result.returncode,
        "state": state,
        "native_calls": len(calls),
        "stub_functions": sorted({call["name"] for call in calls}),
        "values": logged_values(calls),
        "error": result.stderr.strip().splitlines()[-1] if result.stderr.strip() else "",
        "log": str(log_path),
    }


def gui_screenshot(gui: Path, qvm: Path, target: Path, env: dict[str, str]):
    if not gui.exists():
        return None
    result = run([str(gui), "--qvm", str(qvm), "--run", "--screen", "inspector",
                  "--shot", str(target)], env, timeout=60)
    if result.returncode == 0 and target.exists():
        return str(target)
    return None


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--binary", default=str(DEFAULT_BINARY))
    parser.add_argument("--gui", default=str(DEFAULT_GUI))
    parser.add_argument("--ini", default=str(DEFAULT_INI))
    parser.add_argument("--game-path", default=os.environ.get(
        "IGI_GAME_PATH", str(Path.home() / "Downloads" / "IGI")))
    parser.add_argument("--out", default=str(DEFAULT_OUT))
    parser.add_argument("--only", default=None)
    parser.add_argument("--render", action="store_true", default=True)
    args = parser.parse_args()

    binary = Path(args.binary)
    gui = Path(args.gui)
    ini = Path(args.ini)
    game_path = args.game_path
    out_root = Path(args.out)
    out_root.mkdir(parents=True, exist_ok=True)
    (out_root / "screenshots").mkdir(parents=True, exist_ok=True)
    sections = parse_ini(ini)
    env = os.environ.copy()
    env["IGI_GAME_PATH"] = game_path

    results = {}
    for section, config in sections.items():
        if section in CONTROL_SECTIONS:
            continue
        if args.only and section != args.only:
            continue
        if "script" not in config:
            continue
        script = Path(expand(config["script"], game_path))
        mode = config.get("mode", sections.get("runtime", {}).get("mode", "stub"))
        section_dir = out_root / section
        section_dir.mkdir(parents=True, exist_ok=True)
        entry = {
            "section": section,
            "description": config.get("description", ""),
            "script": str(script),
            "mode": mode,
        }
        if not script.is_file():
            entry["status"] = "missing-script"
            results[section] = entry
            print(f"{section}: missing script {script}")
            continue

        source_sha256 = sha256(script)
        entry["script_sha256"] = source_sha256
        copied = section_dir / script.name
        shutil.copyfile(script, copied)
        entry["copied_sha256"] = sha256(copied)
        decompiled = section_dir / "original.qas"
        result = run([str(binary), "-d", str(copied), "-o", str(decompiled)], env)
        if result.returncode != 0:
            entry["status"] = "decompile-failed"
            entry["error"] = result.stderr.strip()
            results[section] = entry
            print(f"{section}: decompile failed: {entry['error'][:120]}")
            continue

        baseline = run_vm(binary, ini, section, copied, env,
                         section_dir / "original.log")
        entry["baseline"] = {key: baseline[key] for key in
                             ("status", "returncode", "native_calls", "error",
                              "stub_functions")}
        entry["baseline_state"] = baseline["state"]
        if baseline["status"] != "ok":
            entry["status"] = "blocked"
            results[section] = entry
            print(f"{section}: baseline {baseline['status']} ({baseline['error']})")
            continue

        lines = decompiled.read_text().splitlines()
        candidates = find_candidates(lines, baseline["values"])
        selected = None
        modified = None
        for line_index, old_value, new_value, value_kind in candidates[:12]:
            candidate_lines = list(lines)
            original_line = candidate_lines[line_index]
            candidate_lines[line_index] = rewrite_line(original_line, old_value, new_value)
            modified_qas = section_dir / "modified.qas"
            modified_qvm = section_dir / "modified.qvm"
            modified_qas.write_text("\n".join(candidate_lines) + "\n")
            assemble = run([str(binary), str(modified_qas), "-o", str(modified_qvm)], env)
            if assemble.returncode != 0:
                continue
            candidate_run = run_vm(binary, ini, section, modified_qvm, env,
                                   section_dir / "modified.log", timeout=30)
            if candidate_run["status"] != "ok":
                continue
            if new_value in candidate_run["values"] and new_value not in baseline["values"]:
                selected = (line_index, old_value, new_value, value_kind,
                            original_line, candidate_lines[line_index])
                modified = candidate_run
                break
        if selected is None:
            entry["status"] = "no-observed-change"
            results[section] = entry
            print(f"{section}: no observed change from {len(candidates)} candidates")
            continue

        line_index, old_value, new_value, value_kind, original_line, modified_line = selected
        entry["edit"] = {
            "qas_line": line_index + 1,
            "kind": value_kind,
            "from": old_value,
            "to": new_value,
            "original_line": original_line,
            "modified_line": modified_line,
        }
        entry["modified"] = {key: modified[key] for key in
                             ("status", "returncode", "native_calls", "error",
                              "stub_functions")}
        entry["modified_state"] = modified["state"]
        entry["observed_change"] = True
        entry["source_stable"] = sha256(script) == source_sha256
        entry["status"] = "ok" if entry["source_stable"] else "source-changed"
        shots = []
        gui_shot = gui_screenshot(gui, section_dir / "modified.qvm",
                                  out_root / "screenshots" / f"{section}-gui.png",
                                  env)
        if gui_shot:
            shots.append(gui_shot)
        entry["screenshots"] = shots

        hybrid = run_vm(binary, ini, section, copied, env,
                        section_dir / "hybrid.log", timeout=30,
                        mode_override="hybrid")
        entry["hybrid"] = {key: hybrid[key] for key in
                           ("status", "returncode", "error")}
        results[section] = entry
        print(f"{section}: {entry['status']} mode={mode} calls={modified['native_calls']} "
              f"edit={old_value}->{new_value} subst={entry['modified']['stub_functions'][:4]}"
              f"({len(entry['modified']['stub_functions'])})")

    report_path = out_root / "report.json"
    report_path.write_text(json.dumps(results, indent=2) + "\n")

    if args.render:
        render = ROOT / "tests" / "render_profile_report.py"
        if render.exists():
            subprocess.run([sys.executable, str(render), "--report", str(report_path),
                            "--out", str(out_root)], check=False)

    ok = [name for name, item in results.items() if item.get("status") == "ok"]
    blocked = [name for name, item in results.items() if item.get("status") != "ok"]
    print(f"sections={len(results)} ok={len(ok)} blocked={len(blocked)}")
    return 0 if not blocked or args.only else 1


if __name__ == "__main__":
    sys.exit(main())
