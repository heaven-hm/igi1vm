"""VM Runtime guard AI view: an edited AI script runs through the game's AI.

A section with `kind = ai` runs the game's own level flow (`level = <n>`) and
reports each guard's AI state from the game's own guard code: the top action
the state machine runs, the view its AI script set, health, patrol node and
target.  The AI script is the one the game loads through its own script paths
(`COMMON/AI/*.QVM` for the AI type, `MISSIONS/.../AI/<task id>.QVM` per task),
so an edited copy in the shadow directory is the one the guard runs.

These portable checks pin the wiring: the `ai` section keeps its frame budget
(it is a bounded viewer run, not the interactive game), the AI log category
exists and defaults off, and the guard observer is the HumanAI_Update entry
hook with no bare retail address in the runtime.
"""
from __future__ import annotations

import re
import shutil
import subprocess
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parent.parent
VM_SOURCE = ROOT / "runtime/src/runtime_vm.c"
CONFIG_HEADER = ROOT / "extern" / "igi-engine" / "runtime" / "include" / "config.h"
CONFIG_SOURCE = ROOT / "extern" / "igi-engine" / "runtime" / "src" / "config.c"
DIAG_SOURCE = ROOT / "extern" / "igi-engine" / "runtime" / "src" / "diag.c"
PRESENTATION_SOURCE = ROOT / "runtime/src/viewer_presentation.c"
GEN_SOURCE = ROOT / "extern" / "igi-engine" / "tools" / "recomp" / "gen.py"

DRIVER = r"""
#include <stdio.h>
#include <string.h>
#include "runtime_vm.h"

int main(int argc, char **argv) {
    if (argc < 2)
        return 2;
    if (rt_vm_load_file(argv[1], "guard") != 0) {
        printf("error: %s\n", rt_vm_error());
        return 1;
    }
    const RtVmSection *section = rt_vm_section();
    if (section == NULL)
        return 1;
    printf("kind=%s asset=%s level=%d frames=%d\n", section->kind, section->asset,
           section->level, section->frames);
    return 0;
}
"""


def _compile_vm_reader(tmp_path: Path) -> Path:
    compiler = shutil.which("cc") or shutil.which("gcc") or shutil.which("clang")
    if compiler is None:
        pytest.skip("no host C compiler available")
    driver = tmp_path / "guard_ai_driver.c"
    driver.write_text(DRIVER, encoding="utf-8")
    binary = tmp_path / "guard_ai_driver"
    built = subprocess.run(
        [compiler, "-std=c11", "-I", str(ROOT / "runtime/include"), str(driver),
         str(VM_SOURCE), "-o", str(binary)],
        capture_output=True, text=True,
    )
    assert built.returncode == 0, built.stderr
    return binary


def test_the_ai_section_keeps_its_level_asset_and_frame_budget(tmp_path: Path) -> None:
    binary = _compile_vm_reader(tmp_path)
    ini = tmp_path / "igi1vm.ini"
    ini.write_text(
        "[guard]\n"
        "kind = ai\n"
        "level = 1\n"
        "asset = AITYPE_GUARD_AK\n"
        "frames = 600\n",
        encoding="utf-8",
    )
    result = subprocess.run([str(binary), str(ini)], capture_output=True, text=True)
    assert result.returncode == 0, result.stdout + result.stderr
    assert "kind=ai asset=AITYPE_GUARD_AK level=1 frames=600" in result.stdout


def test_the_playable_game_section_still_drops_its_budget(tmp_path: Path) -> None:
    binary = _compile_vm_reader(tmp_path)
    ini = tmp_path / "igi1vm.ini"
    ini.write_text(
        "[guard]\nkind = game\nlevel = 1\nframes = 600\nseconds = 20\n",
        encoding="utf-8",
    )
    result = subprocess.run([str(binary), str(ini)], capture_output=True, text=True)
    assert result.returncode == 0, result.stdout + result.stderr
    assert "kind=game asset= level=1 frames=0" in result.stdout


def test_the_ai_kind_is_a_playable_presentation() -> None:
    table = PRESENTATION_SOURCE.read_text(encoding="utf-8")
    for kind in ("ai", "guard"):
        match = re.search(r'\.kind = "%s"[^}]*' % kind, table)
        assert match, f"the presentation table has no row for kind = {kind}"
        row = match.group(0)
        assert "VIEWER_KIND_AI" in row, f"kind = {kind} does not select the guard AI view"
        assert ".playable = 1" in row, f"kind = {kind} must run the level like the playable mode"


def test_the_ai_log_category_exists_and_defaults_off() -> None:
    header = CONFIG_HEADER.read_text(encoding="utf-8")
    assert "RT_CAT_AI" in header, "config.h has no AI log category"
    source = CONFIG_SOURCE.read_text(encoding="utf-8")
    assert 'case RT_CAT_AI: return "ai";' in source
    assert "g_rt_config.cat_enabled[RT_CAT_AI] = b;" in source
    assert '"IGI_LOG_AI"' in source
    defaults = re.search(r"\.cat_enabled = \{([^}]*)\}", source)
    assert defaults, "config.c has no cat_enabled defaults"
    values = [value.strip() for value in defaults.group(1).split(",") if value.strip()]
    assert values[-1] == "0", "the AI category must default off like the other diagnostics"


def test_the_guard_observer_is_the_humanai_update_entry_hook() -> None:
    symbols = {}
    for line in (ROOT / "extern" / "igi-engine" / "symbols" / "symbols.tsv").read_text(encoding="utf-8").splitlines()[1:]:
        fields = line.split("\t")
        if len(fields) >= 2:
            symbols.setdefault(fields[1], fields[0])
    update = symbols.get("HumanAI_Update")
    assert update == "0044F410", f"HumanAI_Update moved in symbols.tsv: {update}"
    gen = GEN_SOURCE.read_text(encoding="utf-8")
    assert f"0x{update}" in gen and "HumanAI_Update" in gen, (
        "tools/recomp/gen.py does not hook the HumanAI_Update entry"
    )
    diag = DIAG_SOURCE.read_text(encoding="utf-8")
    assert 'src_symbol_address("HumanAI_Update")' in diag, (
        "the guard observer does not resolve HumanAI_Update through its recovered symbol"
    )
    assert f"0x{update}" not in diag, (
        "the guard observer carries a bare retail address in runtime code"
    )
    assert "RT_CAT_AI" in diag and '"ai: guard entity=' in diag, (
        "diag.c has no guard AI observation line"
    )


def test_the_ai_kind_turns_the_ai_category_on() -> None:
    main = (ROOT / "runtime/src/host_bridge.c").read_text(encoding="utf-8")
    assert "cat_enabled[RT_CAT_AI] = 1" in main, (
        "main.c does not enable the AI category for the guard AI section"
    )
