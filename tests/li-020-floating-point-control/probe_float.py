#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Dezota LLC

"""Replay isolated z/Architecture floating-point instructions on Hercules."""

import argparse
from pathlib import Path
import re
import subprocess
import tempfile


# CFEBR consumes +2^-149 with rounding toward +infinity. M4=4
# suppresses the inexact flag but leaves the result unchanged.
# MAEBR chooses the third operand's quiet NaN payload.
# LEDBR M3=2 is reserved and raises a specification exception.
# LFAS/SFASR combine old quantum flag with the incoming quantum mask and
# signal a data exception, setting the FPC data exception code to 7.
BFP = {
    "cfebr-subnormal": (
        "68000300B3986010", {0x300: "00000001FEDCBA98"},
        {"R1": "0000000000000001", "FPC": "00080000"},
    ),
    "cfebr-subnormal-suppress": (
        "68000300B3986410", {0x300: "00000001FEDCBA98"},
        {"R1": "0000000000000001", "FPC": "00000000"},
    ),
    "maebr-nan-source": (
        "680003006820030868400310B30E0042",
        {0x300: "3F800000ABCDEF127FC00022000000007FC0004400000000"},
        {"FP00": "7FC00044ABCDEF12"},
    ),
    "ledbr-reserved-rounding": (
        "68000300B3442020", {0x300: "3FF0000000000000"},
        {"WAIT": "0000000000000BAE", "PGM": "00040006"},
    ),
    "lfas-quantum": (
        "B29D0300B2BD0304", {0x300: "0004000004000000"},
        {"WAIT": "0000000000000BAE", "PGM": "00040007", "FPC": "04040700"},
    ),
    "sfasr-quantum": (
        "B29D030058100304B3850010", {0x300: "0004000004000000"},
        {"WAIT": "0000000000000BAE", "PGM": "00040007", "FPC": "04040700"},
    ),
}


def probe(binary, directory, code, data):
    config = directory / "test.cnf"
    commands = directory / "test.rc"
    config.write_text("mainsize 2\nnumcpu 1\n")
    image = {
        0x1A0: "00000001800000000000000000000200",  # Restart PSW.
        0x1D0: "00000001800000000000000000000280",  # Program new PSW.
        0x200: code + "B29C0348B2B20380",  # Record FPC; load normal wait.
        0x280: "B29C0348B2B20390",  # Record FPC; load program-check wait.
        0x380: "00020001800000000000000000000600",
        0x390: "00020001800000000000000000000BAE",
        **data,
    }
    instructions = ["sysclear", "archmode esame", "cr 0=00040000"]
    instructions.extend(f"r {address:X}={value}" for address, value in image.items())
    instructions.extend([
        "restart", "pause 0.5", "psw", "fpr", "gpr",
        "r 8C-8F", "r 348-34B", "pause 0.2", "quit",
    ])
    commands.write_text("\n".join(instructions) + "\n")
    console = directory / "console.log"
    with console.open("w") as log:
        with subprocess.Popen(
            [str(binary), "-f", config.name, "-r", commands.name],
            stdin=subprocess.PIPE, stdout=log, stderr=subprocess.STDOUT, cwd=directory,
        ) as process:
            try:
                status = process.wait(timeout=10)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()
                raise
    if status:
        raise RuntimeError(f"Hercules exited {status}")
    output = console.read_text(errors="replace")
    patterns = {
        "WAIT": r"Processor CP00 PSW: 0002000180000000 ([0-9A-F]{16})",
        "PGM": r"R:0000000000000080 +([0-9A-F]{8})",
        "FPC": r"R:0000000000000340 +([0-9A-F]{8})",
        "R1": r"\bR1=([0-9A-F]{16})",
    }
    values = dict(re.findall(r"\b(FP\d\d)=([0-9A-F]{16})", output))
    for name, pattern in patterns.items():
        match = re.search(pattern, output)
        values[name] = match[1] if match else None
    return values


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("hercules", type=Path, help="Hercules binary or build-tree libtool wrapper")
    parser.add_argument("--output", type=Path, help="Save logs in a new directory")
    args = parser.parse_args()
    binary = args.hercules.resolve(strict=True)
    cases = BFP
    if args.output:
        output = args.output.resolve()
        output.mkdir()
        return run(binary, output, cases)
    with tempfile.TemporaryDirectory(prefix="hyperion-float-") as output:
        return run(binary, Path(output), cases)


def run(binary, output, cases):
    failures = 0
    for name, (code, data, expected) in cases.items():
        directory = output / name
        directory.mkdir()
        expected = {"WAIT": "0000000000000600", "PGM": "00000000", **expected}
        actual = probe(binary, directory, code, data)
        differences = {
            key: {"expected": value, "observed": actual.get(key)}
            for key, value in expected.items() if actual.get(key) != value
        }
        if differences:
            failures += 1
            print(f"FAIL {name}: {differences}")
        else:
            print(f"PASS {name}: {expected}")
    return int(bool(failures))


if __name__ == "__main__":
    raise SystemExit(main())
