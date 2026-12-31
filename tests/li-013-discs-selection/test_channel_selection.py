#!/usr/bin/env python3
# SPDX-License-Identifier: QPL-1.0
# Copyright 2026 Dezota LLC

"""Compare inert System/370 channel selection on configured macOS Hyperion."""

from argparse import ArgumentParser
from pathlib import Path
import shlex
import subprocess
from tempfile import TemporaryDirectory


def verify(build, source, install, findings):
    fixture = Path(__file__).with_name("channel_selection.c")
    libraries = install / "lib"
    with TemporaryDirectory(prefix="channel-selection-") as scratch:
        directory = Path(scratch)
        makefile = directory / "compile.mk"
        makefile.write_text(
            ".PHONY: channel-selection-compile\n"
            "channel-selection-compile:\n"
            "\t@printf '%s\\n' '$(COMPILE)'\n"
        )
        compile_command = shlex.split(subprocess.check_output(
            ["make", "-s", "-f", "Makefile", "-f", str(makefile),
             "channel-selection-compile"], cwd=build, text=True,
        ))
        binary = directory / "channel-selection"
        subprocess.run([
            *compile_command, "-O1", "-Wextra", "-Werror", "-UNDEBUG",
            "-ffunction-sections", "-fdata-sections", "-Wl,-dead_strip",
            str(fixture), str(source / "channel.c"), str(source / "io.c"),
            "-L", str(libraries), "-lherc", "-lhercd", "-lhercu",
            "-o", str(binary),
        ], cwd=build, check=True)
        subprocess.run([binary, *findings], cwd=directory, check=True)


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("--build", required=True, type=Path)
    parser.add_argument("--source", required=True, type=Path)
    parser.add_argument("--install", required=True, type=Path)
    parser.add_argument("--expect", action="append", choices=("H-005", "H-006", "H-007"),
                        default=[], help="Expected finding fix, repeat for combined patches.")
    args = parser.parse_args()
    verify(args.build.resolve(), args.source.resolve(), args.install.resolve(), args.expect)
