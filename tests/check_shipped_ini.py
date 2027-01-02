#!/usr/bin/env python3
"""The shipped `igi1vm.ini` carries no demo or example game values.

Every value in a Game Runtime section comes from the game's own data or from
the file being run; a section that names no value resolves it from the game
rather than from a placeholder in the ini.  This check fails when a shipped
section grows back a demo health, weapon, ammo, mag, asset, model or message
value, or when a playable (`kind = game`) section carries a frames/seconds
viewer budget.
"""
from __future__ import annotations

import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
INI = ROOT / "igi1vm.ini"

# Game content a shipped section must resolve from the game or the file being
# run; none of these belongs in the shipped file as an example value.
DEMO_KEYS = (
    "health",
    "weapon",
    "ammo",
    "mag",
    "asset",
    "model",
    "model_dir",
    "model_file",
    "view",
    "anim",
    "sound",
    "message",
)


def parse_ini(path: Path) -> dict[str, dict[str, str]]:
    sections: dict[str, dict[str, str]] = {}
    current: dict[str, str] | None = None
    for raw_line in path.read_text().splitlines():
        line = raw_line.split(";", 1)[0].strip()
        if not line:
            continue
        if line.startswith("[") and "]" in line:
            current = sections.setdefault(line[1:line.index("]")].strip(), {})
            continue
        if current is not None and "=" in line:
            key, value = line.split("=", 1)
            current[key.strip()] = value.strip()
    return sections


def main() -> int:
    failures: list[str] = []
    sections = parse_ini(INI)
    for name, section in sections.items():
        kind = section.get("kind")
        if kind is None:
            continue
        for key in DEMO_KEYS:
            if key in section:
                failures.append(f"[{name}] carries the demo value '{key} = {section[key]}'")
        if kind == "game":
            for key in ("frames", "seconds"):
                if section.get(key) not in (None, "0"):
                    failures.append(
                        f"[{name}] is playable (kind = game) but carries a viewer budget '{key} = {section[key]}'"
                    )
    if failures:
        print("shipped ini check: FAIL")
        for line in failures:
            print(f"  {line}")
        return 1
    print(f"shipped ini check: PASS ({len(sections)} sections, no demo game values)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
