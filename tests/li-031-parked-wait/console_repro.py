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


def parked_wait_repro(binary):
    output = run(binary, """
r 180=0700
r 230=41100BAD82000338
r 338=000A1500000003FE
gpr 1=00DEADFF
psw cmwp=8 ia=180
b 180
start
pause 0.5
psw cmwp=A ia=230
start
pause 0.5
gpr
quit
""")
    states = set(re.findall(r"HHC00809I .+disabled wait state ([0-9A-F ]+)", output))
    assert states == {"000A0000 00000230"}, states
    values = set(re.findall(r"HHC02269I GR00=[0-9A-F]+ GR01=([0-9A-F]+)", output))
    assert values == {"00DEADFF"}, values


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("herclin", type=Path)
    options = parser.parse_args()
    parked_wait_repro(options.herclin.resolve(strict=True))
    print("PASS parked-wait")
