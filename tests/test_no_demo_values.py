#!/usr/bin/env python3
"""Guard against demo/placeholder values shipping in the VM configuration or
deciding a run by default.

The shipped igi1vm.ini carries real configuration: the QVM toolchain's script
sections and kind-only viewer blocks.  A viewer block may name the kind it
presents and nothing else; every value a run needs comes from the compiled
script or the game's own data and is reported missing when absent.  The GUI
and CLI sources must not hardcode demo assets, demo paths, or default HUD
values.
"""
from __future__ import annotations

import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
INI_PATH = ROOT / "igi1vm.ini"

# Keys that would let the shipped ini decide what a run shows instead of the
# compiled script or the game's own data.
VIEWER_VALUE_KEYS = {
    "active", "asset", "model", "weapon", "ammo", "mag", "health",
    "view", "anim", "model_dir", "model_file", "capture", "capture_file",
    "width", "height", "frames", "seconds", "level", "mission",
    "shadow", "shadow_dir", "script",
}
VIEWER_ALLOWED_KEYS = {"kind", "description"}
RUNTIME_ALLOWED_KEYS = {"mode", "game_path", "safe_mode"}
SCRIPT_ALLOWED_KEYS = {"mode", "script", "description"}
RUNTIME_KINDS = {
    "model", "human", "player", "hud", "sound", "script", "menu", "level",
    "status", "message", "game", "config", "vehicle", "map",
}

DEMO_TOKENS = [
    "mapcomputer", "demo.qvm", "hello", "demo", "placeholder",
    "health = 55", "weapon = 5", "mag = 120",
]

SOURCE_GLOBS = ["gui/**/*.c", "gui/**/*.cp", "gui/**/*.hp", "gui/**/*.h",
                "src/*.c", "include/*.h", "shim/*.c", "tools/*.py"]
# UI copy that itself contains the word "placeholder" (GTK entry hints / list
# placeholder widgets) is not a value deciding a run.
SOURCE_EXCLUDES = {
    "gui/gtk/panel_opcodes.c",
    "gui/gtk/gtk_window.c",
    "gui/gtk/gtk_document.c",
    "gui/gtk/panel_explorer.c",
    "gui/gtk/screen_panel.c",
}
BANNED_SOURCE_TOKENS = [
    "mapcomputer", "demo.qvm", "/Users/", "\"hello\"",
    "health = 55", "weapon = 5", "mag = 120",
]


def parse_ini(path: Path):
    sections: dict[str, dict[str, str]] = {}
    section = "runtime"
    for number, raw in enumerate(path.read_text().splitlines(), 1):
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
            continue
        raise AssertionError(f"{path}:{number}: unparsed line: {raw}")
    return sections


def check_ini(errors: list[str]) -> None:
    sections = parse_ini(INI_PATH)
    script_sections = 0
    viewer_sections = 0
    for section, keys in sections.items():
        if section == "runtime":
            for key, value in keys.items():
                if key not in RUNTIME_ALLOWED_KEYS:
                    errors.append(
                        f"igi1vm.ini: [runtime] sets '{key}' = '{value}'")
            continue
        kind = keys.get("kind")
        if kind is not None:
            viewer_sections += 1
            if kind not in RUNTIME_KINDS:
                errors.append(f"igi1vm.ini: [{section}] has unknown kind '{kind}'")
            for key, value in keys.items():
                if key in VIEWER_VALUE_KEYS:
                    errors.append(
                        f"igi1vm.ini: [{section}] sets viewer value '{key}' = '{value}'; "
                        "ship kind-only viewer blocks, not configured values")
                elif key not in VIEWER_ALLOWED_KEYS:
                    errors.append(
                        f"igi1vm.ini: [{section}] has unexpected active key '{key}' = '{value}'")
        else:
            script_sections += 1
            for key, value in keys.items():
                if key not in SCRIPT_ALLOWED_KEYS:
                    errors.append(
                        f"igi1vm.ini: [{section}] has unexpected active key '{key}' = '{value}'")
            if "script" not in keys:
                errors.append(f"igi1vm.ini: [{section}] names no game script")
            elif not keys["script"].startswith("${IGI_GAME_PATH}/"):
                errors.append(
                    f"igi1vm.ini: [{section}] script path '{keys['script']}' "
                    "does not name a real game file")
    for raw in INI_PATH.read_text().splitlines():
        line = raw.strip()
        if not line or line.startswith(";") or line.startswith("#"):
            continue
        lowered = line.lower()
        for token in DEMO_TOKENS:
            if token in lowered:
                errors.append(f"igi1vm.ini: active line carries demo token '{token}': {raw}")
    if script_sections != 12:
        errors.append(
            f"igi1vm.ini: expected 12 real script sections, found {script_sections}")
    if viewer_sections < 1:
        errors.append("igi1vm.ini: no kind-only viewer sections found")


def check_sources(errors: list[str]) -> None:
    if (ROOT / "gui" / "gtk" / "panels_demo.c").exists():
        errors.append("gui/gtk/panels_demo.c: demo application must not ship")
    for pattern in SOURCE_GLOBS:
        for path in ROOT.glob(pattern):
            relative = path.relative_to(ROOT).as_posix()
            if relative in SOURCE_EXCLUDES:
                continue
            text = path.read_text(errors="replace")
            lowered = text.lower()
            for token in BANNED_SOURCE_TOKENS:
                if token in lowered:
                    errors.append(f"{relative}: carries demo/placeholder token '{token}'")
            if "panels_demo" in text:
                errors.append(f"{relative}: references the removed panels_demo program")
            # A viewer value written as a literal default is banned; a value
            # derived from the compiled file (a variable) is what the run is.
            for match in re.finditer(
                    r'write_value\([^;]*?"(health|mag|ammo|asset)"\s*,\s*"', text):
                errors.append(
                    f"{relative}: writes a default '{match.group(1)}' viewer value to the ini")


def main() -> int:
    errors: list[str] = []
    check_ini(errors)
    check_sources(errors)
    if errors:
        for error in errors:
            print(f"FAIL: {error}", file=sys.stderr)
        return 1
    print("no demo values: igi1vm.ini and GUI/CLI sources carry real values only")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
