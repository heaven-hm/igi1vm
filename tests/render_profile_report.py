#!/usr/bin/env python3
"""Render per-section sandbox evidence as an HTML page and PNG screenshots."""
from __future__ import annotations

import argparse
import html
import json
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
CHROME = "/Applications/Google Chrome.app/Contents/MacOS/Google Chrome"

STYLE = """
body { margin:0; background:#07111f; color:#e2e8f0; font-family:Menlo,Consolas,monospace; }
.frame { padding:28px 34px; }
h1 { margin:0 0 6px; font-size:22px; color:#7dd3fc; font-weight:600; }
.sub { color:#94a3b8; font-size:13px; margin-bottom:18px; }
.meta { display:grid; grid-template-columns:180px 1fr; gap:6px 14px; font-size:13px; margin-bottom:18px; }
.k { color:#94a3b8; } .v { color:#e2e8f0; }
.box { background:#0b1a2e; border:1px solid #1e3a5f; border-radius:8px; padding:14px 16px; margin-bottom:14px; }
.box h2 { margin:0 0 8px; font-size:13px; color:#38bdf8; font-weight:600; letter-spacing:.04em; }
pre { margin:0; white-space:pre-wrap; word-break:break-word; font-size:12px; line-height:1.5; }
.old { color:#f87171; } .new { color:#4ade80; } .dim { color:#94a3b8; }
.badge { display:inline-block; padding:2px 7px; border-radius:4px; font-size:11px; }
.ok { background:#14532d; color:#4ade80; } .blocked { background:#7f1d1d; color:#fca5a5; }
.shot { max-width:100%; border:1px solid #1e3a5f; border-radius:8px; }
"""


def esc(text: str) -> str:
    return html.escape(text)


def excerpt(log_text: str, needle: str) -> str:
    lines = log_text.splitlines()
    for index, line in enumerate(lines):
        if needle and needle in line:
            return line
    for line in lines:
        if line.startswith("stub-test:"):
            return line
    return "\n".join(lines[:4])


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--report", default=str(ROOT / "reports" / "runtime-profiles" / "report.json"))
    parser.add_argument("--out", default=str(ROOT / "reports" / "runtime-profiles"))
    args = parser.parse_args()
    report_path = Path(args.report)
    out_root = Path(args.out)
    results = json.loads(report_path.read_text())
    shots = out_root / "screenshots"
    shots.mkdir(parents=True, exist_ok=True)

    for section, item in results.items():
        section_dir = out_root / section
        modified_log = (section_dir / "modified.log").read_text() if (section_dir / "modified.log").exists() else ""
        original_log = (section_dir / "original.log").read_text() if (section_dir / "original.log").exists() else ""
        baseline = item.get("baseline", {})
        modified = item.get("modified", {})
        edit = item.get("edit", {})
        old_value = edit.get("from", "")
        new_value = edit.get("to", "")
        status = item.get("status", "unknown")
        badge = "ok" if status == "ok" else "blocked"
        functions = ", ".join(modified.get("stub_functions", [])[:8]) or "-"
        gui_image = shots / f"{section}-gui.png"
        gui_block = (f"<div class='box'><h2>IGI1VM GUI (INSPECTOR AFTER RUNNING THE EDITED SCRIPT)</h2>"
                     f"<img class='shot' src='{esc(gui_image.name)}' alt='{esc(section)} gui'></div>"
                     if gui_image.exists() else "")
        body = f"""
<div class="frame">
  <h1>igi1vm sandbox section: {esc(section)}</h1>
  <div class="sub">{esc(item.get('description', ''))}</div>
  <div class="meta">
    <div class="k">script</div><div class="v">{esc(item.get('script', ''))}</div>
    <div class="k">profile mode</div><div class="v">{esc(item.get('mode', ''))}</div>
    <div class="k">state</div><div class="v"><span class="badge {badge}">{esc(status)}</span></div>
    <div class="k">stub-native calls</div><div class="v">{esc(str(baseline.get('native_calls', '?')))} before edit &rarr; {esc(str(modified.get('native_calls', '?')))} after edit</div>
    <div class="k">stub functions</div><div class="v">{esc(functions)}</div>
  </div>
  <div class="box"><h2>REAL SCRIPT EDIT</h2>
    <pre><span class="dim">QAS line {esc(str(edit.get('qas_line', '-')))}</span>
<span class="old">- {esc(edit.get('original_line', '(none)'))}</span>
<span class="new">+ {esc(edit.get('modified_line', '(none)'))}</span></pre>
  </div>
  <div class="box"><h2>BASELINE STUB CALL (before edit)</h2><pre>{esc(excerpt(original_log, old_value))}</pre></div>
  <div class="box"><h2>MODIFIED STUB CALL (after edit)</h2><pre>{esc(excerpt(modified_log, new_value))}</pre></div>
  <div class="box"><h2>OBSERVED</h2><pre>edited value <span class="new">{esc(new_value)}</span> appears in the modified script-native call log: {esc(str(item.get('observed_change', False)))}</pre></div>
  {gui_block}
</div>
"""
        page = (f"<!doctype html><html><head><meta charset='utf-8'><style>{STYLE}</style>"
                f"</head><body>{body}</body></html>")
        html_path = shots / f"{section}.html"
        png_path = shots / f"{section}.png"
        html_path.write_text(page)
        if Path(CHROME).exists():
            with tempfile.TemporaryDirectory(prefix="igi1vm-shot-") as profile:
                height = 1500 if gui_image.exists() else 860
                command = [CHROME, "--headless=new", "--disable-gpu",
                           "--hide-scrollbars", f"--user-data-dir={profile}",
                           f"--window-size=1280,{height}",
                           f"--screenshot={png_path}", html_path.as_uri()]
                try:
                    subprocess.run(command, capture_output=True, text=True,
                                   timeout=90)
                except subprocess.TimeoutExpired:
                    pass
        print(section, status, png_path if png_path.exists() else "(no chrome)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
