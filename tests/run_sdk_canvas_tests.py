#!/usr/bin/env python3
"""Test the actual SDK canvas query and RGN acquisition with host mocks."""
import argparse
import hashlib
import os
from pathlib import Path
import subprocess
import tempfile

APP = Path(__file__).resolve().parents[1]


def function(source, signature):
    start = source.index(signature)
    brace = source.index("{", start)
    end, depth = brace + 1, 1
    while depth:
        depth += (source[end] == "{") - (source[end] == "}")
        end += 1
    return source[start:end]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--sdk", type=Path, default=APP.parent)
    args = parser.parse_args()
    root = Path(tempfile.mkdtemp(prefix="aov-sdk-canvas-"))
    files = [args.sdk / "osdrv/interdrv/vpss/driver/vpss_rgn_ctrl.c",
             args.sdk / "osdrv/interdrv/rgn/driver/rgn.c"]
    functions = [function(files[0].read_text(), "s32 vpss_is_rgn_addr_in_use("),
                 function(files[1].read_text(), "int rgn_get_canvas_info(")]
    (root / "sdk_canvas_functions.h").write_text("\n\n".join(functions) + "\n")
    command = ["gcc", "-D_GNU_SOURCE", "-Wall", "-Wextra", "-Werror", "-O1", "-g",
               "-fsanitize=address,undefined", "-pthread", "-I" + str(root),
               str(APP / "tests/sdk_canvas_test.c"), "-o", str(root / "canvas_test")]
    log = ["Sources:"] + [str(file) + " SHA256=" + hashlib.sha256(file.read_bytes()).hexdigest()
                            for file in files]
    log += ["Build: " + " ".join(command)]
    built = subprocess.run(command, capture_output=True, text=True)
    log += [built.stdout, built.stderr, "Build exit: " + str(built.returncode)]
    if built.returncode == 0:
        result = subprocess.run([str(root / "canvas_test")], capture_output=True, text=True,
                                env=dict(os.environ, ASAN_OPTIONS="detect_leaks=0",
                                         UBSAN_OPTIONS="halt_on_error=1"), timeout=30)
        log += [result.stdout, result.stderr, "Test exit: " + str(result.returncode)]
        status = result.returncode
    else:
        status = built.returncode
    (root / "test.log").write_text("\n".join(log) + "\n")
    print("\n".join(log))
    print("Artifacts:", root)
    raise SystemExit(status)


if __name__ == "__main__":
    main()
