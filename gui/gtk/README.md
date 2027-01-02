# Project IGI - VM GTK4 panels

The panes of the GTK4 **Project IGI - VM** window, kept as self-contained widgets so
the window shell (`gui/gtk/gtk_window.c`) only wires them to the public C API
in `include/igi1vm.h`:

| Panel | Module | Widget API |
| --- | --- | --- |
| File explorer | `panel_explorer.c` | `igi_explorer_panel_new(root, on_open, user_data)`, `set_root`, `refresh` |
| Output log | `panel_output.c` | `igi_output_panel_new()`, `append(level, text)`, `clear` |
| VM inspector | `panel_inspector.c` | `igi_inspector_panel_new()`, `set_snapshot(snapshot, instructions, outcome)`, `clear` |
| Opcode reference | `panel_opcodes.c` | `igi_opcodes_panel_new()`, `set_filter(text)` |
| Live VM screen | `screen_panel.c` | `igi_screen_panel_new()`, `show_file(path)`, `set_status(text)`, `clear()` |
| Runtime bridge | `runtime_view.c` | runtime section-kind catalog, HUD section lookup, section add/switch/activate, game folder resolution, shadow copy of the compiled image |
| Settings dialog | `settings_dialog.c` | `igi_settings_dialog_new(parent)` — lists every runtime section kind (add/switch in `igi1vm.ini`), edits its rows in place |

`panel_model.c` holds the GTK-free model behind the panels (opcode table
filtering, the levelled output log, inspector naming/formatting helpers and
the explorer tree scan) so it can be tested without a display.
`opcode_table.h` is generated from the Opcode Table in `docs/vm-spec.md` by
`tools/gen_gtk_opcode_table.py` (`--check` detects drift).

## Build and run

```sh
cc -std=c11 -Iinclude -Igui/gtk tests/test_gtk_panels.c \
   gui/gtk/panel_model.c -o build/test_gtk_panels
./build/test_gtk_panels

cc -std=c11 -Iinclude -Igui/gtk gui/gtk/panels_demo.c gui/gtk/panel_*.c \
   $(pkg-config --cflags --libs gtk4) -o build/panels_demo
./build/panels_demo --root <folder> --screenshot panels.png
```

`panels_demo` shows all four panels with representative data and exits after
capturing the window when `--screenshot <file>.png` is given.  `--filter`
pre-fills the opcode search box, `--delay-ms` sets the capture delay.

## Wiring the inspector

`igi_inspector_panel_set_snapshot` takes the same `igi1vm_vm_snapshot` that
`igi1vm_vm_open` / `igi1vm_vm_step` / `igi1vm_vm_run` / `igi1vm_vm_read_snapshot`
fill, plus `igi1vm_vm_instruction_count(session)` and the outcome constant
(`IGI_OUTCOME_*`).  The panel never touches the VM itself.
