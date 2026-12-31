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


def fetch_fault_repro(binary):
    output = run(binary, """
r 68=0002000000000200
psw cmwp=0 ia=200000
start
pause 0.5
r 28-2f
quit
""")
    assert re.search(r"HHC00801I .*Addressing exception interruption code 0005 ilc 2", output), output
    result = re.search(r"HHC02290I R:00000020\s+([0-9A-F]{8} [0-9A-F]{8})", output)
    assert result and result[1] == "00000005 40200002", result[1] if result else output


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("herclin", type=Path)
    options = parser.parse_args()
    fetch_fault_repro(options.herclin.resolve(strict=True))
    print("PASS fetch-fault")
