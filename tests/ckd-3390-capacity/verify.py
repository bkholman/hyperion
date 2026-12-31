#!/usr/bin/env python3
# Copyright (c) 2026 Dezota LLC
# SPDX-License-Identifier: MIT
"""Verify the 3390 WRITE CKD capacity boundary."""

import argparse
import os
import shlex
import sys
from hashlib import sha256
from pathlib import Path
from shutil import copyfile
from struct import pack, unpack_from
import subprocess
import tempfile


def run_probe(binary, directory, core, device, environment, *args):
    result = subprocess.run([binary, *args], cwd=directory, text=True, timeout=15,
                            capture_output=True, env=environment)
    output = result.stdout
    if result.returncode:
        raise RuntimeError(f"{Path(args[0]).name}: {output}{result.stderr}")
    paths = {}
    cases = []
    for line in output.splitlines():
        if line.startswith("case "):
            cases.append(line.removeprefix("case "))
        elif line.startswith(("engine=", "device=")):
            name, path = line.split("=", 1)
            paths[name] = Path(path).resolve(strict=True)
    if paths != {"engine": core, "device": device} or not cases:
        raise RuntimeError(f"Probe did not report the expected libraries and cases:\n{output}")
    return cases


def run_utility(*command, directory, environment):
    result = subprocess.run(command, cwd=directory, capture_output=True, text=True, timeout=15, env=environment)
    if result.returncode:
        raise RuntimeError(f"{command[0]} returned {result.returncode}\n{result.stdout}\n{result.stderr}")


def blank_images(hercules, directory, environment):
    raw = directory / "seed.ckd"
    compressed = directory / "seed.cckd"
    run_utility(hercules / "bin/dasdinit", "-r", raw, "3390", "2", directory=directory, environment=environment)
    with raw.open("r+b") as stream:
        header = stream.read(512)
        heads, stride = unpack_from("<II", header, 8)
        assert header[:8] == b"CKD_P370" and heads == 15 and stride == 56832
        track = bytearray(stride)
        track[3:5] = pack(">H", 1)
        track[5:13] = pack(">HHBBH", 0, 1, 0, 0, 8)
        track[21:29] = pack(">HHBBH", 0, 1, 1, 0, 55641)
        track[29:55670] = b"\x6a" * 55641
        track[55670:55678] = b"\xff" * 8
        stream.seek(512 + stride)
        stream.write(track)
    run_utility(hercules / "bin/dasdcopy", "-q", "-z", raw, compressed, directory=directory, environment=environment)
    assert compressed.read_bytes()[:8] == b"CKD_C370"
    return raw, compressed, stride


def verify_media(binary, hercules, directory, core, device, environment, seeds):
    raw, compressed, stride = seeds
    raw_data = raw.read_bytes()[512:]
    witness = []
    failures = []
    for seed in (raw, compressed):
        for outcome, keylen in (("under", 0), ("fit", 3), ("reject", 3)):
            for sli in ("clear", "set"):
                candidate = directory / f"{outcome}-{sli}{seed.suffix}"
                copyfile(seed, candidate)
                print(f"Checking {candidate.name}", flush=True)
                try:
                    cases = run_probe(binary, directory, core, device, environment, candidate, outcome, sli)
                except RuntimeError as error:
                    failures.append(str(error))
                    continue
                assert len(cases) == 1
                reopened = candidate
                if seed == compressed:
                    reopened = candidate.with_suffix(".readback")
                    run_utility(hercules / "bin/dasdcopy", "-q", "-r", "-o", "CKD",
                                candidate, reopened, directory=directory, environment=environment)
                expected = bytearray(raw_data)
                if outcome != "reject":
                    r2 = stride + 55670
                    record = pack(">HHBBH", 0, 1, 2, keylen, 22)
                    record += b"\x5a" * (keylen + 22) + b"\xff" * 8
                    expected[r2:r2 + len(record)] = record
                assert reopened.read_bytes()[512:] == expected, (
                    f"{candidate.name} differed in track readback or adjacent tracks.")
                witness.append(f"media={seed.suffix[1:]} {cases[0]} all_tracks=verified")
    if failures:
        print(*witness, sep="\n")
        raise RuntimeError("\n".join(failures))
    return witness


def file_digest(path):
    digest = sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def compile_command(build, scratch):
    recipe = scratch / "test-inputs.mk"
    recipe.write_text(".PHONY: capacity-test-inputs\n"
                      "capacity-test-inputs:\n\t@printf '%s\\n' '$(COMPILE)'\n")
    return shlex.split(subprocess.check_output(
        ["make", "-s", "-f", "Makefile", "-f", recipe, "capacity-test-inputs"],
        cwd=build, text=True))


def verify(build, hercules, repeat):
    libraries = hercules / "lib"
    suffix = ".dylib" if sys.platform == "darwin" else ".so"
    core = (libraries / f"libherc{suffix}").resolve(strict=True)
    device = (libraries / f"libhercd{suffix}").resolve(strict=True)
    expected = {path: file_digest(path) for path in (core, device)}
    loader_var = "DYLD_LIBRARY_PATH" if sys.platform == "darwin" else "LD_LIBRARY_PATH"
    environment = dict(os.environ, **{loader_var: str(libraries)})
    fixture = Path(__file__).with_name("capacity.c").resolve()

    with tempfile.TemporaryDirectory(prefix="ckd-3390-capacity-") as scratch:
        directory = Path(scratch)
        binary = directory / "capacity"
        command = compile_command(build, directory)
        subprocess.run([
            *command, "-O1", "-Wextra", "-Werror", "-UNDEBUG", fixture,
            "-L", libraries, "-lherc", "-lhercd", "-lhercs", "-lhercu",
            *([] if sys.platform == "darwin" else ["-ldl"]), "-o", binary,
        ], cwd=build, check=True)
        seeds = blank_images(hercules, directory, environment)
        witness = None
        for _ in range(repeat):
            cases = verify_media(binary, hercules, directory, core, device, environment, seeds)
            if witness is None:
                witness = cases
            elif cases != witness:
                raise RuntimeError("Identical CKD scenarios produced different results.")

    for path, digest in expected.items():
        if file_digest(path) != digest:
            raise RuntimeError(f"The supplied library changed during the fixture run: {path}")
        print(f"SHA-256 {digest} at {path}")
    print(*witness, sep="\n")
    print(f"Verified {repeat} run(s), each with {len(witness)} CKD channel cases.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", type=Path, required=True, help="Configured Hyperion build directory")
    parser.add_argument("--install", type=Path, required=True, help="Installation prefix with bin/ and lib/")
    parser.add_argument("--repeat", type=int, default=1)
    args = parser.parse_args()
    if args.repeat < 1:
        parser.error("--repeat must be positive")
    verify(args.build.resolve(), args.install.resolve(), args.repeat)
