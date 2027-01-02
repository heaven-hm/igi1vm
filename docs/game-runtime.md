# Game Runtime

The same `igi1vm` binary runs the Game Runtime viewer — a visual runtime that
shows the one thing a section names (a model, a sound or a status message) in
the game's own renderer; a viewer section never boots a level or starts a
mission. The sections live in the same `igi1vm.ini`: a block with a `kind`; the
target (asset, weapon, script) comes from the run or from the game's own
definitions, never from a section default. The GUI builds the `[viewer]`
section from the compiled script; a CLI run names the section it runs.

A section with `kind = game` is the **playable mode**: the real game on the
section's `level`, with its own 30 FPS loop, input and HUD, and a shadow folder
holding the edited files the game loads. The GUI's Script Type `Game` starts it
and Start VM gives it no frame or time budget — it stays up until Stop is
pressed or the window closes. Only a viewer section is a bounded capture run.

## Command line

The VM Runtime has two modes: `console` (no UI window, logs only) and `game`
(the runtime with its game window). `start runtime` launches the runtime
detached; `--logs` follows its log.

```sh
# Save the game path once (setting, not an environment variable)
igi1vm settings game-path ~/Downloads/IGI
igi1vm settings show

# Start the viewer's section in console mode; --logs follows the runtime log
igi1vm start runtime model --mode console --frames 30 --logs

# Start it with the game window instead
igi1vm start runtime model --mode game

# Lifecycle of a running instance
igi1vm ps
igi1vm pause   runtime model
igi1vm resume  runtime model
igi1vm stop    runtime model
igi1vm restart runtime model

# List the viewer sections in igi1vm.ini
igi1vm runtime list

# Run the viewer in this process and save the last presented frame
igi1vm --viewer model --frames 30 --capture shot.png --game-dir ~/Downloads/IGI
```

The shipped viewer sections carry only their `kind` (and a description); the
game's own definitions supply the model, weapon and HUD values at run time.
Every command resolves the game folder from the `[runtime] game_path` setting
first and only then from `IGI_GAME_PATH`; an explicit `--game-dir` overrides
both. A configured folder that is not an IGI install is reported instead of
failing later.

## Model packs (a `.mtp` and an edited copy)

A `.mtp` file is the model pack the game's own model loader reads: its `MODS`
chunk names the models the pack holds and `ModelFile_Load` loads their `.mef`
meshes and `.tex` textures from the game folder. Open a pack in the GUI and
the **Model pack** panel lists every model; pick one and the VM Runtime loads
it through the game's own loader and draws it.

The run is pointed at the game folder that holds the pack — a scratch copy of
the game works the same — so a pack replaced with an edited one is the pack
that is loaded: the edited mesh and its textures are the drawn result. The
same run from the CLI (console logs, a bounded offscreen capture, no level and
no playable window):

```sh
cat > model.ini <<'MODELINI'
[viewer]
kind = model
asset = mapcomputer
model_dir = LOCAL:MISSIONS/location0/COMMON/
model_file = location0
MODELINI
./build/igi1vm --viewer viewer --ini model.ini --frames 2 --logs \
    --game-dir /path/to/game-copy --capture model.png
```

## Safe Mode

Safe Mode keeps a run away from the game folder. It is on by default and is
the `[runtime] safe_mode = true|false` key of `igi1vm.ini`:

- **on** — every file the user changed (`--shadow DIR`, and a `--script` image
  inside the game folder) is copied into a temporary run folder under the
  system temp directory, laid out like the game folder, and the VM Runtime
  loads from there. The folder is removed when the run ends; the game folder is
  never written. The run logs the folder and the mode, for example
  `safe-mode: on; loading from /tmp/igi1vm-run-Xy12ab (game folder ~/Downloads/IGI)`.
- **off** — the run loads the game folder directly, as the game itself does.

`--safe-mode` and `--no-safe-mode` override the setting for one run:

```sh
# Changed files in shadow/ are copied to a temporary run folder and loaded from there
./build/igi1vm --viewer hud --ini hud.ini --game-dir ~/Downloads/IGI \
    --shadow shadow --capture hud.png --logs

# Load the game folder directly (no temporary run folder)
./build/igi1vm --viewer hud --ini hud.ini --game-dir ~/Downloads/IGI --no-safe-mode
```

The folder a run loaded from and whether it was Safe Mode are in the run log;
the GUI shows them in the VM strip and in the Settings dialog's **Safe Mode**
checkbox.

## Editing a script and seeing it in the game

Compile an edited script into a shadow directory, then run the viewer against
it without the window:

```sh
./build/igi1vm --qsc WEAPONS/DESERTEAGLE/WEAPON.QVM -o deagle.qsc
# edit deagle.qsc (for example the clip size)
./build/igi1vm compile deagle.qsc -o shadow/WEAPONS/DESERTEAGLE/WEAPON.QVM
cat > hud.ini <<'EOF'
[hud]
kind = hud
weapon = 3          ; the weapon id the edited script defines
EOF
./build/igi1vm --viewer hud --ini hud.ini --game-dir ~/Downloads/IGI \
    --shadow shadow --capture hud.png --logs
# -> viewer-hud: ... weapon 3 'DEagle' clip ... ammo ... ; hud.png shows that weapon
```

The id can also come from the image itself: pass a compiled weapon image with
`--script` and the shared resolver supplies its `DefineWeaponType` weapon id,
with no `weapon` key in the ini:

```sh
cat > hud.ini <<'EOF'
[hud]
kind = hud
EOF
./build/igi1vm --viewer hud --ini hud.ini --game-dir ~/Downloads/IGI \
    --script WEAPONS/M16A2/WEAPON.QVM --frames 2 --logs
# -> viewer-hud: ... weapon 4 'M16 A2' ...
# AK47 resolves 5 and DESERTEAGLE resolves 3 the same way
```

The GUI does the same for you — see [gui.md](gui.md).

Every section kind — `model`, `human`, `hud`, `sound`, `status`, `script`,
`level`, `weapon` and `game` — with its ini keys, command, what appears and its
limits is in [runtime-kinds.md](runtime-kinds.md).
