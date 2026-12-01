"""Build and run portable attitude-filter tests; no board or Python packages needed.

Windows: uses Visual Studio C++ Build Tools, discovered through vswhere.
Linux/macOS: uses the CXX environment variable or the available c++ compiler.
All generated files remain in build/tests.
"""
from pathlib import Path
import os
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "build" / "tests"
SOURCE = ROOT / "tests" / "attitude_filter_test.cpp"


def windows_build():
    installer = Path(os.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)"))
    vswhere = installer / "Microsoft Visual Studio" / "Installer" / "vswhere.exe"
    if not vswhere.is_file():
        raise RuntimeError("Install Visual Studio Build Tools with Desktop development with C++.")
    install = subprocess.check_output([
        str(vswhere), "-latest", "-products", "*", "-requires",
        "Microsoft.VisualStudio.Component.VC.Tools.x86.x64", "-property", "installationPath",
    ], text=True).strip()
    if not install:
        raise RuntimeError("Visual Studio C++ compiler was not found by vswhere.")
    vcvars = Path(install) / "VC" / "Auxiliary" / "Build" / "vcvars64.bat"
    executable = BUILD / "attitude_filter_test.exe"
    args = ["/nologo", "/std:c++17", "/EHsc", "/W4", "/WX", "/utf-8",
            str(SOURCE), "/Fe:" + str(executable),
            "/Fo:" + str(BUILD / "attitude_filter_test.obj")]
    response = BUILD / "compile.rsp"
    response.write_text("\n".join('"' + arg + '"' for arg in args), encoding="utf-8")
    batch = BUILD / "compile.cmd"
    batch.write_text(
        f'@echo off\ncall "{vcvars}" >nul\nif errorlevel 1 exit /b 1\n'
        f'cl @"{response}"\nexit /b %errorlevel%\n', encoding="utf-8")
    subprocess.run(["cmd", "/d", "/c", str(batch)], cwd=BUILD, check=True)
    return executable


def main():
    BUILD.mkdir(parents=True, exist_ok=True)
    if os.name == "nt":
        executable = windows_build()
    else:
        compiler = os.environ.get("CXX") or shutil.which("c++")
        if not compiler:
            raise RuntimeError("Install a C++17 compiler or set CXX to its executable path.")
        executable = BUILD / "attitude_filter_test"
        subprocess.run([compiler, "-std=c++17", "-Wall", "-Wextra", "-Werror",
                        str(SOURCE), "-o", str(executable)], cwd=BUILD, check=True)
    subprocess.run([str(executable)], cwd=BUILD, check=True)
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, RuntimeError, subprocess.CalledProcessError) as error:
        print(f"Filter tests failed: {error}", file=sys.stderr)
        sys.exit(1)
