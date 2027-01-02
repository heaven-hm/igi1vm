"""VM Runtime viewer: the `kind = casing` section shows the casing model the weapon definition names.

Drives the real `igi1` binary with `--viewer casing` against the US retail game
folder and a `kind = casing` section of an igi1vm.ini.  The section resolves a
weapon definition through the game's own `WeaponType_*` natives and draws the
definition's casing model key (`WeaponType.casing`, the model `Gun_FireHandler`
ejects through `GunCasing_New`) with the viewer's model loader and free camera.

Three bounded 2-frame runs are compared: the AK47 definition's own casing key,
the same weapon after a shadow `WEAPONS/AK47/WEAPON.QVM` carries an edited
casing key, and a section that names no weapon but runs with the shadow
directory whose WEAPONS/<name> folder names the definition.  The edited key
must be the model selected and must change the picture.
"""
from __future__ import annotations

import os
import shutil
import subprocess
import sys
from pathlib import Path

import pytest

from tests.emu import find_igi1_binary, verify_retail_sha256
from tests.viewer_image import (
    Image,
    ImageError,
    differing_pixel_fraction,
    image_stats,
    mean_absolute_difference,
    read_image,
)

pytestmark = pytest.mark.retail

ROOT = Path(__file__).resolve().parent.parent
VIEWER_FRAMES = 2
VIEWER_WIDTH = 640
VIEWER_HEIGHT = 480
VIEWER_TIMEOUT_SECONDS = 180

# The AK47 definition's casing key in the US retail WEAPONS/AK47/WEAPON.QVM
# (DefineWeaponType arg after the model key `100_01_1`).
AK47_CASING = "113_01_1"
# A different model in the same container the shadow definition names instead.
EDITED_CASING = "108_01_1"

_ENV_TO_CLEAR = (
    "IGI_HEADLESS",
    "IGI_DIFFTEST",
    "IGI_SRC_NATIVE",
    "IGI_NATIVE",
    "IGI_NATIVE_CHECK",
    "IGI_FAKE_CLOCK",
    "IGI_NO_HOST_INPUT",
    "IGI_SHOT",
    "IGI_TRACE_EVERY",
    "IGI_INPUT",
)

_GAME_DATA_MARKERS = ("MISSIONS", "COMMON", "YMBE.AFP")


def _require_display() -> None:
    if sys.platform.startswith("linux") and not os.environ.get("DISPLAY"):
        pytest.skip("the viewer opens a real window; no DISPLAY on this machine")


def _find_game_dir() -> Path:
    candidates = (os.environ.get("IGI_DIR"), os.environ.get("IGI_PATH"), str(Path.home() / "Downloads" / "IGI"))
    for candidate in candidates:
        if not candidate:
            continue
        folder = Path(candidate)
        has_data = any((folder / marker).exists() for marker in _GAME_DATA_MARKERS)
        if (folder / "IGI.EXE").is_file() and has_data:
            return folder.resolve()
    raise FileNotFoundError("no US retail game folder (IGI.EXE with its data files) was found")


def _copy_game_dir(source: Path, target: Path) -> None:
    if target.exists():
        return
    target.parent.mkdir(parents=True, exist_ok=True)
    if sys.platform == "darwin":
        clone = subprocess.run(["cp", "-c", "-R", str(source), str(target)], capture_output=True)
    else:
        clone = subprocess.run(["cp", "-a", "--reflink=auto", str(source), str(target)], capture_output=True)
    if clone.returncode != 0 or not target.is_dir():
        shutil.copytree(source, target)


def _write_casing_ini(path: Path, weapon: str | None, script: str | None) -> None:
    lines = [
        "[runtime]",
        "active = casing",
        "",
        "[casing]",
        "kind = casing",
        "model_dir = LOCAL:MISSIONS/location0/COMMON/",
        "model_file = location0",
        f"width = {VIEWER_WIDTH}",
        f"height = {VIEWER_HEIGHT}",
    ]
    if weapon is not None:
        lines.append(f"weapon = {weapon}")
    if script is not None:
        lines.append(f"script = {script}")
    path.write_text("\n".join(lines) + "\n")


def _write_shadow_casing_key(game_dir: Path, shadow: Path, edited_key: str) -> None:
    """Stage an edited WEAPONS/AK47/WEAPON.QVM whose casing key is `edited_key`."""
    original = (game_dir / "WEAPONS" / "AK47" / "WEAPON.QVM").read_bytes()
    assert AK47_CASING.encode() in original, "the retail AK47 definition does not carry the casing key"
    edited = original.replace(AK47_CASING.encode(), edited_key.encode())
    target = shadow / "WEAPONS" / "AK47" / "WEAPON.QVM"
    target.parent.mkdir(parents=True, exist_ok=True)
    target.write_bytes(edited)


