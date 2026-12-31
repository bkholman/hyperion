#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Dezota LLC
"""Exercise log_read or cursor publication from a Hyperion logger.c."""
# The extracted Hyperion source retains its original notices and QPL terms.
import argparse
import os
from pathlib import Path
import subprocess
import tempfile


def reader(contents):
    start = contents.index("DLL_EXPORT int log_read(")
    end = contents.index("\n}", start) + 3
    return contents[start:end]


def run(case, source):
    contents = source.read_text()
    extract, include, fixture_name = {
        "reader": (reader, "logger_read.inc", "logger_read_harness.c"),
    }[case]
    fixture = Path(__file__).with_name(fixture_name)
    with tempfile.TemporaryDirectory(prefix="hyperion-logger-repro-") as temporary:
        root = Path(temporary)
        (root / include).write_text(extract(contents))
        binary = root / "logger-repro"
        subprocess.run([
            os.environ.get("CC", "cc"), "-std=c11", "-Wall", "-Wextra", "-Werror",
            "-UNDEBUG", "-fsanitize=address,undefined", "-I", root, fixture, "-o", binary,
        ], check=True, timeout=30)
        subprocess.run([binary], check=True, timeout=10)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("logger_c", type=Path)
    options = parser.parse_args()
    run("reader", options.logger_c)
