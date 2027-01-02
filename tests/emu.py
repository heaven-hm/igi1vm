"""Helpers for the moved VM Runtime tests: the built binary and the retail exe."""
from __future__ import annotations

import hashlib
import os
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent.parent
RETAIL_US_SHA256 = "dea34892d417715873ea61d7b2ba5556655f1ad65385104348146f9679915a01"


def find_igi1_binary() -> Path:
    env_bin = os.environ.get("IGI1VM_BIN") or os.environ.get("IGI1_BIN")
    if env_bin and Path(env_bin).is_file():
        return Path(env_bin).resolve()
    candidates = [
        REPO_ROOT / "build" / "igi1vm",
        REPO_ROOT / "build" / "igi1vm.exe",
        REPO_ROOT / "build" / "RelWithDebInfo" / "igi1vm.exe",
    ]
    for cand in candidates:
        if cand.is_file():
            return cand.resolve()
    raise FileNotFoundError(
        "Built `igi1vm` binary not found in build/. Build the igi1vm target first."
    )


def find_retail_exe() -> Path:
    candidates: list[Path] = []
    for var in ("IGI_EXE", "IGI1VM_RETAIL_EXE"):
        v = os.environ.get(var)
        if v:
            candidates.append(Path(v))
    for var in ("IGI_DIR", "IGI_PATH"):
        v = os.environ.get(var)
        if v:
            candidates.extend([Path(v) / "IGI.EXE", Path(v) / "IGI.exe", Path(v) / "pc" / "IGI.EXE"])
    home = Path.home()
    candidates.extend([
        home / "Downloads" / "IGI" / "IGI.EXE",
        home / "Downloads" / "IGI" / "IGI.exe",
        REPO_ROOT / "gamedata" / "IGI.EXE",
        REPO_ROOT / "gamedata" / "IGI.exe",
    ])
    for cand in candidates:
        if cand.is_file():
            return cand.resolve()
    raise FileNotFoundError(
        "US retail IGI.EXE not found (checked IGI_EXE, IGI_DIR, ~/Downloads/IGI/IGI.EXE)."
    )


def verify_retail_sha256(exe_path: Path) -> str:
    digest = hashlib.sha256(exe_path.read_bytes()).hexdigest()
    if digest != RETAIL_US_SHA256:
        raise AssertionError(
            f"{exe_path} SHA-256 {digest} does not match US retail v1.0 {RETAIL_US_SHA256}"
        )
    return digest
