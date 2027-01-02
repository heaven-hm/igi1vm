"""VM Runtime viewer: a `kind = weapon` section shows the edited weapon in hand
and plays its own sounds.

Drives the real `igi1` binary with `--viewer <section>` against the US retail
game folder.  The section names a weapon definition (`weapon = <id or model
key>`) and the view (`first` or `third`); the viewer resolves the definition
through the game's own weapons, loads the definition's model key through the
game's own model loader and attaches it to the human's weapon bone with the
game's own `Human_GetWeaponBoneHandler` code (third-person: the human body
with the weapon in hand; first-person: the view model and the weapon), and it
plays the two sound names the definition carries, `sound` (fire / sustained
loop) and `sound2` (end / release) — `ak47_loop` and `ak47_loop_e` for the
AK47 — through the game's own sound path (`Sound_Find`, `Sound_PlayName`, and
the controller advanced every frame).  A shadow directory holding an edited
`WEAPONS/AK47/WEAPON.QVM` is the definition the run reads, so the edited
model key and sound names are the ones shown and played.

The viewer opens the game's own window, so the test runs only where a display
is reachable and only in the exe-gated suite.
"""
from __future__ import annotations

import os
import shutil
import subprocess
import sys
from pathlib import Path

import pytest

from tests.emu import find_igi1_binary, find_retail_exe, verify_retail_sha256
from tests.viewer_image import (
    Image,
    ImageError,
    differing_pixel_fraction,
    image_stats,
    mean_absolute_difference,
    read_image,
)

pytestmark = pytest.mark.retail

AK47_SOUNDS = ("ak47_loop", "ak47_loop_e")
M16_SOUNDS = ("m16_loop", "m16_loop_e")
EDITED_SOUNDS = ("gate_loop", "colt_shot_1")   # same lengths, both defined in SOUNDS.QSC


def _section(tmp_path: Path, name: str, body: str) -> Path:
    tmp_path.mkdir(parents=True, exist_ok=True)
    ini = tmp_path / "viewer.ini"
    ini.write_text(f"[{name}]\n{body}\n")
    return ini


def _run_section(tmp_path: Path, section: str, body: str, frames: int = 30,
                 shadow: Path | None = None) -> subprocess.CompletedProcess:
    igi1 = find_igi1_binary()
    exe = find_retail_exe()
    verify_retail_sha256(exe)
    game_dir = exe.parent
    if not (game_dir / "COMMON").is_dir():
        game_dir = Path.home() / "Downloads" / "IGI"
    env = dict(os.environ)
    env["IGI_DIR"] = str(game_dir)
    env["IGI_EXE"] = str(game_dir / "IGI.EXE")
    env["IGI_CONFIG"] = str(Path(__file__).resolve().parent / "fixtures" / "empty.ini")
    env.pop("IGI_HEADLESS", None)
    ini = _section(tmp_path, section, body)
    command = [str(igi1), str(game_dir), "--viewer", section, "--ini", str(ini),
               "--frames", str(frames)]
    if shadow is not None:
        command += ["--shadow", str(shadow)]
    return subprocess.run(
        command, env=env, cwd=str(tmp_path), capture_output=True, text=True, timeout=180,
    )


def _sound_line(stdout: str, role: str, sound_name: str, tail: str) -> str:
    for line in stdout.splitlines():
        if f"{role} '{sound_name}'" in line and tail in line:
            return line
    raise AssertionError(f"no '{role}' line for {sound_name} with '{tail}':\n{stdout[-3000:]}")


def _weapon_matches(stdout: str, weapon_id: int, fire: str, end: str) -> None:
    assert (
        f"weapon {weapon_id} " in stdout and f"fire/loop sound '{fire}', end sound '{end}'" in stdout
    ), stdout[-3000:]
    for role, name in (("weapon fire/loop sound", fire), ("weapon end sound", end)):
        loaded = _sound_line(stdout, role, name, "loaded sound")
        assert loaded.rsplit("loaded sound ", 1)[1].strip() != "00000000", loaded
        play = _sound_line(stdout, role, name, "play request")
        requested = play.rsplit("play request -> ", 1)[1].strip()
        assert requested.isdigit() and int(requested) != 0, play


