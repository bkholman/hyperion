#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Dezota LLC
"""Run console regressions against the supplied stock Hyperion herclin binary."""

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


def disassembler_repro(binary):
    valid = run(binary, "r 1ffffe=0700\nu r1ffffe.2\nquit\n")
    invalid = run(binary, "r 1ffffe=4100\nu r1ffffe.2\nquit\n")
    valid_result = set(re.findall(r"HHC02289I.*", valid))
    invalid_result = set(re.findall(r"HHC02289I.*", invalid))
    assert len(valid_result) == 1, valid_result
    assert re.search(r"1FFFFE\b.*\b0700\b.*\b(BCR|NOPR)\b", valid_result.pop())
    assert all("1FFFFE  Addressing exception" in result for result in invalid_result)
    assert invalid_result, invalid


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("herclin", type=Path)
    options = parser.parse_args()
    disassembler_repro(options.herclin.resolve(strict=True))
    print("PASS disassembler")
