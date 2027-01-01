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

    echo "== linking igi1vm"
    LINK_INPUTS="$OBJ/core/src_main.c.o"
    for object in "$OBJ"/core/*.o; do
        [ "$object" = "$OBJ/core/src_main.c.o" ] && continue
        LINK_INPUTS="$LINK_INPUTS $object"
    done
    for object in "$OBJ"/recovered/*.o; do
        LINK_INPUTS="$LINK_INPUTS $object"
    done
    "$CPLUS" --legacy-c --no-werror -o "$BUILD/igi1vm" $LINK_INPUTS -- \
        -framework CoreFoundation -lm $UNICORN_LIBS

    RUNTIME_INPUTS=""
    for object in "$OBJ"/core/*.o; do
        [ "$object" = "$OBJ/core/src_main.c.o" ] && continue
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
            $ROOT/gui/gtk/preview_panel.c $ROOT/gui/gtk/settings_dialog.c"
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
    "$CPLUS" --legacy-c --no-werror -o "$BUILD/igi1vm_gtk_editor_tests" \
        "$OBJ/tests/test_gtk_editor.o" "$OBJ/gui/gtk_document.o" $RUNTIME_INPUTS -- \
        -framework CoreFoundation -lm $UNICORN_LIBS

    echo "== building the GTK4 panel model tests"
    "$CPLUS" --legacy-c --no-werror -c "$ROOT/tests/test_gtk_panels.c" $GUI_INCLUDES \
        -o "$OBJ/tests/test_gtk_panels.o" -- $CORE_CODE
    "$CPLUS" --legacy-c --no-werror -o "$BUILD/igi1vm_gtk_panel_tests" \
        "$OBJ/tests/test_gtk_panels.o" "$OBJ/gui/panel_model.o" $RUNTIME_INPUTS -- \
        -framework CoreFoundation -lm $UNICORN_LIBS

    echo "== built: $BUILD/igi1vm $BUILD/igi1vm-gui $BUILD/igi1vm_tests"
fi

if [ "${1:-}" = "test" ]; then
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
