#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0

"""Build and run PC battery host tests."""

import os
import shlex
import subprocess
import tempfile
from pathlib import Path


def main():
    root = Path(__file__).resolve().parent

    flags = shlex.split(subprocess.check_output(
        ["pkg-config", "--cflags", "--libs", "gtest_main"],
        text=True,
    ))

    compiler = shlex.split(os.environ.get("CXX", "g++"))

    with tempfile.TemporaryDirectory(
            prefix="pc-health-test-") as directory:

        binary = Path(directory) / "battery_pack_test"

        subprocess.run(
            compiler + [
                "-std=c++17",
                "-Wall",
                "-Wextra",
                "-Werror",
                "-pedantic",
                str(root / "battery_pack.cpp"),
                str(root / "battery_pack_test.cpp"),
                str(root / "battery_publisher_test.cpp"),
                "-o", str(binary),
            ] + flags + ["-pthread"],
            check=True,
        )

        subprocess.run([str(binary)], check=True)


if __name__ == "__main__":
    main()
