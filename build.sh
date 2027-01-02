#!/bin/sh
# igi1vm build — the VM runtime, the CLI and the GTK4 editor window are
# compiled with the C-Plus 0.5.0 compiler.
#
#   ./build.sh            build everything into build/ (generating the dispatch
#                         table and guest data from the retail executable)
#   ./build.sh test       build, then run the test binaries
#   ./build.sh clean      remove build/
#
# The compiler is located through CPLUS_BIN (a c+ binary) or CPLUS_SDK (an
# installed C-Plus SDK directory); the default is ~/.capy/work/cplus-sdk-0.5.0.
set -eu

ROOT=$(cd "$(dirname "$0")" && pwd)
BUILD="$ROOT/build"
OBJ="$BUILD/obj"

# A failed C-Plus compile can leave temporary sources next to the originals.
find "$ROOT" -name '.cplus-tmp-*' -type f -delete 2>/dev/null || true

CPLUS="${CPLUS_BIN:-}"
if [ -z "$CPLUS" ]; then
    SDK="${CPLUS_SDK:-$HOME/.capy/work/cplus-sdk-0.5.0}"
    CPLUS="$SDK/bin/c+"
fi
if [ ! -x "$CPLUS" ]; then
    echo "error: C-Plus compiler not found at $CPLUS (set CPLUS_SDK or CPLUS_BIN)" >&2
    exit 1
fi
CPLUS_VERSION=$("$CPLUS" --version 2>/dev/null | head -1)
case "$CPLUS_VERSION" in
    *0.5.0*) ;;
    *)
        echo "error: igi1vm is built with the C-Plus 0.5.0 compiler; $CPLUS reports '$CPLUS_VERSION'" >&2
        exit 1
        ;;
esac
if [ -z "${CPLUS_SDK:-}" ]; then
    CPLUS_SDK=$(cd "$(dirname "$CPLUS")/.." && pwd)
fi
CPLUS_THIRD_PARTY="$CPLUS_SDK/third_party"
if [ ! -d "$CPLUS_THIRD_PARTY/nuklear" ] && [ -d "$HOME/.capy/work/cplus-sdk-0.5.0/third_party" ]; then
    CPLUS_THIRD_PARTY="$HOME/.capy/work/cplus-sdk-0.5.0/third_party"
fi

JOBS="${IGI1VM_JOBS:-4}"

if ! pkg-config --exists unicorn 2>/dev/null; then
    echo "error: libunicorn is required for the hybrid runtime (macOS: brew install unicorn)" >&2
    exit 1
fi
UNICORN_CFLAGS=$(pkg-config --cflags unicorn)
UNICORN_LIBS=$(pkg-config --libs unicorn)

if [ "${1:-}" = "clean" ]; then
    rm -rf "$BUILD"
    exit 0
fi

