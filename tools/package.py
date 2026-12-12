"""Build GitHub release assets from an existing x64 build, using only the standard library."""
import argparse
from hashlib import sha256
from pathlib import Path
import re
import struct
from zipfile import ZIP_DEFLATED, ZipFile, ZipInfo

ROOT = Path(__file__).resolve().parents[1]
# A checkout can share a directory with local experiments, exports and saves.
SOURCE = """
.gitattributes .gitignore .github/workflows/package.yml
README.md INSTALL.txt CMakeLists.txt
plugin/BUILD.md plugin/RE.md plugin/build.sh
plugin/src/game.cpp plugin/src/game.hpp plugin/src/key_map.hpp
plugin/src/play_as.cpp plugin/src/play_as.hpp plugin/src/plugin.cpp
plugin/src/shape_core.cpp plugin/src/shape_core.hpp plugin/src/sig_match.hpp
plugin/tests/test_core.cpp plugin/tests/fake_menu.cpp plugin/tests/smoke_host.cpp
plugin/tests/gen_vectors.sh plugin/tests/vectors.txt
plugin/third_party/vise/LICENSE plugin/third_party/vise/vise.h
plugin/third_party/vise/vise.hpp plugin/third_party/vise/vise_menu_ext.h
presets/presets.ini tools/compose.py tools/package.py
vise-patch/INSTALL.txt vise-patch/NOTICES.txt vise-patch/vise-0.4.0-menu-sliders.patch
""".split()


def read_plugin(path, *markers):
    data = path.read_bytes()
    if data[:2] == b"MZ" and len(data) >= 64:
        pe = struct.unpack_from("<I", data, 60)[0]
        if (data[pe:pe + 6] == b"PE\0\0\x64\x86" and len(data) >= pe + 24
                and struct.unpack_from("<H", data, pe + 22)[0] & 0x2000
                and all(s.encode() + b"\0" in data for s in ("vise_plugin_init", "vise_plugin_shutdown", *markers))):
            return data
    raise SystemExit(f"Unexpected x64 plugin or version: {path}")


def make_zip(path, files):
    # Fixed order, timestamps and modes keep repeated packaging byte-identical.
    with ZipFile(path, "w") as archive:
        for name, data in sorted(files.items()):
            info = ZipInfo(name)
            info.create_system = 3
            info.external_attr = 0o100644 << 16
            archive.writestr(info, data, compress_type=ZIP_DEFLATED, compresslevel=9)
    with ZipFile(path) as archive:
        if set(archive.namelist()) != set(files) or archive.testzip() is not None:
            raise SystemExit(f"Archive verification failed: {path}")
    print(path)
    return f"{sha256(path.read_bytes()).hexdigest()}  {path.name}\n"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--plugin", type=Path, default=ROOT / "plugin/build/lucia-shape.asi")
    parser.add_argument("--menu", type=Path, help="also package a slider-enabled VISE 0.4.0 menu")
    parser.add_argument("--out", type=Path, default=ROOT / "dist")
    parser.add_argument("--tag", help="require a matching vX.Y.Z release tag")
    args = parser.parse_args()

    source = {name: (ROOT / name).read_bytes() for name in SOURCE}
    version = re.search(rb'kVersion = "(\d+\.\d+\.\d+)"', source["plugin/src/plugin.cpp"])[1].decode()
    if args.tag and args.tag != "v" + version:
        parser.error(f"Expected tag v{version}, got {args.tag}")
    stem = f"lucia-shape-v{version}"
    packages = {
        "win64": {
            "INSTALL.txt": source["INSTALL.txt"],
            "plugins/lucia-shape.asi": read_plugin(args.plugin, "lucia-shape", version),
            "plugins/lucia-shape/presets.ini": source["presets/presets.ini"],
            "plugins/lucia-shape/VISE-LICENSE.txt": source["plugin/third_party/vise/LICENSE"],
        },
        "source": {f"{stem}/{name}": data for name, data in source.items()},
    }
    if args.menu:
        packages["optional-sliders-vise-0.4.0"] = {
            "INSTALL.txt": source["vise-patch/INSTALL.txt"],
            "NOTICES.txt": source["vise-patch/NOTICES.txt"],
            "vise-menu.asi": read_plugin(args.menu, "vise_menu_get_sliders_v1"),
        }

    args.out.mkdir(parents=True, exist_ok=True)
    checksums = [make_zip(args.out / f"{stem}-{kind}.zip", files) for kind, files in packages.items()]
    (args.out / "SHA256SUMS").write_bytes("".join(checksums).encode("ascii"))


if __name__ == "__main__":
    main()
