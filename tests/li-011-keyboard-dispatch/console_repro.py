#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Dezota LLC
"""Run Hyperion console regressions against a supplied executable or source file."""
# The extracted Hyperion source retains its original notices and QPL terms.

import argparse
import os
from pathlib import Path
import re
import subprocess
import tempfile


CONFIG = "ARCHMODE S/370\nNUMCPU 1\nMAXCPU 1\nMAINSIZE 2\n"


def run(binary, rc_commands, keyboard=b"", timeout=12):
    with tempfile.TemporaryDirectory(prefix="herclin-repro-") as directory:
        root = Path(directory)
        (root / "machine.cnf").write_text(CONFIG, encoding="ascii")
        (root / "test.rc").write_text(rc_commands, encoding="ascii")
        env = os.environ.copy()
        env.update(HOME=directory, LC_ALL="C")
        subprocess.run(
            [binary, "-f", "machine.cnf", "-r", "test.rc", "-o", "messages.log"],
            input=keyboard, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
            cwd=root, env=env, timeout=timeout, check=True,
        )
        return (root / "messages.log").read_text(encoding="ascii", errors="replace")


def keyboard_repro(binary):
    # The last command has no newline. The process must still exit normally.
    # Startup records may be replayed by the standalone baseline logger.
    commands = ["gpr 1=12345678", "gpr 1=23456789", "gpr 1=3456789A", "quit"]
    output = run(binary, "", "\n".join(commands).encode("ascii"))
    selected = [
        line for line in re.findall(r"HHC01603I (.*)", output)
        if line.startswith(("gpr ", "qui"))
    ]
    assert list(dict.fromkeys(selected)) == commands, selected[:20]


def keyboard_timeout_repro(source):
    contents = source.read_text()
    start = contents.index("        obtain_lock( &kb_lock );", contents.index("Read keyboard, pass to Command Handler"))
    end = contents.index("        sysblk.panel_init = 0;", start)
    fixture = Path(__file__).with_name("keyboard_harness.c")
    with tempfile.TemporaryDirectory(prefix="herclin-keyboard-repro-") as directory:
        root = Path(directory)
        (root / "keyboard_dispatch.inc").write_text(contents[start:end])
        executable = root / "keyboard-repro"
        subprocess.run([
            os.environ.get("CC", "cc"), "-std=c11", "-Wall", "-Wextra", "-Werror",
            "-UNDEBUG", "-I", root, fixture, "-o", executable,
        ], check=True, timeout=30)
        subprocess.run([executable], check=True, timeout=10)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    cases = {
        "keyboard": keyboard_repro,
        "keyboard-timeout": keyboard_timeout_repro,
    }
    parser.add_argument("case", choices=cases)
    parser.add_argument("candidate", type=Path, help="herclin executable or herclin.c for keyboard-timeout")
    options = parser.parse_args()
    cases[options.case](options.candidate.resolve(strict=True))
    print(f"PASS {options.case}")
