"""The `kind = casing` viewer section: the casing model the definition names.

Portable checks only: no retail executable and no built viewer here.  They pin
what the portable CI leg can see -- the shipped `igi1vm.ini` carries the
section, the presentation table selects a 3D view for it, and the casing module
resolves the weapon definition through the game's own `WeaponType_*` natives
and reads the definition's `casing` model key (`WeaponType.casing`, the
DefineWeaponType arg after `modelKey`) rather than a value of its own.  The
picture itself is verified against the retail game by `tests/test_viewer_casing.py`.
"""
from __future__ import annotations

from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

CASING_SOURCE = ROOT / "runtime/src/viewer_casing.c"
WEAPON_SOURCE = ROOT / "runtime/src/viewer_weapon.c"
VIEWER_SOURCE = ROOT / "runtime/src/viewer.c"
TABLE_SOURCE = ROOT / "runtime/src/viewer_presentation.c"


def _ini_section(text: str, name: str) -> dict[str, str]:
    values: dict[str, str] = {}
    inside = False
    for raw_line in text.splitlines():
        line = raw_line.split(";", 1)[0].strip()
        if not line:
            continue
        if line.startswith("["):
            inside = line.strip("[]").strip() == name
            continue
        if inside and "=" in line:
            key, value = line.split("=", 1)
            values[key.strip()] = value.strip()
    return values


def test_the_shipped_ini_has_a_casing_section_with_no_demo_value() -> None:
    section = _ini_section((ROOT / "igi1vm.ini").read_text(), "casing")
    assert section.get("kind") == "casing", f"igi1vm.ini has no kind = casing section: {section}"
    for key in ("weapon", "asset", "model_file", "model_dir"):
        assert key not in section, (
            f"the shipped [casing] section carries a demo value '{key} = {section.get(key)}': "
            "the definition names the casing model, not the section"
        )


def test_the_casing_kind_selects_a_3d_view_of_the_definition_model() -> None:
    source = TABLE_SOURCE.read_text()
    body = source.split("g_viewer_presentations[] = {", 1)[1].split("};", 1)[0]
    rows = [row for row in body.split("{ .kind =") if row.strip()]
    casing = [row for row in rows if row.strip().startswith('"casing"')]
    assert len(casing) == 1, "the presentation table has no casing row"
    row = casing[0]
    for flag, expected in (
        (".shows_scene =", "1"),
        (".free_camera =", "1"),
        (".shows_casing =", "1"),
        (".shows_hud =", "0"),
        (".player_view =", "0"),
    ):
        assert f"{flag} {expected}" in row, f"casing row: expected {flag} {expected} in {row}"
    assert source.count(".shows_casing = 1") == 1, "only the casing row may select the casing view"


def test_the_viewer_reads_the_casing_weapon_from_the_section() -> None:
    viewer = VIEWER_SOURCE.read_text()
    assert "g_viewer.presentation->shows_casing" in viewer, (
        "the viewer does not recognise the casing presentation"
    )
    assert "section->weapon" in viewer, "the casing section's weapon key does not reach the viewer"
    assert "viewer_casing_resolve()" in viewer, "the viewer does not resolve the casing through the weapon definition"
    assert "viewer_model_init(casing_model)" in viewer, (
        "the casing view must load the model the definition names, not the section's asset"
    )


def test_the_casing_module_reads_the_definition_casing_key() -> None:
    source = CASING_SOURCE.read_text()
    assert "viewer_weapon_load_all()" in source, "the casing module does not load the weapon definitions"
    assert "viewer_weapon_find(" in source, "the casing module does not resolve the section's weapon"
    assert "viewer_weapon_from_folder(" in source, (
        "the casing module does not resolve the WEAPONS/<name> file being run"
    )
    assert "type->casing" in source, "the casing module does not read the definition's casing model key"
    assert "modelKey" not in source, "the casing module reads the weapon model key instead of the casing key"
    assert "shows_casing" in source, "the casing module does not gate on the casing presentation"
    assert "casing model" in source, "the casing view does not log the casing key it selected"


def test_the_shared_weapon_resolution_uses_the_game_weapon_definitions() -> None:
    source = WEAPON_SOURCE.read_text()
    for native in ("WeaponType_LoadAll", "WeaponType_Find", "WeaponType_FindByKey", "WeaponType_GetCount", "WeaponType_Get"):
        assert native in source, f"the weapon resolution does not call the game's {native}"
    assert "WEAPON_ID_%s" in source, "an absent weapon must resolve from the WEAPONS/<name> file being run"


def test_the_casing_module_has_no_raw_guest_memory_pokes() -> None:
    source = CASING_SOURCE.read_text()
    for banned in ("memcpy(g_mem", "_guest_u32", "WR32(", "WR64(", "RD32(", "RD64("):
        assert banned not in source, f"raw guest-memory poke in the casing module: {banned}"
    assert "igi_ptr((uintptr_t)0x" not in source, "hard-coded guest address in the casing module"