def _run_casing_viewer(
    igi1: Path,
    game_dir: Path,
    scratch: Path,
    name: str,
    weapon: str | None,
    script: str | None = None,
    shadow: Path | None = None,
) -> dict:
    ini = scratch / f"{name}.ini"
    _write_casing_ini(ini, weapon, script)
    capture = scratch / f"{name}.png"
    env = dict(os.environ)
    for key in list(env):
        if key in _ENV_TO_CLEAR or key.startswith("IGI_LOG_"):
            env.pop(key, None)
    env.update(
        {
            "IGI_EXE": str(game_dir / "IGI.EXE"),
            "IGI_DIR": str(game_dir),
            "IGI_CONFIG": str(Path(__file__).resolve().parent / "fixtures" / "empty.ini"),
        }
    )
    command = [
        str(igi1),
        str(game_dir),
        "--viewer",
        "casing",
        "--ini",
        str(ini),
        "--frames",
        str(VIEWER_FRAMES),
        "--capture",
        str(capture),
    ]
    if shadow is not None:
        command += ["--shadow", str(shadow)]
    completed = subprocess.run(
        command,
        cwd=scratch,
        env=env,
        capture_output=True,
        text=True,
        errors="replace",
        timeout=VIEWER_TIMEOUT_SECONDS,
    )
    return {
        "command": command,
        "returncode": completed.returncode,
        "output": (completed.stdout or "") + (completed.stderr or ""),
        "capture": capture,
    }


@pytest.fixture(scope="session")
def casing_runs(tmp_path_factory: pytest.TempPathFactory) -> dict:
    _require_display()
    try:
        igi1 = find_igi1_binary()
        game_source = _find_game_dir()
    except (FileNotFoundError, RuntimeError) as exc:
        pytest.skip(f"the casing viewer needs the built igi1 and the retail game folder: {exc}")
    verify_retail_sha256(game_source / "IGI.EXE")

    scratch = tmp_path_factory.mktemp("viewer-casing")
    game_dir = scratch / "IGI"
    _copy_game_dir(game_source, game_dir)
    shadow = scratch / "IGI-edits"
    _write_shadow_casing_key(game_dir, shadow, EDITED_CASING)
    return {
        "definition": _run_casing_viewer(igi1, game_dir, scratch, "casing-definition", weapon="5"),
        "edited": _run_casing_viewer(igi1, game_dir, scratch, "casing-edited", weapon="5", shadow=shadow),
        "folder": _run_casing_viewer(
            igi1, game_dir, scratch, "casing-folder", weapon=None, shadow=shadow,
        ),
    }


def _frame(run: dict) -> Image:
    capture: Path = run["capture"]
    assert capture.is_file(), (
        f"the viewer produced no capture file at {capture}\n"
        f"command: {' '.join(run['command'])}\noutput tail:\n{run['output'][-4000:]}"
    )
    try:
        return read_image(capture)
    except ImageError as exc:
        pytest.fail(f"capture is not a valid image: {exc}")


def test_the_casing_section_selects_the_definitions_casing_model(casing_runs: dict) -> None:
    run = casing_runs["definition"]
    output = run["output"]
    assert run["returncode"] == 0, output[-4000:]
    assert f"viewer: done ({VIEWER_FRAMES} frames)" in output, output[-4000:]
    assert (
        f"viewer-casing: weapon 5 'AKM' (WEAPON_ID_AK47) casing model '{AK47_CASING}'" in output
    ), "the weapon definition's casing key did not resolve\noutput tail:\n" + output[-4000:]
    assert f"viewer: casing model '{AK47_CASING}' loaded" in output, output[-4000:]


def test_an_edited_casing_key_changes_the_selected_model(casing_runs: dict) -> None:
    run = casing_runs["edited"]
    output = run["output"]
    assert run["returncode"] == 0, output[-4000:]
    assert (
        f"viewer-casing: weapon 5 'AKM' (WEAPON_ID_AK47) casing model '{EDITED_CASING}'" in output
    ), "the shadowed weapon definition's casing key was not selected\noutput tail:\n" + output[-4000:]
    assert f"viewer: casing model '{EDITED_CASING}' loaded" in output, output[-4000:]
    assert f"viewer: casing model '{AK47_CASING}'" not in output, (
        "the shadowed casing key did not replace the definition's casing model"
    )


def test_the_shadow_weapon_folder_names_the_weapon_when_the_section_does_not(casing_runs: dict) -> None:
    run = casing_runs["folder"]
    output = run["output"]
    assert run["returncode"] == 0, output[-4000:]
    assert (
        f"viewer-casing: weapon 5 'AKM' (WEAPON_ID_AK47) casing model '{EDITED_CASING}'" in output
    ), "the shadow WEAPONS/<name> folder did not name its definition\noutput tail:\n" + output[-4000:]


def test_the_casing_model_is_drawn_and_the_edit_changes_the_picture(casing_runs: dict) -> None:
    definition = _frame(casing_runs["definition"])
    edited = _frame(casing_runs["edited"])
    stats = image_stats(definition)
    assert (stats.width, stats.height) == (VIEWER_WIDTH, VIEWER_HEIGHT)
    assert stats.distinct_colours >= 16, f"the casing capture is flat: {stats.distinct_colours} colours"
    difference = mean_absolute_difference(definition, edited)
    differing = differing_pixel_fraction(definition, edited, 24)
    assert difference > 0.05 or differing > 0.001, (
        "the edited casing key selected the same picture as the definition's key "
        f"(mean difference {difference:.3f}, differing share {differing:.4f})"
    )
