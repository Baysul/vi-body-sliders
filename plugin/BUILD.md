# Building lucia-shape.asi

## GitHub

Run **Actions → Package → Run workflow** or push a tag matching the plugin
version, such as `v0.1.1`. Download the `lucia-shape` artifact and unpack it.
Attach the Windows ZIP, optional menu ZIP and `SHA256SUMS` to a GitHub Release.
The source ZIP contains just the project files. The workflow has read-only
repository permissions and leaves publication to the maintainer.

## Windows

From the repository root, use Visual Studio 2022 with the x64 C++ and
ClangCL tools, CMake 3.24 or newer and Python 3.

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -T ClangCL
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
python tools/package.py --plugin build/Release/lucia-shape.asi
```

## Linux

Use `clang-cl` and `lld-link` with an x64 MSVC CRT and Windows SDK in the
`cargo xwin` layout. The default SDK path is `~/.cache/cargo-xwin/xwin`.
The tests use Clang with ASan and UBSan. The smoke tests also need Wine.

```sh
sh plugin/build.sh          # unit tests, then the DLL
sh plugin/build.sh tests    # unit tests only
sh plugin/build.sh smoke    # tests, DLL, then both Wine smoke tests
python3 tools/package.py
```

Output: `plugin/build/lucia-shape.asi` (Windows x64 DLL, static CRT, imports only `KERNEL32.dll`,
exports `vise_plugin_init` and `vise_plugin_shutdown`). Everything runs under `nice -n 19 ionice -c3`.
Objects go to `$TMPDIR/lucia-shape-build` (default `/tmp`). Another xwin location: `XWIN=/path sh build.sh`.

The exact DLL command (what `build.sh` runs; `X=~/.cache/cargo-xwin/xwin`, from `plugin/`):

```sh
clang-cl --target=x86_64-pc-windows-msvc -fuse-ld=lld-link \
  /nologo /std:c++20 /O2 /MT /EHa /GS /W4 /WX /DNDEBUG /DUNICODE /D_UNICODE \
  -Wno-microsoft-cast -Wno-unused-command-line-argument \
  /imsvc $X/crt/include /imsvc $X/sdk/include/ucrt /imsvc $X/sdk/include/um /imsvc $X/sdk/include/shared \
  /I third_party/vise src/plugin.cpp src/game.cpp src/shape_core.cpp src/play_as.cpp \
  /Fo/tmp/lucia-shape-build/ /Fe build/lucia-shape.asi /LD \
  /link /LIBPATH:$X/crt/lib/x86_64 /LIBPATH:$X/sdk/lib/um/x86_64 /LIBPATH:$X/sdk/lib/ucrt/x86_64 \
  /DEBUG:NONE /OPT:REF /OPT:ICF /INCREMENTAL:NO kernel32.lib
```

`/EHa` matters: clang only guards faults raised inside *calls* in a `__try` block unless built with
`/EHa`. `game.cpp` also does its guarded reads through a non-inlined function, so either alone is
enough. The wine smoke test caught the unguarded case.

## Tests

* `tests/test_core.cpp` (native, ASan + UBSan): parses the real `presets/presets.ini`, checks the
  formula against 142 vectors from `tools/compose.py` (exact `%.4g` string match), and covers lenient
  parsing (comments, case-insensitive hex, `0x`, duplicates, bad tokens), clamping, stepping, plan
  capacity, state file round trips, player identification and incomplete outfits.
  Regenerate the vectors after editing presets.ini with
  `sh plugin/tests/gen_vectors.sh`.
* `tests/smoke_host.cpp` + `tests/fake_menu.cpp` (`build.sh smoke`): a Windows exe run with the
  system `wine` in a throwaway prefix (`/tmp/lucia-shape-build/wineprefix`, its own wineserver,
  never the game's; `winedbg` disabled so a crash cannot pop a window). It checks that every game call fails cleanly on bad addresses (SEH), loads the
  `.asi` with a fake VISE host and a fake `vise-menu.asi`, presses menu items, and checks the
  labels and the saved state file. It cannot reach the game paths (no game image), so in-game
  behaviour needs a separate play test.

## Release files

The packager writes a player ZIP, a source ZIP and SHA-256 checksums to
`dist/`. Pass `--menu path/to/vise-menu.asi` to produce the optional slider
ZIP as well. Build that menu from a clean VISE 0.4.0 checkout with
`vise-patch/vise-0.4.0-menu-sliders.patch`. The exact checkout, build and
offline test commands are in [the workflow](../.github/workflows/package.yml).
The VISE SDK headers and their MIT notice are in `plugin/third_party/vise`.
See [INSTALL.txt](../INSTALL.txt) for setup and controls.

## Layout

```
plugin/
  src/shape_core.{hpp,cpp}  presets.ini parser, formula, state file (portable)
  src/play_as.{hpp,cpp}     character settings, outfit checks, switch logic (portable)
  src/game.{hpp,cpp}        game addresses, signature checks, SEH-guarded calls (Windows)
  src/plugin.cpp            VISE entry, script tick, Lucia lookup, menu, persistence
  tests/                    unit tests, vectors, wine smoke test
  third_party/vise/         VISE SDK headers (MIT, see LICENSE there)
  RE.md  BUILD.md  build.sh
```
