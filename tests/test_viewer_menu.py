"""VM Runtime viewer: a `kind = menu` section draws the game's own menu screen.

The section's `script` is a menu script (`LOCAL:menusystem/ingamemenu.qsc`, the
in-game menu, or `LOCAL:menusystem/mainmenu.qsc`). The viewer builds the screen
the way the game does — `MenuManager_New` loads and runs the script, which
creates the MenuManager and its MenuScreens — then drives the game's menu run
handler and draw pass each frame. Only the menu is drawn: no human, no player,
no level.

The capture is checked for the menu's text pixels in the band the menu draws
in, and an edited copy of the script in the shadow directory must change the
pixels the menu draws.
"""
from __future__ import annotations

import os
import struct
import subprocess
from pathlib import Path

import pytest

from tests.emu import find_igi1_binary, find_retail_exe, verify_retail_sha256
from tests.viewer_image import (
    differing_pixel_fraction,
    image_stats,
    mean_absolute_difference,
    read_image,
)

pytestmark = pytest.mark.retail

INGAME_MENU_SCRIPT = "LOCAL:menusystem/ingamemenu.qsc"
MAIN_MENU_SCRIPT = "LOCAL:menusystem/mainmenu.qsc"
FRAMES = 30
MIN_MENU_TEXT_PIXELS = 200


def _game_dir(exe: Path) -> Path:
    for candidate in (exe.parent, Path.home() / "Downloads" / "IGI"):
        if (candidate / "MISSIONS").is_dir():
            return candidate
    raise AssertionError(f"game data folder not found next to {exe} or in ~/Downloads/IGI")


def _menu_capture(tmp_path: Path, section: str, script: str, shadow: Path | None = None):
    tmp_path.mkdir(parents=True, exist_ok=True)
    ini = tmp_path / "menu.ini"
    ini.write_text(f"[{section}]\nkind = menu\nscript = {script}\n")
    capture = tmp_path / f"{section}.png"
    igi1 = find_igi1_binary()
    exe = find_retail_exe()
    verify_retail_sha256(exe)
    game_dir = _game_dir(exe)
    env = dict(os.environ)
    env["IGI_DIR"] = str(game_dir)
    env["IGI_EXE"] = str(exe)
    env["IGI_CONFIG"] = str(Path(__file__).resolve().parent / "fixtures" / "empty.ini")
    env.pop("IGI_HEADLESS", None)
    for key in ("IGI_SCRIPT_SHADOW", "IGI_SHADOW"):
        env.pop(key, None)
    args = [str(igi1), str(game_dir), "--viewer", section, "--ini", str(ini),
            "--frames", str(FRAMES), "--capture", str(capture)]
    if shadow is not None:
        args += ["--shadow", str(shadow)]
    result = subprocess.run(args, cwd=str(tmp_path), env=env, capture_output=True,
                            text=True, timeout=180)
    return result, capture