def test_weapon_section_plays_the_weapons_fire_loop_and_end_sounds(tmp_path: Path) -> None:
    result = _run_section(tmp_path, "ak47", "kind = weapon\nweapon = 5")
    output = result.stdout + result.stderr
    assert result.returncode == 0, output[-3000:]
    assert "kind weapon -> weapon in hand view |" in output, output[-3000:]
    assert "| shows weapon '5' view third |" in output, output[-3000:]
    # The weapon kind shows the held weapon and plays its sounds; no HUD, no capture.
    assert "viewer: model '" not in output, output[-3000:]
    assert "viewer-hud:" not in output, output[-3000:]
    assert "viewer: capture" not in output, output[-3000:]
    assert not (tmp_path / "frame.bmp").exists(), "a weapon section wrote a capture frame"
    _weapon_matches(result.stdout, 5, *AK47_SOUNDS)
    assert "viewer: done (30 frames)" in output, output[-3000:]


def test_a_different_weapon_plays_its_own_sounds(tmp_path: Path) -> None:
    result = _run_section(tmp_path / "m16", "m16", "kind = weapon\nweapon = 4")
    output = result.stdout + result.stderr
    assert result.returncode == 0, output[-3000:]
    _weapon_matches(result.stdout, 4, *M16_SOUNDS)
    assert "weapon fire/loop sound 'ak47_loop'" not in output, output[-3000:]


def test_a_short_run_still_plays_the_end_sound(tmp_path: Path) -> None:
    result = _run_section(tmp_path, "ak47", "kind = weapon\nweapon = 5", frames=3)
    output = result.stdout + result.stderr
    assert result.returncode == 0, output[-3000:]
    _weapon_matches(result.stdout, 5, *AK47_SOUNDS)


def _shadow_edited_ak47(tmp_path: Path) -> Path:
    """A shadow directory holding the AK47 weapon image with edited sound names.

    The QVM's identifier table holds the sound names as text; replacing them in
    place (same length) is an edit of the image the weapon loader reads.
    """
    exe = find_retail_exe()
    verify_retail_sha256(exe)
    game_dir = exe.parent if (exe.parent / "COMMON").is_dir() else Path.home() / "Downloads" / "IGI"
    edited = (game_dir / "WEAPONS" / "AK47" / "WEAPON.QVM").read_bytes()
    # Longest first: "ak47_loop_e" contains "ak47_loop".
    pairs = sorted(zip(AK47_SOUNDS, EDITED_SOUNDS), key=lambda pair: len(pair[0]), reverse=True)
    for old_name, new_name in pairs:
        assert old_name.encode() in edited, f"{old_name} is not in the weapon image"
        edited = edited.replace(old_name.encode(), new_name.encode())
    shadow = tmp_path / "shadow"
    script = shadow / "WEAPONS" / "AK47" / "WEAPON.QVM"
    script.parent.mkdir(parents=True)
    script.write_bytes(edited)
    return shadow


def test_a_shadow_edited_weapon_script_plays_its_edited_sound_names(tmp_path: Path) -> None:
    shadow = _shadow_edited_ak47(tmp_path)
    result = _run_section(tmp_path, "ak47", "kind = weapon\nweapon = 5", shadow=shadow)
    output = result.stdout + result.stderr
    assert result.returncode == 0, output[-3000:]
    _weapon_matches(result.stdout, 5, *EDITED_SOUNDS)
    assert f"weapon fire/loop sound '{AK47_SOUNDS[0]}'" not in output, output[-3000:]
    assert f"weapon end sound '{AK47_SOUNDS[1]}'" not in output, output[-3000:]


