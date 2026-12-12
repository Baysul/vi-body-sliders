#!/bin/sh
# Builds lucia-shape.asi (Windows x64 DLL) with clang-cl + lld-link against the
# MSVC CRT/SDK that cargo-xwin already downloaded, then builds and runs the
# native unit tests. Usage (from anywhere):
#   sh plugin/build.sh            # DLL + tests
#   sh plugin/build.sh tests      # tests only
# Output: plugin/build/lucia-shape.asi
set -eu
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/.." && pwd)
xwin=${XWIN:-$HOME/.cache/cargo-xwin/xwin}
obj=${TMPDIR:-/tmp}/lucia-shape-build
out="$here/build"
mkdir -p "$obj" "$out"
nice_="nice -n 19 ionice -c3"

# --- native unit tests (formula + ini parsing) ---------------------------
$nice_ clang++ -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    "$here/src/shape_core.cpp" "$here/src/play_as.cpp" "$here/tests/test_core.cpp" -o "$obj/test_core"
"$obj/test_core" "$root/presets/presets.ini" "$here/tests/vectors.txt"
[ "${1:-}" = tests ] && exit 0

# --- Windows DLL ----------------------------------------------------------
for d in "$xwin/crt/include" "$xwin/sdk/include/ucrt" "$xwin/sdk/include/um" "$xwin/sdk/include/shared" \
         "$xwin/crt/lib/x86_64" "$xwin/sdk/lib/um/x86_64" "$xwin/sdk/lib/ucrt/x86_64"; do
    [ -d "$d" ] || { echo "missing $d (set XWIN to the xwin cache root)" >&2; exit 1; }
done
$nice_ clang-cl --target=x86_64-pc-windows-msvc -fuse-ld=lld-link \
    /nologo /std:c++20 /O2 /MT /EHa /GS /W4 /WX /DNDEBUG /DUNICODE /D_UNICODE \
    -Wno-microsoft-cast -Wno-unused-command-line-argument \
    /imsvc "$xwin/crt/include" /imsvc "$xwin/sdk/include/ucrt" \
    /imsvc "$xwin/sdk/include/um" /imsvc "$xwin/sdk/include/shared" \
    /I "$here/third_party/vise" \
    "$here/src/plugin.cpp" "$here/src/game.cpp" "$here/src/shape_core.cpp" "$here/src/play_as.cpp" \
    /Fo"$obj/" /Fe"$out/lucia-shape.asi" /LD \
    /link /LIBPATH:"$xwin/crt/lib/x86_64" /LIBPATH:"$xwin/sdk/lib/um/x86_64" \
    /LIBPATH:"$xwin/sdk/lib/ucrt/x86_64" /DEBUG:NONE /OPT:REF /OPT:ICF /INCREMENTAL:NO \
    kernel32.lib
rm -f "$out/lucia-shape.lib" "$out/lucia-shape.exp"
echo "built $out/lucia-shape.asi ($(stat -c %s "$out/lucia-shape.asi") bytes)"
[ "${1:-}" = smoke ] || exit 0

# --- optional: smoke test under wine in a throwaway prefix ------------------
# Loads the .asi with a fake VISE host and checks the SEH guards. Uses its own
# WINEPREFIX (and so its own wineserver); never the game's prefix.
$nice_ clang-cl --target=x86_64-pc-windows-msvc -fuse-ld=lld-link \
    /nologo /std:c++20 /O2 /MT /EHa /W4 /WX /DNDEBUG -Wno-unused-command-line-argument \
    /imsvc "$xwin/crt/include" /imsvc "$xwin/sdk/include/ucrt" \
    /imsvc "$xwin/sdk/include/um" /imsvc "$xwin/sdk/include/shared" \
    /I "$here/third_party/vise" \
    "$here/tests/smoke_host.cpp" "$here/src/game.cpp" \
    /Fo"$obj/" /Fe"$obj/smoke_host.exe" \
    /link /LIBPATH:"$xwin/crt/lib/x86_64" /LIBPATH:"$xwin/sdk/lib/um/x86_64" \
    /LIBPATH:"$xwin/sdk/lib/ucrt/x86_64" kernel32.lib
smoke_dir="$obj/smoke"
$nice_ clang-cl --target=x86_64-pc-windows-msvc -fuse-ld=lld-link \
    /nologo /std:c++20 /O2 /MT /W4 /WX -Wno-unused-command-line-argument \
    /imsvc "$xwin/crt/include" /imsvc "$xwin/sdk/include/ucrt" \
    /imsvc "$xwin/sdk/include/um" /imsvc "$xwin/sdk/include/shared" \
    /I "$here/third_party/vise" "$here/tests/fake_menu.cpp" \
    /Fo"$obj/" /Fe"$obj/vise-menu.asi" /LD \
    /link /LIBPATH:"$xwin/crt/lib/x86_64" /LIBPATH:"$xwin/sdk/lib/um/x86_64" \
    /LIBPATH:"$xwin/sdk/lib/ucrt/x86_64" kernel32.lib
mkdir -p "$obj/full"
$nice_ clang-cl --target=x86_64-pc-windows-msvc -fuse-ld=lld-link \
    /nologo /std:c++20 /O2 /MT /W4 /WX /DFAKE_FULL -Wno-unused-command-line-argument \
    /imsvc "$xwin/crt/include" /imsvc "$xwin/sdk/include/ucrt" \
    /imsvc "$xwin/sdk/include/um" /imsvc "$xwin/sdk/include/shared" \
    /I "$here/third_party/vise" "$here/tests/fake_menu.cpp" \
    /Fo"$obj/full/" /Fe"$obj/full/vise-menu.asi" /LD \
    /link /LIBPATH:"$xwin/crt/lib/x86_64" /LIBPATH:"$xwin/sdk/lib/um/x86_64" \
    /LIBPATH:"$xwin/sdk/lib/ucrt/x86_64" kernel32.lib
rm -rf "$smoke_dir" && mkdir -p "$smoke_dir/lucia-shape" "$smoke_dir/full/lucia-shape"
cp "$out/lucia-shape.asi" "$obj/vise-menu.asi" "$smoke_dir/"
cp "$root/presets/presets.ini" "$smoke_dir/lucia-shape/presets.ini"
cp "$out/lucia-shape.asi" "$obj/full/vise-menu.asi" "$smoke_dir/full/"
cp "$root/presets/presets.ini" "$smoke_dir/full/lucia-shape/presets.ini"
# winedbg disabled: a crash must fail the test quietly, not open a window on
# the desktop (it would take focus from a running game).
export WINEPREFIX="$obj/wineprefix" WINEDEBUG=-all WINEDLLOVERRIDES="winedbg.exe=d"
set +e
$nice_ wine "$obj/smoke_host.exe" "$(winepath -w "$smoke_dir/lucia-shape.asi" 2>/dev/null)" \
    "$(winepath -w "$smoke_dir/vise-menu.asi" 2>/dev/null)"
status=$?
echo "--- again with the patched vise-menu's tables (slider rows, Play as):"
$nice_ wine "$obj/smoke_host.exe" "$(winepath -w "$smoke_dir/full/lucia-shape.asi" 2>/dev/null)" \
    "$(winepath -w "$smoke_dir/full/vise-menu.asi" 2>/dev/null)" full
[ $? -eq 0 ] || status=1
set -e
echo "--- state file written by the plugin:"
cat "$smoke_dir/lucia-shape/lucia-shape-state.ini" 2>/dev/null || echo "(none)"
wineserver -k 2>/dev/null || true
exit $status
