"""The `kind = weapon` viewer section and the weapon-in-hand wiring (portable checks).

No retail executable and no built viewer here: these pin what the portable CI
leg can see -- the shipped `igi1vm.ini` carries the section, the presentation
table selects it, the weapon module resolves the weapon definition through the
game's own weapon definitions and attaches the weapon's model to the human's
weapon bone through the game's own attachment natives rather than hand-placing
the mesh or poking guest memory.  The picture itself is verified against the
retail game by `tests/test_viewer_weapon.py`.
"""
from __future__ import annotations

from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

WEAPON_KEYS = ("kind", "weapon", "view")
WEAPON_NATIVES = (
    "WeaponType_LoadAll",
    "WeaponType_Find",
    "WeaponType_FindByKey",
    "VirModel_Add",
    "ModelFile_Load",
    "VirModel_Find",
    "BoneDynCubeObj_GetType",
    "BoneDynCubeObj_Init_004D9620",
    "BoneDynCubeObj_SetModel",
    "Human_PlayAnim",
    "BoneObj_Update",
    "Human_GetWeaponBoneHandler",
    "RigidDynCubeObj_GetType",
    "RigidDynCubeObj_Init",
    "DynCube_ListAdd",
    "Human_GetEyePos",
)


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


def test_the_shipped_ini_has_a_weapon_section_with_no_demo_values() -> None:
    section = _ini_section((ROOT / "igi1vm.ini").read_text(), "weapon")
    assert section.get("kind") == "weapon", f"igi1vm.ini has no kind = weapon section: {section}"
    for key in WEAPON_KEYS[1:]:
        assert key not in section, (
            f"the shipped [weapon] section carries a demo value '{key} = {section.get(key)}': "
            "a section that names no value must resolve it from the game or the file being run"
        )


def test_the_weapon_kind_is_in_the_presentation_table() -> None:
    presentations = (ROOT / "runtime/src/viewer_presentation.c").read_text()
    assert '.kind = "weapon"' in presentations and "VIEWER_KIND_WEAPON" in presentations, (
        "the presentation table has no weapon row"
    )
    header = (ROOT / "runtime/include/viewer_presentation.h").read_text()
    assert "shows_weapon" in header, "the presentation has no weapon flag"
    viewer = (ROOT / "runtime/src/viewer.c").read_text()
    assert "g_viewer.presentation->shows_weapon" in viewer
    assert "viewer_weapon_model_start();" in viewer
    assert "viewer_weapon_model_frame();" in viewer


def test_the_weapon_module_uses_the_game_weapon_and_attachment_natives() -> None:
    source = (ROOT / "runtime/src/viewer_weapon.c").read_text()
    for native in WEAPON_NATIVES:
        assert native in source, f"the weapon module does not call the game's {native}"
    assert ("section->weapon" in source or "config->weapon" in source), "the section's weapon key is not read"
    assert "section->human_view" in source, "the section's view key is not read"
    assert "modelKey" in source, "the weapon definition's model key is not used"
    assert "human->matrix" in source or "weapon->matrix" in source, (
        "the weapon is not placed at the bone's transform"
    )
    assert "WEAPON_ID_%s" in source, (
        "a weapon named only by the file being run must resolve from WEAPONS/<name>"
    )


def test_the_weapon_module_has_no_raw_guest_memory_pokes() -> None:
    source = (ROOT / "runtime/src/viewer_weapon.c").read_text()
    for banned in ("memcpy(g_mem", "_guest_u32", "WR32(", "WR64(", "RD32(", "RD64("):
        assert banned not in source, f"raw guest-memory poke in the weapon module: {banned}"
    assert "igi_ptr((uintptr_t)0x" not in source, "hard-coded guest address in the weapon module"
