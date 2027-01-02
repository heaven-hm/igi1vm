"""VM Runtime viewer: the vehicle kind (a level's placed vehicle / 3D object).

A `kind = vehicle` section shows one of the 3D objects a level's OBJECTS.QVM
places — a `Car`, `Heli`, `Plane` or `Train` task — drawn by the game's own
object and vehicle code.  The placement's id, name, position and model key come
from the OBJECTS script (the edited copy in the shadow directory wins); the
vehicle's definition (mass, size, wheels) comes from the vehicle script in
physicsobj/ the game's PhysicsObjLoad parses.

The static checks pin the presentation row, the viewer's dispatch and the
loaders the vehicle module drives.  The exe-gated checks drive the built viewer
against the US retail game folder and read the captured frames back.
"""
from __future__ import annotations

import os
import subprocess
from pathlib import Path

import pytest

from tests.emu import find_igi1_binary, find_retail_exe, verify_retail_sha256
from tests.viewer_image import image_stats, read_image

ROOT = Path(__file__).resolve().parent.parent
PRESENTATION = ROOT / "runtime/src/viewer_presentation.c"
VIEWER = ROOT / "runtime/src/viewer.c"
VEHICLE = ROOT / "runtime/src/viewer_vehicle.c"


def test_the_presentation_table_selects_a_vehicle_kind() -> None:
    text = PRESENTATION.read_text()
    assert '{ .kind = "vehicle", .selection = VIEWER_KIND_VEHICLE' in text
    assert '{ .kind = "object", .selection = VIEWER_KIND_VEHICLE' in text


def test_the_viewer_runs_the_vehicle_module_for_a_vehicle_section() -> None:
    text = VIEWER.read_text()
    assert "VIEWER_KIND_VEHICLE" in text
    assert "viewer_vehicle_start" in text
    assert "viewer_vehicle_frame" in text
    assert "section->asset" in text


def test_the_vehicle_module_runs_the_level_and_reads_the_placement() -> None:
    text = VEHICLE.read_text()
    # The level the placement belongs to is built by the level module: the
    # world, the model containers, PhysicsObjLoad and the OBJECTS script.
    assert "viewer_level_start" in text
    for loader in (
        "Task_FindById",
        "TaskType_GetName",
        "Task_GetName",
        "PhysicsObjType_Find",
        "VirModel_Find",
    ):
        assert f'"{loader}"' in text, f"the vehicle module never calls {loader}"
    assert "model_key" in text, "the placement's model key is never read"
    assert "viewer_scene_camera_move" in text, "the vehicle is never framed"


@pytest.fixture(scope="module")
def vehicle_environment() -> dict[str, str]:
    exe = find_retail_exe()
    verify_retail_sha256(exe)
    env = dict(os.environ)
    env["IGI_DIR"] = str(exe.parent)
    env["IGI_EXE"] = str(exe)
    env["IGI_CONFIG"] = str(ROOT / "tests" / "fixtures" / "empty.ini")
    env.pop("IGI_HEADLESS", None)
    return env


def _run_vehicle(tmp_path: Path, env: dict[str, str], name: str, *, asset: str = "1099",
                 level: int = 1, shadow: Path | None = None,
                 capture: str | None = None, frames: int = 3, timeout: int = 240):
    ini = tmp_path / f"{name}.ini"
    ini.write_text(f"[{name}]\nkind = vehicle\nlevel = {level}\nasset = {asset}\nframes = {frames}\n")
    image = tmp_path / (capture or f"{name}.png")
    args = [str(find_igi1_binary()), env["IGI_DIR"], "--viewer", name, "--ini", str(ini),
            "--frames", str(frames), "--capture", str(image), "--logs"]
    if shadow is not None:
        args += ["--shadow", str(shadow)]
    proc = subprocess.run(args, cwd=tmp_path, env=env, capture_output=True, text=True,
                          timeout=timeout)
    return proc, proc.stdout + proc.stderr, image


def _patched_shadow(tmp_path: Path, relative: str, replacements: list[tuple[bytes, bytes]]) -> Path:
    shadow = tmp_path / "edits"
    target = shadow / relative
    target.parent.mkdir(parents=True, exist_ok=True)
    data = (Path(find_retail_exe()).parent / relative).read_bytes()
    for old, new in replacements:
        assert len(old) == len(new), "a same-length patch keeps the image offsets valid"
        assert old in data, f"{relative} does not hold {old!r}"
        data = data.replace(old, new)
    target.write_bytes(data)
    return shadow


@pytest.mark.retail
def test_the_vehicle_kind_draws_the_placed_vehicle(tmp_path: Path,
                                                    vehicle_environment: dict[str, str]) -> None:
    proc, output, image = _run_vehicle(tmp_path, vehicle_environment, "vehicle", capture="vehicle.png")
    assert proc.returncode == 0, output[-4000:]
    assert "viewer: vehicle placement '1099' placed" in output
    assert "viewer-vehicle: task 1099 type 'Car'" in output
    assert "model '622_01_1'" in output
    assert "viewer-vehicle: vehicle definition '<TRUCK>'" in output
    assert "viewer-vehicle: object" in output
    stats = image_stats(read_image(image))
    assert stats.mean_luminance > 10.0, f"the vehicle capture is nearly black: {stats}"
    assert stats.distinct_colours > 100, f"the vehicle capture is a flat colour: {stats}"


@pytest.mark.retail
def test_an_edited_objects_vehicle_placement_changes_what_is_drawn(
        tmp_path: Path, vehicle_environment: dict[str, str]) -> None:
    stock_proc, stock_output, stock_image = _run_vehicle(tmp_path, vehicle_environment, "stock",
                                                          capture="stock.png")
    assert stock_proc.returncode == 0, stock_output[-4000:]
    stock = read_image(stock_image)

    shadow = _patched_shadow(tmp_path, "MISSIONS/location0/LEVEL1/OBJECTS.QVM",
                             [(b"622_01_1", b"605_01_1")])
    edited_proc, edited_output, edited_image = _run_vehicle(
        tmp_path, vehicle_environment, "edited", shadow=shadow, capture="edited.png")
    assert edited_proc.returncode == 0, edited_output[-4000:]
    assert "viewer-vehicle: task 1099 type 'Car'" in edited_output
    assert "model '605_01_1'" in edited_output, "the edited placement's model key is not read"
    assert "vehicle definition '<TRAINWHEEL>'" in edited_output
    edited = read_image(edited_image)
    assert (stock.width, stock.height) == (edited.width, edited.height)
    assert stock.pixels != edited.pixels, "the edited vehicle placement made no difference to the frame"


@pytest.mark.retail
def test_an_edited_vehicle_script_changes_the_definition_the_viewer_reads(
        tmp_path: Path, vehicle_environment: dict[str, str]) -> None:
    stock_proc, stock_output, _ = _run_vehicle(tmp_path, vehicle_environment, "stock",
                                               frames=1)
    assert stock_proc.returncode == 0, stock_output[-4000:]
    assert "vehicle definition '<TRUCK>'" in stock_output

    shadow = _patched_shadow(tmp_path, "physicsobj/CARS/cutscene_truck/CAR.QVM",
                             [(b"<TRUCK>", b"<TROCK>")])
    edited_proc, edited_output, _ = _run_vehicle(tmp_path, vehicle_environment, "edited",
                                                 shadow=shadow, frames=1)
    assert edited_proc.returncode == 0, edited_output[-4000:]
    assert "viewer-vehicle: vehicle definition '<TROCK>'" in edited_output, (
        "the edited vehicle script is not the definition the viewer reads"
    )
