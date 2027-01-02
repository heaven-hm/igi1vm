"""VM Runtime viewer: the level kind (geometry + the OBJECTS script's places).

A `kind = level` section shows a mission's level geometry — the terrain and the
level's model containers — and the objects the mission's OBJECTS script places
on it.  The script the section names (the file the person selected or edited,
resolved through the game's file layer so the shadow directory's copy wins) is
the one the game's script VM runs: the stock file is never loaded in its place.

The static checks pin the presentation row, the viewer's dispatch and the
loaders the level module drives.  The exe-gated checks drive the built viewer
against the US retail game folder and read the captured frames back.
"""
from __future__ import annotations

import os
import struct
import subprocess
from pathlib import Path

import pytest

from tests.emu import find_igi1_binary, find_retail_exe, verify_retail_sha256
from tests.viewer_image import image_stats, read_image

ROOT = Path(__file__).resolve().parent.parent
PRESENTATION = ROOT / "runtime/src/viewer_presentation.c"
VIEWER = ROOT / "runtime/src/viewer.c"
LEVEL = ROOT / "runtime/src/viewer_level.c"


def _qvm_image() -> bytes:
    """A minimal valid LOOP 8.5 image: PUSH1; POP; BRK (a script that places nothing)."""
    code = bytes([0x10, 0x12, 0x00])
    header = bytearray(60)
    header[0:4] = b"LOOP"
    struct.pack_into("<II", header, 4, 8, 5)
    struct.pack_into("<I", header, 0x0C, 60)  # identifier table: empty
    struct.pack_into("<I", header, 0x10, 60)  # identifier values: empty
    struct.pack_into("<I", header, 0x1C, 60)  # string table: empty
    struct.pack_into("<I", header, 0x20, 60)  # string values: empty
    struct.pack_into("<I", header, 0x2C, 60)  # code starts right after the header
    struct.pack_into("<I", header, 0x30, len(code))
    return bytes(header) + code


def test_the_presentation_table_selects_a_level_kind() -> None:
    text = PRESENTATION.read_text()
    assert '{ .kind = "level", .selection = VIEWER_KIND_LEVEL' in text


def test_the_viewer_runs_the_level_module_for_a_level_section() -> None:
    text = VIEWER.read_text()
    assert "VIEWER_KIND_LEVEL" in text
    assert "viewer_level_start" in text
    assert "viewer_level_frame" in text


def test_the_level_module_drives_the_game_loaders_and_the_sections_script() -> None:
    text = LEVEL.read_text()
    for loader in (
        "World_LoadTextures",
        "Terrain_Load",
        "ModelFile_Load",
        "Level_SetModels",
        "DynCube_BuildMasks",
        "Level_New",
        "Level_Load",
    ):
        assert f'"{loader}"' in text, f"the level module never calls {loader}"
    # The section's script key is the script the level runs; the mission's own
    # OBJECTS.QVM is only the fallback when the section names none.
    assert "config->script" in text
    assert "OBJECTS.QVM" in text


@pytest.fixture(scope="module")
def level_environment() -> dict[str, str]:
    exe = find_retail_exe()
    verify_retail_sha256(exe)
    env = dict(os.environ)
    env["IGI_DIR"] = str(exe.parent)
    env["IGI_EXE"] = str(exe)
    env["IGI_CONFIG"] = str(ROOT / "tests" / "fixtures" / "empty.ini")
    env.pop("IGI_HEADLESS", None)
    return env


def _run_level(tmp_path: Path, env: dict[str, str], name: str, shadow: Path | None = None,
               capture: str | None = None, frames: int = 3, timeout: int = 240):
    ini = tmp_path / f"{name}.ini"
    ini.write_text(f"[{name}]\nkind = level\nlevel = 1\nframes = {frames}\n")
    image = tmp_path / (capture or f"{name}.png")
    args = [str(find_igi1_binary()), env["IGI_DIR"], "--viewer", name, "--ini", str(ini),
            "--frames", str(frames), "--capture", str(image), "--logs"]
    if shadow is not None:
        args += ["--shadow", str(shadow)]
    proc = subprocess.run(args, cwd=tmp_path, env=env, capture_output=True, text=True,
                          timeout=timeout)
    return proc, proc.stdout + proc.stderr, image


@pytest.mark.retail
def test_the_level_kind_renders_the_level_and_the_places_it_makes(tmp_path: Path,
                                                                  level_environment: dict[str, str]) -> None:
    proc, output, image = _run_level(tmp_path, level_environment, "level", capture="level.png")
    assert proc.returncode == 0, output[-4000:]
    assert "viewer: level loaded" in output
    assert "viewer-level: level 1 ready" in output
    # The OBJECTS script ran and its task create handlers registered the places.
    line = next((line for line in output.splitlines() if "script placed" in line), "")
    assert line, output[-4000:]
    placed = int(line.rsplit(" ", 2)[-2])
    assert placed > 100, f"the OBJECTS script placed only {placed} tasks"
    stats = image_stats(read_image(image))
    assert stats.mean_luminance > 10.0, f"the level capture is nearly black: {stats}"
    assert stats.distinct_colours > 100, f"the level capture is a flat colour: {stats}"


@pytest.mark.retail
def test_the_shadow_edited_objects_script_is_the_one_the_level_runs(
        tmp_path: Path, level_environment: dict[str, str]) -> None:
    stock_proc, stock_output, stock_image = _run_level(tmp_path, level_environment, "stock",
                                                       capture="stock.png")
    assert stock_proc.returncode == 0, stock_output[-4000:]
    stock = read_image(stock_image)

    shadow = tmp_path / "edits"
    target = shadow / "MISSIONS" / "location0" / "LEVEL1" / "OBJECTS.QVM"
    target.parent.mkdir(parents=True)
    target.write_bytes(_qvm_image())
    edited_proc, edited_output, edited_image = _run_level(tmp_path, level_environment, "edited",
                                                        shadow=shadow, capture="edited.png")
    assert edited_proc.returncode == 0, edited_output[-4000:]
    assert "shadow: missions/location0/level1/OBJECTS.qvm" in edited_output
    line = next((line for line in edited_output.splitlines() if "script placed" in line), "")
    assert line, edited_output[-4000:]
    placed = int(line.rsplit(" ", 2)[-2])
    assert placed < 100, f"the no-op shadow script should place no level objects, it placed {placed}"
    edited = read_image(edited_image)
    assert (stock.width, stock.height) == (edited.width, edited.height)
    assert stock.pixels != edited.pixels, "the edited shadow script made no difference to the frame"