mkdir -p "$OBJ/recovered" "$OBJ/core" "$OBJ/gui" "$OBJ/third_party" "$OBJ/tests"
# A moved source tree leaves old objects under their historical flat names,
# which would then be linked twice.  Every build recompiles these groups, so
# drop their previous objects first.
rm -f "$OBJ"/recovered/*.o "$OBJ"/core/*.o

if true; then
    echo "== C-Plus compiler: $CPLUS"
    echo "   $CPLUS_VERSION"

    CORE_INCLUDES="-I$ROOT/include $UNICORN_CFLAGS"
    for directory in $(find "$ROOT/recovered" -type d | sort); do
        CORE_INCLUDES="$CORE_INCLUDES -I$directory"
    done

    # The dispatch table and the runtime's static guest data are generated from
    # the recovered tree and the retail executable, into the build directory.
    GEN="$BUILD/gen"
    mkdir -p "$GEN"
    RETAIL_EXE="${IGI1VM_RETAIL_EXE:-$HOME/Downloads/IGI/IGI.EXE}"
    if [ ! -f "$RETAIL_EXE" ]; then
        echo "error: retail IGI.EXE not found at $RETAIL_EXE (set IGI1VM_RETAIL_EXE)" >&2
        exit 1
    fi
    echo "== generating the dispatch table and guest data"
    python3 "$ROOT/tools/generate_dispatch.py" --output "$GEN/dispatch.c"
    python3 "$ROOT/tools/generate_guest_data.py" --exe "$RETAIL_EXE" \
        --globals "$ROOT/recovered/globals.h" --output "$GEN/guest_data.c"

    # The recovered natives are decompiled C: they rebuild guest structures from
    # raw 32-bit values, so they compile in C-Plus's legacy-C mode with the
    # same code-generation flags the recovered sources were written for.
    RECOVERED_FLAGS="--legacy-c --no-werror"
    RECOVERED_CODE="-O0 -Xclang -disable-lifetime-markers -fwrapv -fno-strict-aliasing -fsigned-char -w -Wno-int-conversion -Wno-incompatible-pointer-types -Wno-incompatible-function-pointer-types -Wno-return-type -Wno-deprecated-non-prototype"
    CORE_FLAGS="--legacy-c --no-werror -O2"
    CORE_CODE="-fwrapv -fno-strict-aliasing -fsigned-char -w -Wno-int-conversion -Wno-incompatible-pointer-types -Wno-incompatible-function-pointer-types -Wno-return-type -Wno-deprecated-non-prototype"

    echo "== compiling the recovered VM runtime"
    find "$ROOT/recovered" -name '*.c' | sort | while IFS= read -r source; do
        relative="${source#$ROOT/recovered/}"
        case "$relative" in
            .*|*/.*) continue ;;
        esac
        name=$(echo "$relative" | tr '/' '_')
        printf '%s\n' "$source $OBJ/recovered/$name.o"
    done > "$OBJ/recovered.txt"
    xargs -P "$JOBS" -n 2 sh -c '
        "'"$CPLUS"'" '"$RECOVERED_FLAGS"' -c "$0" '"$CORE_INCLUDES"' -o "$1" -- '"$RECOVERED_CODE"'
    ' < "$OBJ/recovered.txt"

    echo "== compiling the host shim, public API and CLI"
    for source in "$ROOT"/shim/*.c "$ROOT"/src/*.c "$ROOT"/generated/*.c; do
        name=$(echo "${source#$ROOT/}" | tr '/' '_')
        "$CPLUS" $CORE_FLAGS -c "$source" $CORE_INCLUDES \
            -DIGI1VM_VERSION_DEFINED_STRING="\"$(cat "$ROOT/VERSION")\"" \
            -o "$OBJ/core/$name.o" -- $CORE_CODE
    done
    for source in "$GEN"/*.c; do
        name="gen_$(basename "$source")"
        "$CPLUS" $CORE_FLAGS -c "$source" $CORE_INCLUDES \
            -DIGI1VM_VERSION_DEFINED_STRING="\"$(cat "$ROOT/VERSION")\"" \
            -o "$OBJ/core/$name.o" -- $CORE_CODE
    done

    # ---- VM Runtime engine (extern/igi-engine submodule) -----------------
    # The one igi1vm binary carries the QVM toolchain and the VM Runtime: the
    # engine submodule is built here and linked into the same executable.  Its
    # `main` is renamed (igi_engine_main) so src/main.c routes the VM Runtime
    # commands to it, and tools/engine_symbol_prefix.h renames the engine's copy
    # of the recovered routines the two sides share (Qvm_*, Script_*, ...).
    #
    # The engine is upstream C11 decompiled code and is compiled with the system
    # C compiler: a few of its files use pointer arithmetic that the C-Plus
    # 0.5.0 compiler rejects (CPLUS-BOUNDS) and the submodule is not ours to
    # edit.  The toolchain's own C and the GUI stay on C-Plus.
    ENGINE_SRC="$ROOT/extern/igi-engine"
    ENGINE="$BUILD/igi-engine"
    ENGINE_GEN="$BUILD/engine-gen"
    ENGINE_OBJ="$OBJ/engine"
    if [ ! -f "$ENGINE_SRC/runtime/src/main.c" ]; then
        echo "error: the VM Runtime engine submodule is missing; run: git submodule update --init extern/igi-engine" >&2
        exit 1
    fi
    if ! pkg-config --exists sdl2 2>/dev/null; then
        echo "error: SDL2 is required for the VM Runtime engine (macOS: brew install sdl2)" >&2
        exit 1
    fi
    ENGINE_CC="${ENGINE_CC:-cc}"
    ENGINE_HEAD=$(git -C "$ENGINE_SRC" rev-parse HEAD 2>/dev/null || echo unknown)
    # The VM Runtime replaces Game_Start (0x401000) with its viewer entry; the
    # engine's recompiler takes host entry hooks from IGI_RUNTIME_HOOKS.
    ENGINE_RUNTIME_HOOKS="0x00401000=rt_viewer_game_start"
    ENGINE_STAMP="$BUILD/engine.stamp"
    mkdir -p "$ENGINE" "$ENGINE_GEN" "$ENGINE_OBJ/core" "$ENGINE_OBJ/src"
    # The engine's generators write into the tree they run in (src/ C11 bridge
    # rewrites), so they run on a staged copy and never touch the submodule.
    ENGINE_STAMP_KEY="$ENGINE_HEAD $ENGINE_RUNTIME_HOOKS"
    if [ ! -f "$ENGINE_STAMP" ] || [ "$(cat "$ENGINE_STAMP")" != "$ENGINE_STAMP_KEY" ] || [ ! -f "$ENGINE_GEN/src_dispatch.c" ]; then
        echo "== staging and generating the VM Runtime engine ($ENGINE_HEAD)"
        # rsync -a keeps each unchanged source's mtime, so an object built
        # against the previous head's headers would look up to date after a
        # submodule pin bump (measured: a changed ViewerConfig layout left
        # viewer_audio_status.o reading the wrong struct offsets and killed
        # the model viewer). A new head rebuilds every engine object.
        rm -rf "$ENGINE_OBJ"
        mkdir -p "$ENGINE_OBJ/core" "$ENGINE_OBJ/src"
        rsync -a --delete --exclude .git "$ENGINE_SRC/" "$ENGINE/"
        python3 "$ENGINE/tools/gen_src_bridge.py" "$RETAIL_EXE" "$ENGINE_GEN" > "$ENGINE_GEN/bridge.log" 2>&1 || {
            tail -20 "$ENGINE_GEN/bridge.log"; exit 1; }
        IGI_RUNTIME_HOOKS="$ENGINE_RUNTIME_HOOKS" python3 "$ENGINE/tools/recomp/gen.py" "$RETAIL_EXE" "$ENGINE_GEN" "$ENGINE_GEN/src_native_hooks.json" > "$ENGINE_GEN/recomp.log" 2>&1 || {
            tail -20 "$ENGINE_GEN/recomp.log"; exit 1; }
        printf '%s\n' "$ENGINE_STAMP_KEY" > "$ENGINE_STAMP"
    fi
    echo "== compiling the VM Runtime engine ($ENGINE_CC)"
    ENGINE_CFLAGS=$(pkg-config --cflags sdl2)
    ENGINE_LIBS=$(pkg-config --libs sdl2)
    ENGINE_INCLUDES="-I$ROOT/runtime/include -I$ENGINE/runtime/include -I$ENGINE/shim/include -I$ENGINE/src -I$ENGINE -I$ENGINE_GEN $ENGINE_CFLAGS"
    ENGINE_PREFIX="-include $ROOT/tools/engine_symbol_prefix.h"
    ENGINE_CODE="-O2 -fwrapv -fno-strict-aliasing -fsigned-char -w -Wno-int-conversion -Wno-incompatible-pointer-types -Wno-incompatible-function-pointer-types -Wno-return-type -Wno-deprecated-non-prototype -Wno-unused-variable -Wno-parentheses-equality -Dmain=igi_engine_main -DIGI_PORT_VERSION=\"$(cat "$ROOT/VERSION")\""
    : > "$ENGINE_OBJ/list.txt"
    for source in "$ENGINE"/runtime/src/*.c "$ROOT"/runtime/src/*.c "$ENGINE"/shim/src/*.c "$ENGINE_GEN/src_dispatch.c"; do
        printf '%s|%s|core\n' "$source" "$ENGINE_OBJ/core/$(basename "$source" .c).o" >> "$ENGINE_OBJ/list.txt"
    done
    while IFS= read -r relative; do
        case "$relative" in *.c) ;; *) continue ;; esac
        printf '%s|%s|core\n' "$ENGINE_GEN/$relative" "$ENGINE_OBJ/core/recomp_$(basename "$relative" .c).o" >> "$ENGINE_OBJ/list.txt"
    done < "$ENGINE_GEN/files.txt"
    for bucket in active catalog; do
        while IFS= read -r relative; do
            name=$(printf '%s' "$relative" | tr '/.' '__')
            printf '%s|%s|src\n' "$ENGINE/$relative" "$ENGINE_OBJ/src/$name.o" >> "$ENGINE_OBJ/list.txt"
        done < "$ENGINE_GEN/${bucket}_src_files.txt"
    done
    : > "$ENGINE_OBJ/todo.txt"
    while IFS='|' read -r source object bucket; do
        [ -f "$object" ] && [ "$object" -nt "$source" ] && continue
        printf '%s|%s\n' "$source" "$object" >> "$ENGINE_OBJ/todo.txt"
    done < "$ENGINE_OBJ/list.txt"
    export ENGINE_CC ENGINE_INCLUDES ENGINE_PREFIX ENGINE_CODE
    tr '|' '\t' < "$ENGINE_OBJ/todo.txt" | xargs -P "$JOBS" -n 2 sh -c '
        "$ENGINE_CC" $ENGINE_PREFIX $ENGINE_CODE -c "$0" $ENGINE_INCLUDES -o "$1"
    '
    # The engine links the active natives and the type-checked catalog as
    # archives: a catalog file that shadows an active site is never pulled in.
    for bucket in active catalog; do
        if [ "$bucket" = "active" ]; then
            archive="$ENGINE_OBJ/libengine_active.a"
        else
            archive="$ENGINE_OBJ/libengine_catalog.a"
        fi
        rm -f "$archive"
        while IFS= read -r relative; do
            name=$(printf '%s' "$relative" | tr '/.' '__')
            printf '%s\n' "$ENGINE_OBJ/src/$name.o"
        done < "$ENGINE_GEN/${bucket}_src_files.txt" | xargs ar rcs "$archive"
    done
    rm -f "$ENGINE_OBJ/libengine_recomp.a"
    ls "$ENGINE_OBJ"/core/recomp_*.o | xargs ar rcs "$ENGINE_OBJ/libengine_recomp.a"

    echo "== linking igi1vm"
    LINK_INPUTS="$OBJ/core/src_main.c.o"
    for object in "$OBJ"/core/*.o; do
        [ "$object" = "$OBJ/core/src_main.c.o" ] && continue
        LINK_INPUTS="$LINK_INPUTS $object"
    done
    for object in "$OBJ"/recovered/*.o; do
        LINK_INPUTS="$LINK_INPUTS $object"
    done
    for object in "$ENGINE_OBJ"/core/*.o; do
        case "$object" in */recomp_*) continue ;; esac
        LINK_INPUTS="$LINK_INPUTS $object"
    done
    LINK_INPUTS="$LINK_INPUTS $ENGINE_OBJ/libengine_recomp.a $ENGINE_OBJ/libengine_active.a $ENGINE_OBJ/libengine_catalog.a"
    "$CPLUS" --legacy-c --no-werror -o "$BUILD/igi1vm" $LINK_INPUTS -- \
        -framework CoreFoundation -framework OpenGL -lm $UNICORN_LIBS $ENGINE_LIBS

    RUNTIME_INPUTS=""
    for object in "$OBJ"/core/*.o; do
        [ "$object" = "$OBJ/core/src_main.c.o" ] && continue
        # The VM Runtime command router belongs to igi1vm only; the editor
        # window and the tests do not link the engine.
        [ "$object" = "$OBJ/core/src_engine.c.o" ] && continue
        RUNTIME_INPUTS="$RUNTIME_INPUTS $object"
    done
    for object in "$OBJ"/recovered/*.o; do
        RUNTIME_INPUTS="$RUNTIME_INPUTS $object"
    done
    # The GUI's CLI-parity command layer is plain C and needs no toolkit, so it
    # builds (and is tested) even when the GTK4 window is skipped.
    echo "== building the GUI command layer"
    "$CPLUS" --legacy-c --no-werror -c "$ROOT/gui/gui_commands.c" -I"$ROOT/include" \
        -o "$OBJ/gui/gui_commands.o"

    GUI_FLAGS="--default --no-werror"
    GUI_INCLUDES="-I$ROOT/include -I$ROOT/gui -I$ROOT/gui/gtk -I$CPLUS_THIRD_PARTY/nuklear -I$CPLUS_THIRD_PARTY/stb"
    for source in "$ROOT/gui/model.cp" "$ROOT/gui/editor.cp" "$ROOT/gui/explorer.cp" "$ROOT/gui/syntax.cp"; do
        name=$(basename "$source" .cp)
        "$CPLUS" $GUI_FLAGS -c "$source" $GUI_INCLUDES -o "$OBJ/gui/$name.o"
    done

    if [ "${IGI1VM_SKIP_GUI:-0}" = "1" ]; then
        echo "== skipping the GTK4 GUI (IGI1VM_SKIP_GUI=1)"
        rm -f "$BUILD/igi1vm-gui"
    else
        echo "== building the GTK4 GUI"
        if ! pkg-config --exists gtk4 gtksourceview-5 2>/dev/null; then
            echo "error: GTK4 and GtkSourceView5 are required for the GUI (macOS: brew install gtk4 gtksourceview)" >&2
            echo "       set IGI1VM_SKIP_GUI=1 to build the runtime and the tests without the GUI" >&2
            exit 1
        fi
        GTK_CFLAGS=$(pkg-config --cflags gtk4 gtksourceview-5)
        GTK_LIBS=$(pkg-config --libs gtk4 gtksourceview-5)
        GTK_DEFINE="-DIGI_GTK_LANGUAGE_DIR=\"$ROOT/gui/gtk/language-specs\""
        GTK_SOURCES="$ROOT/gui/gtk/gtk_document.c $ROOT/gui/gtk/gtk_window.c $ROOT/gui/gtk/gtk_main.c \
            $ROOT/gui/gtk/panel_common.c $ROOT/gui/gtk/panel_model.c $ROOT/gui/gtk/panel_explorer.c \
            $ROOT/gui/gtk/panel_output.c $ROOT/gui/gtk/panel_inspector.c $ROOT/gui/gtk/panel_opcodes.c \
            $ROOT/gui/gtk/screen_panel.c $ROOT/gui/gtk/runtime_view.c $ROOT/gui/gtk/script_types.c \
            $ROOT/gui/gtk/settings_dialog.c"
        GUI_OBJECTS="$OBJ/gui/gui_commands.o"
        for source in $GTK_SOURCES; do
            name=$(basename "$source" .c)
            "$CPLUS" --legacy-c --no-werror -c "$source" $GUI_INCLUDES $GTK_CFLAGS \
                $GTK_DEFINE -o "$OBJ/gui/$name.o" -- $CORE_CODE
            GUI_OBJECTS="$GUI_OBJECTS $OBJ/gui/$name.o"
        done
        echo "== linking igi1vm-gui"
        "$CPLUS" --legacy-c --no-werror -o "$BUILD/igi1vm-gui" $GUI_OBJECTS \
            $RUNTIME_INPUTS -- $GTK_LIBS -framework CoreFoundation -lm $UNICORN_LIBS
    fi

    echo "== building the tests"
    "$CPLUS" $CORE_FLAGS -c "$ROOT/tests/test_igi1vm.c" $CORE_INCLUDES \
        -o "$OBJ/tests/test_igi1vm.o" -- $CORE_CODE
    "$CPLUS" --legacy-c --no-werror -o "$BUILD/igi1vm_tests" \
        "$OBJ/tests/test_igi1vm.o" $RUNTIME_INPUTS -- -framework CoreFoundation -lm $UNICORN_LIBS

    "$CPLUS" $CORE_FLAGS -c "$ROOT/tests/test_negative.c" $CORE_INCLUDES \
        -o "$OBJ/tests/test_negative.o" -- $CORE_CODE
    "$CPLUS" --legacy-c --no-werror -o "$BUILD/igi1vm_negative_tests" \
        "$OBJ/tests/test_negative.o" $RUNTIME_INPUTS -- -framework CoreFoundation -lm $UNICORN_LIBS

    "$CPLUS" $CORE_FLAGS -c "$ROOT/tests/test_game_files.c" $CORE_INCLUDES \
        -o "$OBJ/tests/test_game_files.o" -- $CORE_CODE
    "$CPLUS" --legacy-c --no-werror -o "$BUILD/igi1vm_game_tests" \
        "$OBJ/tests/test_game_files.o" $RUNTIME_INPUTS -- -framework CoreFoundation -lm $UNICORN_LIBS

    "$CPLUS" $CORE_FLAGS -c "$ROOT/tests/test_qsc_decompiler.c" $CORE_INCLUDES \
        -o "$OBJ/tests/test_qsc_decompiler.o" -- $CORE_CODE
    "$CPLUS" --legacy-c --no-werror -o "$BUILD/igi1vm_qsc_tests" \
        "$OBJ/tests/test_qsc_decompiler.o" $RUNTIME_INPUTS -- -framework CoreFoundation -lm $UNICORN_LIBS

    "$CPLUS" $GUI_FLAGS -c "$ROOT/gui/gui_tests.cp" $GUI_INCLUDES \
        -o "$OBJ/tests/gui_tests.o"
    "$CPLUS" $GUI_FLAGS -o "$BUILD/igi1vm_gui_tests" \
        "$OBJ/tests/gui_tests.o" "$OBJ/gui/model.o" "$OBJ/gui/editor.o" "$OBJ/gui/explorer.o" "$OBJ/gui/syntax.o" $RUNTIME_INPUTS -- \
        -framework CoreFoundation -lm $UNICORN_LIBS

    "$CPLUS" $CORE_FLAGS -c "$ROOT/tests/test_gui_commands.c" \
        $CORE_INCLUDES -I"$ROOT/gui" -o "$OBJ/tests/test_gui_commands.o" -- $CORE_CODE
    "$CPLUS" --legacy-c --no-werror -o "$BUILD/igi1vm_gui_command_tests" \
        "$OBJ/tests/test_gui_commands.o" "$OBJ/gui/gui_commands.o" $RUNTIME_INPUTS -- \
        -framework CoreFoundation -lm $UNICORN_LIBS

    echo "== building the GTK4 editor document tests"
    "$CPLUS" --legacy-c --no-werror -c "$ROOT/tests/test_gtk_editor.c" $GUI_INCLUDES \
        -o "$OBJ/tests/test_gtk_editor.o" -- $CORE_CODE
    "$CPLUS" $CORE_FLAGS -c "$ROOT/gui/gtk/runtime_view.c" $CORE_INCLUDES \
        -I"$ROOT/gui/gtk" -o "$OBJ/tests/runtime_view.o" -- $CORE_CODE
    "$CPLUS" $CORE_FLAGS -c "$ROOT/gui/gtk/script_types.c" $CORE_INCLUDES \
        -I"$ROOT/gui/gtk" -o "$OBJ/tests/script_types.o" -- $CORE_CODE
    "$CPLUS" --legacy-c --no-werror -o "$BUILD/igi1vm_gtk_editor_tests" \
        "$OBJ/tests/test_gtk_editor.o" "$OBJ/gui/gtk_document.o" "$OBJ/tests/runtime_view.o" \
        "$OBJ/tests/script_types.o" $RUNTIME_INPUTS -- -framework CoreFoundation -lm $UNICORN_LIBS

    echo "== building the GTK4 panel model tests"
    "$CPLUS" --legacy-c --no-werror -c "$ROOT/tests/test_gtk_panels.c" $GUI_INCLUDES \
        -o "$OBJ/tests/test_gtk_panels.o" -- $CORE_CODE
    "$CPLUS" --legacy-c --no-werror -o "$BUILD/igi1vm_gtk_panel_tests" \
        "$OBJ/tests/test_gtk_panels.o" "$OBJ/gui/panel_model.o" $RUNTIME_INPUTS -- \
        -framework CoreFoundation -lm $UNICORN_LIBS

    echo "== built: $BUILD/igi1vm $BUILD/igi1vm-gui $BUILD/igi1vm_tests"
fi

if [ "${1:-}" = "test" ]; then
    echo "== test_no_demo_values"
    python3 "$ROOT/tests/test_no_demo_values.py"
    echo "== igi1vm_tests"
    "$BUILD/igi1vm_tests"
    echo "== igi1vm_negative_tests"
    "$BUILD/igi1vm_negative_tests"
    echo "== igi1vm_qsc_tests"
    "$BUILD/igi1vm_qsc_tests"
    echo "== igi1vm_gui_command_tests"
    "$BUILD/igi1vm_gui_command_tests"
    echo "== igi1vm_gui_tests"
    "$BUILD/igi1vm_gui_tests"
    echo "== igi1vm_gtk_editor_tests"
    "$BUILD/igi1vm_gtk_editor_tests"
    if [ "${IGI_GAME_PATH:-$HOME/Downloads/IGI}" != "" ] && [ -d "${IGI_GAME_PATH:-$HOME/Downloads/IGI}" ]; then
        echo "== igi1vm_game_tests"
        "$BUILD/igi1vm_game_tests"
    fi
fi
