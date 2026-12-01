"""Compile actual upload handlers with mocked HTTP/flash boundaries and run tests."""
from pathlib import Path
import os
import shutil
import subprocess
import test_filter

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "build" / "tests" / "upload"
BUILD.mkdir(parents=True, exist_ok=True)
source = (ROOT / "src" / "attitude_web.cpp").read_text(encoding="utf-8")
state = source[source.index("struct UploadState {"):source.index("} uploadState;") + len("} uploadState;")]
callbacks = source[source.index("void failUpload("):source.index("void configureRoutes()")]
test = (ROOT / "tests" / "firmware_upload_test.cpp").read_text(encoding="utf-8")
test = test.replace("// INSERT_PRODUCTION_CALLBACKS", state + "\n" + callbacks)
test = test.replace('"firmware_upload.h"', '"' + (ROOT / "src" / "firmware_upload.h").as_posix() + '"')
generated = BUILD / "upload_callbacks_test.cpp"
generated.write_text(test, encoding="utf-8")
if os.name == "nt":
    test_filter.BUILD = BUILD
    test_filter.SOURCE = generated
    executable = test_filter.windows_build()
else:
    executable = BUILD / "upload_callbacks_test"
    compiler = os.environ.get("CXX") or shutil.which("c++")
    subprocess.run([compiler, "-std=c++17", "-Wall", "-Wextra", "-Werror", str(generated), "-o", str(executable)], check=True)
subprocess.run([str(executable)], check=True)
