#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Dezota LLC

"""Replay isolated z/Architecture floating-point instructions on Hercules."""

import argparse
from pathlib import Path
import re
import subprocess
import tempfile


# LDXR takes the rounding digit from the low fraction, independently of
# its characteristic. (1 + 2^-52)^2 retains its 2^-104 term in FPR2.
# LXER copies the source characteristic minus 14 to the low half.
# (-1) + (1 + 2^-20)^2 = 2^-19 + 2^-40 in short HFP.
HFP = {
    "ldxr-half": (
        "68000300682003082540", {0x300: "41100000000000000080000000000000"},
        {"FP04": "4110000000000001"},
    ),
    "mxdr-pair": (
        "68000300684003082704", {0x300: "41100000000000014110000000000001"},
        {"FP00": "4110000000000002", "FP02": "3300000000000010"},
    ),
    "lxer-characteristic": (
        "68000300B3260040", {0x300: "41100000ABCDEF12"},
        {"FP04": "4110000000000000", "FP06": "3300000000000000"},
    ),
    # MYHR writes one register. A non-pair register is permitted.
    # An exponent of -64 wraps to 64 without changing the positive sign.
    "myhr-single-register": (
        "6800030068400308B33D2040", {0x300: "41100000000000004110000000000000"},
        {"FP02": "4201000000000000"},
    ),
    "myhr-characteristic-wrap": (
        "6800030068200308B33D4020", {0x300: "00100000000000000010000000000000"},
        {"FP04": "4001000000000000"},
    ),
    "maer-cancellation": (
        "680003006820030868400310B32E0042",
        {0x300: "C1100000ABCDEF1241100001000000004110000100000000"},
        {"FP00": "3C200001ABCDEF12"},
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
    cases = HFP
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
