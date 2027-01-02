#!/usr/bin/env python3
"""Guard against demo/placeholder values shipping in the VM configuration or
deciding a run by default.

The shipped igi1vm.ini must carry only real configuration: the QVM toolchain's
script sections.  A viewer block (kind/asset/weapon/health/...) is an example
for a person reading the file and must stay commented out.  The GUI and CLI
sources must not hardcode demo assets, demo paths, or default HUD values.
"""
from __future__ import annotations

import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
INI_PATH = ROOT / "igi1vm.ini"

# Keys a viewer block uses to decide what a run shows.  None of these may be
# active in the shipped configuration.
VIEWER_KEYS = {
    "active", "kind", "asset", "model", "weapon", "ammo", "mag", "health",
    "view", "anim", "model_dir", "model_file", "capture", "capture_file",
    "width", "height", "frames", "seconds", "level", "mission",
    "shadow", "shadow_dir",
}
ALLOWED_KEYS = {"mode", "script", "description", "game_path"}

DEMO_TOKENS = [
    "mapcomputer", "demo.qvm", "hello", "demo", "placeholder",
    "health = 55", "weapon = 5", "mag = 120",
]

SOURCE_GLOBS = ["gui/**/*.c", "gui/**/*.cp", "gui/**/*.hp", "gui/**/*.h",
                "src/*.c", "include/*.h", "shim/*.c", "tools/*.py"]
SOURCE_EXCLUDES = {
    "gui/gtk/panel_opcodes.c",  # gtk search entry placeholder text is UI copy
    "gui/gtk/gtk_window.c",     # gtk find/replace entry placeholder text is UI copy
    "gui/gtk/gtk_document.c",   # binary sniff sample name in code logic
    "gui/gtk/panel_explorer.c", # gtk list box placeholder widget
    "gui/gtk/screen_panel.c",   # UI placeholder label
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
    for section, keys in sections.items():
        for key, value in keys.items():
            if key in VIEWER_KEYS:
                errors.append(
                    f"igi1vm.ini: [{section}] sets viewer key '{key}' = '{value}'; "
                    "ship viewer blocks commented out, not configured")
            elif key not in ALLOWED_KEYS:
                errors.append(
                    f"igi1vm.ini: [{section}] has unexpected active key '{key}' = '{value}'")
        if section != "runtime" and "script" in keys:
            if not keys["script"].startswith("${IGI_GAME_PATH}/"):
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
    if "runtime" not in sections:
        errors.append("igi1vm.ini: missing [runtime] section")
    if len(sections) != 13:
        errors.append(
            f"igi1vm.ini: expected runtime plus 12 real script sections, found {len(sections)}")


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
            for match in re.finditer(
                    r'write_value\([^;]*?"(health|mag|ammo|asset)"', text):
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