def _menu_text_pixels(capture: Path) -> int:
    """The menu's green glyphs inside the central band the menu window draws in."""
    image = read_image(capture)
    pixels = 0
    for y in range(image.height // 4, image.height * 3 // 4):
        for x in range(image.width // 4, image.width * 3 // 4):
            red, green, blue = image.pixel(x, y)
            if green > red + 10 and green > blue + 10:
                pixels += 1
    return pixels


def _edited_menu_image(game_dir: Path, needle: bytes, replacement: bytes) -> bytes:
    """The game's compiled in-game menu with one same-length string replaced.

    The QVM string table is a text blob, so a same-length replacement edits a
    menu label without moving any offset.
    """
    image = bytearray((game_dir / "menusystem" / "ingamemenu.qvm").read_bytes())
    of_svalue = struct.unpack_from("<I", image, 0x20)[0]
    sz_svalue = struct.unpack_from("<I", image, 0x28)[0]
    blob_start, blob_end = of_svalue, of_svalue + sz_svalue
    position = image.find(needle, blob_start, blob_end)
    assert position >= 0, f"'{needle.decode()}' is not in the menu string table"
    assert len(needle) == len(replacement)
    image[position:position + len(needle)] = replacement
    return bytes(image)


def test_menu_section_draws_the_ingame_menu(tmp_path: Path) -> None:
    result, capture = _menu_capture(tmp_path / "ingame", "menu", INGAME_MENU_SCRIPT)
    output = result.stdout + result.stderr
    assert result.returncode == 0, output[-2000:]
    assert f"viewer: menu '{INGAME_MENU_SCRIPT}' built" in output, output[-2000:]
    assert "viewer-menu: menu 'LOCAL:menusystem/ingamemenu.qsc' built" in output
    assert f"viewer: done ({FRAMES} frames)" in output, output[-2000:]
    assert "viewer-hud" not in output and "viewer: model" not in output

    assert capture.exists() and capture.stat().st_size > 0
    stats = image_stats(read_image(capture))
    assert stats.distinct_colours >= 16, stats
    assert _menu_text_pixels(capture) >= MIN_MENU_TEXT_PIXELS, (
        "the capture has no visible menu text in the menu band"
    )


def test_menu_section_draws_the_main_menu(tmp_path: Path) -> None:
    result, capture = _menu_capture(tmp_path / "mainmenu", "mainmenu", MAIN_MENU_SCRIPT)
    output = result.stdout + result.stderr
    assert result.returncode == 0, output[-2000:]
    assert f"viewer: menu '{MAIN_MENU_SCRIPT}' built" in output, output[-2000:]
    assert capture.exists() and capture.stat().st_size > 0
    assert _menu_text_pixels(capture) >= MIN_MENU_TEXT_PIXELS, (
        "the main menu capture has no visible menu text"
    )


def test_an_edited_menu_script_shows_in_the_drawn_menu(tmp_path: Path) -> None:
    exe = find_retail_exe()
    verify_retail_sha256(exe)
    game_dir = _game_dir(exe)

    base_result, base_capture = _menu_capture(tmp_path / "base", "menu", INGAME_MENU_SCRIPT)
    base_output = base_result.stdout + base_result.stderr
    assert base_result.returncode == 0, base_output[-2000:]

    shadow = tmp_path / "edits"
    target = shadow / "menusystem" / "ingamemenu.qvm"
    target.parent.mkdir(parents=True, exist_ok=True)
    target.write_bytes(_edited_menu_image(game_dir, b"Resume Game", b"XXXXXXXXXXX"))

    edited_result, edited_capture = _menu_capture(tmp_path / "edited", "menu", INGAME_MENU_SCRIPT, shadow)
    edited_output = edited_result.stdout + edited_result.stderr
    assert edited_result.returncode == 0, edited_output[-2000:]
    assert "shadow: menusystem/ingamemenu.qvm" in edited_output, edited_output[-2000:]

    base_image = read_image(base_capture)
    edited_image = read_image(edited_capture)
    assert mean_absolute_difference(base_image, edited_image) > 0.0
    assert differing_pixel_fraction(base_image, edited_image, 24) > 0.0002, (
        "the edited menu label did not change the drawn menu"
    )


def test_the_menu_path_uses_the_game_menus_own_natives() -> None:
    source = (Path(__file__).resolve().parent.parent / "runtime/src/viewer_menu.c").read_text()
    for call in ('viewer_menu_call("MenuManager_New"', 'viewer_menu_call("SubLevel_Run"',
                 'viewer_menu_call("Screen_Draw"'):
        assert call in source, f"viewer_menu.c does not call {call}"
    assert "DebugText_" not in source and "SDL_" not in source
    viewer = (Path(__file__).resolve().parent.parent / "runtime/src/viewer.c").read_text()
    assert "if (presentation->shows_menu)" in viewer
    assert "viewer_menu_start(config->script)" in viewer
