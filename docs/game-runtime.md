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
