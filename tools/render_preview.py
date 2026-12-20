"""Build and render the real LVGL instrument without hardware (Windows/MSVC).

Uses PlatformIO's installed LVGL, or --lvgl PATH to an LVGL 8.4 source directory.
Writes BMPs and PNGs to build/preview; Pillow optionally adds a contact sheet.
"""
from pathlib import Path
import argparse
import os
import struct
import subprocess
import zlib

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "build" / "preview"


def find_lvgl(explicit):
    candidates = [Path(explicit)] if explicit else []
    candidates += list((ROOT / ".pio" / "libdeps").glob("*/lvgl"))
    candidates += list((ROOT.parent / "smooth-sweep" / ".pio" / "libdeps").glob("*/lvgl"))
    candidates += [Path.home() / "Documents/GitHub/skyglass/build/windows-simulator/deps/lvgl-8.4.0"]
    for path in candidates:
        if (path / "src/lvgl.h").exists() or (path / "lvgl.h").exists():
            return path.resolve()
    raise RuntimeError("LVGL not found. Run the PlatformIO build first or pass --lvgl PATH.")


def response_file(name, arguments):
    path = BUILD / name
    path.write_text("\n".join('"' + str(arg) + '"' for arg in arguments), encoding="utf-8")
    return path


def compile_preview(lvgl):
    vswhere = Path(os.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)")) / "Microsoft Visual Studio/Installer/vswhere.exe"
    if not vswhere.exists():
        raise RuntimeError("Install Visual Studio Build Tools with Desktop development with C++.")
    install = subprocess.check_output([
        str(vswhere), "-latest", "-products", "*", "-requires",
        "Microsoft.VisualStudio.Component.VC.Tools.x86.x64", "-property", "installationPath",
    ], text=True).strip()
    if not install:
        raise RuntimeError("Visual Studio C++ compiler not found.")
    vcvars = Path(install) / "VC/Auxiliary/Build/vcvars64.bat"
    objects = BUILD / "obj"
    objects.mkdir(parents=True, exist_ok=True)
    common = ["/nologo", "/O2", "/MD", "/utf-8", "/D_CRT_SECURE_NO_WARNINGS",
              "/D__builtin_trap=__debugbreak", "/DLV_CONF_INCLUDE_SIMPLE",
              "/I" + str(ROOT / "include"), "/I" + str(ROOT / "src"), "/I" + str(lvgl)]
    c_sources = sorted((lvgl / "src").rglob("*.c"))
    cpp_sources = [ROOT / "src/attitude_view.cpp", ROOT / "tools/render_preview.cpp"]
    c_rsp = response_file("c.rsp", common + ["/std:c11", "/c", "/Fo" + objects.as_posix() + "/"] + c_sources)
    cpp_rsp = response_file("cpp.rsp", common + ["/std:c++17", "/EHsc", "/c", "/Fo" + objects.as_posix() + "/"] + cpp_sources)
    executable = BUILD / "render-preview.exe"
    link_rsp = response_file("link.rsp", ["/NOLOGO", "/OUT:" + str(executable)] +
                             [objects / (source.stem + ".obj") for source in c_sources + cpp_sources])
    batch = BUILD / "compile.cmd"
    batch.write_text(f'@echo off\ncall "{vcvars}" >nul\nif errorlevel 1 exit /b 1\n'
                     f'cl @"{c_rsp}"\nif errorlevel 1 exit /b 1\n'
                     f'cl @"{cpp_rsp}"\nif errorlevel 1 exit /b 1\n'
                     f'link @"{link_rsp}"\n', encoding="utf-8")
    print("Building LVGL preview; details in " + str(BUILD / "build.log"), flush=True)
    with (BUILD / "build.log").open("w") as log:
        result = subprocess.run(["cmd", "/c", str(batch)], cwd=ROOT, stdout=log, stderr=subprocess.STDOUT)
    if result.returncode:
        print((BUILD / "build.log").read_text(errors="replace")[-10000:])
        raise RuntimeError("Preview build failed; see build/preview/build.log.")


def png_from_bmp(path):
    """Encode the harness's uncompressed 24-bit BMP using only the stdlib."""
    source = path.read_bytes()
    offset = struct.unpack_from("<I", source, 10)[0]
    width, height = struct.unpack_from("<ii", source, 18)
    stride = (width * 3 + 3) & ~3
    scanlines = bytearray()
    for y in range(height):
        start = offset + (height - 1 - y) * stride
        bgr = source[start:start + width * 3]
        rgb = bytearray(width * 3)
        rgb[0::3], rgb[1::3], rgb[2::3] = bgr[2::3], bgr[1::3], bgr[0::3]
        scanlines.append(0)  # PNG filter: none
        scanlines.extend(rgb)
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
    png = b"\x89PNG\r\n\x1a\n"
    png += chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0))
    png += chunk(b"IDAT", zlib.compress(scanlines)) + chunk(b"IEND", b"")
    path.with_suffix(".png").write_bytes(png)


def images():
    names = ["level", "pitch-bank", "invalid", "demo", "calibrating",
             "touch-holding", "touch-release", "touch-accepted", "touch-refused",
             "classic", "glass", "vintage", "night", "tilt-right", "tilt-left", "tilt-invalid", "tilt-demo", "boeing", "airbus", "cessna",
             "battery-footer", "settings-screen", "power-waiting"]
    for name in names:
        png_from_bmp(BUILD / (name + ".bmp"))
    try:
        from PIL import Image, ImageDraw
    except ImportError:
        print("BMP and PNG previews ready. Install Pillow for an optional contact sheet.")
        return
    sheet = Image.new("RGB", (466 * 3, 496 * ((len(names) + 2) // 3)), "#07101a")
    draw = ImageDraw.Draw(sheet)
    for index, name in enumerate(names):
        with Image.open(BUILD / (name + ".bmp")) as image:
            image.save(BUILD / (name + ".png"))
            x, y = index % 3 * 466, index // 3 * 496
            sheet.paste(image, (x, y + 30))
            draw.text((x + 16, y + 8), name.upper(), fill="white")
    sheet.save(BUILD / "contact-sheet.png")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--lvgl", help="Path to LVGL 8.4 source")
    parser.add_argument("--rebuild", action="store_true")
    args = parser.parse_args()
    BUILD.mkdir(parents=True, exist_ok=True)
    executable = BUILD / "render-preview.exe"
    inputs = [Path(__file__), ROOT / "tools/render_preview.cpp", ROOT / "src/attitude_view.cpp",
              ROOT / "src/attitude_view.h", ROOT / "src/touch_hold.h", ROOT / "src/touch_samples.h",
              ROOT / "src/config.h", ROOT / "include/lv_conf.h"]
    if args.rebuild or not executable.exists() or any(path.stat().st_mtime > executable.stat().st_mtime for path in inputs):
        compile_preview(find_lvgl(args.lvgl))
    subprocess.run([str(executable), str(BUILD)], cwd=ROOT, check=True)
    images()
    print("Previews ready in " + str(BUILD))


if __name__ == "__main__":
    main()