def test_a_section_that_names_no_weapon_takes_the_shadow_weapon_script(tmp_path: Path) -> None:
    shadow = _shadow_edited_ak47(tmp_path)
    result = _run_section(tmp_path, "byname", "kind = weapon", shadow=shadow)
    output = result.stdout + result.stderr
    assert result.returncode == 0, output[-3000:]
    _weapon_matches(result.stdout, 5, *EDITED_SOUNDS)


ROOT = Path(__file__).resolve().parent.parent
VIEWER_FRAMES = 3
VIEWER_WIDTH = 640
VIEWER_HEIGHT = 480
VIEWER_TIMEOUT_SECONDS = 240

WEAPON_ID = "5"
WEAPON_NAME = "WEAPON_ID_AK47"
WEAPON_MODEL = "100_01_1"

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


def _write_weapon_ini(path: Path, weapon: str, view: str) -> None:
    path.write_text(
        "[runtime]\n"
        "active = weapon\n\n"
        "[weapon]\n"
        "kind = weapon\n"
        f"weapon = {weapon}\n"
        f"view = {view}\n"
        f"width = {VIEWER_WIDTH}\n"
        f"height = {VIEWER_HEIGHT}\n"
    )


def _run_weapon_viewer(igi1: Path, game_dir: Path, scratch: Path, name: str, weapon: str, view: str) -> dict:
    ini = scratch / f"{name}.ini"
    _write_weapon_ini(ini, weapon, view)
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
        "weapon",
        "--ini",
        str(ini),
        "--frames",
        str(VIEWER_FRAMES),
        "--capture",
        str(capture),
    ]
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
def weapon_runs(tmp_path_factory: pytest.TempPathFactory) -> dict:
    """Run the weapon viewer in both views for one weapon definition."""
    _require_display()
    try:
        igi1 = find_igi1_binary()
        game_source = _find_game_dir()
    except (FileNotFoundError, RuntimeError) as exc:
        pytest.skip(f"the weapon viewer needs the built igi1 and the retail game folder: {exc}")
    verify_retail_sha256(game_source / "IGI.EXE")

    scratch = tmp_path_factory.mktemp("viewer-weapon")
    game_dir = scratch / "IGI"
    _copy_game_dir(game_source, game_dir)
    return {
        "third": _run_weapon_viewer(igi1, game_dir, scratch, "weapon-third", WEAPON_ID, "third"),
        "first": _run_weapon_viewer(igi1, game_dir, scratch, "weapon-first", WEAPON_ID, "first"),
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


def test_weapon_section_attaches_the_weapon_model_to_the_human_bone(weapon_runs: dict) -> None:
    run = weapon_runs["third"]
    output = run["output"]
    assert run["returncode"] == 0, output[-4000:]
    assert f"viewer-weapon: weapon id {WEAPON_ID} '{WEAPON_NAME}'" in output, output[-4000:]
    assert f"viewer-weapon: weapon model '{WEAPON_MODEL}'" in output, output[-4000:]
    assert "viewer-weapon: view third person" in output, output[-4000:]
    assert "viewer-weapon: object " in output and "weapon object " in output, output[-4000:]
    assert f"viewer: done ({VIEWER_FRAMES} frames)" in output, output[-4000:]
    assert "viewer: weapon loaded" in output, output[-4000:]


def test_weapon_views_draw_the_weapon_in_hand(weapon_runs: dict) -> None:
    third = _frame(weapon_runs["third"])
    first = _frame(weapon_runs["first"])
    for frame in (third, first):
        stats = image_stats(frame)
        assert (stats.width, stats.height) == (VIEWER_WIDTH, VIEWER_HEIGHT)
        assert stats.distinct_colours >= 16, f"the captured frame is flat: {stats.distinct_colours} colours"
    difference = mean_absolute_difference(third, first)
    differing = differing_pixel_fraction(third, first, 24)
    assert difference > 0.05 or differing > 0.001, (
        "the first-person view rendered the same frame as the third-person view "
        f"(mean difference {difference:.3f}, differing share {differing:.4f})"
    )
